// qpwgraph_layout.cpp
//
/****************************************************************************
   Copyright (C) 2026, ArturoAtomplay. All rights reserved.

   This program is free software; you can redistribute it and/or
   modify it under the terms of the GNU General Public License
   as published by the Free Software Foundation; either version 2
   of the License, or (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License along
   with this program; if not, write to the Free Software Foundation, Inc.,
   51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

*****************************************************************************/

#include "qpwgraph_layout.h"

#include "qpwgraph_node.h"
#include "qpwgraph_port.h"
#include "qpwgraph_connect.h"

#include <QMap>
#include <QPair>
#include <QRectF>

#include <algorithm>
#include <limits>


// Layout spacing (scene units).
static const qreal LAYER_GAP     = 120.0; // between columns.
static const qreal NODE_GAP      =  24.0; // between nodes in a column.
static const qreal DUMMY_GAP     =  24.0; // next to a placeholder.
static const qreal DUMMY_WIRE    =  20.0; // placeholder height per wire.
static const qreal COMPONENT_GAP =  60.0; // between components.
static const qreal LOOSE_GAP     =  40.0; // between unconnected nodes.

static const int ORDER_ROUNDS = 24;
static const int ALIGN_ROUNDS = 12;


//----------------------------------------------------------------------------
// qpwgraph_layout -- Layered (Sugiyama style) automatic graph layout.

qpwgraph_layout::qpwgraph_layout ( const QList<qpwgraph_node *>& nodes )
	: m_nodes(nodes)
{
}


