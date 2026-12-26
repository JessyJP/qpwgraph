// Sample graphs shared by the layout tests. SPDX-License-Identifier: GPL-2.0-or-later
#ifndef LAYOUT_SAMPLES_H
#define LAYOUT_SAMPLES_H

#include <QList>
#include <QPointF>
#include <QString>
#include <random>

namespace samples {

enum { Audio = 1, Midi = 2, Video = 4 };

struct Node { QString name; int ins, outs; uint media = Audio; };
struct Link { int from, out, to, in; };
struct Graph { QString name; QList<Node> nodes; QList<Link> links; };

inline void stereo(Graph& g, int from, int to, int out = 0, int in = 0)
{
    g.links.append({from, out, to, in});
    g.links.append({from, out + 1, to, in + 1});
}

inline QList<Graph> handMade()
{
    QList<Graph> graphs;
    {
        Graph g {"simple chain", {{"mic",0,1},{"filter",1,1},{"eq",1,1},{"comp",1,1},{"speakers",1,0}}, {}};
        for (int i = 0; i < 4; ++i) g.links.append({i,0,i+1,0});
        graphs.append(g);
    }
    {
        Graph g {"stereo chain", {{"player",0,2},{"eq",2,2},{"comp",2,2},{"limiter",2,2},{"speakers",2,0}}, {}};
        for (int i = 0; i < 4; ++i) stereo(g, i, i + 1);
        graphs.append(g);
    }
    {
        Graph g {"split", {{"mic",0,1},{"gate",1,1},{"reverb",1,2},{"delay",1,2},{"eq",1,2},{"mixer",6,2},{"speakers",2,0}}, {}};
        g.links = {{0,0,1,0},{1,0,2,0},{1,0,3,0},{1,0,4,0}};
        stereo(g,2,5,0,0); stereo(g,3,5,0,2); stereo(g,4,5,0,4); stereo(g,5,6);
        graphs.append(g);
    }
    {
        Graph g {"merge", {{"keys",0,1,Midi},{"pads",0,1,Midi},{"synth z",1,2,Audio|Midi},{"synth a",1,2,Audio|Midi},
            {"bus",4,2},{"speakers",2,0},{"recorder",2,0}}, {}};
        g.links = {{0,0,2,0},{1,0,3,0}};
        stereo(g,2,4,0,0); stereo(g,3,4,0,2); stereo(g,4,5); stereo(g,4,6);
        graphs.append(g);
    }
    {
        Graph g {"feedback loop", {{"mic",0,1},{"mixer",3,2},{"send fx",1,1},{"return eq",1,1},{"speakers",2,0}}, {}};
        g.links = {{0,0,1,0},{1,0,2,0},{2,0,3,0},{3,0,1,2}};
        stereo(g,1,4);
        graphs.append(g);
    }
    {
        Graph g {"self connection", {{"looper",2,2},{"speakers",2,0},{"lonely",1,1}}, {}};
        g.links = {{0,1,0,1},{0,0,1,0},{2,0,2,0}};
        graphs.append(g);
    }
    {
        Graph g {"shared speakers", {{"browser",0,2},{"game",0,2},{"player",0,2},{"chat",0,2},{"synth",1,2,Audio|Midi},
            {"keys",0,1,Midi},{"eq",2,2},{"speakers",2,0},{"recorder",2,0}}, {}};
        for (int i : {0,1,3}) stereo(g,i,7);
        stereo(g,2,6); stereo(g,6,7); stereo(g,4,7); stereo(g,4,8); g.links.append({5,0,4,0});
        graphs.append(g);
    }
    {
        Graph g {"sources to destinations", {{"a",0,2},{"b",0,2},{"c",0,2},{"x",2,0},{"y",2,0},{"z",2,0}}, {}};
        stereo(g,0,5); stereo(g,1,4); stereo(g,2,3);
        graphs.append(g);
    }
    {
        Graph g {"studio", {{"keyboard",0,1,Midi},{"drum pad",0,1,Midi},{"mic",0,1},{"browser",0,2},
            {"synth",1,2,Audio|Midi},{"sampler",1,2,Audio|Midi},{"synth eq",2,2},{"synth comp",2,2},{"noise filter",1,1},
            {"arpeggiator",1,1,Midi},{"camera",0,1,Video},{"obs",4,0,Audio|Video},{"speakers",2,0},{"recorder",2,0},
            {"idle mic",0,2},{"idle sink",2,0},{"idle midi",1,1,Midi}}, {}};
        g.links = {{0,0,9,0},{9,0,4,0},{1,0,5,0},{2,0,8,0},{8,0,11,0},{10,0,11,3}};
        stereo(g,4,6); stereo(g,6,7); stereo(g,7,12); stereo(g,7,13); stereo(g,5,12); stereo(g,3,12); stereo(g,3,11,0,1);
        graphs.append(g);
    }
    graphs.append({"idle only", {{"one",0,2},{"two",2,0},{"three",1,1,Midi}}, {}});
    return graphs;
}

// About 250 nodes, connected mostly forwards with a few feedback links.
inline Graph large()
{
    std::mt19937 random(42);
    Graph g {"large", {}, {}};
    for (int i = 0; i < 250; ++i) {
        const int role = random() % 4;
        const int ports = 1 + random() % 6;
        g.nodes.append({QString("node %1").arg((i * 97) % 250, 3, 10, QChar('0')),
            role == 0 ? 0 : ports, role == 1 ? 0 : ports, uint(1 + random() % 3)});
    }
    for (int k = 0; k < 330; ++k) {
        int a = random() % 200;
        int b = (a / 10) * 10 + int(random() % 20);
        if (k % 25 && a > b) std::swap(a, b);
        if (a == b || !g.nodes[a].outs || !g.nodes[b].ins) continue;
        const Link link {a, int(random() % g.nodes[a].outs), b, int(random() % g.nodes[b].ins)};
        bool known = false;
        for (const Link& other : g.links) known |= other.from == link.from && other.out == link.out
            && other.to == link.to && other.in == link.in;
        if (!known) g.links.append(link);
    }
    return g;
}

struct Wire { QPointF from, to; };
struct Metrics { int crossings = 0, level = 0, wires = 0; qreal slope = 0; };

inline Metrics measure(const QList<Wire>& wires)
{
    Metrics m;
    m.wires = wires.size();
    auto side = [](const QPointF& a, const QPointF& b, const QPointF& p) {
        const qreal v = (b.x()-a.x())*(p.y()-a.y()) - (b.y()-a.y())*(p.x()-a.x());
        return v > 1e-6 ? 1 : v < -1e-6 ? -1 : 0;
    };
    for (int i = 0; i < wires.size(); ++i) {
        const Wire& a = wires[i];
        const qreal dy = qAbs(a.from.y() - a.to.y());
        m.slope += dy;
        // A wire going backwards loops around, so it never counts as level.
        if (dy <= 1 && a.to.x() > a.from.x()) ++m.level;
        for (int j = i + 1; j < wires.size(); ++j) {
            const Wire& b = wires[j];
            if (side(a.from,a.to,b.from) * side(a.from,a.to,b.to) < 0
                && side(b.from,b.to,a.from) * side(b.from,b.to,a.to) < 0) ++m.crossings;
        }
    }
    return m;
}

// Synthetic geometry, independent of fonts.
inline QSizeF nodeSize(const Node& n) { return {200, 36.0 + 20 * qMax(1, qMax(n.ins, n.outs))}; }
inline qreal portY(int index) { return 40.0 + 20 * index; }

template <class Position>
QList<Wire> wires(const Graph& g, Position position)
{
    QList<Wire> list;
    for (const Link& l : g.links) {
        if (l.from == l.to) continue;
        list.append({position(l.from) + QPointF(nodeSize(g.nodes[l.from]).width(), portY(l.out)),
            position(l.to) + QPointF(0, portY(l.in))});
    }
    return list;
}

}
#endif
