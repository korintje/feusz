// SPDX-License-Identifier: GPL-3.0-or-later
// Shapes placed relative to their graph or page, or at axis coordinates
// (Veusz FreePlotter): rectangles and ellipses (widgets/shape.py), lines
// and arrows (widgets/line.py) and polygons (widgets/polygon.py).
#pragma once

#include "render/displaylist.h"

#include <QRectF>
#include <QString>

namespace feusz {
class Widget;
}

namespace feusz::render {

class Axis;
class Context;

// Whether Feusz draws widgets of this type with drawShape()
bool isShapeType(const QString& type);

// Draws the rect, ellipse, line or polygon `shape` in the bounds `posn` of
// its parent. With "axes" positioning `xaxis` and `yaxis` are its axes
// (nothing is drawn without them). Returns why Feusz cannot draw it
// (nothing is drawn then), or an empty string.
QString drawShape(const Context& ctx, DisplayList& out, const Widget& shape, const QRectF& posn,
                  Axis* xaxis, Axis* yaxis);

} // namespace feusz::render
