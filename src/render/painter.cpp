// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/painter.h"

#include <QPaintDevice>
#include <QPainter>

namespace feusz::render {

QPen toQPen(const Stroke& s) {
    QPen pen(s.color, s.width);
    pen.setCosmetic(false);
    pen.setCapStyle(s.cap == Cap::Flat     ? Qt::FlatCap
                    : s.cap == Cap::Square ? Qt::SquareCap
                                           : Qt::RoundCap);
    // Qt::MiterJoin keeps a clipped miter past the limit; SVG bevels
    pen.setJoinStyle(s.join == Join::Miter   ? Qt::SvgMiterJoin
                     : s.join == Join::Bevel ? Qt::BevelJoin
                                             : Qt::RoundJoin);
    pen.setMiterLimit(s.miterLimit);
    if (!s.dashes.empty()) {
        // Qt dash lengths are in units of the pen width
        QList<qreal> pattern;
        for (double d : s.dashes)
            pattern << d / s.width;
        if (pattern.size() % 2)
            pattern += QList<qreal>(pattern); // as SVG repeats an odd list
        pen.setDashPattern(pattern);
        pen.setDashOffset(s.dashOffset / s.width);
    }
    return pen;
}

namespace {

QFont toQFont(const TextItem& t, const QPaintDevice* device) {
    QFont font(t.family);
    // QPainter turns point sizes into pixels with the device's resolution
    // before applying the transform, whose user units are already points
    const int dpi = device ? device->logicalDpiY() : 72;
    font.setPointSizeF(t.size * 72.0 / (dpi > 0 ? dpi : 72));
    font.setBold(t.bold);
    font.setItalic(t.italic);
    font.setUnderline(t.underline);
    font.setKerning(true);
    return font;
}

struct Replayer {
    QPainter& p;

    void operator()(const PathItem& item) const {
        p.setPen(item.stroke ? toQPen(*item.stroke) : QPen(Qt::NoPen));
        p.setBrush(item.fill ? QBrush(item.fill->color) : QBrush(Qt::NoBrush));
        p.drawPath(item.path);
    }
    void operator()(const TextItem& item) const {
        p.save();
        p.translate(item.origin);
        p.rotate(item.angle);
        p.setFont(toQFont(item, p.device()));
        p.setPen(item.color);
        p.drawText(QPointF(0, 0), item.text);
        p.restore();
    }
    void operator()(const ImageItem& item) const {
        p.save();
        p.setRenderHint(QPainter::SmoothPixmapTransform, item.smooth);
        p.drawImage(item.target, item.image);
        p.restore();
    }
    void operator()(const ClipBegin& item) const {
        p.save();
        p.setClipPath(item.path, Qt::IntersectClip);
    }
    void operator()(const ClipEnd&) const { p.restore(); }
};

} // namespace

void replay(const DisplayList& list, QPainter& painter) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    int depth = 0;
    for (const Item& item : list.items()) {
        if (std::holds_alternative<ClipBegin>(item))
            ++depth;
        else if (std::holds_alternative<ClipEnd>(item))
            --depth;
        std::visit(Replayer{painter}, item);
    }
    for (; depth > 0; --depth) // unbalanced list: close its clips
        painter.restore();
    painter.restore();
}

} // namespace feusz::render
