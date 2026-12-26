// SPDX-License-Identifier: GPL-2.0-or-later
#include "qpwgraph_canvas.h"
#include "qpwgraph_config.h"
#include "qpwgraph_connect.h"
#include "qpwgraph_layout.h"
#include "qpwgraph_pipewire.h"
#include "layout_samples.h"
#include <QApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QImage>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QSet>
#include <QUndoStack>
#include <functional>
#include <stdexcept>

using qpwgraph_area_layout::Kind;
typedef QMap<QString, QPointF> Positions;

static void require(bool ok, const QString& message)
{
    if (!ok) throw std::runtime_error(message.toStdString());
}

static void wait(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

static void waitFor(const char *what, const std::function<bool()>& done)
{
    for (int i = 0; i < 100 && !done(); ++i) wait(20);
    require(done(), QString("Timed out: ") + what);
}

class Canvas : public qpwgraph_canvas
{
public:
    explicit Canvas(QSettings *settings = nullptr) {
        resize(900, 600);
        if (settings) { setSettings(settings); restoreState(); }
        connect(this, QOverload<qpwgraph_port *, qpwgraph_port *>::of(&qpwgraph_canvas::connected),
            [this](auto *, auto *) { ++routingRequests; });
        connect(this, &qpwgraph_canvas::disconnected, [this](auto *, auto *) { ++routingRequests; });
    }

    qpwgraph_node *add(const QString& name, int ins, int outs, uint media = samples::Audio) {
        auto *node = new qpwgraph_node(++m_last, name, ins && outs ? qpwgraph_item::Duplex
            : ins ? qpwgraph_item::Input : qpwgraph_item::Output, qpwgraph_pipewire::nodeType());
        const uint type = media & samples::Audio ? qpwgraph_pipewire::audioPortType()
            : media & samples::Midi ? qpwgraph_pipewire::midiPortType() : qpwgraph_pipewire::videoPortType();
        for (int i = 0; i < ins; ++i) node->addInputPort(100 + i, QString("in %1").arg(i), type);
        for (int i = 0; i < outs; ++i) node->addOutputPort(200 + i, QString("out %1").arg(i), type);
        node->updatePath();
        addItem(node);
        for (auto *port : node->ports()) addItem(port);
        nodes.insert(name, node);
        return node;
    }
    qpwgraph_port *port(const QString& name, bool out, int index) {
        for (auto *port : nodes[name]->ports())
            if (port->isOutput() == out && port->portId() == uint((out ? 200 : 100) + index)) return port;
        throw std::runtime_error("no such port");
    }
    qpwgraph_connect *link(const QString& from, int out, const QString& to, int in) {
        auto *connect = new qpwgraph_connect;
        connect->setPort1(port(from, true, out));
        connect->setPort2(port(to, false, in));
        addItem(connect);
        connect->updatePath();
        return connect;
    }
    void unlink(qpwgraph_connect *connect) { connect->disconnect(); removeItem(connect); delete connect; }
    void build(const samples::Graph& graph, bool reversed = false) {
        for (int k = 0; k < graph.nodes.size(); ++k) {
            const auto& n = graph.nodes[reversed ? graph.nodes.size() - 1 - k : k];
            add(n.name, n.ins, n.outs, n.media);
        }
        for (int k = 0; k < graph.links.size(); ++k) {
            const auto& l = graph.links[reversed ? graph.links.size() - 1 - k : k];
            links.append(link(graph.nodes[l.from].name, l.out, graph.nodes[l.to].name, l.in));
        }
    }
    Positions positions() const {
        Positions result;
        for (auto it = nodes.begin(); it != nodes.end(); ++it) result.insert(it.key(), it.value()->pos());
        return result;
    }
    void scatter() {
        int k = 0;
        for (auto *node : nodes) { ++k; node->setPos((k * 7919) % 3001 - 1500.25, (k * 104729) % 2003 - 1000.75); }
    }
    QRectF box(const QString& name) const { return nodeBounds(nodes[name]); }
    int home(const QString& name) const {
        const auto keys = layoutKeys();
        for (int i = 0; i < islands().size(); ++i)
            if (islands()[i].members.contains(keys.key(nodes[name]))) return i;
        return -1;
    }
    Kind kind(const QString& name) const { return islands()[home(name)].kind; }
    QImage background() {
        QImage image(300, 200, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::black);
        QPainter painter(&image);
        drawBackground(&painter, QRectF(0, 0, 300, 200));
        return image;
    }
    // Drag a node by its title, as a user would.
    void grab(const QString& name) {
        m_at = nodes[name]->pos() + QPointF(nodes[name]->boundingRect().width() / 2, 6);
        mouse(QEvent::MouseButtonPress, m_at);
    }
    void moveBy(const QPointF& delta) {
        mouse(QEvent::MouseMove, m_at + delta / 2);
        mouse(QEvent::MouseMove, m_at + delta);
        m_at += delta;
    }
    // Drag from one port to another; nowhere without the second one.
    void wire(qpwgraph_port *from, qpwgraph_port *to, Qt::KeyboardModifiers modifiers) {
        m_modifiers = modifiers;
        m_at = from->sceneBoundingRect().center();
        mouse(QEvent::MouseButtonPress, m_at);
        moveBy((to ? to->sceneBoundingRect().center() : QPointF(150, 400)) - m_at);
    }
    void click(qpwgraph_port *port, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        m_modifiers = modifiers;
        m_at = port->sceneBoundingRect().center();
        mouse(QEvent::MouseButtonPress, m_at);
        drop();
    }
    QList<int> selected(const QString& name, bool out) {
        QList<int> list;
        for (auto *port : nodes[name]->ports())
            if (port->isOutput() == out && port->isSelected()) list.append(int(port->portId()) - (out ? 200 : 100));
        std::sort(list.begin(), list.end());
        return list;
    }
    int wires() const {
        int count = 0;
        for (auto *item : scene()->items()) count += item->type() == qpwgraph_connect::Type;
        return count;
    }
    void drop() { mouse(QEvent::MouseButtonRelease, m_at); }
    void drag(const QString& name, const QPointF& delta) { grab(name); moveBy(delta); drop(); }

    QMap<QString, qpwgraph_node *> nodes;
    QList<qpwgraph_connect *> links;
    int routingRequests = 0;

private:
    void mouse(QEvent::Type type, const QPointF& at) {
        const QPointF pos = mapFromScene(at);
        QMouseEvent event(type, pos, pos, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
            type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, m_modifiers);
        if (type == QEvent::MouseButtonPress) mousePressEvent(&event);
        else if (type == QEvent::MouseMove) mouseMoveEvent(&event);
        else mouseReleaseEvent(&event);
    }
    QPointF m_at;
    Qt::KeyboardModifiers m_modifiers = Qt::NoModifier;
    uint m_last = 0;
};

static void valid(const Canvas& canvas, const QString& when)
{
    const auto names = canvas.nodes.keys();
    for (int i = 0; i < names.size(); ++i) {
        const int home = canvas.home(names[i]);
        require(home >= 0, when + ": node without an island: " + names[i]);
        require(canvas.islands()[home].rect.contains(canvas.box(names[i])), when + ": node outside its island: " + names[i]);
        for (int j = i + 1; j < names.size(); ++j)
            require(!canvas.box(names[i]).intersects(canvas.box(names[j])), when + ": nodes overlap: " + names[i] + ", " + names[j]);
    }
    const auto& islands = canvas.islands();
    for (int i = 0; i < islands.size(); ++i)
        for (int j = i + 1; j < islands.size(); ++j)
            require(!islands[i].rect.intersects(islands[j].rect), when + ": islands overlap");
}

static QList<QRectF> rects(const Canvas& canvas)
{
    QList<QRectF> list;
    for (const auto& island : canvas.islands()) list.append(island.rect);
    return list;
}

static samples::Graph sample(const QString& name)
{
    for (const auto& graph : samples::handMade()) if (graph.name == name) return graph;
    throw std::runtime_error("no such sample");
}

static void testRepeatable(const QString& path, qpwgraph_canvas::ArrangeAlgorithm algorithm)
{
    const bool stages = algorithm == qpwgraph_canvas::ArrangeStages;
    const auto graph = sample("studio");
    QSettings settings(path, QSettings::IniFormat);
    Canvas canvas(&settings);
    canvas.setArrangeAlgorithm(algorithm);
    canvas.build(graph);
    const QImage plain = canvas.background();
    canvas.arrangeNodes();
    const Positions expected = canvas.positions();
    const auto islands = rects(canvas);
    valid(canvas, "Arranged");
    require(canvas.background() != plain, "Islands are not painted");
    require(canvas.kind("keyboard") == Kind::Sources && canvas.kind("speakers") == Kind::Destinations
        && canvas.kind("synth eq") == (stages ? Kind::Processing : Kind::Chain)
        && canvas.kind("idle mic") == (stages ? Kind::Sources : Kind::Idle), "Wrong kind of island");
    if (stages) {
        require(canvas.home("synth eq") == canvas.home("noise filter"), "Audio processing is split");
        require(canvas.home("arpeggiator") != canvas.home("synth eq"), "MIDI and audio share an island");
        require(canvas.home("mic") != canvas.home("idle mic"), "Idle nodes are not kept apart");
        require(canvas.nodes["synth eq"]->x() < canvas.nodes["synth comp"]->x(), "Chain does not read left to right");
    } else {
        require(canvas.home("arpeggiator") == canvas.home("synth comp"), "Chain is split");
        require(canvas.home("synth") != canvas.home("sampler"), "Shared speakers merged two chains");
    }

    auto same = [&](const char *when) {
        require(canvas.positions() == expected, QString("Arrange is not repeatable: ") + when);
        require(rects(canvas) == islands, QString("Islands are not repeatable: ") + when);
    };
    canvas.arrangeNodes(); same("immediately");
    canvas.scatter(); canvas.arrangeNodes(); same("after moving nodes");
    canvas.resize(1500, 400); canvas.setZoom(0.37); canvas.arrangeNodes(); same("after resizing and zooming");
    for (auto *link : canvas.links) canvas.unlink(link);
    canvas.links.clear();
    canvas.arrangeNodes();
    require(canvas.positions() != expected, "Connections made no difference");
    for (int k = graph.links.size() - 1; k >= 0; --k) {
        const auto& l = graph.links[k];
        canvas.links.append(canvas.link(graph.nodes[l.from].name, l.out, graph.nodes[l.to].name, l.in));
    }
    canvas.arrangeNodes(); same("after reconnecting");
    canvas.saveState();
    settings.sync();

    // A restart, with everything showing up the other way around.
    Canvas restarted(&settings);
    restarted.setArrangeAlgorithm(algorithm);
    restarted.build(graph, true);
    require(restarted.positions() == expected, "Positions did not survive a restart");
    waitFor("islands after a restart", [&] { return rects(restarted) == islands; });
    wait(600);
    require(restarted.positions() == expected, "Nodes moved by themselves after a restart");
    restarted.scatter();
    restarted.arrangeNodes();
    require(restarted.positions() == expected && rects(restarted) == islands, "Arrange is not repeatable: after a restart");
    require(!canvas.routingRequests && !restarted.routingRequests, "Arrange requested a routing change");
}

static void testUndo()
{
    Canvas canvas;
    canvas.build(sample("studio"));
    for (auto algorithm : {qpwgraph_canvas::ArrangeChains, qpwgraph_canvas::ArrangeStages,
        qpwgraph_canvas::ArrangeSugiyama, qpwgraph_canvas::ArrangeToposort}) {
        canvas.setArrangeAlgorithm(algorithm);
        canvas.scatter();
        const Positions before = canvas.positions();
        const auto members = canvas.islands().size();
        const int index = canvas.commands()->index();
        canvas.arrangeNodes();
        const Positions after = canvas.positions();
        const auto membersAfter = canvas.islands().size();
        require(after != before, "Arrange did nothing");
        require((membersAfter > 0) == canvas.isIslandLayout(), "Wrong layout with islands");
        require(canvas.commands()->index() == index + 1, "Arrange is not a single undo step");
        canvas.commands()->undo();
        require(canvas.positions() == before && canvas.islands().size() == members, "Arrange could not be undone");
        canvas.commands()->redo();
        require(canvas.positions() == after && canvas.islands().size() == membersAfter, "Arrange could not be redone");
    }
    canvas.commands()->undo(); canvas.commands()->undo();
    require(!canvas.islands().isEmpty(), "Undo did not bring the islands back");
    require(!canvas.routingRequests, "Arrange requested a routing change");
}

static void testSelection()
{
    for (auto algorithm : {qpwgraph_canvas::ArrangeChains, qpwgraph_canvas::ArrangeStages,
        qpwgraph_canvas::ArrangeSugiyama, qpwgraph_canvas::ArrangeToposort}) {
        Canvas canvas;
        canvas.build(sample("studio"));
        canvas.arrangeNodes();
        canvas.setArrangeAlgorithm(algorithm);
        const Positions before = canvas.positions();
        const QStringList selection {"synth", "synth eq", "synth comp"};
        canvas.nodes["synth"]->setSelected(true);
        require(!canvas.canArrangeNodes(), "A single node cannot be arranged");
        for (const auto& name : selection) canvas.nodes[name]->setSelected(true);
        require(canvas.canArrangeNodes(), "Selection cannot be arranged");
        canvas.arrangeNodes();
        const Positions after = canvas.positions();
        for (auto it = before.begin(); it != before.end(); ++it)
            require(selection.contains(it.key()) || after[it.key()] == it.value(), "Arranging a selection moved " + it.key());
        if (!canvas.isIslandLayout()) continue;
        valid(canvas, "Selection arranged");
        canvas.arrangeNodes();
        require(canvas.positions() == after, "Arranging a selection again moved it");
    }
    Canvas canvas;
    require(!canvas.canArrangeNodes(), "Nothing to arrange");
}

static void testDragging()
{
    Canvas canvas;
    canvas.setZoom(0.5);
    canvas.build(sample("studio"));
    canvas.arrangeNodes();
    const Positions arranged = canvas.positions();
    const int chain = canvas.home("synth eq");
    const QRectF rect = canvas.islands()[chain].rect;

    // Within reach of its island: the island follows, and only once dropped.
    canvas.centerOn(canvas.nodes["synth eq"]);
    int index = canvas.commands()->index();
    canvas.grab("synth eq");
    canvas.moveBy({0, 90});
    require(canvas.isBusy(), "Not dragging");
    wait(150);
    require(canvas.islands()[chain].rect == rect, "Island moved during a drag");
    canvas.drop();
    waitFor("island to follow", [&] { return canvas.islands()[chain].rect.contains(canvas.box("synth eq")); });
    require(canvas.home("synth eq") == chain && canvas.islands()[chain].rect != rect, "Island did not follow its node");
    const Positions moved = canvas.positions();
    require(moved["synth eq"] != arranged["synth eq"], "Node was not moved");

    // Connection changes move nothing.
    canvas.unlink(canvas.links.takeLast());
    wait(700);
    require(canvas.positions() == moved, "A moved node did not stay in place");
    canvas.commands()->undo();
    require(canvas.positions() == arranged, "Drag could not be undone");

    // Out in the open: leaves the island.
    canvas.centerOn(canvas.nodes["synth comp"]);
    index = canvas.commands()->index();
    const int members = canvas.islands()[chain].members.size();
    canvas.drag("synth comp", {0, -5000});
    require(canvas.home("synth comp") < 0, "Node did not leave its island");
    require(canvas.islands()[chain].members.size() == members - 1, "Island kept the node");
    require(canvas.commands()->index() == index + 1, "Drag is not a single undo step");
    canvas.commands()->undo();
    require(canvas.home("synth comp") == chain && canvas.positions() == arranged, "Leaving an island could not be undone");

    // Onto another one: joins it, and the empty island is gone.
    const int count = canvas.islands().size();
    const QString other = canvas.islands()[canvas.home("synth eq")].title;
    canvas.centerOn(canvas.nodes["sampler"]);
    canvas.drag("sampler", canvas.nodes["synth eq"]->pos() + QPointF(0, 5) - canvas.nodes["sampler"]->pos());
    require(canvas.islands().size() == count - 1, "Empty island did not disappear");
    require(canvas.islands()[canvas.home("sampler")].title == other, "Node did not join the other island");
    canvas.commands()->undo();
    require(canvas.islands().size() == count && canvas.positions() == arranged, "Joining an island could not be undone");
    require(!canvas.routingRequests, "Dragging requested a routing change");
}

static void testNewNodes(const QString& path, qpwgraph_canvas::ArrangeAlgorithm algorithm)
{
    const bool stages = algorithm == qpwgraph_canvas::ArrangeStages;
    QSettings settings(path, QSettings::IniFormat);
    {
        // Nothing saved: everything gets arranged once, without an undo step.
        Canvas canvas(&settings);
        canvas.setArrangeAlgorithm(algorithm);
        canvas.build(sample("studio"));
        waitFor("first arrangement", [&] { return !canvas.islands().isEmpty(); });
        valid(canvas, "First run");
        require(!canvas.commands()->count(), "First arrangement added an undo step");
        const Positions first = canvas.positions();
        canvas.arrangeNodes();
        require(canvas.positions() == first, "First arrangement differs from later ones");

        canvas.add("new player", 0, 2);
        canvas.add("new recorder", 2, 0);
        canvas.add("new effect", 2, 2);
        canvas.add("new idle", 0, 1, samples::Midi);
        canvas.link("new player", 0, "speakers", 0);
        canvas.link("synth", 0, "new recorder", 0);
        canvas.link("synth eq", 0, "new effect", 0);
        waitFor("new nodes", [&] { return canvas.home("new idle") >= 0 && canvas.home("new player") >= 0; });
        valid(canvas, "New nodes");
        require(canvas.kind("new player") == Kind::Sources && canvas.kind("new recorder") == Kind::Destinations
            && canvas.kind("new effect") == (stages ? Kind::Processing : Kind::Chain)
            && canvas.kind("new idle") == (stages ? Kind::Sources : Kind::Idle), "New node in the wrong island");
        const auto& idle = canvas.islands()[canvas.home("new idle")];
        require(idle.idle == stages && idle.band == (stages ? 0 : -1), "New idle node in the wrong band");
        const Positions now = canvas.positions();
        for (auto it = first.begin(); it != first.end(); ++it)
            require(now[it.key()] == it.value(), "A new node moved " + it.key());

        // One grabbed by the user meanwhile is left alone.
        canvas.setZoom(0.5);
        auto *node = canvas.add("grabbed", 0, 1);
        canvas.centerOn(node);
        canvas.drag("grabbed", {0, -4000});
        const QPointF dropped = node->pos();
        wait(700);
        require(node->pos() == dropped, "A node placed by hand was moved");
        canvas.saveState();
        settings.sync();
    }
    Canvas canvas(&settings);
    canvas.add("speakers", 2, 0);
    const QPointF saved = canvas.nodes["speakers"]->pos();
    wait(700);
    require(canvas.nodes["speakers"]->pos() == saved && !saved.isNull(), "Known node did not return to its position");
}

static void testMigration(const QString& path)
{
    QSettings settings(path, QSettings::IniFormat);
    settings.setValue("GraphCanvas/OrganizedMode", true);
    settings.setValue("GraphView/ArrangeAlgorithm", 0);
    settings.setValue("LayoutAreas/size", 1);
    settings.setValue("LayoutAreas/1/Title", "Audio");
    settings.setValue("LayoutKeys", QStringList {"x"});
    settings.setValue("GraphNodePos/speakers:Input", QPointF(120, 340));
    settings.setValue("GraphCanvas/CanvasRect", QRectF(-500, -500, 2000, 2000));
    QMainWindow window;
    {
        qpwgraph_config config(&settings);
        config.restoreState(&window);
        require(config.arrangeAlgorithm() == qpwgraph_canvas::ArrangeStages, "Organized Mode did not become Stages");
        require(!settings.contains("GraphCanvas/OrganizedMode") && !settings.contains("LayoutAreas/size")
            && !settings.contains("LayoutKeys"), "Old settings were not removed");
        config.setArrangeAlgorithm(qpwgraph_canvas::ArrangeToposort);
        config.saveState(&window);
    }
    qpwgraph_config config(&settings);
    config.restoreState(&window);
    require(config.arrangeAlgorithm() == qpwgraph_canvas::ArrangeToposort, "Settings were migrated twice");
    Canvas canvas(&settings);
    canvas.add("speakers", 2, 0);
    require(canvas.nodes["speakers"]->pos() == QPointF(120, 340), "Migration lost node positions");
}

// Real node geometry, next to upstream's layered layout for reference.
static void testComparison()
{
    auto graphs = samples::handMade();
    graphs.append(samples::large());
    int crossings = 0, level = 0, otherCrossings = 0, otherLevel = 0;
    for (const auto& graph : graphs) {
        Canvas canvas;
        canvas.build(graph);
        auto measure = [&] {
            QList<samples::Wire> wires;
            for (const auto& l : graph.links) if (l.from != l.to)
                wires.append({canvas.port(graph.nodes[l.from].name, true, l.out)->portPos(),
                    canvas.port(graph.nodes[l.to].name, false, l.in)->portPos()});
            return samples::measure(wires);
        };
        QElapsedTimer timer;
        timer.start();
        canvas.arrangeNodes();
        const qint64 elapsed = timer.elapsed();
        const auto chains = measure();
        valid(canvas, graph.name);
        canvas.setArrangeAlgorithm(qpwgraph_canvas::ArrangeStages);
        timer.restart();
        canvas.arrangeNodes();
        const qint64 stagesElapsed = timer.elapsed();
        const auto stages = measure();
        valid(canvas, graph.name + " in stages");
        canvas.setArrangeAlgorithm(qpwgraph_canvas::ArrangeSugiyama);
        canvas.arrangeNodes();
        const auto flow = measure();
        qInfo().noquote() << QString("%1 chains: %2 crossings, %3 level | signal flow: %4, %5 | %6 wires, %7 ms | stages: %8, %9, %10 ms")
            .arg(graph.name, -24).arg(chains.crossings).arg(chains.level)
            .arg(flow.crossings).arg(flow.level).arg(chains.wires).arg(elapsed)
            .arg(stages.crossings).arg(stages.level).arg(stagesElapsed);
        crossings += chains.crossings; level += chains.level;
        otherCrossings += flow.crossings; otherLevel += flow.level;
#ifdef NDEBUG   // Sanitizers and debug builds are many times slower.
        require(elapsed < 1000 && stagesElapsed < 1000, "Arranging takes too long");
#endif
    }
    qInfo() << "Total chains:" << crossings << level << "signal flow:" << otherCrossings << otherLevel;
}

static void testConnecting()
{
    typedef QList<QPair<int, int>> Links;
    const auto check = [](const char *what, const QList<int>& selected, int from, int to,
        Qt::KeyboardModifiers modifiers, const Links& expected, const Links& existing = {}) {
        Canvas canvas;
        canvas.add("source", 0, 6);
        canvas.add("target", 4, 0)->setPos(300, 20);
        canvas.add("midi", 0, 1, samples::Midi)->setPos(0, 250);
        canvas.centerOn(150, 150);
        for (const auto& l : existing) canvas.link("source", l.first, "target", l.second);
        for (int i : selected) canvas.port("source", true, i)->setSelected(true);
        canvas.port("midi", true, 0)->setSelected(true);    // Another type: never comes along.
        Links made;
        QObject::connect(&canvas, QOverload<qpwgraph_port *, qpwgraph_port *>::of(&qpwgraph_canvas::connected),
            [&](qpwgraph_port *port1, qpwgraph_port *port2) {
                made.append({int(port1->portId()) - 200, int(port2->portId()) - 100});
            });
        const int index = canvas.commands()->index();
        canvas.wire(canvas.port("source", true, from), to < 0 ? nullptr : canvas.port("target", false, to), modifiers);
        const int dragged = modifiers ? QSet<int>(selected.begin(), selected.end()).unite({from}).size() : 1;
        require(canvas.wires() == existing.size() + dragged, QString(what) + ": wrong number of wires dragged");
        require(made.isEmpty(), QString(what) + ": connected before the drop");
        canvas.drop();
        require(made == expected, QString(what) + ": wrong connections");
        require(canvas.wires() == existing.size() + expected.size(), QString(what) + ": wires left behind");
        require(canvas.commands()->index() == index + !expected.isEmpty(), QString(what) + ": not a single undo step");
        require(!canvas.isBusy(), QString(what) + ": still dragging");
        for (int i = 0; expected.isEmpty() && i < 4; ++i)
            require(existing.size() || !canvas.port("target", false, i)->isHighlight(), QString(what) + ": port still highlighted");
        if (to < 0 && modifiers) for (int i : selected)
            require(canvas.port("source", true, i)->isSelected(), QString(what) + ": selection lost");
    };
    const auto ctrl = Qt::ControlModifier;
    check("First of the selection", {1, 2, 3}, 1, 0, ctrl, {{1, 0}, {2, 1}, {3, 2}});
    check("Middle of the selection", {1, 2, 3}, 2, 1, ctrl, {{1, 0}, {2, 1}, {3, 2}});
    check("Selected in another order", {3, 1, 2}, 3, 3, ctrl, {{1, 1}, {2, 2}, {3, 3}});
    check("With gaps", {0, 2, 5}, 0, 0, ctrl, {{0, 0}, {2, 1}, {5, 2}});
    check("Too few below", {1, 2, 3}, 1, 3, ctrl, {{1, 3}});
    check("Too few above", {1, 2, 3}, 3, 0, ctrl, {{3, 0}});
    check("Grabbed port not selected", {2, 3}, 1, 0, ctrl, {{1, 0}, {2, 1}, {3, 2}});
    check("Partly connected", {1, 2, 3}, 1, 0, ctrl, {{1, 0}, {3, 2}}, {{2, 1}});
    check("Fully connected", {1, 2}, 1, 0, ctrl, {}, {{1, 0}, {2, 1}});
    check("With Shift", {1, 2, 3}, 2, 1, Qt::ShiftModifier, {{1, 0}, {2, 1}, {3, 2}});
    check("Missed", {1, 2, 3}, 1, -1, ctrl, {});
    check("Without Ctrl", {1, 2, 3}, 1, 0, Qt::NoModifier, {{1, 0}});
    check("Missed without Ctrl", {1, 2, 3}, 1, -1, Qt::NoModifier, {});

    // Inputs work the other way around, and Esc cancels.
    Canvas canvas;
    canvas.add("source", 0, 3);
    canvas.add("target", 3, 0)->setPos(300, 20);
    canvas.centerOn(150, 150);
    for (int i = 0; i < 3; ++i) canvas.port("target", false, i)->setSelected(true);
    canvas.wire(canvas.port("target", false, 0), canvas.port("source", true, 0), ctrl);
    canvas.clear();
    require(!canvas.wires() && !canvas.isBusy() && !canvas.routingRequests, "Dragging was not cancelled");
    for (int i = 0; i < 3; ++i) canvas.port("target", false, i)->setSelected(true);
    canvas.wire(canvas.port("target", false, 0), canvas.port("source", true, 0), ctrl);
    canvas.drop();
    require(canvas.routingRequests == 3, "Inputs were not connected to outputs");
    canvas.commands()->undo();
    require(canvas.routingRequests == 6, "Connecting could not be undone");
}

static void testPortRange()
{
    const auto shift = Qt::ShiftModifier, ctrl = Qt::ControlModifier;
    typedef QList<int> Ports;
    Canvas canvas;
    canvas.add("source", 6, 6);
    canvas.add("target", 6, 0)->setPos(300, 20);
    canvas.centerOn(150, 150);
    const auto out = [&](int i) { return canvas.port("source", true, i); };
    const auto in = [&](int i) { return canvas.port("target", false, i); };
    const auto expect = [&](const char *what, const Ports& outs, const Ports& ins = {}) {
        require(canvas.selected("source", true) == outs && canvas.selected("target", false) == ins
            && canvas.selected("source", false).isEmpty(), QString(what) + ": wrong selection");
    };
    canvas.click(out(2)); canvas.click(out(5), shift); expect("Downwards", {2, 3, 4, 5});
    canvas.click(out(0), shift); expect("Same start, upwards", {0, 1, 2, 3, 4, 5});
    canvas.click(out(4)); expect("Plain click", {4});
    canvas.click(out(2), shift); expect("Upwards", {2, 3, 4});
    canvas.click(in(1), shift); expect("Another node", {2, 3, 4}, {1});
    canvas.click(in(3), shift); expect("Range on another node", {2, 3, 4}, {1, 2, 3});
    canvas.click(out(0)); canvas.click(out(3), ctrl); canvas.click(out(5), shift);
    expect("After Ctrl", {0, 3, 4, 5});
    canvas.click(out(4), ctrl); canvas.click(out(1), shift); expect("After deselecting", {0, 1, 3, 5});
    canvas.click(out(1)); canvas.scene()->clearSelection(); canvas.click(out(4), shift);
    expect("After clearing", {4});

    // Select a range and drag it, all with Shift.
    canvas.click(out(2)); canvas.click(out(4), shift);
    canvas.wire(out(2), in(0), shift);
    canvas.drop();
    require(canvas.routingRequests == 3 && canvas.wires() == 3, "Range was not connected");
    for (int i = 0; i < 3; ++i) require(out(2 + i)->findConnect(in(i)), "Range connected in the wrong order");

    // The last clicked port is gone.
    canvas.click(in(5));
    auto *node = canvas.nodes["target"];
    auto *port = in(5);
    node->removePort(port);
    delete port;
    canvas.click(in(3), shift);
    require(canvas.selected("target", false) == Ports {3}, "Range from a removed port");
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    try {
        QTemporaryDir temporary;
        const QMap<QString, std::function<void()>> tests {
            {"repeatable-chains", [&] { testRepeatable(temporary.filePath("repeatable.ini"), qpwgraph_canvas::ArrangeChains); }},
            {"repeatable-stages", [&] { testRepeatable(temporary.filePath("repeatable2.ini"), qpwgraph_canvas::ArrangeStages); }},
            {"undo", testUndo},
            {"selection", testSelection},
            {"dragging", testDragging},
            {"connecting", testConnecting},
            {"port-range", testPortRange},
            {"new-nodes-chains", [&] { testNewNodes(temporary.filePath("new.ini"), qpwgraph_canvas::ArrangeChains); }},
            {"new-nodes-stages", [&] { testNewNodes(temporary.filePath("new2.ini"), qpwgraph_canvas::ArrangeStages); }},
            {"migration", [&] { testMigration(temporary.filePath("migration.ini")); }},
            {"comparison", testComparison}};
        const QString only = app.arguments().value(1);
        for (auto it = tests.begin(); it != tests.end(); ++it) {
            if (!only.isEmpty() && only != it.key()) continue;
            it.value()();
            qInfo().noquote() << "PASS:" << it.key();
        }
    } catch (const std::exception& error) {
        qCritical() << error.what();
        return 1;
    }
    return 0;
}
