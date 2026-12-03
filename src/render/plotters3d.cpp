// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/plotters3d.h"

#include "core/setting.h"
#include "core/widget.h"
#include "render/colormap.h"
#include "render/markers.h"
#include "render/plotters.h"
#include "render/style.h"
#include "render/threed/clipcontainer.h"

#include <cmath>
#include <optional>

namespace feusz::render::d3 {

namespace {

const QString kAxisSettings[3] = {QStringLiteral("xAxis"), QStringLiteral("yAxis"),
                                  QStringLiteral("zAxis")};

QString axisName(const Widget& p, int i) {
    static const QString defaults[3] = {QStringLiteral("x"), QStringLiteral("y"),
                                        QStringLiteral("z")};
    return settingString(p.settings(), kAxisSettings[i], defaults[i]);
}

// Veusz GenericPlotter3D.fetchAxes(): the x, y and z axes, or false if
// one is missing or points the wrong way
bool fetchAxes(const Widget& p, const AxisLookup& lookup, Axis3D* axes[3]) {
    static const QString dirs[3] = {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("z")};
    for (int i = 0; i < 3; ++i) {
        axes[i] = lookup(axisName(p, i));
        if (!axes[i] || axes[i]->direction() != dirs[i])
            return false;
    }
    return true;
}

// Veusz GenericPlotter3D.makeClipContainer()
ObjectContainer* makeClipContainer(Axis3D* const axes[3]) {
    return new ClipContainer(
        Vec3(axes[0]->lowerPosition(), axes[1]->lowerPosition(), axes[2]->lowerPosition()),
        Vec3(axes[0]->upperPosition(), axes[1]->upperPosition(), axes[2]->upperPosition()));
}

// Veusz Dataset1D.rangeVisit() with the updateRange() of Point3D.getRange()
void updateRange(const PlotData& d, bool log, std::array<double, 2>& range) {
    auto visit = [&](auto value) {
        double lo = INFINITY, hi = -INFINITY;
        for (size_t i = 0; i < d.data.size(); ++i) {
            const double v = value(i);
            if (!std::isfinite(v) || (log && !(v > 0)))
                continue;
            lo = std::min(lo, v);
            hi = std::max(hi, v);
        }
        if (lo <= hi) {
            range[0] = std::min(range[0], lo);
            range[1] = std::max(range[1], hi);
        }
    };
    auto err = [](const std::optional<Vec>& e, size_t i) { return i < e->size() ? (*e)[i] : NAN; };
    visit([&](size_t i) { return d.data[i]; });
    if (d.serr) {
        visit([&](size_t i) { return d.data[i] - err(d.serr, i); });
        visit([&](size_t i) { return d.data[i] + err(d.serr, i); });
    }
    if (d.nerr)
        visit([&](size_t i) { return d.data[i] + err(d.nerr, i); });
    if (d.perr)
        visit([&](size_t i) { return d.data[i] + err(d.perr, i); });
}

// Veusz applyColorMap(cmap, 'linear', applyScaling(vals, ...), 0, 1,
// transparency) as the colours of a 3D property
RGBVec colorMapRGBs(const Context& ctx, const SettingsGroup& colorGroup, const Vec& cvals,
                    const QString& cmapname, bool invert, double transparency) {
    const QString scaling =
        settingString(colorGroup, QStringLiteral("scaling"), QStringLiteral("linear"));
    const double cmin = settingNumber(colorGroup, QStringLiteral("min"), 0);
    const double cmax = settingNumber(colorGroup, QStringLiteral("max"), 1);
    const ColorMap cmap =
        transparentColorMap(colorMap(ctx.document(), cmapname, invert), transparency);
    RGBVec out;
    out.reserve(cvals.size());
    for (double v : cvals)
        out.push_back(colorOfFraction(applyScaling(applyScaling(v, scaling, cmin, cmax),
                                                   QStringLiteral("linear"), 0, 1),
                                      cmap)
                          .rgba());
    return out;
}

// ---------------------------------------------------------------------------
// Veusz Point3D

const QString kPointData[3] = {QStringLiteral("xData"), QStringLiteral("yData"),
                               QStringLiteral("zData")};

// Veusz Point3D.dataDrawPointsLine()
void pointsAndLine(DrawTarget& t, const Widget& p, ObjectContainer* cont,
                   const ValVector coord[3]) {
    const Context& ctx = t.ctx;
    const SettingsGroup& s = p.settings();
    bool unknown = false;
    const auto scalepts =
        plotData(ctx.document(), s.setting(QStringLiteral("scalePoints")), unknown);

    const SettingsGroup& markerLine = group(s, QStringLiteral("MarkerLine"));
    const SettingsGroup& markerFill = group(s, QStringLiteral("MarkerFill"));
    const auto shape =
        markerShape(settingString(s, QStringLiteral("marker"), QStringLiteral("circle")),
                    settingNumber(s, QStringLiteral("markerSize"), 10),
                    settingNumber(markerLine, QStringLiteral("width"), 1));
    const QPainterPath pointpath = shape ? shape->path : QPainterPath();
    const bool filled = shape && shape->fill;

    // convert color values to 0..1 quantity
    const SettingsGroup& colorGroup = group(s, QStringLiteral("Color"));
    const auto cvals =
        plotData(ctx.document(), colorGroup.setting(QStringLiteral("points")), unknown);

    LineProp* markerlineprop = nullptr;
    SurfaceProp* markerfillprop = nullptr;
    if (!settingBool(markerLine, QStringLiteral("hide")))
        markerlineprop = makeLineProp(ctx, markerLine);

    if (filled && !settingBool(markerFill, QStringLiteral("hide"))) {
        markerfillprop = makeSurfaceProp(ctx, markerFill);
        const QString cmapname = settingString(markerFill, QStringLiteral("colorMap"));
        if (cvals && cmapname != QLatin1String("none"))
            markerfillprop->rgbs =
                colorMapRGBs(ctx, colorGroup, cvals->data, cmapname,
                             settingBool(markerFill, QStringLiteral("colorMapInvert")),
                             settingNumber(markerFill, QStringLiteral("transparency")));
    }

    if (markerlineprop || markerfillprop) {
        auto* ptobj =
            new Points(coord[0], coord[1], coord[2], pointpath, markerlineprop, markerfillprop);
        if (scalepts && !scalepts->data.empty())
            ptobj->setSizes(scalepts->data);
        ptobj->scalepersp = settingBool(s, QStringLiteral("scalePersp"), true);
        ptobj->scaleline = settingBool(markerLine, QStringLiteral("scale"), true);
        cont->addObject(ptobj);
    }

    const SettingsGroup& plotLine = group(s, QStringLiteral("PlotLine"));
    if (!settingBool(plotLine, QStringLiteral("hide"))) {
        LineProp* lineprop = makeLineProp(ctx, plotLine);
        const QString cmapname = settingString(plotLine, QStringLiteral("colorMap"));
        if (cvals && cmapname != QLatin1String("none"))
            lineprop->rgbs = colorMapRGBs(ctx, colorGroup, cvals->data, cmapname,
                                          settingBool(plotLine, QStringLiteral("colorMapInvert")),
                                          settingNumber(plotLine, QStringLiteral("transparency")));
        auto* lineobj = new PolyLine(lineprop);
        lineobj->addPoints(coord[0], coord[1], coord[2]);
        cont->addObject(lineobj);
    }
}

// Veusz Point3D.dataDrawErrorBars()
void errorBars(DrawTarget& t, const Widget& p, ObjectContainer* cont, Axis3D* const axes[3],
               const ValVector coord[3], const PlotData* const datasets[3]) {
    const SettingsGroup& err = group(p, QStringLiteral("Error"));
    if (settingBool(err, QStringLiteral("hide")))
        return;
    // (held here too: the property is deleted with the last object using
    // it, or here if none does)
    const PropSmartPtr<const LineProp> prop(makeLineProp(t.ctx, err));

    for (int i = 0; i < 3; ++i) {
        const PlotData& ds = *datasets[i];
        if (!ds.hasErrors())
            continue;
        auto plus = [&](const Vec& e, double sign) {
            Vec out(ds.data.size());
            for (size_t k = 0; k < out.size(); ++k)
                out[k] = ds.data[k] + sign * (k < e.size() ? e[k] : NAN);
            return out;
        };
        std::optional<Vec> neg, pos;
        if (ds.nerr)
            neg = plus(*ds.nerr, 1);
        else if (ds.serr)
            neg = plus(*ds.serr, -1);
        if (ds.perr)
            pos = plus(*ds.perr, 1);
        else if (ds.serr)
            pos = plus(*ds.serr, 1);

        for (const auto& end : {neg, pos}) {
            if (!end)
                continue;
            ValVector coordend[3] = {coord[0], coord[1], coord[2]};
            coordend[i] = axes[i]->dataToLogicalCoords(*end);
            cont->addObject(new LineSegments(coord[0], coord[1], coord[2], coordend[0], coordend[1],
                                             coordend[2], prop.ptr()));
        }
    }
}

// Veusz Point3D.dataDrawToObject()
Object* point3D(DrawTarget& t, const Widget& p, Axis3D* const axes[3], QString& why) {
    const SettingsGroup& s = p.settings();
    bool unknown = false;
    std::optional<PlotData> data[3];
    for (int i = 0; i < 3; ++i)
        data[i] = plotData(t.ctx.document(), s.setting(kPointData[i]), unknown);
    if (unknown) {
        why = QStringLiteral("point3d (data computed by Python)");
        return nullptr;
    }
    for (const auto& d : data)
        if (!d || d->data.empty())
            return nullptr;

    ValVector coord[3];
    for (int i = 0; i < 3; ++i)
        coord[i] = axes[i]->dataToLogicalCoords(data[i]->data);

    ObjectContainer* clipcont = makeClipContainer(axes);
    pointsAndLine(t, p, clipcont, coord);
    const PlotData* datasets[3] = {&*data[0], &*data[1], &*data[2]};
    errorBars(t, p, clipcont, axes, coord, datasets);
    return clipcont;
}

} // namespace

bool isPlotter3D(const Widget& w) {
    const QString t = w.typeName();
    return t == QLatin1String("point3d") || t == QLatin1String("function3d") ||
           t == QLatin1String("surface3d") || t == QLatin1String("volume3d");
}

std::vector<std::pair<QString, QString>> affectedAxes3D(const Widget& p) {
    const QString t = p.typeName();
    if (t == QLatin1String("point3d") || t == QLatin1String("surface3d") ||
        t == QLatin1String("volume3d"))
        return {{axisName(p, 0), QStringLiteral("sx")},
                {axisName(p, 1), QStringLiteral("sy")},
                {axisName(p, 2), QStringLiteral("sz")}};
    // (function3d: depends on its mode; not drawn yet)
    return {{axisName(p, 0), QStringLiteral("sx")},
            {axisName(p, 1), QStringLiteral("sy")},
            {axisName(p, 2), QStringLiteral("sz")}};
}

std::vector<std::pair<QString, QString>> requiredAxes3D(const Widget&) {
    return {};
}

bool plotterRange3D(const Context& ctx, const Widget& p, Axis3D& axis, const QString& dep,
                    std::array<double, 2>& range, const AxisLookup&) {
    if (p.typeName() == QLatin1String("point3d")) {
        // Veusz Point3D.getRange()
        const int i = dep == QLatin1String("sx") ? 0 : dep == QLatin1String("sy") ? 1 : 2;
        bool unknown = false;
        const auto data = plotData(ctx.document(), p.settings().setting(kPointData[i]), unknown);
        if (data)
            updateRange(*data, axis.log(), range);
        return !unknown;
    }
    return false;
}

Object* plotterObject3D(DrawTarget& target, const Widget& p, const AxisLookup& lookup,
                        QString& why) {
    // Veusz GenericPlotter3D.drawToObject()
    if (settingBool(p.settings(), QStringLiteral("hide")))
        return nullptr;
    Axis3D* axes[3];
    if (!fetchAxes(p, lookup, axes))
        return nullptr;
    if (p.typeName() == QLatin1String("point3d"))
        return point3D(target, p, axes, why);
    why = p.typeName();
    return nullptr;
}

} // namespace feusz::render::d3
