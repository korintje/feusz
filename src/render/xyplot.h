// SPDX-License-Identifier: GPL-3.0-or-later
// The xy plotter (Veusz widgets/point.py PointPlotter): points with
// markers, a line through them, fills to an edge and error bars.
#pragma once

#include "render/displaylist.h"

#include <QRectF>
#include <QString>

#include <utility>
#include <vector>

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

// Veusz PointPlotter.getAxisLabels(): adds to `out` the labels of the
// points (positions in data coordinates) for an axis of that direction.
// False if Feusz cannot know them.
bool xyAxisLabels(const Context& ctx, const Widget& xy, bool horizontalAxis,
                  std::vector<std::pair<double, QString>>& out);

// Veusz PointPlotter.drawKeySymbol(): the symbol of `xy` in a key, in the
// box (x, y, width, height). Returns why Feusz cannot draw it, or "".
QString drawXYKeySymbol(const Context& ctx, DisplayList& out, const Widget& xy, double x,
                        double y, double width, double height);

} // namespace feusz::render
