// SPDX-License-Identifier: GPL-3.0-or-later
#include "veuszcompare.h"

#include <QHash>
#include <QRegularExpression>
#include <QTransform>
#include <QXmlStreamReader>

#include <cmath>
#include <numbers>

namespace feusz::render::test {

namespace {

constexpr double kPxToPt = 72.0 / 90.0;

QString asciiRefs(const QString& text) {
    QString out;
    for (const char32_t c : text.toUcs4()) {
        if (c < 128)
            out += QChar(char16_t(c));
        else
            out += QStringLiteral("&#%1;").arg(quint32(c));
    }
    return out;
}

// subpaths of a path, as the points of its elements
std::vector<std::vector<QPointF>> subpaths(const QPainterPath& path) {
    std::vector<std::vector<QPointF>> out;
    for (int i = 0; i < path.elementCount(); ++i) {
        const QPainterPath::Element e = path.elementAt(i);
        if (e.type == QPainterPath::MoveToElement || out.empty())
            out.emplace_back();
        out.back().push_back(QPointF(e.x, e.y));
    }
    // a lone moveTo draws nothing
    std::erase_if(out, [](const auto& s) { return s.size() < 2; });
    return out;
}

void addPathUnits(std::vector<Unit>& out, const QPainterPath& path, const QTransform& t,
                  const QColor* fill, const QColor* stroke, double width) {
    for (const auto& sub : subpaths(t.map(path))) {
        if (fill && fill->alpha() > 0) {
            Unit u;
            u.kind = Unit::Fill;
            u.color = *fill;
            u.points = sub;
            out.push_back(std::move(u));
        }
        if (stroke && stroke->alpha() > 0) {
            Unit u;
            u.kind = Unit::Stroke;
            u.color = *stroke;
            u.width = width;
            u.points = sub;
            out.push_back(std::move(u));
        }
    }
}

// --------------------------------------------------------------------------
// Veusz' SVG

struct Style {
    QColor fill = Qt::black; // SVG defaults
    bool hasFill = true;
    QColor stroke;
    bool hasStroke = false;
    double strokeWidth = 1; // px
    QTransform transform;
};

QColor parseColor(const QString& v, const QString& opacity) {
    QColor c(v);
    if (!opacity.isEmpty())
        c.setAlphaF(opacity.toDouble());
    return c;
}

void applyStyle(Style& s, const QXmlStreamAttributes& a) {
    if (a.hasAttribute(QStringLiteral("fill"))) {
        const QString f = a.value(QStringLiteral("fill")).toString();
        s.hasFill = f != QLatin1String("none");
        if (s.hasFill)
            s.fill = QColor(f);
    }
    if (a.hasAttribute(QStringLiteral("fill-opacity")))
        s.fill.setAlphaF(a.value(QStringLiteral("fill-opacity")).toDouble());
    if (a.hasAttribute(QStringLiteral("stroke"))) {
        const QString f = a.value(QStringLiteral("stroke")).toString();
        s.hasStroke = f != QLatin1String("none");
        if (s.hasStroke)
            s.stroke = QColor(f);
    }
    if (a.hasAttribute(QStringLiteral("stroke-opacity")))
        s.stroke.setAlphaF(a.value(QStringLiteral("stroke-opacity")).toDouble());
    if (a.hasAttribute(QStringLiteral("stroke-width")))
        s.strokeWidth = a.value(QStringLiteral("stroke-width")).toDouble();
    if (a.hasAttribute(QStringLiteral("transform"))) {
        static const QRegularExpression num(QStringLiteral(R"([-+0-9.eE]+)"));
        const QString t = a.value(QStringLiteral("transform")).toString();
        std::vector<double> v;
        for (auto it = num.globalMatch(t); it.hasNext();)
            v.push_back(it.next().captured().toDouble());
        QTransform local;
        if (t.startsWith(QLatin1String("translate")) && v.size() == 2)
            local.translate(v[0], v[1]);
        else if (t.startsWith(QLatin1String("matrix")) && v.size() == 6)
            local = QTransform(v[0], v[1], v[2], v[3], v[4], v[5]);
        s.transform = local * s.transform;
    }
}

QPainterPath parsePathData(const QString& d) {
    static const QRegularExpression tok(QStringLiteral(R"([MmLlCcZz]|[-+]?[0-9]*\.?[0-9]+(?:[eE][-+]?[0-9]+)?)"));
    QStringList toks;
    for (auto it = tok.globalMatch(d); it.hasNext();)
        toks << it.next().captured();
    QPainterPath p;
    QPointF cur;
    QChar cmd;
    qsizetype i = 0;
    auto num = [&] { return i < toks.size() ? toks[i++].toDouble() : 0.0; };
    while (i < toks.size()) {
        if (toks[i][0].isLetter())
            cmd = toks[i++][0];
        const bool rel = cmd.isLower();
        const QPointF base = rel ? cur : QPointF();
        switch (cmd.toLower().unicode()) {
        case 'm': {
            const double x = num(), y = num();
            cur = base + QPointF(x, y);
            p.moveTo(cur);
            cmd = rel ? QLatin1Char('l') : QLatin1Char('L');
            break;
        }
        case 'l': {
            const double x = num(), y = num();
            cur = base + QPointF(x, y);
            p.lineTo(cur);
            break;
        }
        case 'c': {
            const double x1 = num(), y1 = num(), x2 = num(), y2 = num(), x = num(), y = num();
            p.cubicTo(base + QPointF(x1, y1), base + QPointF(x2, y2), base + QPointF(x, y));
            cur = base + QPointF(x, y);
            break;
        }
        case 'z':
            p.closeSubpath();
            cur = p.currentPosition();
            break;
        default:
            ++i;
        }
    }
    return p;
}

} // namespace

std::vector<Unit> veuszUnits(const QByteArray& svg, QString* error) {
    std::vector<Unit> out;
    QHash<QString, QPainterPath> ids;
    std::vector<Style> stack{Style{}};
    int defsDepth = 0;
    QXmlStreamReader r(svg);
    const QTransform toPt = QTransform::fromScale(kPxToPt, kPxToPt);
    while (!r.atEnd()) {
        const auto tt = r.readNext();
        if (tt == QXmlStreamReader::EndElement) {
            if (r.name() == QLatin1String("defs") || r.name() == QLatin1String("clipPath"))
                --defsDepth;
            stack.pop_back();
            continue;
        }
        if (tt != QXmlStreamReader::StartElement)
            continue;
        const auto name = r.name();
        const QXmlStreamAttributes a = r.attributes();
        Style s = stack.back();
        applyStyle(s, a);
        stack.push_back(s);
        if (name == QLatin1String("defs") || name == QLatin1String("clipPath")) {
            ++defsDepth;
            continue;
        }
        if (defsDepth > 0)
            continue;
        const QTransform t = s.transform * toPt;
        const QColor* fill = s.hasFill ? &s.fill : nullptr;
        const QColor* stroke = s.hasStroke ? &s.stroke : nullptr;
        const double width = s.strokeWidth * kPxToPt;
        if (name == QLatin1String("path")) {
            const QPainterPath p = parsePathData(a.value(QStringLiteral("d")).toString());
            if (a.hasAttribute(QStringLiteral("id")))
                ids.insert(a.value(QStringLiteral("id")).toString(), p);
            addPathUnits(out, p, t, fill, stroke, width);
        } else if (name == QLatin1String("use")) {
            const QString ref = a.value(QStringLiteral("xlink:href")).toString().mid(1);
            const QPainterPath p = ids.value(ref).translated(
                a.value(QStringLiteral("x")).toDouble(), a.value(QStringLiteral("y")).toDouble());
            addPathUnits(out, p, t, fill, stroke, width);
        } else if (name == QLatin1String("polyline") || name == QLatin1String("polygon")) {
            static const QRegularExpression num(QStringLiteral(R"([-+0-9.eE]+)"));
            std::vector<double> v;
            for (auto it = num.globalMatchView(a.value(QStringLiteral("points"))); it.hasNext();)
                v.push_back(it.next().captured().toDouble());
            QPainterPath p;
            for (size_t k = 0; k + 1 < v.size(); k += 2) {
                if (k == 0)
                    p.moveTo(v[0], v[1]);
                else
                    p.lineTo(v[k], v[k + 1]);
            }
            addPathUnits(out, p, t, fill, stroke, width);
        } else if (name == QLatin1String("ellipse")) {
            QPainterPath p;
            p.addEllipse(QPointF(a.value(QStringLiteral("cx")).toDouble(),
                                 a.value(QStringLiteral("cy")).toDouble()),
                         a.value(QStringLiteral("rx")).toDouble(),
                         a.value(QStringLiteral("ry")).toDouble());
            addPathUnits(out, p, t, fill, stroke, width);
        } else if (name == QLatin1String("text")) {
            Unit u;
            u.kind = Unit::Text;
            u.color = s.fill;
            u.size = a.value(QStringLiteral("font-size")).toString().remove(QStringLiteral("pt")).toInt();
            u.points = {t.map(QPointF(a.value(QStringLiteral("x")).toDouble(),
                                      a.value(QStringLiteral("y")).toDouble()))};
            u.angle = std::atan2(s.transform.m12(), s.transform.m11()) * 180 / std::numbers::pi;
            u.text = asciiRefs(r.readElementText());
            stack.pop_back(); // readElementText() consumed the end element
            out.push_back(std::move(u));
        } else if (name == QLatin1String("image")) {
            Unit u;
            u.kind = Unit::Image;
            const QRectF rect(a.value(QStringLiteral("x")).toDouble(), a.value(QStringLiteral("y")).toDouble(),
                              a.value(QStringLiteral("width")).toDouble(),
                              a.value(QStringLiteral("height")).toDouble());
            u.points = {t.map(rect.topLeft()), t.map(rect.bottomRight())};
            out.push_back(std::move(u));
        }
    }
    if (r.hasError() && error)
        *error = r.errorString();
    return out;
}

// --------------------------------------------------------------------------
// Display lists

std::vector<Unit> listUnits(const DisplayList& list) {
    std::vector<Unit> out;
    for (const Item& item : list.items()) {
        if (const auto* p = std::get_if<PathItem>(&item)) {
            const QColor fill = p->fill ? p->fill->color : QColor();
            const QColor stroke = p->stroke ? p->stroke->color : QColor();
            addPathUnits(out, p->path, QTransform(), p->fill ? &fill : nullptr,
                         p->stroke ? &stroke : nullptr, p->stroke ? p->stroke->width : 0);
        } else if (const auto* t = std::get_if<TextItem>(&item)) {
            Unit u;
            u.kind = Unit::Text;
            u.color = t->color;
            u.text = asciiRefs(t->text);
            u.size = qRound(t->size);
            u.angle = t->angle;
            u.points = {t->origin};
            out.push_back(std::move(u));
        } else if (const auto* im = std::get_if<ImageItem>(&item)) {
            Unit u;
            u.kind = Unit::Image;
            u.points = {im->target.topLeft(), im->target.bottomRight()};
            out.push_back(std::move(u));
        }
    }
    return out;
}

QString Unit::describe() const {
    static const char* const kinds[] = {"fill", "stroke", "text", "image"};
    QString s = QString::fromLatin1(kinds[kind]);
    if (kind == Text)
        s += QStringLiteral(" '%1' size %2 angle %3").arg(text).arg(size).arg(angle);
    if (kind != Image)
        s += QLatin1Char(' ') + color.name(QColor::HexArgb);
    if (kind == Stroke)
        s += QStringLiteral(" width %1").arg(width);
    s += QStringLiteral(" [%1 pts]").arg(points.size());
    for (size_t i = 0; i < std::min<size_t>(points.size(), 3); ++i)
        s += QStringLiteral(" (%1,%2)").arg(points[i].x(), 0, 'f', 1).arg(points[i].y(), 0, 'f', 1);
    return s;
}

namespace {

bool sameColor(const QColor& a, const QColor& b) {
    return a.rgb() == b.rgb() && std::abs(a.alphaF() - b.alphaF()) < 0.01;
}

bool matches(const Unit& f, const Unit& v, double tol) {
    if (f.kind != v.kind || f.points.size() != v.points.size())
        return false;
    if (f.kind != Unit::Image && !sameColor(f.color, v.color))
        return false;
    if (f.kind == Unit::Stroke && std::abs(f.width - v.width) > 0.05)
        return false;
    if (f.kind == Unit::Text &&
        (f.text != v.text || f.size != v.size ||
         std::abs(std::remainder(f.angle - v.angle, 360.0)) > 0.5))
        return false;
    for (size_t i = 0; i < f.points.size(); ++i)
        if (std::abs(f.points[i].x() - v.points[i].x()) > tol ||
            std::abs(f.points[i].y() - v.points[i].y()) > tol)
            return false;
    return true;
}

} // namespace

Comparison compareUnits(const std::vector<Unit>& feusz, const std::vector<Unit>& veusz,
                        double tolerance) {
    Comparison c;
    c.feuszUnits = int(feusz.size());
    c.veuszUnits = int(veusz.size());
    std::vector<bool> used(veusz.size(), false);
    // candidates by kind and size, in drawing order
    QHash<QPair<int, int>, std::vector<size_t>> buckets;
    for (size_t i = 0; i < veusz.size(); ++i)
        buckets[{int(veusz[i].kind), int(veusz[i].points.size())}].push_back(i);
    for (const Unit& f : feusz) {
        bool found = false;
        for (size_t i : buckets.value({int(f.kind), int(f.points.size())})) {
            if (!used[i] && matches(f, veusz[i], tolerance)) {
                used[i] = true;
                found = true;
                break;
            }
        }
        if (found)
            ++c.matched;
        else
            c.unmatched << f.describe();
    }
    for (size_t i = 0; i < veusz.size() && c.missing.size() < 20; ++i)
        if (!used[i])
            c.missing << veusz[i].describe();
    return c;
}

} // namespace feusz::render::test
