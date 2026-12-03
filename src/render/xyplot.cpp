// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/xyplot.h"

#include "render/axis.h"
#include "render/clip.h"
#include "render/colormap.h"
#include "render/markers.h"
#include "render/plotters.h"
#include "render/style.h"
#include "render/text.h"

#include "core/setting.h"
#include "core/widget.h"

#include <QPolygonF>

#include <cmath>
#include <optional>

namespace feusz::render {

namespace {

using Vec = std::vector<double>;

const SettingsGroup& group(const Widget& w, const QString& name) {
    const SettingsGroup* g = w.settings().group(name);
    return g ? *g : w.settings();
}

Vec thinned(const Vec& v, int thin) {
    if (thin <= 1)
        return v;
    Vec out;
    for (size_t i = 0; i < v.size(); i += size_t(thin))
        out.push_back(v[i]);
    return out;
}

// Veusz addNumpyToPolygonF(): points from pairs of columns, row by row,
// leaving out repeats
QPolygonF polygonFrom(const std::vector<const Vec*>& cols) {
    QPolygonF poly;
    QPointF last(-1e6, -1e6);
    for (size_t row = 0;; ++row) {
        bool any = false;
        for (size_t c = 0; c + 1 < cols.size(); c += 2) {
            if (row < cols[c]->size() && row < cols[c + 1]->size()) {
                const QPointF pt((*cols[c])[row], (*cols[c + 1])[row]);
                if (!smallDelta(pt, last)) {
                    poly << pt;
                    last = pt;
                }
                any = true;
            }
        }
        if (!any)
            return poly;
    }
}

// Veusz addNumpyPolygonToPath(): one polygon per row
void addPolygonsToPath(QPainterPath& path, const std::vector<const Vec*>& cols,
                       const std::optional<QRectF>& clip) {
    for (size_t row = 0;; ++row) {
        QPolygonF poly;
        bool any = false;
        for (size_t c = 0; c + 1 < cols.size(); c += 2) {
            if (row < cols[c]->size() && row < cols[c + 1]->size()) {
                poly << QPointF((*cols[c])[row], (*cols[c + 1])[row]);
                any = true;
            }
        }
        if (!any)
            return;
        path.addPolygon(clip ? clipPolygon(poly, *clip) : poly);
        path.closeSubpath();
    }
}

Vec offset(const Vec& v, double d) {
    Vec o = v;
    for (double& x : o)
        x += d;
    return o;
}

Vec reversed(const Vec& v) { return Vec(v.rbegin(), v.rend()); }

class XYDrawer {
public:
    // (no axes for drawing key symbols)
    XYDrawer(const Context& ctx, DisplayList& out, const Widget& w, Axis* xa, Axis* ya,
             const QRectF& posn)
        : m_ctx(ctx), m_out(out), m_w(w), m_s(w.settings()), m_xa(xa), m_ya(ya), m_posn(posn) {}

    QString unsupported() const {
        const SettingsGroup& line = group(m_w, QStringLiteral("PlotLine"));
        if (settingString(line, QStringLiteral("interpType"), QStringLiteral("linear")) !=
            QLatin1String("linear"))
            return QStringLiteral("xy (Bezier line)");
        const SettingsGroup& mf = group(m_w, QStringLiteral("MarkerFill"));
        if (!settingBool(mf, QStringLiteral("hide")) &&
            settingString(mf, QStringLiteral("style"), QStringLiteral("solid")) != QLatin1String("solid"))
            return QStringLiteral("xy (patterned markers)");
        return {};
    }

