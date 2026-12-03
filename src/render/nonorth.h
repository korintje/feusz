// SPDX-License-Identifier: GPL-3.0-or-later
// Graphs with non-orthogonal axes (Veusz widgets/nonorthgraph.py: polar.py
// Polar and ternary.py Ternary) and the plotters drawn on them
// (nonorthpoint.py NonOrthPoint, nonorthfunction.py NonOrthFunction).
#pragma once

#include "render/displaylist.h"

#include <QRectF>
#include <QStringList>

namespace feusz {
class Widget;
}

namespace feusz::render {

class Context;

// A polar or ternary graph
bool isNonOrthGraph(const Widget& w);

// Veusz NonOrthGraph.draw(): the graph `graph` in `bounds` (its parent's
// bounds less its margins): background, axes and children. Returns what
// Feusz could not draw.
QStringList drawNonOrthGraph(Context& ctx, DisplayList& out, const Widget& graph,
                             const QRectF& bounds);

} // namespace feusz::render