QHash<qpwgraph_node *, QPointF> qpwgraph_layout::arrange (void)
{
	QHash<qpwgraph_node *, QPointF> result;

	const int nnodes = m_nodes.size();
	if (nnodes < 1)
		return result;

	QHash<qpwgraph_node *, int> index;
	QPointF origin(
		std::numeric_limits<qreal>::max(),
		std::numeric_limits<qreal>::max());
	for (int i = 0; i < nnodes; ++i) {
		qpwgraph_node *node = m_nodes.at(i);
		index.insert(node, i);
		const QRectF& rect = node->sceneBoundingRect();
		origin.setX(qMin(origin.x(), rect.left()));
		origin.setY(qMin(origin.y(), rect.top()));
	}

	// Collect connections among the given nodes only...
	QList<Edge> edges;
	for (int i = 0; i < nnodes; ++i) {
		qpwgraph_node *node1 = m_nodes.at(i);
		const qreal top1 = node1->sceneBoundingRect().top();
		foreach (qpwgraph_port *port1, node1->ports()) {
			if (!port1->isOutput())
				continue;
			foreach (qpwgraph_connect *connect, port1->connects()) {
				// Connections drawn by hand may start from either end...
				qpwgraph_port *port2 = connect->port2();
				if (port2 == port1)
					port2 = connect->port1();
				if (port2 == nullptr || port2 == port1 || !port2->isInput())
					continue;
				qpwgraph_node *node2 = port2->portNode();
				if (node2 == nullptr || node2 == node1)
					continue;
				const int j = index.value(node2, -1);
				if (j < 0)
					continue;
				Edge edge;
				edge.u  = i;
				edge.v  = j;
				edge.uy = port1->portPos().y() - top1;
				edge.vy = port2->portPos().y()
					- node2->sceneBoundingRect().top();
				edges.append(edge);
			}
		}
	}

	// Connected components (union-find)...
	QVector<int> parent(nnodes);
	for (int i = 0; i < nnodes; ++i)
		parent[i] = i;
	auto find = [&parent] (int i) {
		while (parent[i] != i)
			i = parent[i] = parent[parent[i]];
		return i;
	};
	QVector<bool> linked(nnodes, false);
	foreach (const Edge& edge, edges) {
		parent[find(edge.u)] = find(edge.v);
		linked[edge.u] = linked[edge.v] = true;
	}

	QHash<int, QList<int> > comp_nodes;
	QHash<int, QList<Edge> > comp_edges;
	QList<int> comp_roots;
	QList<int> loose;
	for (int i = 0; i < nnodes; ++i) {
		if (!linked[i]) {
			loose.append(i);
			continue;
		}
		const int root = find(i);
		if (!comp_nodes.contains(root))
			comp_roots.append(root);
		comp_nodes[root].append(i);
	}
	foreach (const Edge& edge, edges)
		comp_edges[find(edge.u)].append(edge);

	// Biggest components first...
	std::stable_sort(comp_roots.begin(), comp_roots.end(),
		[&] (int a, int b) {
			return comp_nodes.value(a).size() > comp_nodes.value(b).size();
		});

	QHash<int, QPointF> positions;
	qreal y0 = 0.0;
	qreal width = 0.0;
	foreach (int root, comp_roots) {
		QHash<int, QPointF> comp_positions;
		const QSizeF& size = layoutComponent(
			comp_nodes.value(root), comp_edges.value(root), comp_positions);
		QHash<int, QPointF>::ConstIterator iter = comp_positions.constBegin();
		for ( ; iter != comp_positions.constEnd(); ++iter)
			positions.insert(iter.key(), iter.value() + QPointF(0.0, y0));
		y0 += size.height() + COMPONENT_GAP;
		width = qMax(width, size.width());
	}

	// Unconnected nodes go in a band below: outputs (sources) on the
	// left, inputs (sinks) on the right and anything else in between,
	// in columns no taller than the connected graph...
	if (!loose.isEmpty()) {
		const qreal max_height = qMax(480.0, y0 - COMPONENT_GAP);
		// Keep their current order, read column by column, so that
		// arranging again leaves them where they are...
		std::stable_sort(loose.begin(), loose.end(),
			[this] (int a, int b) {
				const QRectF& ra = m_nodes.at(a)->sceneBoundingRect();
				const QRectF& rb = m_nodes.at(b)->sceneBoundingRect();
				const int xa = qRound(ra.left());
				const int xb = qRound(rb.left());
				if (xa != xb)
					return xa < xb;
				return ra.top() < rb.top();
			});
		// Grouped by the ports they actually have, as the node mode
		// may say otherwise (eg. a device monitor is a Duplex node).
		QList<int> groups[3];
		foreach (int i, loose) {
			bool ins = false, outs = false;
			foreach (qpwgraph_port *port, m_nodes.at(i)->ports()) {
				if (port->isOutput())
					outs = true;
				else
					ins = true;
			}
			if (outs && !ins)
				groups[0].append(i);
			else
			if (ins && !outs)
				groups[2].append(i);
			else
				groups[1].append(i);
		}
		qreal x = 0.0;
		for (int g = 0; g < 3; ++g) {
			// Stack in columns, relative to the group...
			QHash<int, QPointF> group_positions;
			qreal cx = 0.0, cy = 0.0, cw = 0.0, gw = 0.0;
			foreach (int i, groups[g]) {
				const QRectF& rect = m_nodes.at(i)->sceneBoundingRect();
				if (cy > 0.0 && cy + rect.height() > max_height) {
					cx += cw + LOOSE_GAP;
					cy = cw = 0.0;
				}
				group_positions.insert(i, QPointF(cx, cy));
				cy += rect.height() + NODE_GAP;
				cw = qMax(cw, rect.width());
				gw = qMax(gw, cx + cw);
			}
			if (groups[g].isEmpty())
				continue;
			// Sinks get right-aligned with the graph above, if any...
			if (g == 2)
				x = qMax(x, width - gw);
			QHash<int, QPointF>::ConstIterator iter = group_positions.constBegin();
			for ( ; iter != group_positions.constEnd(); ++iter)
				positions.insert(iter.key(), iter.value() + QPointF(x, y0));
			x += gw + LAYER_GAP;
		}
	}

	// Map top-left corners back to node positions, keeping the
	// top-left corner of the whole thing where it was...
	QPointF corner(
		std::numeric_limits<qreal>::max(),
		std::numeric_limits<qreal>::max());
	QHash<int, QPointF>::ConstIterator iter = positions.constBegin();
	for ( ; iter != positions.constEnd(); ++iter) {
		corner.setX(qMin(corner.x(), iter.value().x()));
		corner.setY(qMin(corner.y(), iter.value().y()));
	}
	for (iter = positions.constBegin(); iter != positions.constEnd(); ++iter) {
		qpwgraph_node *node = m_nodes.at(iter.key());
		const QPointF& top_left = node->sceneBoundingRect().topLeft();
		result.insert(node,
			node->pos() + origin + iter.value() - corner - top_left);
	}

	return result;
}