    // Veusz PointPlotter.dataDraw()
    QString draw() {
        bool unknown = false;
        const Setting* xs = m_s.setting(QStringLiteral("xData"));
        const Setting* ys = m_s.setting(QStringLiteral("yData"));
        std::optional<PlotData> xv = plotData(m_ctx.document(), xs, unknown);
        std::optional<PlotData> yv = plotData(m_ctx.document(), ys, unknown);
        if (unknown)
            return QStringLiteral("xy (data needs Python)");
        if (const QString why = unsupported(); !why.isEmpty())
            return why;
        auto empty = [](const std::optional<PlotData>& d) { return !d || d->data.empty(); };
        auto indexes = [](size_t n) {
            PlotData d;
            for (size_t i = 0; i < n; ++i)
                d.data.push_back(double(i + 1));
            return d;
        };
        if (!empty(xv) && empty(yv) && settingEmpty(ys))
            yv = indexes(xv->data.size());
        else if (!empty(yv) && empty(xv) && settingEmpty(xs))
            xv = indexes(yv->data.size());
        if (empty(xv) || empty(yv))
            return {};
        // Veusz s.Color.get('points').getData()
        std::optional<PlotData> cv;
        if (const SettingsGroup* c = m_s.group(QStringLiteral("Color")))
            cv = plotData(m_ctx.document(), c->setting(QStringLiteral("points")), unknown);
        if (unknown)
            return QStringLiteral("xy (colours need Python)");
        if (cv && cv->data.empty())
            cv.reset();
        // Veusz s.get('scalePoints').getData()
        std::optional<PlotData> sv =
            plotData(m_ctx.document(), m_s.setting(QStringLiteral("scalePoints")), unknown);
        if (unknown)
            return QStringLiteral("xy (point sizes need Python)");
        if (sv && sv->data.empty())
            sv.reset();

        // the labels, repeated for every point
        QStringList texts;
        if (const Setting* lst = m_s.setting(QStringLiteral("labels"));
            lst && !lst->value().toString().isEmpty()) {
            const auto t = datasetOrStrTexts(m_ctx, lst);
            if (!t)
                return QStringLiteral("xy (labels of dates)");
            const qsizetype length = qsizetype(std::min(xv->data.size(), yv->data.size()));
            if (!t->isEmpty())
                for (qsizetype i = 0; i < length; ++i)
                    texts << (*t)[i % t->size()];
            for (const QString& text : texts)
                if (text.contains(QLatin1String("%{{")))
                    return QStringLiteral("xy (labels with an expression)");
        }

        // Veusz clipAxesBounds()
        m_xa->updateLocation(m_posn);
        m_ya->updateLocation(m_posn);
        m_clip = QRectF(QPointF(std::min(m_xa->parr1(), m_xa->parr2()), std::min(m_ya->parr1(), m_ya->parr2())),
                        QPointF(std::max(m_xa->parr1(), m_xa->parr2()), std::max(m_ya->parr1(), m_ya->parr2())));
        QPainterPath clipPath;
        clipPath.addRect(m_clip);
        m_out.beginClip(clipPath);

        // Veusz generateValidDatasetParts()
        size_t n = std::min(xv->data.size(), yv->data.size());
        if (cv)
            n = std::min(n, cv->data.size());
        if (sv)
            n = std::min(n, sv->data.size());
        std::vector<bool> bad(n);
        bool anyBad = false;
        for (size_t i = 0; i < n; ++i) {
            bad[i] = xv->invalid(i) || yv->invalid(i) || (cv && cv->invalid(i)) ||
                     (sv && sv->invalid(i));
            anyBad = anyBad || bad[i];
        }
        auto partOf = [](const std::optional<PlotData>& d, auto&& part) -> std::optional<PlotData> {
            if (!d)
                return std::nullopt;
            return part(*d);
        };
        auto textsOf = [&](const std::vector<size_t>& rows) {
            QStringList out;
            for (size_t r : rows)
                if (qsizetype(r) < texts.size())
                    out << texts[qsizetype(r)];
            return out;
        };
        if (!anyBad) {
            drawPart(*xv, *yv, texts, cv, sv);
        } else if (settingString(m_s, QStringLiteral("nanHandling"), QStringLiteral("break-on")) ==
                   QLatin1String("break-on")) {
            size_t last = 0;
            for (size_t i = 0; i <= n; ++i) {
                if (i < n && !bad[i])
                    continue;
                if (i != last)
                    drawPart(xv->slice(last, i), yv->slice(last, i),
                             texts.mid(qsizetype(last), qsizetype(i - last)),
                             partOf(cv, [&](const PlotData& d) { return d.slice(last, i); }),
                             partOf(sv, [&](const PlotData& d) { return d.slice(last, i); }));
                last = i + 1;
            }
        } else {
            std::vector<size_t> rows;
            for (size_t i = 0; i < n; ++i)
                if (!bad[i])
                    rows.push_back(i);
            drawPart(xv->select(rows), yv->select(rows), textsOf(rows),
                     partOf(cv, [&](const PlotData& d) { return d.select(rows); }),
                     partOf(sv, [&](const PlotData& d) { return d.select(rows); }));
        }
        m_out.endClip();
        return {};
    }

private:
    Vec toX(const Vec& v) const { return m_xa->dataToPlotter(v); }
    Vec toY(const Vec& v) const { return m_ya->dataToPlotter(v); }

