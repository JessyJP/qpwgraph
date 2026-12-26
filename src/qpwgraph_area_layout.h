// Chain layout for qpwgraph. SPDX-License-Identifier: GPL-2.0-or-later
#ifndef QPWGRAPH_AREA_LAYOUT_H
#define QPWGRAPH_AREA_LAYOUT_H

#include <QColor>
#include <QHash>
#include <QList>
#include <QMarginsF>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>

namespace qpwgraph_area_layout {

enum Media { Audio = 1, Midi = 2, Video = 4, Other = 8 };

struct Node {
    QString key;    // stable and unique
    QString title;
    QSizeF size;
    uint media = Other;
    bool input = false;
    bool output = false;
};

// One wire. Port heights are relative to the top of their node.
struct Link {
    QString from, to;
    qreal fromY = 0, toY = 0;
};

// Chains: every chain of processing nodes gets an island, idle nodes go below.
// Stages: a band for each media type, split into sources, processing and
// destinations, with the idle ones right below.
enum class Style { Chains, Stages };

enum class Kind { Sources = 0, Chain, Destinations, Idle, Processing };

struct Area {
    Kind kind = Kind::Chain;
    QString title;
    QRectF rect;
    QColor color;
    QStringList members;
    int band = -1;      // media band, stages only
    bool idle = false;  // stages only
};

struct Result {
    QHash<QString, QPointF> positions;
    QList<Area> areas;
};

// Pure geometry: positions refer to the top-left of each complete node bounds.
// The result depends only on the given nodes and links, never on their order.
Result arrange(const QList<Node>& nodes, const QList<Link>& links,
    Style style = Style::Chains);

// Room for the heading and borders of a panel around its members.
QMarginsF areaMargins();
QRectF areaRect(const QRectF& members);

int mediaBand(uint media);
QString areaTitle(Kind kind, int band = -1, bool idle = false);
QColor areaColor(Kind kind, uint media, bool stage = false, bool idle = false);

}
#endif
