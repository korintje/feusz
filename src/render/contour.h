// SPDX-License-Identifier: GPL-3.0-or-later
// Contour plots of 2D datasets (Veusz widgets/contour.py Contour): lines
// at levels, fills between them, sub-contours and labels along the lines
// (Veusz qtloops LineLabeller). The contours are traced by Feusz' own
// ContourTracer.
#pragma once

#include "render/displaylist.h"

#include <QRectF>
#include <QString>

#include <vector>

namespace feusz {
class Document;
class Widget;
} // namespace feusz

namespace feusz::render {

class Axis;
class Context;

// Veusz Contour.calculateLevels() and calculateSubLevels() for the
// values' range [minval, maxval] (after the min and max settings)
struct ContourLevels {
    double minval = 0, maxval = 1;
    std::vector<double> levels, sublevels;
};
ContourLevels contourLevels(const Widget& contour, double dataMin, double dataMax);

// Draws `contour` against its axes in the bounds `posn`. Returns why Feusz
// cannot draw it (nothing is drawn then), or an empty string.
QString drawContour(const Context& ctx, DisplayList& out, const Widget& contour, Axis& xaxis,
                    Axis& yaxis, const QRectF& posn);

} // namespace feusz::render
