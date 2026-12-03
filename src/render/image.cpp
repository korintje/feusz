// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/image.h"

#include "render/axis.h"
#include "render/colormap.h"
#include "render/data2d.h"
#include "render/style.h"

#include "core/dataset.h"
#include "core/document.h"
#include "core/setting.h"
#include "core/widget.h"

#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <limits>

namespace feusz::render {

namespace {

using Vec = std::vector<double>;
using Rows = std::vector<std::vector<double>>;

const SettingsGroup& group(const Widget& w, const QString& name) {
    const SettingsGroup* g = w.settings().group(name);
    return g ? *g : w.settings();
}

// Veusz Image.getDataValueRange()
std::pair<double, double> dataValueRange(const SettingsGroup& s, const Dataset2D* data) {
    auto extreme = [&](bool wantMin) {
        double out = std::nan("");
        for (const auto& row : data->rows())
            for (double v : row)
                if (!std::isnan(v) && (std::isnan(out) || (wantMin ? v < out : v > out)))
                    out = v;
        return out;
    };
    const bool haveData = data && data->rowCount() != 0;
    const std::optional<double> mn = floatOrAuto(s, QStringLiteral("min"));
    const double minval = mn ? *mn : haveData ? extreme(true) : 0.;
    const std::optional<double> mx = floatOrAuto(s, QStringLiteral("max"));
    const double maxval = mx ? *mx : haveData ? extreme(false) : minval + 1;
    return {minval, maxval};
}

// Veusz qtloops.plotImageAsRects() and plotNonlinearImageAsBoxes(): a
// box per pixel, in that pixel's colour
void drawBox(DisplayList& out, QRectF r, const QRectF& clip, const QColor& col) {
    r = r.normalized() & clip;
    if (!r.isValid())
        return;
    const int alpha = col.alpha();
    if (alpha == 0)
        return;
    QPainterPath path;
    path.addRect(r);
    if (alpha == 255) {
        // opaque, so outlined to avoid antialiasing gaps between boxes
        // (QPen width 0: 1 pixel)
        Stroke pen;
        pen.color = col;
        pen.width = 0.8;
        out.drawPath(path, Fill{col}, pen);
    } else {
        out.drawPath(path, Fill{col}, std::nullopt);
    }
}

} // namespace

QImage applyColorMap(const Context& ctx, const QString& cmapName, bool invert,
                     const QString& scaling, const Rows& rows, double minval, double maxval,
                     double transparency, const Rows* alpha) {
    ColorMap cmap = colorMap(ctx.document(), cmapName, invert);
    cmap = orderedColorMap(std::move(cmap), minval, maxval);
    cmap = transparentColorMap(std::move(cmap), transparency);
    const int yw = int(rows.size());
    const int xw = rows.empty() ? 0 : int(rows[0].size());
    QImage img(xw, yw, QImage::Format_ARGB32);
    // numpyToQImage(): numpy row 0 is the bottom line of the image
    for (int y = 0; y < yw; ++y) {
        auto* line = reinterpret_cast<QRgb*>(img.scanLine(yw - y - 1));
        for (int x = 0; x < xw; ++x)
            line[x] = colorOfFraction(applyScaling(rows[size_t(y)][size_t(x)], scaling, minval,
                                                   maxval),
                                      cmap)
                          .rgba();
    }
    if (alpha) {
        // applyImageTransparancy()
        const int axw = std::min(alpha->empty() ? 0 : int((*alpha)[0].size()), xw);
        const int ayw = std::min(int(alpha->size()), yw);
        for (int y = 0; y < ayw; ++y) {
            auto* line = reinterpret_cast<QRgb*>(img.scanLine(ayw - y - 1));
            for (int x = 0; x < axw; ++x) {
                const double v = std::clamp((*alpha)[size_t(y)][size_t(x)], 0., 1.);
                const QRgb c = line[x];
                line[x] = qRgba(qRed(c), qGreen(c), qBlue(c), int(qAlpha(c) * v));
            }
        }
    }
    return img;
}

bool imageRange(const Document& doc, const Widget& image, const QString& dep,
                std::array<double, 2>& range) {
    bool unknown = false;
    const auto d = data2D(doc, image.settings().setting(QStringLiteral("data")), unknown);
    if (!d)
        return !unknown;
    const auto [lo, hi] = dep == QLatin1String("sx") ? edgeRange(d->xAxis(), d->columnCount())
                                                     : edgeRange(d->yAxis(), d->rowCount());
    if (dep == QLatin1String("sx") || dep == QLatin1String("sy")) {
        range[0] = std::min(range[0], lo);
        range[1] = std::max(range[1], hi);
    }
    return true;
}

std::optional<ColorbarParameters> colorbarParameters(const Context& ctx, const Widget& plotter,
                                                     QString& why) {
    const SettingsGroup& s = plotter.settings();
    ColorbarParameters p;
    if (plotter.typeName() == QLatin1String("image")) {
        bool unknown = false;
        const auto d = data2D(ctx.document(), s.setting(QStringLiteral("data")), unknown);
        if (unknown) {
            why = QStringLiteral("colorbar (image data need Python)");
            return std::nullopt;
        }
        std::tie(p.min, p.max) = dataValueRange(s, d.get());
        p.scaling = settingString(s, QStringLiteral("colorScaling"), QStringLiteral("linear"));
        p.colorMap = settingString(s, QStringLiteral("colorMap"), QStringLiteral("grey"));
        p.transparency = settingNumber(s, QStringLiteral("transparency"), 0);
        p.invert = settingBool(s, QStringLiteral("colorInvert"));
        return p;
    }
    if (plotter.typeName() == QLatin1String("xy")) {
        const SettingsGroup& c = group(plotter, QStringLiteral("Color"));
        const SettingsGroup& mf = group(plotter, QStringLiteral("MarkerFill"));
        p.min = settingNumber(c, QStringLiteral("min"), 0);
        p.max = settingNumber(c, QStringLiteral("max"), 1);
        p.scaling = settingString(c, QStringLiteral("scaling"), QStringLiteral("linear"));
        p.colorMap = settingString(mf, QStringLiteral("colorMap"), QStringLiteral("grey"));
        p.invert = settingBool(mf, QStringLiteral("colorMapInvert"));
        return p;
    }
    why = QStringLiteral("colorbar (of %1)").arg(plotter.typeName());
    return std::nullopt;
}

QString drawImage(const Context& ctx, DisplayList& out, const Widget& image, Axis& xa, Axis& ya,
                  const QRectF& posn) {
    const SettingsGroup& s = image.settings();
    const Document& doc = ctx.document();
    bool unknown = false;
    const auto data = data2D(doc, s.setting(QStringLiteral("data")), unknown);
    const auto trans = data2D(doc, s.setting(QStringLiteral("transparencyData")), unknown);
    if (unknown)
        return QStringLiteral("image (data need Python)");
    if (!data)
        return {};

    // Veusz clipAxesBounds()
    xa.updateLocation(posn);
    ya.updateLocation(posn);
    const QRectF clip(QPointF(std::min(xa.parr1(), xa.parr2()), std::min(ya.parr1(), ya.parr2())),
                      QPointF(std::max(xa.parr1(), xa.parr2()), std::max(ya.parr1(), ya.parr2())));

    const auto [rx0, rx1] = edgeRange(data->xAxis(), data->columnCount());
    const auto [ry0, ry1] = edgeRange(data->yAxis(), data->rowCount());
    Vec pltx = xa.dataToPlotter({rx0, rx1});
    Vec plty = ya.dataToPlotter({ry0, ry1});
    if (std::abs(pltx[0] - pltx[1]) < 1e-2 || std::abs(plty[0] - plty[1]) < 1e-2)
        return {};

    const auto [minval, maxval] = dataValueRange(s, data.get());
    QImage img = applyColorMap(
        ctx, settingString(s, QStringLiteral("colorMap"), QStringLiteral("grey")),
        settingBool(s, QStringLiteral("colorInvert")),
        settingString(s, QStringLiteral("colorScaling"), QStringLiteral("linear")), data->rows(),
        minval, maxval, settingNumber(s, QStringLiteral("transparency"), 0),
        trans ? &trans->rows() : nullptr);
    const QString drawmode = settingString(s, QStringLiteral("drawMode"), QStringLiteral("default"));

    QPainterPath clipPath;
    clipPath.addRect(clip);

    const bool linearAxes = xa.isLinear() && ya.isLinear();
    if (!isLinearImage(*data) ||
        (!linearAxes && settingString(s, QStringLiteral("mapping"), QStringLiteral("pixels")) ==
                            QLatin1String("pixels"))) {
        // Veusz drawNonlinearImage()
        if (drawmode != QLatin1String("default") && drawmode != QLatin1String("rectangles"))
            return QStringLiteral("image (resampled non-linear)");
        const Vec xe = pixelEdges(data->xAxis(), data->columnCount(),
                                  [&](const Vec& v) { return xa.dataToPlotter(v); });
        const Vec ye = pixelEdges(data->yAxis(), data->rowCount(),
                                  [&](const Vec& v) { return ya.dataToPlotter(v); });
        const int w = img.width(), h = img.height();
        if (int(xe.size()) != w + 1 || int(ye.size()) != h + 1)
            return {}; // (Veusz raises an error)
        out.beginClip(clipPath);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const size_t i = size_t(x), j = size_t(y);
                drawBox(out, QRectF(QPointF(xe[i], ye[j]), QPointF(xe[i + 1], ye[j + 1])), clip,
                        img.pixelColor(x, h - 1 - y));
            }
        out.endClip();
        return {};
    }