    void drawPart(const PlotData& xd, const PlotData& yd, const QStringList& texts,
                  const std::optional<PlotData>& cd, const std::optional<PlotData>& sd) {
        const Vec xplt = toX(xd.data), yplt = toY(yd.data);
        const SettingsGroup& line = group(m_w, QStringLiteral("PlotLine"));
        const QString steps = settingString(line, QStringLiteral("steps"), QStringLiteral("off"));
        Vec xpoint = xplt;
        if (steps == QLatin1String("right-shift-points")) {
            for (size_t i = 1; i < xplt.size(); ++i)
                xpoint[i] = 0.5 * (xplt[i - 1] + xplt[i]);
        } else if (steps == QLatin1String("left-shift-points")) {
            for (size_t i = 0; i + 1 < xplt.size(); ++i)
                xpoint[i] = 0.5 * (xplt[i] + xplt[i + 1]);
        }
        const QString errorStyle = settingString(m_s, QStringLiteral("errorStyle"), QStringLiteral("bar"));
        const bool filledErrors =
            errorStyle == QLatin1String("fillvert") || errorStyle == QLatin1String("fillhorz");
        if (filledErrors)
            plotErrors(xpoint, yplt, xd, yd);
        if (!settingBool(line, QStringLiteral("hide")) ||
            !settingBool(group(m_w, QStringLiteral("FillAbove")), QStringLiteral("hide")) ||
            !settingBool(group(m_w, QStringLiteral("FillBelow")), QStringLiteral("hide")))
            drawPlotLine(xplt, yplt, xd, yd, steps);
        if (!filledErrors)
            plotErrors(xpoint, yplt, xd, yd);
        drawMarkers(xpoint, yplt, cd ? &cd->data : nullptr, sd ? &sd->data : nullptr);
        const SettingsGroup& lab = group(m_w, QStringLiteral("Label"));
        if (!texts.isEmpty() && !settingBool(lab, QStringLiteral("hide")))
            drawLabels(xpoint, yplt, texts);
    }

    // Veusz PointPlotter.drawLabels(): the texts beside the points
    void drawLabels(const Vec& x, const Vec& y, const QStringList& texts) {
        const SettingsGroup& lab = group(m_w, QStringLiteral("Label"));
        const double markersize = m_ctx.distance(m_s, QStringLiteral("markerSize"));
        const QString h = settingString(lab, QStringLiteral("posnHorz"), QStringLiteral("centre"));
        const QString v = settingString(lab, QStringLiteral("posnVert"), QStringLiteral("centre"));
        const int sh = h == QLatin1String("left") ? -1 : h == QLatin1String("right") ? 1 : 0;
        const int sv = v == QLatin1String("top") ? -1 : v == QLatin1String("bottom") ? 1 : 0;
        const double dx = markersize * 1.5 * sh, dy = markersize * 1.5 * sv;
        const Font font = m_ctx.font(lab);
        const QColor color = m_ctx.textColor(lab);
        const double angle = settingNumber(lab, QStringLiteral("angle"), 0);
        const size_t n = std::min({x.size(), y.size(), size_t(texts.size())});
        for (size_t i = 0; i < n; ++i)
            TextRenderer(m_ctx, font, color, x[i] + dx, y[i] + dy, texts[qsizetype(i)], -sh, sv,
                         angle)
                .render(m_out);
    }

    // Veusz _getLinePoints()
    QPolygonF linePoints(const Vec& x, const Vec& y, const PlotData& xd, const PlotData& yd,
                         const QString& steps) const {
        if (steps == QLatin1String("off"))
            return polygonFrom({&x, &y});
        const size_t n = std::min(x.size(), y.size());
        const Vec x1(x.begin(), x.begin() + std::max<size_t>(n, 1) - 1);
        const Vec x2(x.begin() + std::min<size_t>(1, n), x.begin() + n);
        const Vec y1(y.begin(), y.begin() + std::max<size_t>(n, 1) - 1);
        const Vec y2(y.begin() + std::min<size_t>(1, n), y.begin() + n);
        if (steps.startsWith(QLatin1String("left")))
            return polygonFrom({&x1, &y1, &x2, &y1, &x2, &y2});
        if (steps.startsWith(QLatin1String("right")))
            return polygonFrom({&x1, &y1, &x1, &y2, &x2, &y2});
        if (steps.startsWith(QLatin1String("centre"))) {
            if (xd.hasErrors()) {
                const auto [lo, hi] = xd.pointRanges();
                const Vec xmin = toX(lo), xmax = toX(hi);
                return polygonFrom({&xmin, &y, &xmax, &y});
            }
            Vec xc(x1.size());
            for (size_t i = 0; i < xc.size(); ++i)
                xc[i] = 0.5 * (x1[i] + x2[i]);
            QPolygonF p = polygonFrom({&x1, &y1, &xc, &y1, &xc, &y2});
            if (n > 0)
                p << QPointF(x[n - 1], y[n - 1]);
            return p;
        }
        if (steps.startsWith(QLatin1String("vcentre"))) {
            if (yd.hasErrors()) {
                const auto [lo, hi] = yd.pointRanges();
                const Vec ymin = toY(lo), ymax = toY(hi);
                return polygonFrom({&x, &ymin, &x, &ymax});
            }
            Vec yc(y1.size());
            for (size_t i = 0; i < yc.size(); ++i)
                yc[i] = 0.5 * (y1[i] + y2[i]);
            QPolygonF p = polygonFrom({&x1, &y1, &x1, &yc, &x2, &yc});
            if (n > 0)
                p << QPointF(x[n - 1], y[n - 1]);
            return p;
        }
        return {};
    }