// Lays out one connected component, anchored at (0,0).
QSizeF qpwgraph_layout::layoutComponent ( const QList<int>& nodes,
	const QList<Edge>& edges, QHash<int, QPointF>& positions )
{
	const int n = nodes.size();

	QHash<int, int> local;
	for (int i = 0; i < n; ++i)
		local.insert(nodes.at(i), i);

	QVector<QList<int> > out(n), in(n);
	for (int e = 0; e < edges.size(); ++e) {
		out[local.value(edges.at(e).u)].append(e);
		in[local.value(edges.at(e).v)].append(e);
	}

	// 1. Break cycles: depth-first, starting from sources;
	// edges closing a cycle get reversed.
	QVector<bool> reversed(edges.size(), false);
	QVector<int> state(n, 0); // 0=new, 1=on stack, 2=done.
	QList<int> visit_order;
	auto visit = [&] (int i0) {
		// Iterative, so long chains can't overflow the stack:
		// each entry is a node and its next outgoing edge.
		QList<QPair<int, int> > stack;
		state[i0] = 1;
		visit_order.append(i0);
		stack.append(QPair<int, int>(i0, 0));
		while (!stack.isEmpty()) {
			const int i = stack.last().first;
			const int k = stack.last().second;
			if (k >= out.at(i).size()) {
				state[i] = 2;
				stack.removeLast();
				continue;
			}
			++stack.last().second;
			const int e = out.at(i).at(k);
			const int j = local.value(edges.at(e).v);
			if (state.at(j) == 1) {
				reversed[e] = true;
			}
			else
			if (state.at(j) == 0) {
				state[j] = 1;
				visit_order.append(j);
				stack.append(QPair<int, int>(j, 0));
			}
		}
	};
	for (int i = 0; i < n; ++i) {
		if (in.at(i).isEmpty() && state.at(i) == 0)
			visit(i);
	}
	for (int i = 0; i < n; ++i) {
		if (state.at(i) == 0)
			visit(i);
	}

	// Edges oriented after cycle breaking: s -> t.
	auto source = [&] (int e) {
		return local.value(reversed.at(e) ? edges.at(e).v : edges.at(e).u);
	};
	auto target = [&] (int e) {
		return local.value(reversed.at(e) ? edges.at(e).u : edges.at(e).v);
	};

	// 2. Layering: longest path from sources...
	QVector<QList<int> > succs(n), preds(n);
	QVector<int> indegree(n, 0);
	for (int e = 0; e < edges.size(); ++e) {
		const int s = source(e), t = target(e);
		succs[s].append(t);
		preds[t].append(s);
		++indegree[t];
	}
	QList<int> topo;
	for (int i = 0; i < n; ++i) {
		if (indegree.at(i) == 0)
			topo.append(i);
	}
	for (int k = 0; k < topo.size(); ++k) {
		foreach (int t, succs.at(topo.at(k))) {
			if (--indegree[t] == 0)
				topo.append(t);
		}
	}
	QVector<int> layer(n, 0);
	foreach (int s, topo) {
		foreach (int t, succs.at(s))
			layer[t] = qMax(layer.at(t), layer.at(s) + 1);
	}
	// ...then push sinks all the way to the right...
	int last_layer = 0;
	for (int i = 0; i < n; ++i)
		last_layer = qMax(last_layer, layer.at(i));
	for (int i = 0; i < n; ++i) {
		if (succs.at(i).isEmpty() && !preds.at(i).isEmpty())
			layer[i] = last_layer;
	}
	// ...and pull sources right next to their nearest target.
	for (int k = topo.size() - 1; k >= 0; --k) {
		const int i = topo.at(k);
		if (!preds.at(i).isEmpty() || succs.at(i).isEmpty())
			continue;
		int min_layer = std::numeric_limits<int>::max();
		foreach (int t, succs.at(i))
			min_layer = qMin(min_layer, layer.at(t));
		layer[i] = min_layer - 1;
	}
	// ...and squeeze out any layer left empty.
	QMap<int, int> used;
	for (int i = 0; i < n; ++i)
		used.insert(layer.at(i), 0);
	int nlayers = 0;
	for (auto iter = used.begin(); iter != used.end(); ++iter)
		iter.value() = nlayers++;
	for (int i = 0; i < n; ++i)
		layer[i] = used.value(layer.at(i));

	// 3. Vertices: the nodes themselves plus placeholders along
	// connections that span over more than one layer; connections
	// between the same pair of nodes (eg. stereo) share those.
	m_vertices.clear();
	m_segments.clear();
	for (int i = 0; i < n; ++i) {
		qpwgraph_node *node = m_nodes.at(nodes.at(i));
		const QRectF& rect = node->sceneBoundingRect();
		Vertex vertex;
		vertex.node  = node;
		vertex.w     = rect.width();
		vertex.h     = rect.height();
		vertex.layer = layer.at(i);
		vertex.y     = 0.0;
		m_vertices.append(vertex);
	}

	QHash<QPair<int, int>, QList<int> > bundles;
	QList<QPair<int, int> > bundle_keys;
	for (int e = 0; e < edges.size(); ++e) {
		const QPair<int, int> key(source(e), target(e));
		if (!bundles.contains(key))
			bundle_keys.append(key);
		bundles[key].append(e);
	}

	auto addSegment = [this] (int u, int v, qreal uy, qreal vy) {
		Segment segment;
		segment.u  = u;
		segment.v  = v;
		segment.uy = uy;
		segment.vy = vy;
		m_segments.append(segment);
	};

	foreach (const auto& key, bundle_keys) {
		const int s = key.first, t = key.second;
		const int span = layer.at(t) - layer.at(s);
		const qreal dh = DUMMY_WIRE * qreal(bundles.value(key).size());
		int s1 = s;
		bool placeholder = false;
		for (int l = layer.at(s) + 1; l < layer.at(s) + span; ++l) {
			Vertex vertex;
			vertex.node  = nullptr;
			vertex.w     = 0.0;
			vertex.h     = dh;
			vertex.layer = l;
			vertex.y     = 0.0;
			m_vertices.append(vertex);
			const int d = m_vertices.size() - 1;
			if (placeholder) {
				addSegment(s1, d, 0.5 * dh, 0.5 * dh);
			} else {
				foreach (int e, bundles.value(key)) {
					const qreal sy = reversed.at(e) ? edges.at(e).vy : edges.at(e).uy;
					addSegment(s1, d, sy, 0.5 * dh);
				}
			}
			s1 = d;
			placeholder = true;
		}
		foreach (int e, bundles.value(key)) {
			const qreal sy = reversed.at(e) ? edges.at(e).vy : edges.at(e).uy;
			const qreal ty = reversed.at(e) ? edges.at(e).uy : edges.at(e).vy;
			addSegment(s1, t, placeholder ? 0.5 * dh : sy, ty);
		}
	}

	const int nv = m_vertices.size();
	QVector<QList<int> > segs_in(nv), segs_out(nv);
	for (int k = 0; k < m_segments.size(); ++k) {
		segs_out[m_segments.at(k).u].append(k);
		segs_in[m_segments.at(k).v].append(k);
	}

	// 4. Ordering: initial order as visited, then barycenter
	// sweeps on the actual port positions, keeping the order
	// with the least crossings.
	QVector<QList<int> > layers(nlayers);
	foreach (int i, visit_order)
		layers[m_vertices.at(i).layer].append(i);
	for (int v = n; v < nv; ++v)
		layers[m_vertices.at(v).layer].append(v);
	for (int l = 0; l < nlayers; ++l)
		packLayer(layers.at(l));

	QVector<QList<int> > best = layers;
	int best_crossings = countCrossings(layers, segs_out);
	for (int round = 0; round < ORDER_ROUNDS && best_crossings > 0; ++round) {
		const bool down = ((round & 1) == 0);
		if (down) {
			for (int l = 1; l < nlayers; ++l)
				sortLayer(layers[l], true, segs_in, segs_out);
		} else {
			for (int l = nlayers - 2; l >= 0; --l)
				sortLayer(layers[l], false, segs_in, segs_out);
		}
		const int crossings = countCrossings(layers, segs_out);
		if (crossings < best_crossings) {
			best_crossings = crossings;
			best = layers;
		}
	}
	layers = best;
	for (int l = 0; l < nlayers; ++l)
		packLayer(layers.at(l));

	// 5. Vertical alignment: move nodes towards where their
	// connections come from, so wires run straight, never
	// overlapping nor changing the order.
	for (int round = 0; round < ALIGN_ROUNDS; ++round) {
		const bool both = (round >= ALIGN_ROUNDS - 2);
		const bool down = both || ((round & 1) == 0);
		const bool up   = both || ((round & 1) == 1);
		if (down) {
			for (int l = 0; l < nlayers; ++l)
				alignLayer(layers.at(l), true, both, segs_in, segs_out);
		} else {
			for (int l = nlayers - 1; l >= 0; --l)
				alignLayer(layers.at(l), false, up, segs_in, segs_out);
		}
	}

	// 6. Columns: sources right-aligned, sinks left-aligned (so wires
	// reach them without a gap), everything else centered.
	QVector<qreal> column_x(nlayers, 0.0), column_w(nlayers, 0.0);
	for (int v = 0; v < nv; ++v) {
		const Vertex& vertex = m_vertices.at(v);
		column_w[vertex.layer] = qMax(column_w.at(vertex.layer), vertex.w);
	}
	for (int l = 1; l < nlayers; ++l)
		column_x[l] = column_x.at(l - 1) + column_w.at(l - 1) + LAYER_GAP;

	qreal top = std::numeric_limits<qreal>::max();
	qreal bottom = std::numeric_limits<qreal>::lowest();
	for (int v = 0; v < nv; ++v) {
		top = qMin(top, m_vertices.at(v).y);
		bottom = qMax(bottom, m_vertices.at(v).y + m_vertices.at(v).h);
	}

	for (int i = 0; i < n; ++i) {
		const Vertex& vertex = m_vertices.at(i);
		const int l = vertex.layer;
		qreal x = column_x.at(l);
		if (segs_out.at(i).isEmpty())
			; // sink: left-aligned.
		else
		if (segs_in.at(i).isEmpty())
			x += column_w.at(l) - vertex.w; // source: right-aligned.
		else
			x += 0.5 * (column_w.at(l) - vertex.w);
		positions.insert(nodes.at(i), QPointF(x, vertex.y - top));
	}

	const qreal width = column_x.at(nlayers - 1) + column_w.at(nlayers - 1);
	return QSizeF(width, bottom - top);
}