    // Veusz cropLinearImageToBox(): pixels outside the bounds left out
    // (Veusz' test, comparing the bottom with the top and the reverse)
    if (pltx[0] < posn.left() || pltx[1] > posn.right() || plty[0] < posn.top() ||
        plty[1] > posn.bottom()) {
        const double x1 = posn.left(), y1 = posn.top(), x2 = posn.right(), y2 = posn.bottom();
        const double pltx1 = pltx[0], pltx2 = pltx[1];
        const double plty2 = plty[0], plty1 = plty[1];
        const int imw = img.width(), imh = img.height();
        const double pixw = (pltx2 - pltx1) / imw;
        const double pixh = (plty2 - plty1) / imh;
        int cut[4] = {0, 0, imw - 1, imh - 1};
        if (pltx1 < x1) {
            const int d = int((x1 - pltx1) / pixw);
            cut[0] += d;
            pltx[0] += d * pixw;
        }
        if (pltx2 > x2) {
            const int d = std::max(0, int((pltx2 - x2) / pixw) - 1);
            cut[2] -= d;
            pltx[1] -= d * pixw;
        }
        if (plty1 < y1) {
            const int d = int((y1 - plty1) / pixh);
            cut[1] += d;
            plty[1] += d * pixh;
        }
        if (plty2 > y2) {
            const int d = std::max(0, int((plty2 - y2) / pixh) - 1);
            cut[3] -= d;
            plty[0] -= d * pixh;
        }
        img = img.copy(cut[0], cut[1], cut[2] - cut[0] + 1, cut[3] - cut[1] + 1);
    }