    // Veusz brushExtFillPolygon()
    void fillPolygon(const SettingsGroup& fill, const QPolygonF& poly, bool ignoreHide) {
        QPainterPath path;
        path.addPolygon(clipPolygon(poly, m_clip));
        m_ctx.fillPath(m_out, fill, path, std::nullopt, ignoreHide);
    }

    // Veusz plotClippedPolyline(): clipped to the box grown by the pen
    void clippedPolyline(const QPolygonF& pts, const Stroke& pen) {
        const double lw = pen.width;
        const QRectF clip = m_clip.adjusted(-lw, -lw, lw, lw);
        for (const QPolygonF& part : clipPolyline(clip, pts)) {
            QPainterPath p;
            p.addPolygon(part);
            m_out.strokePath(p, pen);
        }
    }

    // Veusz _drawPlotLine() and fillPtsToEdge()
    void drawPlotLine(const Vec& x, const Vec& y, const PlotData& xd, const PlotData& yd,
                      const QString& steps) {
        const QPolygonF pts = linePoints(x, y, xd, yd, steps);
        if (pts.size() < 2)
            return;
        for (const char* name : {"FillBelow", "FillAbove"}) {
            const SettingsGroup& fill = group(m_w, QLatin1String(name));
            if (settingBool(fill, QStringLiteral("hide")))
                continue;
            const QString to = settingString(fill, QStringLiteral("fillto"), QStringLiteral("top"));
            QPointF p1, p2;
            if (to == QLatin1String("top")) {
                p1 = {pts.first().x(), m_posn.top()};
                p2 = {pts.last().x(), m_posn.top()};
            } else if (to == QLatin1String("bottom")) {
                p1 = {pts.first().x(), m_posn.bottom()};
                p2 = {pts.last().x(), m_posn.bottom()};
            } else if (to == QLatin1String("left")) {
                p1 = {m_posn.left(), pts.first().y()};
                p2 = {m_posn.left(), pts.last().y()};
            } else {
                p1 = {m_posn.right(), pts.first().y()};
                p2 = {m_posn.right(), pts.last().y()};
            }
            QPolygonF poly;
            poly << p1 << pts << p2;
            fillPolygon(fill, poly, false);
        }
        const SettingsGroup& line = group(m_w, QStringLiteral("PlotLine"));
        if (!settingBool(line, QStringLiteral("hide")))
            if (const auto pen = m_ctx.stroke(line, true))
                clippedPolyline(pts, *pen);
    }

    // Veusz plotLinesToPainter() with a clip grown by the pen width
    void lines(const Vec& x1, const Vec& y1, const Vec& x2, const Vec& y2) {
        if (m_errPen)
            plotLines(m_out, x1, y1, x2, y2, *m_errPen, m_clip);
    }

    void strokePath(const QPainterPath& p) {
        if (m_errPen && !p.isEmpty())
            m_out.strokePath(p, *m_errPen);
    }

    // Veusz _plotErrors() and ErrorBarDraw
    void plotErrors(Vec xplt, Vec yplt, const PlotData& xd, const PlotData& yd) {
        const QString style = settingString(m_s, QStringLiteral("errorStyle"), QStringLiteral("bar"));
        if (style == QLatin1String("none"))
            return;
        const int thin = std::max(1, int(settingNumber(m_s, QStringLiteral("errorthin"), 1)));
        std::optional<Vec> xmin, xmax, ymin, ymax;
        if (xd.hasErrors()) {
            const auto [lo, hi] = xd.pointRanges();
            xmin = toX(thinned(lo, thin));
            xmax = toX(thinned(hi, thin));
        }
        if (yd.hasErrors()) {
            const auto [lo, hi] = yd.pointRanges();
            ymin = toY(thinned(lo, thin));
            ymax = toY(thinned(hi, thin));
        }
        if (!xmin && !ymin)
            return;
        errorBars(style, xmin, xmax, ymin, ymax, thinned(xplt, thin), thinned(yplt, thin));
    }

