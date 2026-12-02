// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/markers.h"

#include "render/clip.h"

#include <QPolygonF>
#include <QTransform>

#include <cmath>
#include <map>

namespace feusz::render {

namespace {

#include "render/markershapes.inc"

void addPoly(QPainterPath& path, const std::vector<QPointF>& pts, double scale) {
    QPolygonF poly;
    for (const QPointF& p : pts)
        poly << p * scale;
    path.addPolygon(poly);
    path.closeSubpath();
}

void circle(QPainterPath& p, double s) { p.addEllipse(QRectF(-s, -s, s * 2, s * 2)); }

void dot(QPainterPath& p, double lw) { p.addEllipse(QRectF(-lw * 0.5, -lw * 0.5, lw, lw)); }

// Veusz pathsymbols
bool symbolPath(const QString& name, QPainterPath& p, double s, double lw) {
    if (name == QLatin1String("square")) {
        p.addRect(QRectF(-s, -s, s * 2, s * 2));
    } else if (name == QLatin1String("circle")) {
        circle(p, s);
    } else if (name == QLatin1String("circleplus")) {
        circle(p, s);
        p.moveTo(0, -s);
        p.lineTo(0, s);
        p.moveTo(-s, 0);
        p.lineTo(s, 0);
    } else if (name == QLatin1String("circlecross")) {
        circle(p, s);
        const double m = std::sqrt(2.0) * s * 0.5;
        p.moveTo(-m, -m);
        p.lineTo(m, m);
        p.moveTo(-m, m);
        p.lineTo(m, -m);
    } else if (name == QLatin1String("circlepairhorz")) {
        p.addEllipse(QRectF(-s, -s * 0.5, s, s));
        p.addEllipse(QRectF(0, -s * 0.5, s, s));
    } else if (name == QLatin1String("circlepairvert")) {
        p.addEllipse(QRectF(-s * 0.5, -s, s, s));
        p.addEllipse(QRectF(-s * 0.5, 0, s, s));
    } else if (name == QLatin1String("ellipsehorz")) {
        p.addEllipse(QRectF(-s, -s * 0.5, s * 2, s));
    } else if (name == QLatin1String("ellipsevert")) {
        p.addEllipse(QRectF(-s * 0.5, -s, s, s * 2));
    } else if (name == QLatin1String("circlehole")) {
        circle(p, s);
        circle(p, s * 0.5);
    } else if (name == QLatin1String("squareplus")) {
        p.addRect(QRectF(-s, -s, s * 2, s * 2));
        p.moveTo(0, -s);
        p.lineTo(0, s);
        p.moveTo(-s, 0);
        p.lineTo(s, 0);
    } else if (name == QLatin1String("squarecross")) {
        p.addRect(QRectF(-s, -s, s * 2, s * 2));
        p.moveTo(-s, -s);
        p.lineTo(s, s);
        p.moveTo(-s, s);
        p.lineTo(s, -s);
    } else if (name == QLatin1String("squarehole")) {
        p.addRect(QRectF(-s, -s, s * 2, s * 2));
        p.addRect(QRectF(-s * 0.5, -s * 0.5, s, s));
    } else if (name == QLatin1String("diamondhole")) {
        addPoly(p, kPolygons.at(QStringLiteral("diamond")), s);
        addPoly(p, kPolygons.at(QStringLiteral("diamond")), s * 0.5);
    } else if (name == QLatin1String("pentagonhole")) {
        addPoly(p, kPolygons.at(QStringLiteral("pentagon")), s);
        addPoly(p, kPolygons.at(QStringLiteral("pentagon")), s * 0.5);
    } else if (name == QLatin1String("squarerounded")) {
        p.addRoundedRect(QRectF(-s, -s, s * 2, s * 2), 50, 50, Qt::RelativeSize);
    } else if (name == QLatin1String("dot")) {
        dot(p, lw);
    } else if (name == QLatin1String("bullseye")) {
        p.setFillRule(Qt::WindingFill);
        circle(p, s);
        circle(p, s * 0.5);
    } else if (name == QLatin1String("circledot")) {
        p.setFillRule(Qt::WindingFill);
        circle(p, s);
        dot(p, lw);
    } else {
        return false;
    }
    return true;
}

} // namespace

const QStringList& markerCodes() { return kMarkerCodes; }

std::optional<MarkerShape> markerShape(const QString& name, double size, double lineWidth) {
    MarkerShape m;
    if (const auto it = kLineSymbols.find(name); it != kLineSymbols.end()) {
        for (const auto& line : it->second) {
            m.path.moveTo(line[0] * size);
            for (size_t i = 1; i < line.size(); ++i)
                m.path.lineTo(line[i] * size);
        }
        m.fill = false;
        return m;
    }
    if (const auto it = kPolygons.find(name); it != kPolygons.end()) {
        addPoly(m.path, it->second, size);
        return m;
    }
    if (symbolPath(name, m.path, size, lineWidth))
        return m;
    if (name == QLatin1String("none"))
        return m;
    return std::nullopt;
}

double markerAreaScale(const QString& name) {
    const auto it = kAreaScales.find(name);
    return it == kAreaScales.end() ? 1.0 : it->second;
}

QPainterPath scalePath(const QPainterPath& path, double scale) {
    QPainterPath out;
    out.setFillRule(path.fillRule());
    for (int i = 0; i < path.elementCount(); ++i) {
        const QPainterPath::Element& el = path.elementAt(i);
        if (el.isMoveTo()) {
            out.moveTo(QPointF(el) * scale);
        } else if (el.isLineTo()) {
            out.lineTo(QPointF(el) * scale);
        } else if (el.isCurveTo()) {
            out.cubicTo(QPointF(el) * scale, QPointF(path.elementAt(i + 1)) * scale,
                        QPointF(path.elementAt(i + 2)) * scale);
            i += 2;
        }
    }
    return out;
}

void plotMarkers(DisplayList& out, const std::vector<double>& x, const std::vector<double>& y,
                 const MarkerStyle& style, const std::optional<QRectF>& clip,
                 const std::vector<double>* scaling, bool scaleLine) {
    if (style.name == QLatin1String("none"))
        return;
    std::optional<Stroke> stroke = style.stroke;
    if (stroke)
        stroke->join = Join::Miter;
    // a QPen(NoPen) is 1 device pixel wide (90 dpi in Veusz' exports)
    const double lw = stroke ? stroke->width : 0.8;
    auto shape = markerShape(style.name, style.size, lw);
    if (!shape)
        return;
    std::optional<Fill> fill = shape->fill ? style.fill : std::nullopt;
    QPainterPath path = shape->path;
    if (style.equalArea && kAreaScales.count(style.name))
        path = scalePath(path, kAreaScales.at(style.name));

    // Veusz plotPathsToPainter(), including its swapped adjustment
    QRectF cliprect(QPointF(-32767, -32767), QPointF(32767, 32767));
    if (clip)
        cliprect = *clip;
    const QRectF box = path.boundingRect();
    cliprect.adjust(box.left(), box.top(), box.bottom(), box.right());

    size_t n = std::min(x.size(), y.size());
    if (scaling)
        n = std::min(n, scaling->size());
    QPointF last(-1e6, -1e6);
    for (size_t i = 0; i < n; ++i) {
        const QPointF pt(x[i], y[i]);
        if (!cliprect.contains(pt) || smallDelta(last, pt))
            continue;
        QPainterPath p = path;
        std::optional<Stroke> s = stroke;
        if (scaling) {
            const double k = (*scaling)[i];
            p = scaleLine ? QTransform::fromScale(k, k).map(path) : scalePath(path, k);
            if (scaleLine && s) {
                s->width *= k;
                for (double& d : s->dashes)
                    d *= k;
            }
        }
        out.drawPath(p.translated(pt), fill, s);
        last = pt;
    }
}

} // namespace feusz::render
