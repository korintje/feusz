// SPDX-License-Identifier: GPL-3.0-or-later
// What views need to let users move widgets on the page (Veusz
// widgets/controlgraph.py): boxes recorded while rendering, with what
// turns a new place back into settings.
#pragma once

#include <QPointF>
#include <QRectF>
#include <QString>

#include <optional>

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

// Veusz ControlMovableBox for a text label: one of its positions, which
// may be dragged
struct LabelBox {
    QString path;  // the label
    int index = 0; // which of its positions
    QRectF bounds; // its text (points)
    QPointF cross; // the position (points)
    // Veusz FreePlotter._getGraphCoords(): relative to `posn`, or by axes
    QRectF posn;
    bool axes = false;
    AxisInverse x, y;
    // the label's xPos and yPos for a point of the page
    QPointF position(QPointF point) const;
};

} // namespace feusz::render
