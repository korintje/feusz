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
void replay(const DisplayList& list, QPainter& painter);

// The QPen a Stroke stands for (never cosmetic).
QPen toQPen(const Stroke& stroke);

} // namespace feusz::render