    // Veusz ErrorBarDraw.plot(): error bars of `style` from the extents
    // given (in page coordinates)
    void errorBars(const QString& style, const std::optional<Vec>& xmin,
                   const std::optional<Vec>& xmax, const std::optional<Vec>& ymin,
                   const std::optional<Vec>& ymax, const Vec& xplt, const Vec& yplt) {
        const SettingsGroup& el = group(m_w, QStringLiteral("ErrorBarLine"));
        m_errPen = m_ctx.stroke(el);
        if (m_errPen)
            m_errPen->cap = Cap::Flat;
        const bool hideVert = settingBool(el, QStringLiteral("hideVert"));
        const bool hideHorz = settingBool(el, QStringLiteral("hideHorz"));
        const bool vert = ymin && !hideVert;
        const bool horz = xmin && !hideHorz;
        const double markersize = m_ctx.distance(m_s, QStringLiteral("markerSize"));
        const double size = markersize * settingNumber(el, QStringLiteral("endsize"), 1);
        const SettingsGroup& above = group(m_w, QStringLiteral("FillAbove"));
        const SettingsGroup& below = group(m_w, QStringLiteral("FillBelow"));
        const bool all = xmin && ymin;

        auto bar = [&] {
            if (vert)
                lines(xplt, *ymin, xplt, *ymax);
            if (horz)
                lines(*xmin, yplt, *xmax, yplt);
        };
        auto barHi = [&] {
            if (vert)
                lines(xplt, yplt, xplt, *ymax);
            if (horz)
                lines(xplt, yplt, *xmax, yplt);
        };
        auto barLo = [&] {
            if (vert)
                lines(xplt, yplt, xplt, *ymin);
            if (horz)
                lines(xplt, yplt, *xmin, yplt);
        };
        auto ends = [&](bool lo, bool hi) {
            if (vert) {
                const Vec a = offset(xplt, -size), b = offset(xplt, size);
                if (lo)
                    lines(a, *ymin, b, *ymin);
                if (hi)
                    lines(a, *ymax, b, *ymax);
            }
            if (horz) {
                const Vec a = offset(yplt, -size), b = offset(yplt, size);
                if (lo)
                    lines(*xmin, a, *xmin, b);
                if (hi)
                    lines(*xmax, a, *xmax, b);
            }
        };
        auto box = [&] {
            if (!all || !m_errPen)
                return;
            const double lw = m_errPen->width;
            const QRectF clip = m_clip.adjusted(-lw, -lw, lw, lw);
            const size_t n = std::min({xmin->size(), xmax->size(), ymin->size(), ymax->size()});
            for (size_t i = 0; i < n; ++i) {
                const QRectF r(QPointF((*xmin)[i], (*ymin)[i]), QPointF((*xmax)[i], (*ymax)[i]));
                if (clip.intersects(r)) {
                    QPainterPath p;
                    p.addRect(clip.intersected(r));
                    m_out.strokePath(p, *m_errPen);
                }
            }
        };
        auto boxFilled = [&] {
            if (!all)
                return;
            if (!settingBool(below, QStringLiteral("hideerror"))) {
                QPainterPath p;
                addPolygonsToPath(p, {&*xmin, &*ymin, &*xmin, &yplt, &*xmax, &yplt, &*xmax, &*ymin}, m_clip);
                m_ctx.fillPath(m_out, below, p, std::nullopt, true);
            }
            if (!settingBool(above, QStringLiteral("hideerror"))) {
                QPainterPath p;
                addPolygonsToPath(p, {&*xmin, &yplt, &*xmax, &yplt, &*xmax, &*ymax, &*xmin, &*ymax}, m_clip);
                m_ctx.fillPath(m_out, above, p, std::nullopt, true);
            }
        };
        auto diamond = [&] {
            if (!all)
                return;
            const double pw = m_errPen ? m_errPen->width * 2 : 0.8 * 2;
            const QRectF clip(QPointF(m_clip.left() - pw, m_clip.top() - pw),
                              QPointF(m_clip.right() + pw, m_clip.bottom() + pw));
            QPainterPath p;
            addPolygonsToPath(p, {&*xmin, &yplt, &xplt, &*ymax, &*xmax, &yplt, &xplt, &*ymin}, clip);
            strokePath(p);
        };
        auto diamondFilled = [&] {
            if (!all)
                return;
            if (!settingBool(below, QStringLiteral("hideerror"))) {
                QPainterPath p;
                addPolygonsToPath(p, {&*xmin, &yplt, &xplt, &*ymin, &*xmax, &yplt}, m_clip);
                m_ctx.fillPath(m_out, below, p, std::nullopt, true);
            }
            if (!settingBool(above, QStringLiteral("hideerror"))) {
                QPainterPath p;
                addPolygonsToPath(p, {&*xmin, &yplt, &xplt, &*ymax, &*xmax, &yplt}, m_clip);
                m_ctx.fillPath(m_out, above, p, std::nullopt, true);
            }
        };
        auto arc = [](QPainterPath& p, double cx, double cy, double rx, double ry, double start) {
            p.arcTo(QRectF(cx - rx, cy - ry, rx * 2, ry * 2), start, 90);
        };
        auto curve = [&] {
            if (!all)
                return;
            const size_t n = std::min({xplt.size(), yplt.size(), xmin->size(), ymin->size(),
                                       xmax->size(), ymax->size()});
            for (size_t i = 0; i < n; ++i) {
                const double xp = xplt[i], yp = yplt[i], xmn = (*xmin)[i], ymn = (*ymin)[i],
                             xmx = (*xmax)[i], ymx = (*ymax)[i];
                QPainterPath p;
                p.moveTo(xp + (xmx - xp), yp);
                arc(p, xp, yp, xmx - xp, yp - ymx, 0);
                arc(p, xp, yp, xp - xmn, yp - ymx, 90);
                arc(p, xp, yp, xp - xmn, ymn - yp, 180);
                arc(p, xp, yp, xmx - xp, ymn - yp, 270);
                strokePath(p);
            }
        };
        auto curveFilled = [&] {
            if (!all)
                return;
            const size_t n = std::min({xplt.size(), yplt.size(), xmin->size(), ymin->size(),
                                       xmax->size(), ymax->size()});
            for (size_t i = 0; i < n; ++i) {
                const double xp = xplt[i], yp = yplt[i], xmn = (*xmin)[i], ymn = (*ymin)[i],
                             xmx = (*xmax)[i], ymx = (*ymax)[i];
                if (!settingBool(above, QStringLiteral("hideerror"))) {
                    QPainterPath p;
                    p.moveTo(xp + (xmx - xp), yp);
                    arc(p, xp, yp, xmx - xp, yp - ymx, 0);
                    arc(p, xp, yp, xp - xmn, yp - ymx, 90);
                    m_ctx.fillPath(m_out, above, p, std::nullopt, true);
                }
                if (!settingBool(below, QStringLiteral("hideerror"))) {
                    QPainterPath p;
                    p.moveTo(xp + (xp - xmn), yp);
                    arc(p, xp, yp, xp - xmn, ymn - yp, 180);
                    arc(p, xp, yp, xmx - xp, ymn - yp, 270);
                    m_ctx.fillPath(m_out, below, p, std::nullopt, true);
                }
            }
        };
        auto filled = [&] {
            QPolygonF ptsabove, ptsbelow;
            bool shown = false;
            const bool lo = !style.endsWith(QLatin1String("hi"));
            const bool hi = !style.endsWith(QLatin1String("lo"));
            if (style.contains(QLatin1String("vert")) && vert) {
                shown = true;
                if (lo)
                    ptsbelow = polygonFrom({&xplt, &*ymin});
                if (hi)
                    ptsabove = polygonFrom({&xplt, &*ymax});
            } else if (style.contains(QLatin1String("horz")) && horz) {
                shown = true;
                if (lo)
                    ptsbelow = polygonFrom({&*xmin, &yplt});
                if (hi)
                    ptsabove = polygonFrom({&*xmax, &yplt});
            }
            if (style.contains(QLatin1String("fill")) && shown) {
                const Vec rx = reversed(xplt), ry = reversed(yplt);
                const QPolygonF back = polygonFrom({&rx, &ry});
                if (!settingBool(below, QStringLiteral("hideerror")) && !ptsbelow.isEmpty())
                    fillPolygon(below, ptsbelow + back, true);
                if (!settingBool(above, QStringLiteral("hideerror")) && !ptsabove.isEmpty())
                    fillPolygon(above, ptsabove + back, true);
            }
            if (m_errPen) {
                if (!ptsabove.isEmpty())
                    clippedPolyline(ptsabove, *m_errPen);
                if (!ptsbelow.isEmpty())
                    clippedPolyline(ptsbelow, *m_errPen);
            }
        };

        // Veusz ErrorBarDraw.error_functions
        const QString& s = style;
        if (s == QLatin1String("bar")) {
            bar();
        } else if (s == QLatin1String("bardiamond")) {
            bar();
            diamond();
        } else if (s == QLatin1String("barcurve")) {
            bar();
            curve();
        } else if (s == QLatin1String("barbox")) {
            bar();
            box();
        } else if (s == QLatin1String("barends")) {
            bar();
            ends(true, true);
        } else if (s == QLatin1String("box")) {
            box();
        } else if (s == QLatin1String("boxfill")) {
            boxFilled();
            box();
        } else if (s == QLatin1String("diamond")) {
            diamond();
        } else if (s == QLatin1String("diamondfill")) {
            diamond();
            diamondFilled();
        } else if (s == QLatin1String("curve")) {
            curve();
        } else if (s == QLatin1String("curvefill")) {
            curveFilled();
            curve();
        } else if (s == QLatin1String("linehorzbar") || s == QLatin1String("linevertbar")) {
            bar();
            filled();
        } else if (s == QLatin1String("barhi")) {
            barHi();
        } else if (s == QLatin1String("barlo")) {
            barLo();
        } else if (s == QLatin1String("barendshi")) {
            barHi();
            ends(false, true);
        } else if (s == QLatin1String("barendslo")) {
            barLo();
            ends(true, false);
        } else if (s.startsWith(QLatin1String("fill")) || s.startsWith(QLatin1String("line"))) {
            filled();
        }
    }

public:
    // Veusz PointPlotter.drawKeySymbol(): fills, error bars, line and
    // marker in the box (x, y, width, height), clipped to it
    QString drawKeySymbol(double x, double y, double width, double height) {
        bool unknown = false;
        const auto xv = plotData(m_ctx.document(), m_s.setting(QStringLiteral("xData")), unknown);
        const auto yv = plotData(m_ctx.document(), m_s.setting(QStringLiteral("yData")), unknown);
        if (unknown)
            return QStringLiteral("key (of xy data needing Python)");
        bool xerrs = xv && !xv->data.empty() && xv->hasErrors();
        bool yerrs = yv && !yv->data.empty() && yv->hasErrors();
        QString style = settingString(m_s, QStringLiteral("errorStyle"), QStringLiteral("bar"));
        if (style == QLatin1String("linehorz") || style == QLatin1String("fillhorz") ||
            style == QLatin1String("linehorzbar")) {
            style.replace(QLatin1String("horz"), QLatin1String("vert"));
            std::swap(xerrs, yerrs);
        }
        const double yp = y + height / 2;
        const Vec xpts{x - width, x + width / 2, x + 2 * width};
        const Vec ypts{yp, yp, yp};
        m_clip = QRectF(QPointF(x, y), QPointF(x + width, y + height));
        QPainterPath clip;
        clip.addRect(m_clip);
        m_out.beginClip(clip);

        const SettingsGroup& below = group(m_w, QStringLiteral("FillBelow"));
        if (!settingBool(below, QStringLiteral("hide"))) {
            QPainterPath p;
            p.addRect(QRectF(QPointF(x, yp), QPointF(x + width, yp + height * 0.45)));
            m_ctx.fillPath(m_out, below, p);
        }
        const SettingsGroup& above = group(m_w, QStringLiteral("FillAbove"));
        if (!settingBool(above, QStringLiteral("hide"))) {
            QPainterPath p;
            p.moveTo(x, yp);
            p.lineTo(x + width, yp);
            p.lineTo(x + width, yp - height * 0.45);
            p.lineTo(x, yp - height * 0.45);
            p.closeSubpath();
            m_ctx.fillPath(m_out, above, p);
        }

        // (Veusz draws every error style here, with or without errors)
        const double errorsize = height * 0.4;
        Vec xneg = xpts, xpos = xpts, yneg = ypts, ypos = ypts;
        if (xerrs) {
            xneg = {x - width, x + width / 2 - errorsize, x + 2 * width};
            xpos = {x - width, x + width / 2 + errorsize, x + 2 * width};
        }
        if (yerrs) {
            yneg = Vec(3, yp - errorsize);
            ypos = Vec(3, yp + errorsize);
        }
        if (style != QLatin1String("none"))
            errorBars(style, xneg, xpos, yneg, ypos, xpts, ypts);

        const SettingsGroup& line = group(m_w, QStringLiteral("PlotLine"));
        if (!settingBool(line, QStringLiteral("hide")))
            if (const auto pen = m_ctx.stroke(line, true)) {
                QPainterPath p;
                p.moveTo(x, yp);
                p.lineTo(x + width, yp);
                m_out.strokePath(p, *pen);
            }
        m_clip = QRectF(-32767, -32767, 65534, 65534);
        drawMarkers({x + width / 2}, {yp});
        m_out.endClip();
        return {};
    }

private:
    void drawMarkers(const Vec& x, const Vec& y, const Vec* cvals = nullptr,
                     const Vec* sizes = nullptr) {
        const SettingsGroup& ml = group(m_w, QStringLiteral("MarkerLine"));
        const SettingsGroup& mf = group(m_w, QStringLiteral("MarkerFill"));
        const bool lineHidden = settingBool(ml, QStringLiteral("hide"));
        const bool fillHidden = settingBool(mf, QStringLiteral("hide"));
        if (lineHidden && fillHidden)
            return;
        MarkerStyle style;
        style.name = settingString(m_s, QStringLiteral("marker"), QStringLiteral("circle"));
        style.size = m_ctx.distance(m_s, QStringLiteral("markerSize"));
        style.equalArea = settingBool(mf, QStringLiteral("newMarkerSizes"));
        if (!fillHidden) {
            // Veusz Brush.makeQBrush()
            QColor c = m_ctx.color(settingString(mf, QStringLiteral("color"), QStringLiteral("auto")));
            const double t = settingNumber(mf, QStringLiteral("transparency"));
            if (t > 0)
                c.setAlphaF((100 - t) / 100.0);
            style.fill = Fill{c};
        }
        if (!lineHidden)
            style.stroke = m_ctx.stroke(ml, true);
        const int thin = std::max(1, int(settingNumber(m_s, QStringLiteral("thinfactor"), 1)));
        // colour points individually
        std::vector<QColor> colors;
        const QString cmapname =
            settingString(mf, QStringLiteral("colorMap"), QStringLiteral("grey"));
        const bool colored = cvals && !fillHidden && cmapname != QLatin1String("none");
        if (colored) {
            const SettingsGroup& c = group(m_w, QStringLiteral("Color"));
            const QString scaling =
                settingString(c, QStringLiteral("scaling"), QStringLiteral("linear"));
            const double cmin = settingNumber(c, QStringLiteral("min"), 0);
            const double cmax = settingNumber(c, QStringLiteral("max"), 1);
            // Veusz applyColorMap(cmap, 'linear', vals, 0, 1, trans)
            const double trans = (1 - style.fill->color.alphaF()) * 100;
            const ColorMap cmap = transparentColorMap(
                colorMap(m_ctx.document(), cmapname,
                         settingBool(mf, QStringLiteral("colorMapInvert"))),
                trans);
            for (double v : thinned(*cvals, thin))
                colors.push_back(colorOfFraction(
                    applyScaling(applyScaling(v, scaling, cmin, cmax), QStringLiteral("linear"), 0, 1),
                    cmap));
        }
        const Vec scales = sizes ? thinned(*sizes, thin) : Vec();
        plotMarkers(m_out, thinned(x, thin), thinned(y, thin), style, m_clip,
                    sizes ? &scales : nullptr, settingBool(ml, QStringLiteral("scaleLine"), true),
                    colored ? &colors : nullptr);
    }