    // the image from (pltx[0], plty[1]) to (pltx[1], plty[0]), mirrored
    // if an axis is reversed
    const double xw = pltx[1] - pltx[0];
    const double yw = plty[0] - plty[1];
    const QRectF target(std::min(pltx[0], pltx[1]), std::min(plty[0], plty[1]), std::abs(xw),
                        std::abs(yw));
    out.beginClip(clipPath);
    if (drawmode == QLatin1String("rectangles") ||
        (drawmode == QLatin1String("default") && (img.width() < 30 || img.height() < 30))) {
        // low resolution images as boxes
        const int w = img.width(), h = img.height();
        const double dx = xw / w, dy = yw / h;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                drawBox(out, QRectF(pltx[0] + x * dx, plty[1] + y * dy, dx, dy), clip,
                        img.pixelColor(x, y));
    } else {
        if (xw < 0 || yw < 0) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
            img = img.flipped((xw < 0 ? Qt::Horizontal : Qt::Orientations()) |
                              (yw < 0 ? Qt::Vertical : Qt::Orientations()));
#else
            img = img.mirrored(xw < 0, yw < 0);
#endif
        }
        if (drawmode == QLatin1String("resample-pixels") ||
            drawmode == QLatin1String("resample-smooth"))
            img = img.scaled(int(xw), int(yw), Qt::IgnoreAspectRatio,
                             drawmode == QLatin1String("resample-smooth")
                                 ? Qt::SmoothTransformation
                                 : Qt::FastTransformation);
        out.drawImage(img, target, false);
    }
    out.endClip();
    return {};
}

} // namespace feusz::render
