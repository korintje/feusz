// SPDX-License-Identifier: GPL-3.0-or-later
// Plot markers (Veusz utils/points.py): the shape of each marker code
// and the drawing of markers at points.
#pragma once

#include "render/displaylist.h"

#include <QPainterPath>
#include <QString>
#include <QStringList>

#include <optional>
#include <vector>

namespace feusz::render {

// Veusz MarkerCodes
const QStringList& markerCodes();

struct MarkerShape {
    QPainterPath path;
    bool fill = true; // false for markers made of lines
};

// Veusz getPointPainterPath(): the marker centred on (0, 0); `lineWidth`
// sizes the "dot". nullopt for unknown names.
std::optional<MarkerShape> markerShape(const QString& name, double size, double lineWidth);

// Veusz area_scales: the factor making `name` the area of a circle (1 if
// none)
double markerAreaScale(const QString& name);

// Veusz scalePath()
QPainterPath scalePath(const QPainterPath& path, double scale);

struct MarkerStyle {
    QString name;
    double size = 3;
    std::optional<Fill> fill;
    std::optional<Stroke> stroke;
    bool equalArea = false;
};

// Veusz plotMarkers() without per-point colours: markers at the points
// inside `clip` (if given), each scaled by `scaling` if given.
void plotMarkers(DisplayList& out, const std::vector<double>& x, const std::vector<double>& y,
                 const MarkerStyle& style, const std::optional<QRectF>& clip = std::nullopt,
                 const std::vector<double>* scaling = nullptr, bool scaleLine = true);

} // namespace feusz::render