    const Context& m_ctx;
    DisplayList& m_out;
    const Widget& m_w;
    const SettingsGroup& m_s;
    Axis* m_xa;
    Axis* m_ya;
    QRectF m_posn;
    QRectF m_clip;
    std::optional<Stroke> m_errPen;
};

} // namespace

bool xyAxisLabels(const Context& ctx, const Widget& xy, bool horizontalAxis,
                  std::vector<std::pair<double, QString>>& out) {
    const SettingsGroup& s = xy.settings();
    const Setting* lst = s.setting(QStringLiteral("labels"));
    if (!lst || lst->value().toString().isEmpty())
        return true;
    const auto labels = datasetOrStrTexts(ctx, lst);
    if (!labels)
        return false;
    bool unknown = false;
    const Setting* xs = s.setting(QStringLiteral("xData"));
    const Setting* ys = s.setting(QStringLiteral("yData"));
    std::optional<PlotData> xv = plotData(ctx.document(), xs, unknown);
    std::optional<PlotData> yv = plotData(ctx.document(), ys, unknown);
    if (unknown)
        return false;
    auto indexes = [](size_t n) {
        PlotData d;
        for (size_t i = 0; i < n; ++i)
            d.data.push_back(double(i + 1));
        return d;
    };
    if (yv && !xv && settingEmpty(xs))
        xv = indexes(yv->data.size());
    else if (xv && !yv && settingEmpty(ys))
        yv = indexes(xv->data.size());
    if (!xv || !yv)
        return true;
    const Vec& p = horizontalAxis ? xv->data : yv->data;
    for (size_t i = 0; i < std::min(size_t(labels->size()), p.size()); ++i)
        out.emplace_back(p[i], (*labels)[qsizetype(i)]);
    return true;
}

QString drawXYKeySymbol(const Context& ctx, DisplayList& out, const Widget& xy, double x,
                        double y, double width, double height) {
    XYDrawer d(ctx, out, xy, nullptr, nullptr, QRectF(x, y, width, height));
    return d.drawKeySymbol(x, y, width, height);
}

QString drawXY(const Context& ctx, DisplayList& out, const Widget& xy, Axis& xaxis, Axis& yaxis,
               const QRectF& posn) {
    XYDrawer d(ctx, out, xy, &xaxis, &yaxis, posn);
    return d.draw();
}

} // namespace feusz::render
