// Chain layout for qpwgraph. SPDX-License-Identifier: GPL-2.0-or-later
//
// Sources go on the left, destinations on the right, and every chain of
// processing nodes gets a row of its own in between. The ordering follows the
// usual layered approach (Sugiyama): cut loops, assign columns, reserve lanes
// for wires that skip columns, reduce crossings, then line up the ports.
//
// Stages work the same way, except that there is a row for each media type and
// its sources and destinations are part of it.
#include "qpwgraph_area_layout.h"

#include <QCoreApplication>
#include <QMap>
#include <algorithm>
#include <functional>
#include <limits>
#include <vector>

namespace qpwgraph_area_layout {

int mediaBand(uint media)
{
    if (media == Midi) return 0;
    if (media == (Audio | Midi)) return 1;
    if (media == Audio) return 2;
    if (media == Video) return 3;
    return 4;
}

namespace {

constexpr qreal Padding = 24, Header = 48, NodeGap = 28, ColumnGap = 100,
    AreaGap = 40, LaneGap = 16, LaneWire = 20, IdleWidth = 1200;
constexpr int OrderRounds = 24, SwapRounds = 4, AlignRounds = 40;

QString text(const char *s) { return QCoreApplication::translate("qpwgraph_area_layout", s); }

QColor mediaColor(uint media)
{
    static const char *colors[] = { "#ab83e8", "#63adce", "#65b78e", "#799fe3", "#a9a4b5" };
    return QColor(colors[mediaBand(media)]);
}

// A node, or an empty lane that keeps room for wires passing through a column.
struct Vertex {
    int node = -1;
    qreal height = 0;
    int row = -1;       // chain row, -1 for sources and destinations
    qreal y = 0;
    std::vector<int> in, out;   // segments
};

// Part of a wire between neighbouring columns.
struct Segment { int u, v; qreal uy, vy; };

// All wires between the same two nodes.
struct Bundle {
    int from, to;
    std::vector<std::pair<qreal, qreal>> ports;
    bool feedback = false;
    std::vector<int> path;      // vertices, including lanes
    qreal offset = 0;           // y(to) - y(from) that levels the most wires
    int level = 0;              // how many it levels
    qreal eccentricity = 0;
};

// A chain, or a lane for wires that bypass processing altogether.
struct Row { bool island = true; std::vector<std::vector<int>> columns; };

struct Order {
    std::vector<int> sources, destinations, rows;
    std::vector<Row> content;
};

class Engine
{
public:
    Engine(QList<Node> nodes, const QList<Link>& links, Style style);
    Result run();

private:
    void classify();
    void buildRows();
    void buildStages(const std::vector<int>& column);
    void buildSegments();
    void addSegment(int u, int v, qreal uy, qreal vy);

    qreal rowTop(int row) const { return m_order.content[row].island ? Header : 0; }
    qreal rowBottom(int row) const { return m_order.content[row].island ? Padding : 0; }
    qreal rowGap(int above, int below) const {
        return m_order.content[above].island || m_order.content[below].island ? AreaGap : LaneGap;
    }
    // Distance between the top of the last vertex in one row and the next.
    qreal rowSpace(int above, int below) const {
        return rowBottom(above) + rowGap(above, below) + rowTop(below);
    }

    void pack();
    qreal packColumn(const std::vector<int>& column, qreal top);
    qreal columnHeight(const std::vector<int>& column) const;
    bool pull(int v, bool left, qreal& sum, int& count) const;
    void sortColumn(std::vector<int>& column, bool left);
    void sortRows(bool left);
    long pairCrossings(const std::vector<int>& a, const std::vector<int>& b, bool left) const;
    bool swapColumn(std::vector<int>& column);
    bool swapRows();
    long crossings() const;
    qreal slope() const;
    void reduceCrossings();

    void buildConstraints();
    void levelWires();
    bool join(const std::vector<std::pair<int, qreal>>& group);
    void settle();

    qreal widest(const std::vector<int>& column) const;
    void put(const std::vector<int>& column, qreal x, qreal width, qreal align, Result& result) const;
    Result finish();
    Result finishStages();
    static void fromCorner(Result& result);
    Area area(Kind kind, const QString& title, const std::vector<int>& nodes,
        const QHash<QString, QPointF>& positions) const;

    const Style m_style;
    QList<Node> m_nodes;                // sorted by key
    std::vector<Bundle> m_bundles;
    std::vector<int> m_sources, m_processors, m_destinations, m_idle;
    std::vector<int> m_vertex;          // node -> vertex
    std::vector<Vertex> m_vertices;
    std::vector<Segment> m_segments;
    Order m_order;

