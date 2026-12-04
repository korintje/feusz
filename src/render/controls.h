// SPDX-License-Identifier: GPL-3.0-or-later
// What views need to let users move widgets on the page (Veusz
// widgets/controlgraph.py): boxes recorded while rendering, with what
// turns a new place back into settings.
#pragma once

#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>

#include <optional>
#include <utility>

namespace feusz::render {

// Veusz utils.round2delt(): `a` to the decimal place where it differs
// from `b` (a value a pixel away), keeping at least one significant
// figure
double round2delt(double a, double b);

// An axis' page coordinates back to its values, as it was when drawn
// (Veusz Axis.plotterToDataCoords() for linear and log axes)
struct AxisInverse {
    bool log = false;
    double p0 = 0, p1 = 1; // two page coordinates
    double v0 = 0, v1 = 1; // their values
    double operator()(double p) const;
};

class Axis;

// Where a widget placed by Veusz FreePlotter is: relative to `posn`, the
// bounds of its parent, or by axes
struct Placement {
    QString path;  // the widget
    int index = 0; // which of its positions
    QRectF posn;
    bool axes = false;
    AxisInverse x, y;
    // Veusz FreePlotter._getGraphCoords(): its xPos and yPos for a point
    // of the page
    QPointF position(QPointF point) const;
    // with axes: false if they cannot be inverted (Feusz only inverts
    // linear and log axes; updateLocation() has been called)
    bool setAxes(const Axis& xaxis, const Axis& yaxis);
};

// Veusz ControlMovableBox for a text label: one of its positions, which
// may be dragged
struct LabelBox : Placement {
    QRectF bounds; // its text (points)
    QPointF cross; // the position (points)
};

// Veusz ControlResizableBox for a rect or ellipse at one of its positions:
// a box about `center` (points), rotated clockwise by `angle` degrees
struct ShapeBox : Placement {
    QPointF center;
    QSizeF size;
    double angle = 0;
    // corners 0 to 3: top left, top right, bottom left, bottom right
    // before rotation (Veusz _GraphResizableBox.corners)
    QPointF corner(int i) const;
    // the rotation handle, the middle of the top edge
    QPointF rotator() const;
    // Veusz _GraphResizableBox.updateFromCorner(): a corner dragged to
    // `point`; the opposite corner stays, or with `symmetric` the centre
    void dragCorner(QPointF point, bool symmetric);
    // ... and the rotator: the angle to `point`, to 0.01 degrees
    void dragRotator(QPointF point);
};

// Veusz ControlKey: a key's box (points), dragged within its graph
// `parent`; near the places Veusz aligns keys to it takes their names
struct KeyBox {
    QString path;
    QRectF bounds;
    QRectF parent;
    double textheight = 0; // (the keys' margin from the graph's edges)
    // Veusz _GraphControlKey.highlightpoints: the top left corners of the
    // box at horzPosn `h` and vertPosn `v` (left/centre/right,
    // top/centre/bottom)
    QPointF place(const QString& h, const QString& v) const;
    // Veusz checkHighlight(): the place (horzPosn, vertPosn) whose corner
    // is within `tolerance` (points) of the box `moved`'s, if any
    std::optional<std::pair<QString, QString>> snap(const QRectF& moved, double tolerance) const;
    // Veusz mouseReleaseEvent(): horzPosn, vertPosn, horzManual and
    // vertManual for the box `moved`
    struct Settings {
        QString horzPosn, vertPosn;
        double horzManual = 0, vertManual = 0;
    };
    Settings settings(const QRectF& moved, double tolerance) const;
};

} // namespace feusz::render
