// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/textlabel.h"

#include "render/axis.h"
#include "render/numberformat.h"
#include "render/plotters.h"
#include "render/style.h"
#include "render/text.h"

#include "core/dataset.h"
#include "core/document.h"
#include "core/setting.h"
#include "core/widget.h"

#include <QPainterPath>

#include <optional>

namespace feusz::render {

namespace {

const SettingsGroup& group(const Widget& w, const QString& name) {
    const SettingsGroup* g = w.settings().group(name);
    return g ? *g : w.settings();
}

int alignHorz(const QString& a) {
    return a == QLatin1String("centre") ? 0 : a == QLatin1String("right") ? 1 : -1;
}
int alignVert(const QString& a) {
    return a == QLatin1String("centre") ? 0 : a == QLatin1String("top") ? 1 : -1;
}

// Veusz DatasetOrStr.getData(): the values of a 1D dataset of that name
// as text, or the text itself. nullopt if Feusz cannot show them yet.
std::optional<QStringList> labelTexts(const Context& ctx, const Setting* st) {
    const QString val = st ? st->value().toString() : QString();
    const Document& doc = ctx.document();
    if (doc.dataset(val)) {
        const auto d = doc.evaluated(val);
        if (d && d->dimensions() == 1) {
            if (const auto* t = dynamic_cast<const DatasetText*>(d.get()))
                return t->data();
            if (d->dataType() != QLatin1String("numeric"))
                return std::nullopt; // dates
            const auto* d1 = dynamic_cast<const Dataset1D*>(d.get());
            if (!d1)
                return std::nullopt;
            QStringList out;
            for (double v : d1->data())
                out << formatNumber(v, QStringLiteral("%Vg"), ctx.decimalPoint());
            return out;
        }
    }
    return QStringList{val};
}

} // namespace

QString drawLabel(const Context& ctx, DisplayList& out, const Widget& w, const QRectF& posn,
                  Axis* xa, Axis* ya) {
    const SettingsGroup& s = w.settings();
    const SettingsGroup& text = group(w, QStringLiteral("Text"));
    if (settingBool(text, QStringLiteral("hide")))
        return {};
    const auto texts = labelTexts(ctx, s.setting(QStringLiteral("label")));
    if (!texts)
        return QStringLiteral("label (of dates)");
    for (const QString& t : *texts)
        if (t.contains(QLatin1String("%{{")))
            return QStringLiteral("label (with an expression)");

    // Veusz FreePlotter._getPlotterCoords()
    bool unknown = false;
    const auto xd = plotData(ctx.document(), s.setting(QStringLiteral("xPos")), unknown);
    const auto yd = plotData(ctx.document(), s.setting(QStringLiteral("yPos")), unknown);
    if (unknown)
        return QStringLiteral("label (position needs Python)");
    if (!xd || !yd)
        return {};
    std::vector<double> xp, yp;
    if (settingString(s, QStringLiteral("positioning"), QStringLiteral("relative")) ==
        QLatin1String("axes")) {
        if (!xa || !ya)
            return {};
        xa->updateLocation(posn);
        ya->updateLocation(posn);
        xp = xa->dataToPlotter(xd->data);
        yp = ya->dataToPlotter(yd->data);
    } else {
        for (double x : xd->data)
            xp.push_back(posn.left() + posn.width() * x);
        for (double y : yd->data)
            yp.push_back(posn.bottom() - posn.height() * y);
    }
    if (texts->isEmpty())
        return {};

    const bool clip = settingBool(s, QStringLiteral("clip"));
    if (clip) {
        QPainterPath c;
        c.addRect(posn);
        out.beginClip(c);
    }
    const SettingsGroup& border = group(w, QStringLiteral("Border"));
    const SettingsGroup& background = group(w, QStringLiteral("Background"));
    const bool borderOrFill =
        !settingBool(border, QStringLiteral("hide")) || !settingBool(background, QStringLiteral("hide"));
    const Font font = ctx.font(text);
    const QColor color = ctx.textColor(text);
    const double margin = ctx.distance(s, QStringLiteral("margin"));
    const int ah = alignHorz(settingString(s, QStringLiteral("alignHorz"), QStringLiteral("left")));
    const int av = alignVert(settingString(s, QStringLiteral("alignVert"), QStringLiteral("bottom")));
    const double angle = settingNumber(s, QStringLiteral("angle"), 0);
    const size_t n = std::min(xp.size(), yp.size());
    for (size_t i = 0; i < n; ++i) {
        double dx = 0, dy = 0;
        if (borderOrFill) {
            dx = -ah * margin;
            dy = av * margin;
        }
        TextRenderer r(ctx, font, color, xp[i] + dx, yp[i] + dy,
                       (*texts)[qsizetype(i % size_t(texts->size()))], ah, av, angle);
        if (borderOrFill) {
            const auto b = r.bounds();
            QPainterPath path;
            path.addRect(QRectF(QPointF(b[0] - margin, b[1] - margin),
                                QPointF(b[2] + margin, b[3] + margin)));
            ctx.fillPath(out, background, path, ctx.stroke(border));
        }
        r.render(out);
    }
    if (clip)
        out.endClip();
    return {};
}

} // namespace feusz::render
