// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/axis.h"

#include "render/axisticks.h"
#include "render/numberformat.h"
#include "render/style.h"
#include "render/text.h"

#include "core/setting.h"
#include "core/widget.h"

#include <QRegularExpression>

#include <cmath>
#include <deque>

namespace feusz::render {

namespace {

const SettingsGroup& group(const Widget& w, const QString& name) {
    const SettingsGroup* g = w.settings().group(name);
    if (!g)
        return w.settings(); // never: the spec defines the groups
    return *g;
}

std::vector<double> floatList(const SettingsGroup& s, const QString& name) {
    std::vector<double> out;
    if (const Setting* st = s.setting(name))
        for (const QVariant& v : sequenceItems(st->value()))
            out.push_back(v.toDouble());
    return out;
}

// Veusz AutoRange.autoRangeToFracs()
std::optional<std::pair<double, double>> autoRangeFracs(const QString& rng) {
    static const QRegularExpression plusminus(QStringLiteral(R"(^\s*([+-][0-9]+(?:\.[0-9]+)?)\s*%\s*$)"));
    static const QRegularExpression percrange(
        QStringLiteral(R"(^\s*(-?[0-9]+(?:\.[0-9]+)?)\s*-\s*([0-9]+(?:\.[0-9]+)?)\s*%\s*$)"));
    static const QRegularExpression lower(QStringLiteral(R"(^\s*<\s*([0-9]+(?:\.[0-9]+)?)\s*%\s*$)"));
    static const QRegularExpression upper(QStringLiteral(R"(^\s*>\s*([0-9]+(?:\.[0-9]+)?)\s*%\s*$)"));
    if (auto m = plusminus.match(rng); m.hasMatch()) {
        const double v = m.captured(1).toDouble() * 0.01;
        return std::pair{v, v};
    }
    if (auto m = percrange.match(rng); m.hasMatch())
        return std::pair{-m.captured(1).toDouble() * 0.01, -(1 - m.captured(2).toDouble() * 0.01)};
    if (auto m = lower.match(rng); m.hasMatch())
        return std::pair{0.0, -(1 - m.captured(1).toDouble() * 0.01)};
    if (auto m = upper.match(rng); m.hasMatch())
        return std::pair{-(m.captured(1).toDouble() * 0.01), 0.0};
    return std::nullopt;
}

} // namespace

Axis::Axis(const Context& ctx, const Widget& widget) : m_ctx(ctx), m_w(widget) {
    const SettingsGroup& s = widget.settings();
    m_horizontal = settingString(s, QStringLiteral("direction"), QStringLiteral("horizontal")) ==
                   QLatin1String("horizontal");
    m_labelMode = settingString(s, QStringLiteral("mode")) == QLatin1String("labels");
    m_dateMode = settingString(s, QStringLiteral("mode")) == QLatin1String("datetime");
    m_log = settingBool(s, QStringLiteral("log"));
    const auto mn = floatOrAuto(s, QStringLiteral("min"));
    const auto mx = floatOrAuto(s, QStringLiteral("max"));
    m_minAuto = !mn;
    m_maxAuto = !mx;
    m_min = mn.value_or(0);
    m_max = mx.value_or(1);
    setAutoRange(std::nullopt);
}

bool Axis::hidden() const { return settingBool(m_w.settings(), QStringLiteral("hide")); }

QString Axis::unsupported() const {
    const SettingsGroup& s = m_w.settings();
    if (m_w.typeName() != QLatin1String("axis") && m_w.typeName() != QLatin1String("colorbar"))
        return m_w.typeName();
    const QString mode = settingString(s, QStringLiteral("mode"), QStringLiteral("numeric"));
    if (mode != QLatin1String("numeric") && mode != QLatin1String("labels") &&
        mode != QLatin1String("datetime"))
        return QStringLiteral("axis (%1 mode)").arg(mode);
    if (m_dateMode && m_log)
        return QStringLiteral("axis (log dates)");
    if (m_dateMode && !m_dateTicksOk)
        return QStringLiteral("axis (dates out of range)");
    if (!settingString(s, QStringLiteral("match")).isEmpty())
        return QStringLiteral("axis (matched)");
    return {};
}

void Axis::setAutoRange(std::optional<std::array<double, 2>> range) {
    if (range) {
        const double scale = settingNumber(m_w.settings(), QStringLiteral("datascale"), 1);
        m_autorange = {(*range)[0] * scale, (*range)[1] * scale};
        if (m_log)
            m_autorange[0] = std::max(1e-99, m_autorange[0]);
    } else {
        m_autorange = m_log ? std::array<double, 2>{1e-2, 1.0} : std::array<double, 2>{0.0, 1.0};
    }
    m_computed = false;
}

void Axis::computePlottedRange() {
    if (m_computed)
        return;
    m_computed = true;
    const SettingsGroup& s = m_w.settings();
    m_range = {m_minAuto ? m_autorange[0] : m_min, m_maxAuto ? m_autorange[1] : m_max};

    if (std::abs(m_range[0] - m_range[1]) < (std::abs(m_range[0]) + std::abs(m_range[1])) * 1e-12)
        m_range[1] = m_range[0] + std::max(1.0, m_range[0] * 0.1);

    const bool invert = m_range[0] > m_range[1];
    if (invert)
        std::swap(m_range[0], m_range[1]);

    if (m_log) {
        m_range[0] = std::max(m_range[0], 1e-99);
        m_range[1] = std::max(m_range[1], 1e-99);
        if (m_range[0] == m_range[1])
            m_range[1] = m_range[0] * 2;
    }

    // Veusz AutoRange.adjustPlottedRange()
    const QString rng = settingString(s, QStringLiteral("autoRange"), QStringLiteral("next-tick"));
    if (rng != QLatin1String("exact") && rng != QLatin1String("next-tick")) {
        const auto fracs = autoRangeFracs(rng).value_or(std::pair{0.0, 0.0});
        const auto orig = m_range;
        if (m_log) {
            const double logrng = std::abs(std::log(m_range[1]) - std::log(m_range[0]));
            if (m_minAuto)
                m_range[0] /= std::exp(logrng * fracs.first);
            if (m_maxAuto)
                m_range[1] *= std::exp(logrng * fracs.second);
        } else {
            const double r = m_range[1] - m_range[0];
            if (m_minAuto)
                m_range[0] -= r * fracs.first;
            if (m_maxAuto)
                m_range[1] += r * fracs.second;
        }
        if (m_range[1] <= m_range[0])
            m_range = orig;
    }

    computeTicks();
    if (invert)
        std::swap(m_range[0], m_range[1]);
}

void Axis::computeTicks() {
    const SettingsGroup& s = m_w.settings();
    const SettingsGroup& major = group(m_w, QStringLiteral("MajorTicks"));
    const SettingsGroup& minor = group(m_w, QStringLiteral("MinorTicks"));
    const bool nexttick =
        settingString(s, QStringLiteral("autoRange"), QStringLiteral("next-tick")) == QLatin1String("next-tick");
    if (m_dateMode) {
        DateTicks t;
        t.minval = m_range[0];
        t.maxval = m_range[1];
        t.numticks = int(settingNumber(major, QStringLiteral("number"), 6));
        t.numminorticks = int(settingNumber(minor, QStringLiteral("number"), 20));
        t.extendmin = nexttick && m_minAuto;
        t.extendmax = nexttick && m_maxAuto;
        m_dateTicksOk = t.compute();
        if (m_dateTicksOk) {
            m_range = {t.minval, t.maxval};
            m_major = t.tickvals;
            m_minor = t.minorticks;
            m_autoformat = t.autoformat;
        }
    } else {
    AxisTicks t;
    t.minval = m_range[0];
    t.maxval = m_range[1];
    t.numticks = int(settingNumber(major, QStringLiteral("number"), 6));
    t.numminorticks = int(settingNumber(minor, QStringLiteral("number"), 20));
    t.extendmin = nexttick && m_minAuto;
    t.extendmax = nexttick && m_maxAuto;
    t.logaxis = m_log;
    t.compute();
    m_range = {t.minval, t.maxval};
    m_major = t.tickvals;
    m_minor = t.minorticks;
    m_autoformat = t.autoformat;
    }

    auto manual = [&](const SettingsGroup& g, std::vector<double>& out) {
        const std::vector<double> list = floatList(g, QStringLiteral("manualTicks"));
        if (list.empty())
            return;
        out.clear();
        for (double v : list)
            if (v >= m_range[0] && v <= m_range[1])
                out.push_back(v);
    };
    manual(major, m_major);
    manual(minor, m_minor);
}

void Axis::updateLocation(const QRectF& b, std::optional<double> otherPosition) {
    const SettingsGroup& s = m_w.settings();
    const double p1 = settingNumber(s, QStringLiteral("lowerPosition"), 0);
    const double p2 = settingNumber(s, QStringLiteral("upperPosition"), 1);
    const double other = otherPosition.value_or(settingNumber(s, QStringLiteral("otherPosition"), 0));
    const double x1 = b.left(), y1 = b.top(), x2 = b.right(), y2 = b.bottom();
    const double dx = x2 - x1, dy = y2 - y1;
    if (m_horizontal) {
        m_parr1 = x1 + dx * p1;
        m_parr2 = x1 + dx * p2;
        m_perp = y2 - dy * other;
        m_perp1 = y1;
        m_perp2 = y2;
    } else {
        m_parr1 = y2 - dy * p1;
        m_parr2 = y2 - dy * p2;
        m_perp = x1 + dx * other;
        m_perp1 = x1;
        m_perp2 = x2;
    }
    const bool reflect = settingBool(s, QStringLiteral("reflect"));
    m_reflected = other > 0.5 ? !reflect : reflect;
}

double Axis::toPlotter(double v) const {
    double frac;
    if (m_log) {
        const double l1 = std::log(m_range[0]), l2 = std::log(m_range[1]);
        frac = (std::log(std::clamp(v, 1e-99, 1e99)) - l1) / (l2 - l1);
    } else {
        frac = (v - m_range[0]) / (m_range[1] - m_range[0]);
    }
    return m_parr1 + frac * (m_parr2 - m_parr1);
}

std::vector<double> Axis::plotterToData(const std::vector<double>& coords) const {
    const double datascale = settingNumber(m_w.settings(), QStringLiteral("datascale"), 1);
    const double scale = datascale == 0 ? 0 : 1 / datascale;
    std::vector<double> out;
    out.reserve(coords.size());
    for (double c : coords) {
        const double frac = (c - m_parr1) / (m_parr2 - m_parr1);
        const double v = m_log ? m_range[0] * std::pow(m_range[1] / m_range[0], frac)
                               : m_range[0] + frac * (m_range[1] - m_range[0]);
        out.push_back(scale * v);
    }
    return out;
}

std::vector<double> Axis::dataToPlotter(const std::vector<double>& values) const {
    const double scale = settingNumber(m_w.settings(), QStringLiteral("datascale"), 1);
    std::vector<double> out;
    out.reserve(values.size());
    for (double v : values)
        out.push_back(toPlotter(v * scale));
    return out;
}

void Axis::lines(DisplayList& out, const std::vector<double>& a1, const std::vector<double>& b1,
                 const std::vector<double>& a2, const std::vector<double>& b2,
                 const Stroke& stroke) {
    QPainterPath p;
    for (size_t i = 0; i < a1.size(); ++i) {
        if (!std::isfinite(a1[i]) || !std::isfinite(b1[i]) || !std::isfinite(a2[i]) ||
            !std::isfinite(b2[i]))
            continue;
        if (m_horizontal) {
            p.moveTo(a1[i], b1[i]);
            p.lineTo(a2[i], b2[i]);
        } else {
            p.moveTo(b1[i], a1[i]);
            p.lineTo(b2[i], a2[i]);
        }
    }
    out.strokePath(p, stroke);
}

void Axis::drawLine(DisplayList& out) {
    std::optional<Stroke> pen = m_ctx.stroke(group(m_w, QStringLiteral("Line")), true);
    if (!pen)
        return;
    pen->cap = Cap::Flat;
    lines(out, {m_parr1}, {m_perp}, {m_parr2}, {m_perp}, *pen);
}

void Axis::drawTicks(DisplayList& out, const QString& name, const std::vector<double>& coords,
                     bool major) {
    const SettingsGroup& g = group(m_w, name);
    double delta = m_ctx.distance(g, QStringLiteral("length"));
    if (!m_horizontal)
        delta = -delta;
    if (m_reflected)
        delta = -delta;
    const bool outer = settingBool(m_w.settings(), QStringLiteral("outerticks"));
    if (outer)
        delta = -delta;
    if (std::optional<Stroke> pen = m_ctx.stroke(g, true)) {
        pen->cap = Cap::Flat;
        const std::vector<double> y(coords.size(), m_perp), y2(coords.size(), m_perp - delta);
        lines(out, coords, y, coords, y2, *pen);
    }
    if (major && outer && !m_reflected)
        m_deltaAxis += std::abs(delta);
}

void Axis::drawGrid(DisplayList& out, const QRectF& bounds, bool onTop) {
    const SettingsGroup& major = group(m_w, QStringLiteral("GridLines"));
    const SettingsGroup& minor = group(m_w, QStringLiteral("MinorGridLines"));
    const bool majorHide = settingBool(major, QStringLiteral("hide"), true);
    const bool minorHide = settingBool(minor, QStringLiteral("hide"), true);
    if (hidden() || (majorHide && minorHide) || settingBool(major, QStringLiteral("onTop")) != onTop)
        return;
    updateLocation(bounds);
    computePlottedRange();
    QPainterPath clip;
    clip.addRect(bounds);
    out.beginClip(clip);
    auto gridLines = [&](const SettingsGroup& g, const std::vector<double>& vals) {
        std::vector<double> coords;
        // leave out lines on the graph's border, if it has one
        const Widget* parent = m_w.parent();
        const bool border = parent && parent->typeName() == QLatin1String("graph") &&
                            !settingBool(parent->settings(), QStringLiteral("Border/hide"));
        for (double v : vals) {
            const double c = toPlotter(v);
            if (border) {
                const double lo = m_horizontal ? bounds.left() : bounds.top();
                const double hi = m_horizontal ? bounds.right() : bounds.bottom();
                if (std::abs(c - lo) <= 1e-3 || std::abs(c - hi) <= 1e-3)
                    continue;
            }
            coords.push_back(c);
        }
        if (std::optional<Stroke> pen = m_ctx.stroke(g, true)) {
            lines(out, coords, std::vector<double>(coords.size(), m_perp1), coords,
                  std::vector<double>(coords.size(), m_perp2), *pen);
        }
    };
    if (!minorHide)
        gridLines(minor, m_minor);
    if (!majorHide)
        gridLines(major, m_major);
    out.endClip();
}

bool Axis::suppressText(const QRectF& parent, const std::optional<QRectF>& outer) const {
    if (!outer)
        return false;
    const double height = m_ctx.metrics().height(m_ctx.font(group(m_w, QStringLiteral("Label"))));
    const double other = settingNumber(m_w.settings(), QStringLiteral("otherPosition"), 0);
    if (!m_horizontal)
        return (other < 0.01 && std::abs(parent.left() - outer->left()) < height) ||
               (other > 0.99 && std::abs(parent.right() - outer->right()) < height);
    return (other < 0.01 && std::abs(parent.bottom() - outer->bottom()) < height) ||
           (other > 0.99 && std::abs(parent.top() - outer->top()) < height);
}

void Axis::draw(DisplayList& out, const QRectF& bounds, const std::optional<QRectF>& outer) {
    updateLocation(bounds);
    if (hidden())
        return;
    computePlottedRange();
    const SettingsGroup& s = m_w.settings();
    std::vector<double> coords, minorCoords;
    for (double v : m_major)
        coords.push_back(toPlotter(v));
    for (double v : m_minor)
        minorCoords.push_back(toPlotter(v));

    double sign = 1;
    if (!m_horizontal)
        sign = -sign;
    if (m_reflected)
        sign = -sign;

    if (!settingBool(s, QStringLiteral("Line/hide")))
        drawLine(out);
    if (!settingBool(s, QStringLiteral("MinorTicks/hide")))
        drawTicks(out, QStringLiteral("MinorTicks"), minorCoords, false);
    m_deltaAxis = 0;
    if (!settingBool(s, QStringLiteral("MajorTicks/hide")))
        drawTicks(out, QStringLiteral("MajorTicks"), coords, true);

    std::deque<TextRenderer> texts; // the label first
    const bool suppress = suppressText(bounds, outer);

    // Veusz _drawTickLabels()
    const SettingsGroup& tl = group(m_w, QStringLiteral("TickLabels"));
    if (!settingBool(tl, QStringLiteral("hide")) && !suppress) {
        const Font font = m_ctx.font(tl);
        const QColor color = m_ctx.textColor(tl);
        const TextMetrics& m = m_ctx.metrics();
        const double spacing = m.leading(font) + m.descent(font);
        int angle = settingString(tl, QStringLiteral("rotate"), QStringLiteral("0")).toInt();
        if (!m_reflected && angle != 0)
            angle = 360 - angle;
        int ax = m_horizontal ? 0 : 1, ay = m_horizontal ? 1 : 0;
        if (m_reflected) {
            ax = -ax;
            ay = -ay;
        }
        const double scale = settingNumber(tl, QStringLiteral("scale"), 1);
        m_deltaAxis += m_ctx.distance(tl, QStringLiteral("offset"));
        QString format = settingString(tl, QStringLiteral("format"), QStringLiteral("Auto"));
        if (format.toLower() == QLatin1String("auto"))
            format = m_autoformat;
        const double perpposn = m_perp + sign * (m_deltaAxis + spacing);
        double maxdim = 0;
        std::vector<std::pair<double, QString>> ticklabels;
        if (m_labelMode) {
            for (const auto& [coord, text] : m_labels)
                if (std::isfinite(coord) && m_range[0] <= coord && coord <= m_range[1])
                    ticklabels.emplace_back(toPlotter(coord), text);
        } else {
            for (size_t i = 0; i < coords.size(); ++i)
                ticklabels.emplace_back(
                    coords[i], formatNumber(m_major[i] * scale, format, m_ctx.decimalPoint()));
        }
        for (const auto& [parlposn, text] : ticklabels) {
            const double x = m_horizontal ? parlposn : perpposn;
            const double y = m_horizontal ? perpposn : parlposn;
            TextRenderer r(m_ctx, font, color, x, y, text, ax, ay, angle);
            if (outer) {
                if (!m_horizontal)
                    r.ensureInBox(-32767, 32767, outer->top(), outer->bottom(), true);
                else
                    r.ensureInBox(outer->left(), outer->right(), -32767, 32767, true);
            }
            const auto b = r.bounds();
            maxdim = std::max(maxdim, m_horizontal ? b[3] - b[1] : b[2] - b[0]);
            texts.push_back(std::move(r));
        }
        m_deltaAxis += 2 * spacing + maxdim;
    }

    // Veusz _drawAxisLabel()
    const SettingsGroup& lab = group(m_w, QStringLiteral("Label"));
    const QString label = settingString(s, QStringLiteral("label"));
    if (!settingBool(lab, QStringLiteral("hide")) && !suppress) {
        const Font font = m_ctx.font(lab);
        const TextMetrics& m = m_ctx.metrics();
        const double spacing = m.leading(font) + m.descent(font);
        m_deltaAxis += m_ctx.distance(lab, QStringLiteral("offset"));
        if (!label.isEmpty()) {
            const QString position = settingString(lab, QStringLiteral("position"), QStringLiteral("centre"));
            const int align1 = 1;
            const int align2 = position == QLatin1String("at-minimum")   ? -1
                               : position == QLatin1String("at-maximum") ? 1
                                                                         : 0;
            int ax = m_horizontal ? align2 : align1;
            int ay = m_horizontal ? align1 : align2;
            if (m_reflected) {
                if (m_horizontal)
                    ay = -ay;
                else
                    ax = -ax;
            }
            int angle = settingString(lab, QStringLiteral("rotate"), QStringLiteral("0")).toInt();
            if (m_horizontal) {
                if (!m_reflected)
                    angle = 360 - angle;
            } else {
                angle += 270;
                if (m_reflected)
                    angle = 360 - angle;
            }
            angle = ((angle % 360) + 360) % 360;
            double x = position == QLatin1String("centre")       ? 0.5 * (m_parr1 + m_parr2)
                       : position == QLatin1String("at-minimum") ? m_parr1
                                                                 : m_parr2;
            double y = m_perp + sign * (m_deltaAxis + spacing);
            if (!m_horizontal)
                std::swap(x, y);
            const double other = settingNumber(s, QStringLiteral("otherPosition"), 0);
            if (outer && settingBool(lab, QStringLiteral("atEdge"))) {
                if (std::abs(other) < 1e-4 && !m_reflected) {
                    if (m_horizontal) {
                        y = outer->bottom();
                        ay = -ay;
                    } else {
                        x = outer->left();
                        ax = -ax;
                    }
                } else if (std::abs(other - 1.0) < 1e-4 && m_reflected) {
                    if (m_horizontal) {
                        y = outer->top();
                        ay = -ay;
                    } else {
                        x = outer->right();
                        ax = -ax;
                    }
                }
            }
            TextRenderer r(m_ctx, font, m_ctx.textColor(lab), x, y, label, ax, ay, angle, true);
            if (outer)
                r.ensureInBox(outer->left(), outer->right(), outer->top(), outer->bottom());
            texts.push_front(std::move(r));
        }
    }

    // Veusz _drawTextWithoutOverlap()
    OverlapTester overlaps;
    for (TextRenderer& r : texts) {
        const RotatedRect rect = r.tightBounds();
        if (!overlaps.willOverlap(rect)) {
            r.render(out);
            overlaps.add(rect);
        }
    }
}

void Axis::drawAutoMirror(DisplayList& out, const QRectF& bounds, const std::vector<Axis*>& all) {
    const SettingsGroup& s = m_w.settings();
    int count = 0;
    for (const Axis* a : all)
        if (a->m_horizontal == m_horizontal && !a->hidden())
            ++count;
    if (count > 1 || !settingBool(s, QStringLiteral("autoMirror"), true) || hidden())
        return;
    updateLocation(bounds);
    computePlottedRange();
    std::vector<double> coords, minorCoords;
    for (double v : m_major)
        coords.push_back(toPlotter(v));
    for (double v : m_minor)
        minorCoords.push_back(toPlotter(v));
    const double other = settingNumber(s, QStringLiteral("otherPosition"), 0);
    updateLocation(bounds, other < 0.5 ? 1.0 : 0.0);
    if (!settingBool(s, QStringLiteral("Line/hide")))
        drawLine(out);
    if (!settingBool(s, QStringLiteral("MinorTicks/hide")))
        drawTicks(out, QStringLiteral("MinorTicks"), minorCoords, false);
    if (!settingBool(s, QStringLiteral("MajorTicks/hide")))
        drawTicks(out, QStringLiteral("MajorTicks"), coords, true);
}

} // namespace feusz::render