// Stack a layer's vertices top-down, in order.
void qpwgraph_layout::packLayer ( const QList<int>& layer )
{
	qreal y = 0.0;
	for (int k = 0; k < layer.size(); ++k) {
		const int v = layer.at(k);
		if (k > 0)
			y += gap(layer.at(k - 1), v);
		m_vertices[v].y = y;
		y += m_vertices.at(v).h;
	}
}


// Reorder a layer by the mean position of the ports it connects to,
// on the previous (down) or the next (up) layer.
void qpwgraph_layout::sortLayer ( QList<int>& layer, bool down,
	const QVector<QList<int> >& segs_in,
	const QVector<QList<int> >& segs_out )
{
	QHash<int, qreal> keys;
	foreach (int v, layer) {
		qreal sum = 0.0;
		int count = 0;
		foreach (int k, (down ? segs_in.at(v) : segs_out.at(v))) {
			const Segment& segment = m_segments.at(k);
			if (down)
				sum += m_vertices.at(segment.u).y + segment.uy;
			else
				sum += m_vertices.at(segment.v).y + segment.vy;
			++count;
		}
		const Vertex& vertex = m_vertices.at(v);
		keys.insert(v, count > 0
			? sum / qreal(count) : vertex.y + 0.5 * vertex.h);
	}

	std::stable_sort(layer.begin(), layer.end(),
		[&keys] (int a, int b) { return keys.value(a) < keys.value(b); });

	packLayer(layer);
}


