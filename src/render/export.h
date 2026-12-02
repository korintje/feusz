// SPDX-License-Identifier: GPL-3.0-or-later
// Writing pages to files: bitmaps and PDF by replaying the display list
// with QPainter, SVG with Feusz's own writer (plan §5.6).
#pragma once

#include "render/displaylist.h"

#include <QImage>
#include <QString>

namespace feusz::render {

// A display list as a bitmap at `dpi` (Veusz' default export resolution
// is 100). The page background is part of the list; elsewhere the image
// is `background`.
QImage renderImage(const DisplayList& list, double dpi, const QColor& background = Qt::transparent);

// The file formats exportList() writes, by extension.
QStringList exportFormats(); // e.g. "png", "pdf", "svg"

struct ExportOptions {
    double dpi = 100;  // bitmaps
    int quality = 85;  // JPEG
    QString title;     // PDF and SVG
};

// Writes `list` to `filename`; the format follows its extension. Returns
// an empty string on success, otherwise the problem.
QString exportList(const DisplayList& list, const QString& filename,
                   const ExportOptions& options = {});

} // namespace feusz::render