    // Alignment: vertices followed by one fence between each pair of rows.
    struct Below { int to; qreal space; };
    std::vector<std::vector<Below>> m_below;
    std::vector<int> m_cluster;
    std::vector<qreal> m_offset;
    std::vector<std::vector<int>> m_members;
};

Engine::Engine(QList<Node> nodes, const QList<Link>& links, Style style)
    : m_style(style), m_nodes(std::move(nodes))
{
    std::sort(m_nodes.begin(), m_nodes.end(),
        [](const Node& a, const Node& b) { return a.key < b.key; });
    QHash<QString, int> index;
    for (int i = 0; i < m_nodes.size(); ++i) index.insert(m_nodes[i].key, i);

    QMap<std::pair<int, int>, std::vector<std::pair<qreal, qreal>>> pairs;
    for (const Link& link : links) {
        const int from = index.value(link.from, -1), to = index.value(link.to, -1);
        if (from >= 0 && to >= 0 && from != to)
            pairs[{from, to}].push_back({link.fromY, link.toY});
    }
    for (auto it = pairs.begin(); it != pairs.end(); ++it) {
        Bundle bundle;
        bundle.from = it.key().first;
        bundle.to = it.key().second;
        bundle.ports = it.value();
        std::sort(bundle.ports.begin(), bundle.ports.end());
        for (const auto& port : bundle.ports) {
            const qreal offset = port.first - port.second;
            const int level = std::count_if(bundle.ports.begin(), bundle.ports.end(),
                [&](const auto& other) { return qAbs(other.first - other.second - offset) <= 0.5; });
            if (level > bundle.level) { bundle.level = level; bundle.offset = offset; }
        }
        m_bundles.push_back(bundle);
    }
}

void Engine::classify()
{
    std::vector<bool> linked(m_nodes.size(), false);
    for (const Bundle& b : m_bundles) linked[b.from] = linked[b.to] = true;
    m_vertex.assign(m_nodes.size(), -1);
    for (int i = 0; i < m_nodes.size(); ++i) {
        if (!linked[i]) {
            m_idle.push_back(i);
            if (m_style == Style::Chains) continue;
        }
        const Node& node = m_nodes[i];
        if (linked[i]) (node.input && node.output ? m_processors
            : node.output ? m_sources : m_destinations).push_back(i);
        m_vertex[i] = int(m_vertices.size());
        m_vertices.push_back({i, node.size.height(), -1, 0, {}, {}});
    }
    if (m_style == Style::Stages) return;
    auto place = [&](std::vector<int>& list, std::vector<int>& column) {
        std::stable_sort(list.begin(), list.end(), [&](int a, int b) {
            return mediaBand(m_nodes[a].media) < mediaBand(m_nodes[b].media); });
        for (int i : list) column.push_back(m_vertex[i]);
    };
    place(m_sources, m_order.sources);
    place(m_destinations, m_order.destinations);
}

// Chains, loops and columns.
void Engine::buildRows()
{
    const int count = m_nodes.size();
    std::vector<bool> processor(count, false);
    for (int i : m_processors) processor[i] = true;

    std::vector<int> parent(count);
    for (int i = 0; i < count; ++i) parent[i] = i;
    auto find = [&](int i) { while (parent[i] != i) i = parent[i] = parent[parent[i]]; return i; };
    std::vector<std::vector<int>> next(count);      // bundles
    std::vector<int> incoming(count, 0);
    for (int b = 0; b < int(m_bundles.size()); ++b) {
        const Bundle& bundle = m_bundles[b];
        if (!processor[bundle.from] || !processor[bundle.to]) continue;
        const int x = find(bundle.from), y = find(bundle.to);
        parent[qMax(x, y)] = qMin(x, y);
        next[bundle.from].push_back(b);
        ++incoming[bundle.to];
    }

    // Links closing a loop only count as feedback. Start where signal enters.
    std::vector<int> starts;
    std::vector<bool> fed(count, false);
    for (const Bundle& b : m_bundles) if (!processor[b.from]) fed[b.to] = true;
    for (int i : m_processors) if (!incoming[i]) starts.push_back(i);
    for (int i : m_processors) if (incoming[i] && fed[i]) starts.push_back(i);
    for (int i : m_processors) if (incoming[i] && !fed[i]) starts.push_back(i);
    std::vector<int> state(count, 0);
    for (int start : starts) {
        if (state[start]) continue;
        std::vector<std::pair<int, size_t>> stack {{start, 0}};
        state[start] = 1;
        while (!stack.empty()) {
            const int i = stack.back().first;
            const size_t k = stack.back().second;
            if (k == next[i].size()) { state[i] = 2; stack.pop_back(); continue; }
            ++stack.back().second;
            Bundle& bundle = m_bundles[next[i][k]];
            if (state[bundle.to] == 1) bundle.feedback = true;
            else if (!state[bundle.to]) { state[bundle.to] = 1; stack.push_back({bundle.to, 0}); }
        }
    }

    // Longest path, then pull chain inputs next to what they feed.
    std::vector<int> column(count, 0), degree(count, 0), ready;
    for (const Bundle& b : m_bundles)
        if (processor[b.from] && processor[b.to] && !b.feedback) ++degree[b.to];
    for (int i : m_processors) if (!degree[i]) ready.push_back(i);
    for (size_t k = 0; k < ready.size(); ++k)
        for (int b : next[ready[k]]) {
            const Bundle& bundle = m_bundles[b];
            if (bundle.feedback) continue;
            column[bundle.to] = qMax(column[bundle.to], column[ready[k]] + 1);
            if (!--degree[bundle.to]) ready.push_back(bundle.to);
        }
    std::vector<bool> preceded(count, false);
    for (const Bundle& b : m_bundles)
        if (processor[b.from] && processor[b.to] && !b.feedback) preceded[b.to] = true;
    for (int i : m_processors) {
        int nearest = std::numeric_limits<int>::max();
        for (int b : next[i])
            if (!m_bundles[b].feedback) nearest = qMin(nearest, column[m_bundles[b].to]);
        if (!preceded[i] && nearest != std::numeric_limits<int>::max()) column[i] = nearest - 1;
    }

    if (m_style == Style::Stages) { buildStages(column); return; }

    QMap<int, std::vector<int>> chains;
    for (int i : m_processors) chains[find(i)].push_back(i);
    for (const auto& chain : chains) {
        Row row;
        for (int i : chain) {
            if (int(row.columns.size()) <= column[i]) row.columns.resize(column[i] + 1);
            row.columns[column[i]].push_back(m_vertex[i]);
            m_vertices[m_vertex[i]].row = int(m_order.content.size());
        }
        m_order.content.push_back(row);
    }
}

// One row for each media type in use and another one for its idle nodes. The
// first column is for sources, the last for destinations.
void Engine::buildStages(const std::vector<int>& column)
{
    std::vector<bool> idle(m_nodes.size(), false);
    for (int i : m_idle) idle[i] = true;
    auto processor = [&](int i) { return m_nodes[i].input && m_nodes[i].output; };
    int last = 1;
    for (int i = 0; i < m_nodes.size(); ++i)
        if (processor(i)) last = qMax(last, column[i] + 2);
    QMap<int, Row> rows;
    for (int i = 0; i < m_nodes.size(); ++i) {
        Row& row = rows[2 * mediaBand(m_nodes[i].media) + (idle[i] ? 1 : 0)];
        row.columns.resize(last + 1);
        row.columns[processor(i) ? column[i] + 1 : m_nodes[i].input ? last : 0].push_back(m_vertex[i]);
    }
    for (const Row& row : rows) {
        for (const auto& c : row.columns)
            for (int v : c) m_vertices[v].row = int(m_order.content.size());
        m_order.content.push_back(row);
    }
}

void Engine::addSegment(int u, int v, qreal uy, qreal vy)
{
    m_vertices[u].out.push_back(int(m_segments.size()));
    m_vertices[v].in.push_back(int(m_segments.size()));
    m_segments.push_back({u, v, uy, vy});
}

void Engine::buildSegments()
{
    std::vector<int> column(m_vertices.size(), 0);
    for (const Row& row : m_order.content)
        for (int c = 0; c < int(row.columns.size()); ++c)
            for (int v : row.columns[c]) column[v] = c;
    const bool lanes = !m_order.content.empty();

    for (Bundle& bundle : m_bundles) {
        int u = m_vertex[bundle.from], v = m_vertex[bundle.to];
        std::vector<std::pair<qreal, qreal>> ports = bundle.ports;
        if (bundle.feedback) {      // drawn backwards, ordered as if forwards
            std::swap(u, v);
            for (auto& port : ports) std::swap(port.first, port.second);
        }
        const int uRow = m_vertices[u].row, vRow = m_vertices[v].row;
        int row = uRow >= 0 ? uRow : vRow, first = 0, last = -1;
        if (row >= 0) {
            first = uRow >= 0 ? column[u] + 1 : 0;
            last = vRow >= 0 ? column[v] - 1 : int(m_order.content[row].columns.size()) - 1;
        } else if (lanes) {
            row = int(m_order.content.size());
            m_order.content.push_back({false, {{}}});
            last = 0;
        }
        bundle.path.push_back(u);
        const qreal height = LaneWire * qreal(ports.size());
        for (int c = first; c <= last; ++c) {
            bundle.path.push_back(int(m_vertices.size()));
            m_order.content[row].columns[c].push_back(int(m_vertices.size()));
            m_vertices.push_back({-1, height, row, 0, {}, {}});
        }
        bundle.path.push_back(v);
        for (size_t k = 0; k + 1 < bundle.path.size(); ++k)
            for (size_t p = 0; p < ports.size(); ++p) {
                const qreal lane = LaneWire * (qreal(p) + 0.5);
                addSegment(bundle.path[k], bundle.path[k + 1],
                    k == 0 ? ports[p].first : lane,
                    k + 2 == bundle.path.size() ? ports[p].second : lane);
            }
    }

    for (int r = 0; r < int(m_order.content.size()); ++r) m_order.rows.push_back(r);
    if (m_style == Style::Stages) return;

    // Start with rows grouped by media type, then by name.
    std::vector<int> bands(m_order.content.size(), 5);
    for (size_t r = 0; r < bands.size(); ++r) {
        uint media = 0;
        for (const auto& c : m_order.content[r].columns)
            for (int v : c) if (m_vertices[v].node >= 0) media |= m_nodes[m_vertices[v].node].media;
        if (media) bands[r] = mediaBand(media);
    }
    std::stable_sort(m_order.rows.begin(), m_order.rows.end(),
        [&](int a, int b) { return bands[a] < bands[b]; });
}

// --- Ordering ---------------------------------------------------------------

qreal Engine::columnHeight(const std::vector<int>& column) const
{
    qreal height = column.empty() ? 0 : NodeGap * qreal(column.size() - 1);
    for (int v : column) height += m_vertices[v].height;
    return height;
}

qreal Engine::packColumn(const std::vector<int>& column, qreal top)
{
    for (int v : column) {
        m_vertices[v].y = top;
        top += m_vertices[v].height + NodeGap;
    }
    return top;
}

// Provisional heights: rows stacked, every column centred.
void Engine::pack()
{
    qreal y = 0;
    for (size_t k = 0; k < m_order.rows.size(); ++k) {
        const int r = m_order.rows[k];
        if (k) y += rowSpace(m_order.rows[k - 1], r);
        qreal height = 0;
        for (const auto& column : m_order.content[r].columns) height = qMax(height, columnHeight(column));
        for (const auto& column : m_order.content[r].columns)
            packColumn(column, y + (height - columnHeight(column)) / 2);
        y += height;
    }
    packColumn(m_order.sources, (y - columnHeight(m_order.sources)) / 2);
    packColumn(m_order.destinations, (y - columnHeight(m_order.destinations)) / 2);
}

bool Engine::pull(int v, bool left, qreal& sum, int& count) const
{
    const Vertex& vertex = m_vertices[v];
    for (int s : left ? vertex.in : vertex.out) {
        const Segment& segment = m_segments[s];
        sum += left ? m_vertices[segment.u].y + segment.uy : m_vertices[segment.v].y + segment.vy;
        ++count;
    }
    return count > 0;
}

void Engine::sortColumn(std::vector<int>& column, bool left)
{
    std::vector<std::pair<qreal, int>> keyed;
    for (int v : column) {
        qreal sum = 0;
        int count = 0;
        keyed.push_back({pull(v, left, sum, count) ? sum / count
            : m_vertices[v].y + m_vertices[v].height / 2, v});
    }
    std::stable_sort(keyed.begin(), keyed.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t k = 0; k < column.size(); ++k) column[k] = keyed[k].second;
}

void Engine::sortRows(bool left)
{
    if (m_style == Style::Stages) return;   // always in the same place

    std::vector<std::pair<qreal, int>> keyed;
    for (int r : m_order.rows) {
        const auto& columns = m_order.content[r].columns;
        qreal sum = 0, y = 0;
        int count = 0;
        for (int pass = 0; pass < 2 && !count; ++pass) {
            const bool side = pass ? !left : left;
            for (int v : side ? columns.front() : columns.back()) pull(v, side, sum, count);
        }
        if (!count) for (int v : columns.front()) y = m_vertices[v].y;
        keyed.push_back({count ? sum / count : y, r});
    }
    std::stable_sort(keyed.begin(), keyed.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t k = 0; k < keyed.size(); ++k) m_order.rows[k] = keyed[k].second;
}

// Crossings caused by having all of a above all of b.
long Engine::pairCrossings(const std::vector<int>& a, const std::vector<int>& b, bool left) const
{
    long total = 0;
    auto end = [&](int s) {
        const Segment& segment = m_segments[s];
        return left ? m_vertices[segment.u].y + segment.uy : m_vertices[segment.v].y + segment.vy;
    };
    for (int v : a) for (int s : left ? m_vertices[v].in : m_vertices[v].out) {
        const qreal y = end(s);
        for (int w : b) for (int t : left ? m_vertices[w].in : m_vertices[w].out)
            if (y > end(t)) ++total;
    }
    return total;
}

bool Engine::swapColumn(std::vector<int>& column)
{
    bool improved = false;
    for (size_t k = 0; k + 1 < column.size(); ++k) {
        const std::vector<int> a {column[k]}, b {column[k + 1]};
        if (pairCrossings(b, a, true) + pairCrossings(b, a, false)
            < pairCrossings(a, b, true) + pairCrossings(a, b, false)) {
            std::swap(column[k], column[k + 1]);
            improved = true;
        }
    }
    return improved;
}

bool Engine::swapRows()
{
    if (m_style == Style::Stages) return false;

    bool improved = false;
    for (size_t k = 0; k + 1 < m_order.rows.size(); ++k) {
        const auto& a = m_order.content[m_order.rows[k]].columns;
        const auto& b = m_order.content[m_order.rows[k + 1]].columns;
        if (pairCrossings(b.front(), a.front(), true) + pairCrossings(b.back(), a.back(), false)
            < pairCrossings(a.front(), b.front(), true) + pairCrossings(a.back(), b.back(), false)) {
            std::swap(m_order.rows[k], m_order.rows[k + 1]);
            improved = true;
        }
    }
    return improved;
}

long Engine::crossings() const
{
    long total = 0;
    auto count = [&](const std::vector<int>& column, bool left) {
        for (size_t i = 0; i < column.size(); ++i)
            for (size_t j = i + 1; j < column.size(); ++j)
                total += pairCrossings({column[i]}, {column[j]}, left);
    };
    if (m_style == Style::Stages) {     // wires run between rows as well
        for (size_t c = 1; !m_order.rows.empty() && c < m_order.content.front().columns.size(); ++c) {
            std::vector<int> column;
            for (int r : m_order.rows) {
                const auto& part = m_order.content[r].columns[c];
                column.insert(column.end(), part.begin(), part.end());
            }
            count(column, true);
        }
        return total;
    }
    count(m_order.sources, false);
    count(m_order.destinations, true);
    for (const Row& row : m_order.content)
        for (size_t c = 1; c < row.columns.size(); ++c) count(row.columns[c], true);
    return total;
}

qreal Engine::slope() const
{
    qreal total = 0;
    for (const Segment& s : m_segments)
        total += qAbs(m_vertices[s.u].y + s.uy - m_vertices[s.v].y - s.vy);
    return total;
}

// Sweep back and forth, and keep the best order seen rather than the last.
void Engine::reduceCrossings()
{
    pack();
    Order best = m_order;
    long fewest = crossings();
    qreal flattest = slope();
    for (int round = 0; round < OrderRounds; ++round) {
        const bool left = round % 2 == 0;
        auto inner = [&] {
            size_t most = 0;
            for (const Row& row : m_order.content) most = qMax(most, row.columns.size());
            for (size_t c = 0; c < most; ++c)
                for (Row& row : m_order.content) {
                    if (c >= row.columns.size()) continue;
                    auto& column = row.columns[left ? c : row.columns.size() - 1 - c];
                    if (column.empty()) continue;
                    const qreal top = m_vertices[column.front()].y;
                    sortColumn(column, left);
                    packColumn(column, top);
                }
        };
        if (left) { sortRows(true); pack(); inner(); pack(); sortColumn(m_order.destinations, true); }
        else { sortRows(false); pack(); inner(); pack(); sortColumn(m_order.sources, false); }
        pack();
        for (int pass = 0; pass < SwapRounds; ++pass) {
            bool improved = swapRows();
            pack();
            for (Row& row : m_order.content)
                for (auto& column : row.columns)
                    if (swapColumn(column)) { improved = true; pack(); }
            if (swapColumn(m_order.sources)) { improved = true; pack(); }
            if (swapColumn(m_order.destinations)) { improved = true; pack(); }
            if (!improved) break;
        }
        const long count = crossings();
        const qreal total = slope();
        if (count < fewest || (count == fewest && total < flattest - 0.5)) {
            fewest = count;
            flattest = total;
            best = m_order;
        }
    }
    m_order = best;
    pack();
}

// --- Alignment --------------------------------------------------------------

// Every vertex must stay above the next one in its column, and every row above
// the next row. Fences stand for the space between rows.
void Engine::buildConstraints()
{
    const int count = int(m_vertices.size());
    const int fences = qMax(0, int(m_order.rows.size()) - 1);
    m_below.assign(count + fences, {});
    auto chain = [&](const std::vector<int>& column) {
        for (size_t k = 0; k + 1 < column.size(); ++k)
            m_below[column[k]].push_back({column[k + 1], m_vertices[column[k]].height + NodeGap});
    };
    chain(m_order.sources);
    chain(m_order.destinations);
    for (int k = 0; k < int(m_order.rows.size()); ++k) {
        for (const auto& column : m_order.content[m_order.rows[k]].columns) {
            chain(column);
            if (column.empty()) continue;
            if (k < fences)
                m_below[column.back()].push_back({count + k, m_vertices[column.back()].height});
            if (k > 0)
                m_below[count + k - 1].push_back({column.front(),
                    rowSpace(m_order.rows[k - 1], m_order.rows[k])});
        }
    }
    m_cluster.resize(m_below.size());
    m_offset.assign(m_below.size(), 0);
    m_members.resize(m_below.size());
    for (int v = 0; v < int(m_below.size()); ++v) { m_cluster[v] = v; m_members[v] = {v}; }
}

// Lock vertices at relative heights, unless something would have to give way.
bool Engine::join(const std::vector<std::pair<int, qreal>>& group)
{
    // Desired offsets of whole clusters, relative to the first vertex.
    std::vector<std::pair<int, qreal>> clusters;
    for (const auto& item : group) {
        const int cluster = m_cluster[item.first];
        const qreal base = item.second - m_offset[item.first];
        auto known = std::find_if(clusters.begin(), clusters.end(),
            [&](const auto& c) { return c.first == cluster; });
        if (known == clusters.end()) clusters.push_back({cluster, base});
        else if (qAbs(known->second - base) > 0.5) return false;
    }
    if (clusters.size() < 2) return true;

    std::vector<char> seen(m_below.size(), 0);      // 1 = joined, 2 = visited
    std::vector<qreal> offset(m_below.size(), 0);
    std::vector<int> joined, queue;
    for (const auto& cluster : clusters)
        for (int v : m_members[cluster.first]) {
            seen[v] = 1;
            offset[v] = cluster.second + m_offset[v];
            joined.push_back(v);
        }
    auto visit = [&](int v) {
        for (int w : m_members[m_cluster[v]]) if (!seen[w]) { seen[w] = 2; queue.push_back(w); }
    };
    for (int v : joined)
        for (const Below& below : m_below[v]) {
            if (seen[below.to] == 1) {
                if (offset[below.to] - offset[v] < below.space - 1e-6) return false;
            } else visit(below.to);
        }
    // Anything squeezed in between would make a circle of "above".
    for (size_t k = 0; k < queue.size(); ++k)
        for (const Below& below : m_below[queue[k]]) {
            if (seen[below.to] == 1) return false;
            visit(below.to);
        }

    const int target = clusters.front().first;
    m_members[target] = joined;
    for (size_t c = 1; c < clusters.size(); ++c) m_members[clusters[c].first].clear();
    for (int v : joined) { m_cluster[v] = target; m_offset[v] = offset[v]; }
    return true;
}

void Engine::levelWires()
{
    // For shared nodes prefer the wire in the middle, so the rest fan out evenly.
    std::vector<int> candidates;
    std::vector<std::vector<int>> into(m_nodes.size()), outOf(m_nodes.size());
    for (int b = 0; b < int(m_bundles.size()); ++b) {
        if (m_bundles[b].feedback) continue;
        candidates.push_back(b);
        into[m_bundles[b].to].push_back(b);
        outOf[m_bundles[b].from].push_back(b);
    }
    auto rank = [&](std::vector<int>& list, bool from) {
        auto height = [&](int b) {
            const Bundle& bundle = m_bundles[b];
            return from ? m_vertices[bundle.path[bundle.path.size() - 2]].y : m_vertices[bundle.path[1]].y;
        };
        std::stable_sort(list.begin(), list.end(), [&](int a, int b) { return height(a) < height(b); });
        for (size_t k = 0; k < list.size(); ++k)
            m_bundles[list[k]].eccentricity += qAbs(qreal(k) - qreal(list.size() - 1) / 2);
    };
    for (auto& list : into) rank(list, true);
    for (auto& list : outOf) rank(list, false);
    std::stable_sort(candidates.begin(), candidates.end(), [&](int a, int b) {
        const Bundle& x = m_bundles[a], &y = m_bundles[b];
        if (x.level != y.level) return x.level > y.level;
        if (x.path.size() != y.path.size()) return x.path.size() < y.path.size();
        return x.eccentricity < y.eccentricity;
    });

    for (int b : candidates) {
        const Bundle& bundle = m_bundles[b];
        // Lanes follow the first wire that can be level.
        std::vector<std::pair<int, qreal>> group {{bundle.path.front(), 0}};
        qreal lane = 0;
        for (size_t p = 0; p < bundle.ports.size(); ++p)
            if (qAbs(bundle.ports[p].first - bundle.ports[p].second - bundle.offset) <= 0.5) {
                lane = bundle.ports[p].first - LaneWire * (qreal(p) + 0.5);
                break;
            }
        for (size_t k = 1; k + 1 < bundle.path.size(); ++k) group.push_back({bundle.path[k], lane});
        group.push_back({bundle.path.back(), bundle.offset});
        if (!join(group) && group.size() > 3)
            join({group.begin() + 1, group.end() - 1});     // at least keep the lane straight
    }
}

// Move everything towards its wires, within the space the order leaves.
void Engine::settle()
{
    const int count = int(m_vertices.size());
    std::vector<std::vector<Below>> above(m_below.size());
    std::vector<int> waiting(m_below.size(), 0), order;
    for (int v = 0; v < int(m_below.size()); ++v)
        for (const Below& below : m_below[v]) {
            above[below.to].push_back({v, below.space});
            if (m_cluster[v] != m_cluster[below.to]) ++waiting[m_cluster[below.to]];
        }
    for (int c = 0; c < int(m_members.size()); ++c)
        if (!m_members[c].empty() && !waiting[c]) order.push_back(c);
    std::vector<qreal> base(m_below.size(), 0);
    auto top = [&](int v) { return base[m_cluster[v]] + m_offset[v]; };
    std::vector<bool> based(m_below.size(), false);
    for (size_t k = 0; k < order.size(); ++k) {
        const int c = order[k];
        for (int v : m_members[c])
            for (const Below& a : above[v]) {
                if (m_cluster[a.to] == c) continue;
                const qreal need = top(a.to) + a.space - m_offset[v];
                if (!based[c] || need > base[c]) { base[c] = need; based[c] = true; }
            }
        for (int v : m_members[c])
            for (const Below& b : m_below[v])
                if (m_cluster[b.to] != c && !--waiting[m_cluster[b.to]]) order.push_back(m_cluster[b.to]);
    }

    constexpr qreal Far = 1e12;
    // Fences give way, so look through them at the rows behind.
    auto limit = [&](int c, bool up) {
        qreal bound = up ? -Far : Far;
        for (int v : m_members[c])
            for (const Below& n : up ? above[v] : m_below[v]) {
                if (n.to < count) {
                    if (m_cluster[n.to] == c) continue;
                    const qreal value = up ? top(n.to) + n.space - m_offset[v]
                        : top(n.to) - n.space - m_offset[v];
                    bound = up ? qMax(bound, value) : qMin(bound, value);
                } else for (const Below& f : up ? above[n.to] : m_below[n.to]) {
                    const qreal value = up ? top(f.to) + f.space + n.space - m_offset[v]
                        : top(f.to) - f.space - n.space - m_offset[v];
                    bound = up ? qMax(bound, value) : qMin(bound, value);
                }
            }
        return bound;
    };
    for (int round = 0; round < AlignRounds; ++round)
        for (size_t k = 0; k < order.size(); ++k) {
            const int c = order[round % 2 ? k : order.size() - 1 - k];
            if (m_members[c].front() >= count) continue;
            std::vector<qreal> wishes;
            for (int v : m_members[c]) {
                for (int s : m_vertices[v].in) if (m_cluster[m_segments[s].u] != c)
                    wishes.push_back(top(m_segments[s].u) + m_segments[s].uy - m_segments[s].vy - m_offset[v]);
                for (int s : m_vertices[v].out) if (m_cluster[m_segments[s].v] != c)
                    wishes.push_back(top(m_segments[s].v) + m_segments[s].vy - m_segments[s].uy - m_offset[v]);
            }
            if (wishes.empty()) continue;
            std::sort(wishes.begin(), wishes.end());
            const qreal wish = (wishes[(wishes.size() - 1) / 2] + wishes[wishes.size() / 2]) / 2;
            base[c] = qMax(limit(c, true), qMin(limit(c, false), wish));
        }
    for (int v = 0; v < count; ++v) m_vertices[v].y = top(v);
}

// --- Result -----------------------------------------------------------------

Area Engine::area(Kind kind, const QString& title, const std::vector<int>& nodes,
    const QHash<QString, QPointF>& positions) const
{
    Area area;
    area.kind = kind;
    area.title = title;
    QRectF rect;
    uint media = 0;
    for (int i : nodes) {
        const Node& node = m_nodes[i];
        rect |= QRectF(positions.value(node.key), node.size);
        media |= node.media;
        area.members.append(node.key);
    }
    area.members.sort();
    area.rect = areaRect(rect);
    area.color = areaColor(kind, media);
    return area;
}

qreal Engine::widest(const std::vector<int>& column) const
{
    qreal width = 0;
    for (int v : column)
        if (m_vertices[v].node >= 0) width = qMax(width, m_nodes[m_vertices[v].node].size.width());
    return width;
}

// Sources sit right in their column and destinations left, next to their wires.
void Engine::put(const std::vector<int>& column, qreal x, qreal width, qreal align, Result& result) const
{
    for (int v : column) if (m_vertices[v].node >= 0) {
        const Node& node = m_nodes[m_vertices[v].node];
        result.positions[node.key] = {x + (width - node.size.width()) * align, m_vertices[v].y};
    }
}

// Always start from the same corner.
void Engine::fromCorner(Result& result)
{
    QPointF corner(1e12, 1e12);
    for (const Area& a : result.areas)
        corner = {qMin(corner.x(), a.rect.left()), qMin(corner.y(), a.rect.top())};
    for (Area& a : result.areas) a.rect.translate(-corner);
    for (QPointF& position : result.positions) position -= corner;
}

Result Engine::finishStages()
{
    Result result;
    const int last = int(m_order.content.front().columns.size()) - 1;
    qreal x = 0;
    for (int c = 0; c <= last; ++c) {
        qreal width = 0;
        for (const Row& row : m_order.content) width = qMax(width, widest(row.columns[c]));
        for (const Row& row : m_order.content)
            put(row.columns[c], x, width, c == 0 ? 1 : c == last ? 0 : 0.5, result);
        // Islands end where the stage changes.
        if (width > 0)
            x += width + ColumnGap + (c == 0 || c + 1 >= last ? 2 * Padding : 0);
    }
    for (int r : m_order.rows) {
        const Row& row = m_order.content[r];
        for (Kind kind : { Kind::Sources, Kind::Processing, Kind::Destinations }) {
            std::vector<int> nodes;
            for (int c = 0; c <= last; ++c) {
                if (kind != (c == 0 ? Kind::Sources : c == last ? Kind::Destinations : Kind::Processing)) continue;
                for (int v : row.columns[c]) if (m_vertices[v].node >= 0) nodes.push_back(m_vertices[v].node);
            }
            if (nodes.empty()) continue;
            const uint media = m_nodes[nodes.front()].media;
            const bool idle = std::find(m_idle.begin(), m_idle.end(), nodes.front()) != m_idle.end();
            Area stage = area(kind, areaTitle(kind, mediaBand(media), idle), nodes, result.positions);
            stage.band = mediaBand(media);
            stage.idle = idle;
            stage.color = areaColor(kind, media, true, idle);
            result.areas.append(stage);
        }
    }
    fromCorner(result);
    return result;
}

Result Engine::finish()
{
    if (m_style == Style::Stages) return finishStages();

    Result result;
    const qreal between = 2 * Padding + ColumnGap;
    qreal x = 0, right = 0;
    if (!m_order.sources.empty()) {
        const qreal width = widest(m_order.sources);
        put(m_order.sources, x, width, 1, result);
        right = x + width;
        x = right + between;
    }
    qreal next = x;
    for (const Row& row : m_order.content) {
        if (!row.island) continue;
        qreal at = x;
        for (const auto& column : row.columns) {
            const qreal width = widest(column);
            put(column, at, width, 0.5, result);
            right = qMax(right, at + width);
            at += width + ColumnGap;
        }
        next = qMax(next, at - ColumnGap + between);
    }
    x = next;
    if (!m_order.destinations.empty()) {
        const qreal width = widest(m_order.destinations);
        put(m_order.destinations, x, width, 0, result);
        right = x + width;
    }

    if (!m_sources.empty())
        result.areas.append(area(Kind::Sources, areaTitle(Kind::Sources), m_sources, result.positions));
    for (int r : m_order.rows) {
        const Row& row = m_order.content[r];
        if (!row.island) continue;
        std::vector<int> nodes, heads;
        for (const auto& column : row.columns) {
            bool first = true;
            for (int v : column) if (m_vertices[v].node >= 0) {
                nodes.push_back(m_vertices[v].node);
                if (first) heads.push_back(nodes.back());
                first = false;
            }
        }
        QString title = m_nodes[heads.front()].title;
        if (nodes.size() > 1) {
            const int last = heads.size() > 1 ? heads.back() : nodes.back();
            title += QStringLiteral(" → ") + m_nodes[last].title;
        }
        result.areas.append(area(Kind::Chain, title, nodes, result.positions));
    }
    if (!m_destinations.empty())
        result.areas.append(area(Kind::Destinations, areaTitle(Kind::Destinations), m_destinations, result.positions));

    // Unconnected nodes go in rows below, one type after the other.
    if (!m_idle.empty()) {
        qreal top = 0;
        for (const Area& a : result.areas) top = qMax(top, a.rect.bottom());
        if (!result.areas.isEmpty()) top += AreaGap + Header;
        std::stable_sort(m_idle.begin(), m_idle.end(), [&](int a, int b) {
            return mediaBand(m_nodes[a].media) < mediaBand(m_nodes[b].media); });
        const qreal limit = qMax(IdleWidth, right);
        qreal at = 0, height = 0;
        int band = -1;
        for (int i : m_idle) {
            const Node& node = m_nodes[i];
            const int own = mediaBand(node.media);
            if (at > 0 && (own != band || at + node.size.width() > limit)) {
                top += height + NodeGap;
                at = height = 0;
            }
            band = own;
            result.positions[node.key] = {at, top};
            at += node.size.width() + NodeGap;
            height = qMax(height, node.size.height());
        }
        result.areas.append(area(Kind::Idle, areaTitle(Kind::Idle), m_idle, result.positions));
    }

    fromCorner(result);
    return result;
}

Result Engine::run()
{
    if (m_nodes.isEmpty()) return {};
    classify();
    buildRows();
    buildSegments();
    if (!m_vertices.empty()) {
        reduceCrossings();
        buildConstraints();
        levelWires();
        settle();
    }
    return finish();
}

}

QMarginsF areaMargins() { return {Padding, Header, Padding, Padding}; }

QRectF areaRect(const QRectF& members) { return members.marginsAdded(areaMargins()); }

QString areaTitle(Kind kind, int band, bool idle)
{
    QString title;
    switch (kind) {
    case Kind::Sources: title = text("Sources"); break;
    case Kind::Destinations: title = text("Destinations"); break;
    case Kind::Processing: title = text("Processing"); break;
    case Kind::Idle: title = text("Idle"); break;
    default: break;
    }
    if (band >= 0) {
        const QString names[] = { text("MIDI"), text("Audio + MIDI"), text("Audio"),
            text("Video"), text("Other") };
        title = names[qBound(0, band, 4)] + QStringLiteral(" · ") + title;
    }
    return idle ? title + QStringLiteral(" · ") + text("Idle") : title;
}

QColor areaColor(Kind kind, uint media, bool stage, bool idle)
{
    if (kind == Kind::Idle) return mediaColor(Other).darker(115);
    QColor color = mediaColor(media);
    if (idle) color = QColor::fromRgbF((color.redF() + 0.55) / 2,
        (color.greenF() + 0.55) / 2, (color.blueF() + 0.55) / 2);
    if (stage && kind == Kind::Sources) color = color.darker(112);
    if (stage && kind == Kind::Destinations) color = color.lighter(115);
    return color;
}

Result arrange(const QList<Node>& nodes, const QList<Link>& links, Style style)
{
    return Engine(nodes, links, style).run();
}

}
