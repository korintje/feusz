// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/plotters.h"

#include "render/style.h"

#include "core/dataset.h"
#include "core/document.h"
#include "core/expression.h"
#include "core/setting.h"
#include "core/widget.h"

#include <cmath>

namespace feusz::render {

bool isPlotter(const Widget& w) {
    static const QStringList plotters = {
        QStringLiteral("bar"),       QStringLiteral("boxplot"),    QStringLiteral("contour"),
        QStringLiteral("covariance"), QStringLiteral("fit"),       QStringLiteral("function"),
        QStringLiteral("function3d"), QStringLiteral("histo"),     QStringLiteral("image"),
        QStringLiteral("point3d"),   QStringLiteral("surface3d"),  QStringLiteral("vectorfield"),
        QStringLiteral("volume3d"),  QStringLiteral("xy")};
    return plotters.contains(w.typeName());
}

bool isAxisWidget(const Widget& w) {
    const QString t = w.typeName();
    return t == QLatin1String("axis") || t == QLatin1String("axis-broken") ||
           t == QLatin1String("axis-function");
}

const Widget* lookupAxis(const Widget& plotter, const QString& name) {
    for (const Widget* w = plotter.parent(); w; w = w->parent())
        for (const auto& c : w->children())
            if (c->name() == name && isAxisWidget(*c))
                return c.get();
    return nullptr;
}

QStringList plotterAxes(const Widget& plotter) {
    QStringList out;
    for (const char* n : {"xAxis", "yAxis"}) {
        const QString name = QLatin1String(n);
        if (plotter.settings().setting(name))
            out << settingString(plotter.settings(), name);
    }
    return out;
}

std::vector<std::pair<QString, QString>> affectedAxes(const Widget& p) {
    const SettingsGroup& s = p.settings();
    const QString x = settingString(s, QStringLiteral("xAxis"), QStringLiteral("x"));
    const QString y = settingString(s, QStringLiteral("yAxis"), QStringLiteral("y"));
    const QString t = p.typeName();
    if (t == QLatin1String("function")) {
        if (settingString(s, QStringLiteral("variable"), QStringLiteral("x")) == QLatin1String("x"))
            return {{y, QStringLiteral("both")}};
        return {{x, QStringLiteral("both")}};
    }
    if (t == QLatin1String("histo")) {
        if (settingString(s, QStringLiteral("direction"), QStringLiteral("vertical")) ==
            QLatin1String("vertical"))
            return {{x, QStringLiteral("bins")}, {y, QStringLiteral("cts")}};
        return {{x, QStringLiteral("cts")}, {y, QStringLiteral("bins")}};
    }
    if (t == QLatin1String("covariance") || t.endsWith(QLatin1String("3d")))
        return {}; // drawn in their own coordinates
    return {{x, QStringLiteral("sx")}, {y, QStringLiteral("sy")}};
}

namespace {

struct Values {
    Column data;
    std::optional<Column> serr, nerr, perr;
};

// Veusz DatasetExtended.getData() for 1D numbers. `unknown` is set if
// an expression could not be evaluated (no Python in this build).
std::optional<Values> datasetExtended(const Document& doc, const Setting* st, bool& unknown) {
    if (!st)
        return std::nullopt;
    const QVariant v = st->value();
    if (v.typeId() == QMetaType::QString) {
        const QString expr = v.toString();
        if (expr.isEmpty())
            return std::nullopt;
        if (!expressionEvaluator() &&
            std::dynamic_pointer_cast<const DerivedDataset>(doc.dataset(expr))) {
            unknown = true; // computed by Python
            return std::nullopt;
        }
        QStringList log;
        if (const auto d1 = evaluateDataset1D(doc, expr, log))
            return Values{d1->data(), d1->serr(), d1->nerr(), d1->perr()};
        // without Python, expressions, the datasets computed from them
        // and those of statements not run (plugins) are unknown
        if (!expressionEvaluator() && (!isIdentifier(expr) || doc.dataset(expr) ||
                                       !doc.preservedStatements().isEmpty()))
            unknown = true;
        return std::nullopt;
    }
    Values out;
    for (const QVariant& x : v.toList())
        out.data.push_back(x.toDouble());
    return out;
}

bool settingEmpty(const Setting* st) {
    if (!st)
        return true;
    const QVariant v = st->value();
    return v.typeId() == QMetaType::QString ? v.toString().isEmpty() : v.toList().isEmpty();
}

// Veusz Dataset1D.updateRangeAuto()
void updateRangeAuto(const Values& d, std::array<double, 2>& range, bool noneg) {
    const size_t n = d.data.size();
    Column pos = d.data, neg = d.data;
    for (size_t i = 0; i < n; ++i) {
        if (d.serr && i < d.serr->size()) {
            pos[i] += (*d.serr)[i];
            neg[i] -= (*d.serr)[i];
        }
        if (d.perr && i < d.perr->size())
            pos[i] += (*d.perr)[i];
        if (d.nerr && i < d.nerr->size())
            neg[i] += (*d.nerr)[i];
    }
    for (const Column* col : std::initializer_list<const Column*>{&d.data, &pos, &neg}) {
        double lo = INFINITY, hi = -INFINITY;
        bool any = false;
        for (double x : *col) {
            if (noneg && !(x > 0))
                continue;
            any = true; // numpy nanmin ignores NaN
            if (!std::isnan(x)) {
                lo = std::min(lo, x);
                hi = std::max(hi, x);
            }
        }
        if (any && lo <= hi) {
            range[0] = std::min(range[0], lo);
            range[1] = std::max(range[1], hi);
        }
    }
}

} // namespace

bool plotterRange(const Document& doc, const Widget& p, const QString& dep, bool logAxis,
                  std::array<double, 2>& range) {
    const QString t = p.typeName();
    if (t == QLatin1String("xy")) {
        // Veusz PointPlotter.getRange()
        const QString own = dep == QLatin1String("sx") ? QStringLiteral("xData") : QStringLiteral("yData");
        const QString other = dep == QLatin1String("sx") ? QStringLiteral("yData") : QStringLiteral("xData");
        const Setting* st = p.settings().setting(own);
        bool unknown = false;
        const auto data = datasetExtended(doc, st, unknown);
        if (data && !data->data.empty()) {
            updateRangeAuto(*data, range, logAxis);
        } else if (settingEmpty(st)) {
            // no data: the other coordinate is plotted against its index
            const auto o = datasetExtended(doc, p.settings().setting(other), unknown);
            if (o && !o->data.empty()) {
                range[0] = std::min(range[0], 1.0);
                range[1] = std::max(range[1], double(o->data.size()));
            }
        }
        return !unknown;
    }
    return false;
}

} // namespace feusz::render
