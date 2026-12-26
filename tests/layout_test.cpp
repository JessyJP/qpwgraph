// SPDX-License-Identifier: GPL-2.0-or-later
#include "qpwgraph_area_layout.h"
#include "layout_samples.h"
#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <algorithm>
#include <stdexcept>

using namespace qpwgraph_area_layout;
static void require(bool ok, const QString& message)
{
    if (!ok) throw std::runtime_error(message.toStdString());
}

struct Input { QList<Node> nodes; QList<Link> links; };

static Input input(const samples::Graph& g)
{
    Input in;
    for (const auto& n : g.nodes)
        in.nodes.append({n.name, n.name, samples::nodeSize(n), n.media, n.ins > 0, n.outs > 0});
    for (const auto& l : g.links)
        in.links.append({g.nodes[l.from].name, g.nodes[l.to].name, samples::portY(l.out), samples::portY(l.in)});
    return in;
}

static void validate(const samples::Graph& g, const Input& in, const Result& layout, Style style)
{
    const auto fail = [&](const char *what) { return g.name + ": " + what; };
    require(layout.positions.size() == in.nodes.size(), fail("every node must be placed exactly once"));
    for (int i = 0; i < layout.areas.size(); ++i)
        for (int j = i + 1; j < layout.areas.size(); ++j)
            require(!layout.areas[i].rect.intersects(layout.areas[j].rect), fail("islands overlap"));
    QHash<QString, bool> linked;
    for (const Link& l : in.links) if (l.from != l.to) linked[l.from] = linked[l.to] = true;
    for (int i = 0; i < in.nodes.size(); ++i) {
        const Node& node = in.nodes[i];
        const QRectF box(layout.positions.value(node.key), node.size);
        int homes = 0;
        for (const Area& area : layout.areas) {
            require(area.rect.contains(box) == area.members.contains(node.key), fail("node outside its island"));
            if (!area.members.contains(node.key)) continue;
            ++homes;
            const bool idle = !linked.value(node.key);
            if (style == Style::Stages) {
                require(area.idle == idle && area.band == mediaBand(node.media), fail("wrong band"));
                require(area.kind == (!node.input ? Kind::Sources : !node.output ? Kind::Destinations
                    : Kind::Processing), fail("wrong stage"));
                continue;
            }
            require((area.kind == Kind::Idle) == idle, fail("wrong idle island"));
            if (!idle) {
                require((area.kind == Kind::Sources) == !node.input, fail("source on the wrong side"));
                require((area.kind == Kind::Destinations) == !node.output, fail("destination on the wrong side"));
            }
        }
        require(homes == 1, fail("node must have exactly one island"));
        for (int j = i + 1; j < in.nodes.size(); ++j)
            require(!box.adjusted(-8,-8,8,8).intersects(
                QRectF(layout.positions.value(in.nodes[j].key), in.nodes[j].size)), fail("nodes overlap"));
    }
}

static samples::Metrics metrics(const samples::Graph& g, const Result& r)
{
    return samples::measure(samples::wires(g, [&](int i) { return r.positions.value(g.nodes[i].name); }));
}

static int backwards(const samples::Graph& g, const Result& r)
{
    int count = 0;
    for (const auto& w : samples::wires(g, [&](int i) { return r.positions.value(g.nodes[i].name); }))
        count += w.to.x() <= w.from.x();
    return count;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    try {
        require(arrange({}, {}).areas.isEmpty(), "Empty graph must have no islands");

        // Crossings and level wires of the former Organized Mode on these samples.
        const QHash<QString, std::pair<int, int>> former {
            {"simple chain", {1,0}}, {"stereo chain", {4,0}}, {"split", {26,0}}, {"merge", {6,2}},
            {"feedback loop", {2,0}}, {"self connection", {0,0}}, {"shared speakers", {11,4}},
            {"sources to destinations", {0,6}}, {"studio", {20,1}}, {"idle only", {0,0}}, {"large", {2868,2}}};
        for (Style style : { Style::Chains, Style::Stages }) {
        qInfo() << (style == Style::Chains ? "--- Chains" : "--- Stages");
        int crossings = 0, level = 0, formerCrossings = 0, formerLevel = 0;
        auto graphs = samples::handMade();
        graphs.append(samples::large());
        std::mt19937 random(7);
        for (const auto& g : graphs) {
            Input in = input(g);
            QElapsedTimer timer;
            timer.start();
            const Result layout = arrange(in.nodes, in.links, style);
            const qint64 elapsed = timer.elapsed();
            const auto m = metrics(g, layout);
            const auto before = former.value(g.name);
            qInfo().noquote() << QString("%1 crossings %2 (was %3), level %4 (was %5) of %6, slope %7, %8 ms")
                .arg(g.name, -24).arg(m.crossings).arg(before.first).arg(m.level).arg(before.second)
                .arg(m.wires).arg(m.slope).arg(elapsed);
            validate(g, in, layout, style);
            require(m.crossings <= before.first, g.name + ": more crossings than before");
            if (g.name.endsWith("chain")) require(m.level == m.wires, g.name + ": wires are not level");
            if (g.name == "feedback loop") require(backwards(g, layout) == 1, "Only the feedback wire may go back");
            else if (g.name != "large") require(!backwards(g, layout), g.name + ": wire goes backwards");
            crossings += m.crossings; level += m.level;
            formerCrossings += before.first; formerLevel += before.second;

            for (int pass = 0; pass < (g.name == "large" ? 3 : 20); ++pass) {
                std::shuffle(in.nodes.begin(), in.nodes.end(), random);
                std::shuffle(in.links.begin(), in.links.end(), random);
                const Result again = arrange(in.nodes, in.links, style);
                require(again.positions == layout.positions, g.name + ": input order changes positions");
                require(again.areas.size() == layout.areas.size(), g.name + ": input order changes islands");
                for (int i = 0; i < again.areas.size(); ++i)
                    require(again.areas[i].title == layout.areas[i].title && again.areas[i].rect == layout.areas[i].rect
                        && again.areas[i].members == layout.areas[i].members, g.name + ": input order changes islands");
            }
        }
        require(crossings < formerCrossings && level > formerLevel, "Not cleaner than before overall");
        qInfo() << "PASS: crossings" << crossings << "was" << formerCrossings
            << "- level wires" << level << "was" << formerLevel;
        }
    } catch (const std::exception& error) {
        qCritical() << error.what();
        return 1;
    }
    return 0;
}