// Move a layer's vertices as close as possible to where their
// connections want them, keeping their order and without overlaps.
void qpwgraph_layout::alignLayer ( const QList<int>& layer, bool down, bool up,
	const QVector<QList<int> >& segs_in,
	const QVector<QList<int> >& segs_out )
{
	const int nk = layer.size();
	if (nk < 1)
		return;

	QVector<qreal> desired(nk);
	for (int k = 0; k < nk; ++k) {
		const int v = layer.at(k);
		qreal sum = 0.0;
		int count = 0;
		if (down) {
			foreach (int s, segs_in.at(v)) {
				const Segment& segment = m_segments.at(s);
				sum += m_vertices.at(segment.u).y + segment.uy - segment.vy;
				++count;
			}
		}
		if (up) {
			foreach (int s, segs_out.at(v)) {
				const Segment& segment = m_segments.at(s);
				sum += m_vertices.at(segment.v).y + segment.vy - segment.uy;
				++count;
			}
		}
		desired[k] = (count > 0 ? sum / qreal(count) : m_vertices.at(v).y);
	}

	// Merge overlapping vertices into blocks placed at the mean
	// of their members' wishes (minimal squared displacement).
	struct Block { int first, last, count; qreal top, height, sum; };
	QVector<qreal> offset(nk, 0.0);
	QList<Block> blocks;
	for (int k = 0; k < nk; ++k) {
		Block block;
		block.first  = block.last = k;
		block.count  = 1;
		block.top    = desired.at(k);
		block.height = m_vertices.at(layer.at(k)).h;
		block.sum    = desired.at(k);
		while (!blocks.isEmpty()) {
			Block prev = blocks.last();
			const qreal g = gap(layer.at(prev.last), layer.at(block.first));
			if (prev.top + prev.height + g <= block.top)
				break;
			const qreal shift = prev.height + g;
			for (int j = block.first; j <= block.last; ++j)
				offset[j] += shift;
			prev.sum   += block.sum - qreal(block.count) * shift;
			prev.count += block.count;
			prev.height = shift + block.height;
			prev.last   = block.last;
			prev.top    = prev.sum / qreal(prev.count);
			block = prev;
			blocks.removeLast();
		}
		blocks.append(block);
	}

	foreach (const Block& block, blocks) {
		for (int j = block.first; j <= block.last; ++j)
			m_vertices[layer.at(j)].y = block.top + offset.at(j);
	}
}


// Count wire crossings between adjacent layers.
int qpwgraph_layout::countCrossings ( const QVector<QList<int> >& layers,
	const QVector<QList<int> >& segs_out ) const
{
	int crossings = 0;

	foreach (const QList<int>& layer, layers) {
		QList<QPair<qreal, qreal> > ends;
		foreach (int v, layer) {
			foreach (int k, segs_out.at(v)) {
				const Segment& segment = m_segments.at(k);
				ends.append(QPair<qreal, qreal>(
					m_vertices.at(segment.u).y + segment.uy,
					m_vertices.at(segment.v).y + segment.vy));
			}
		}
		for (int a = 0; a < ends.size(); ++a) {
			for (int b = a + 1; b < ends.size(); ++b) {
				if ((ends.at(a).first - ends.at(b).first)
					* (ends.at(a).second - ends.at(b).second) < 0.0)
					++crossings;
			}
		}
	}

	return crossings;
}


// Minimum vertical gap between two adjacent vertices.
qreal qpwgraph_layout::gap ( int v1, int v2 ) const
{
	if (m_vertices.at(v1).node && m_vertices.at(v2).node)
		return NODE_GAP;
	else
		return DUMMY_GAP;
}


// end of qpwgraph_layout.cpp
