// SPDX-License-Identifier: GPL-3.0-or-later
// The xy plotter (Veusz widgets/point.py PointPlotter): points with
// markers, a line through them, fills to an edge and error bars.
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

// Draws `xy` against its axes in the bounds `posn`. Returns why Feusz
// cannot draw it yet (nothing is drawn then), or an empty string.
QString drawXY(const Context& ctx, DisplayList& out, const Widget& xy, Axis& xaxis, Axis& yaxis,
               const QRectF& posn);

} // namespace feusz::render
