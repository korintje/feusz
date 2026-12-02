// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/export.h"

#include "render/painter.h"
#include "render/svgwriter.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>

#include <cmath>

namespace feusz::render {

QImage renderImage(const DisplayList& list, double dpi, const QColor& background) {
    const double scale = dpi / 72.0;
    const QSize size(std::max(1, int(std::lround(list.pageSize().width() * scale))),
                     std::max(1, int(std::lround(list.pageSize().height() * scale))));
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    const int dpm = int(std::lround(dpi / 0.0254));
    image.setDotsPerMeterX(dpm);
    image.setDotsPerMeterY(dpm);
    image.fill(background);
    QPainter p(&image);
    p.scale(scale, scale);
    replay(list, p);
    p.end();
    return image;
}

QStringList exportFormats() {
    return {QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
            QStringLiteral("bmp"), QStringLiteral("tif"), QStringLiteral("tiff"),
            QStringLiteral("pdf"), QStringLiteral("svg")};
}

namespace {

QString writeFile(const QString& filename, const QByteArray& data) {
    QSaveFile f(filename);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit())
        return QStringLiteral("Cannot write '%1': %2").arg(filename, f.errorString());
    return {};
}

QString writePdf(const DisplayList& list, const QString& filename, const ExportOptions& o) {
    // write to memory first, so a failed export leaves no partial file
    QByteArray data;
    {
        QBuffer buffer(&data);
        buffer.open(QIODevice::WriteOnly);
        QPdfWriter pdf(&buffer);
        pdf.setCreator(QStringLiteral("Feusz"));
        if (!o.title.isEmpty())
            pdf.setTitle(o.title);
        pdf.setPageSize(QPageSize(list.pageSize(), QPageSize::Point));
        pdf.setPageMargins(QMarginsF(0, 0, 0, 0));
        const int resolution = 1200; // device units of the painter
        pdf.setResolution(resolution);
        QPainter p;
        if (!p.begin(&pdf))
            return QStringLiteral("Cannot write PDF '%1'").arg(filename);
        p.scale(resolution / 72.0, resolution / 72.0);
        replay(list, p);
        p.end();
    }
    return writeFile(filename, data);
}

} // namespace

QString exportList(const DisplayList& list, const QString& filename, const ExportOptions& o) {
    const QString ext = QFileInfo(filename).suffix().toLower();
    if (ext == QLatin1String("svg"))
        return writeFile(filename, writeSvg(list, SvgOptions{o.title}));
    if (ext == QLatin1String("pdf"))
        return writePdf(list, filename, o);
    if (!exportFormats().contains(ext))
        return QStringLiteral("Unknown export format '%1'").arg(ext);
    // formats without transparency get the white of paper
    const bool alpha = ext == QLatin1String("png") || ext.startsWith(QLatin1String("tif"));
    const QImage image = renderImage(list, o.dpi, alpha ? QColor(Qt::transparent) : QColor(Qt::white));
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, ext.toLatin1().constData(),
                    ext.startsWith(QLatin1String("jp")) ? o.quality : -1))
        return QStringLiteral("Cannot write '%1' as %2").arg(filename, ext);
    return writeFile(filename, data);
}

} // namespace feusz::render
