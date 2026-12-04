// SPDX-License-Identifier: GPL-3.0-or-later
// Replaying a display list with QPainter: the screen, bitmaps and PDF
// (plan §5.6). QPainter is the reference renderer, not the source of truth.
#pragma once

#include "render/displaylist.h"

#include <QPen>

class QPainter;

namespace feusz::render {

// Draws `list` on `painter`, whose transform must map points (page
// coordinates) to the device. The painter's state is restored afterwards.
// Antialiased unless `antialias` is false (Veusz export_antialias).
void replay(const DisplayList& list, QPainter& painter, bool antialias = true);

// The QPen a Stroke stands for (never cosmetic).
QPen toQPen(const Stroke& stroke);

// Veusz PaintHelper.identifyWidgetAtPoint(): the path of the widget that
// drew last at `point` (in points), seen at `scale` device pixels per
// point: the last whose drawing changes the pixels around it (7 by 7).
// Empty if nothing was drawn there.
QString widgetAt(const DisplayList& list, QPointF point, double scale);

// The box (in points) of what the widget at `path` and its children drew;
// empty if they drew nothing.
QRectF drawnBounds(const DisplayList& list, const QString& path);

} // namespace feusz::render
