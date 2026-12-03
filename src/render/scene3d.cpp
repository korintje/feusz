// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/scene3d.h"

#include "render/axis.h"
#include "render/axisticks.h"
#include "render/numberformat.h"
#include "render/recorder.h"
#include "render/style.h"
#include "render/text.h"
#include "render/threed/camera.h"
#include "render/threed/objects.h"
#include "render/threed/scene.h"

#include "core/setting.h"
#include "core/widget.h"

#include <QPainter>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <numbers>
#include <optional>

namespace feusz::render {

namespace {

using namespace feusz::threed;
using std::numbers::pi;
using Vec = std::vector<double>;

// Veusz' self test (and its exports) draw on a 90 dpi device: one device
// pixel is 0.8 pt
constexpr double kDevicePixel = 72.0 / 90.0;

const SettingsGroup& group(const SettingsGroup& s, const QString& name) {
    const SettingsGroup* g = s.group(name);
    return g ? *g : s; // (never: the spec defines the groups)
}

const SettingsGroup& group(const Widget& w, const QString& name) {
    return group(w.settings(), name);
}

// Veusz Line3D.makeLineProp()
LineProp* makeLineProp(const Context& ctx, const SettingsGroup& line) {
    if (settingBool(line, QStringLiteral("hide")))
        return nullptr;
    const double width = settingNumber(line, QStringLiteral("width"), 1);
    const QString style = settingString(line, QStringLiteral("style"), QStringLiteral("solid"));
    Qt::PenStyle penStyle = Qt::SolidLine;
    std::vector<double> dash;
    if (width == 0) {
        penStyle = Qt::NoPen;
    } else if (style != QLatin1String("solid")) {
        // (a custom dash with Qt's pattern draws as the Qt style does)
        dash = dashPattern(style);
        penStyle = dash.empty() ? Qt::SolidLine : Qt::CustomDashLine;
    }
    const QColor col = ctx.color(settingString(line, QStringLiteral("color")));
    auto* prop = new LineProp(col.redF(), col.greenF(), col.blueF(),
                              settingNumber(line, QStringLiteral("transparency")) * 0.01,
                              settingNumber(line, QStringLiteral("reflectivity")) * 0.01, width,
                              false, penStyle);
    if (!dash.empty())
        prop->setDashPattern(dash);
    return prop;
}

// Veusz Surface3D.makeSurfaceProp()
SurfaceProp* makeSurfaceProp(const Context& ctx, const SettingsGroup& surface) {
    if (settingBool(surface, QStringLiteral("hide")))
        return nullptr;
    const QColor col = ctx.color(settingString(surface, QStringLiteral("color")));
    return new SurfaceProp(col.redF(), col.greenF(), col.blueF(),
                           settingNumber(surface, QStringLiteral("reflectivity"), 50) * 0.01,
                           settingNumber(surface, QStringLiteral("transparency")) * 0.01);
}

// Veusz helpers.qtloops.RotatedRectangle.rotateAboutOrigin()
void rotateAboutOrigin(RotatedRect& r, double dtheta) {
    const double c = std::cos(dtheta);
    const double s = std::sin(dtheta);
    const double tcx = r.cx;
    const double tcy = r.cy;
    r.cx = c * tcx - s * tcy;
    r.cy = c * tcy + s * tcx;
    r.angle += dtheta;
}

// What the scene draws on, shared by objects that draw themselves (text)
struct DrawTarget {
    const Context& ctx;
    DisplayList& out;
    OverlapTester textrects; // Veusz painter.textrects
};

// Veusz axis3d._AxisLabels: tick labels and the axis label, drawn when
// the scene draws them
class AxisLabels3D : public AxisLabels {
public:
    AxisLabels3D(DrawTarget& target, const Vec3& box1, const Vec3& box2, const ValVector& tickfracs,
                 QStringList ticklabels, const SettingsGroup& ticklabelsprop, QString axislabel,
                 double axislabelposn, const SettingsGroup& axislabelprop)
        : AxisLabels(box1, box2, tickfracs, axislabelposn), m_target(target),
          m_ticklabels(std::move(ticklabels)), m_tickprop(ticklabelsprop),
          m_axislabel(std::move(axislabel)), m_axislabelposn(axislabelposn),
          m_labelprop(axislabelprop) {}

    // Veusz _AxisLabels.drawLabel()
    void drawLabel(QPainter* painter, int index, QPointF pt, QPointF ax1, QPointF ax2,
                   double axangle) override {
        painter->translate(pt.x(), pt.y());

        // angle of axis inclination
        double angle = std::atan2(ax2.y() - ax1.y(), ax2.x() - ax1.x()) * (180 / pi);

        // vector to axis from graph centre
        const double cvecy = std::sin(axangle * pi / 180);
        const double cvecx = std::cos(axangle * pi / 180);

        // character upright vector
        const double avecy = std::sin((angle - 90) * pi / 180);
        const double avecx = std::cos((angle - 90) * pi / 180);
        const double dot = cvecx * avecx + cvecy * avecy;

        // flip depending on relative direction of label and graph centre
        if (dot < 0) {
            angle = angle + 180;
            if (angle > 180)
                angle = angle - 360;
        }

        // flip if upside down
        int valign;
        if (angle < -90 || angle > 90) {
            angle = angle + 180;
            valign = 1;
        } else {
            valign = -1;
        }

        painter->rotate(angle);

        if (index >= 0)
            drawTickLabel(painter, pt.x(), pt.y(), angle, index, valign);
        else
            drawAxisLabel(painter, valign);
    }

private:
    // the text, drawn at the painter's origin as Veusz draws it
    void render(QPainter* painter, TextRenderer& r) {
        DisplayList local(m_target.out.pageSize());
        r.render(local);
        appendTransformed(m_target.out, local, painter->worldTransform());
    }

    // Veusz _AxisLabels.drawTickLabel()
    void drawTickLabel(QPainter* painter, double x, double y, double angle, int index,
                       int valign) {
        const Context& ctx = m_target.ctx;
        TextRenderer renderer(ctx, ctx.font(m_tickprop), ctx.textColor(m_tickprop), 0, 0,
                              m_ticklabels.value(index), 0, valign, 0, true);

        // get text bounds
        RotatedRect rect = renderer.tightBounds();
        rotateAboutOrigin(rect, angle * pi / 180);
        rect.cx += x;
        rect.cy += y;

        // draw text if it doesn't overlap with existing text
        if (!m_target.textrects.willOverlap(rect)) {
            render(painter, renderer);
            m_target.textrects.add(rect);
        }
    }

    // Veusz _AxisLabels.drawAxisLabel()
    void drawAxisLabel(QPainter* painter, int valign) {
        const Context& ctx = m_target.ctx;

        // y increment from labels closer to axis
        double deltay = 0;
        if (!m_ticklabels.isEmpty())
            deltay = valign * ctx.metrics().lineSpacing(ctx.font(m_tickprop));

        // change alignment depending on label position
        int halign = 0;
        if (m_axislabelposn == 0.)
            halign = -1;
        else if (m_axislabelposn == 1.)
            halign = 1;

        TextRenderer renderer(ctx, ctx.font(m_labelprop), ctx.textColor(m_labelprop), 0, deltay,
                              m_axislabel, halign, valign, 0, true);
        render(painter, renderer);
    }

    DrawTarget& m_target;
    QStringList m_ticklabels;
    const SettingsGroup& m_tickprop;
    QString m_axislabel;
    double m_axislabelposn;
    const SettingsGroup& m_labelprop;
};

// Veusz Axis3D: plotted range, ticks and the objects drawing the axis
class Axis3D {
public:
    Axis3D(const Context& ctx, const Widget& w) : m_ctx(ctx), m_w(w) {
        const SettingsGroup& s = w.settings();
        m_log = settingBool(s, QStringLiteral("log"));
        m_minAuto = !floatOrAuto(s, QStringLiteral("min"));
        m_maxAuto = !floatOrAuto(s, QStringLiteral("max"));
        setAutoRange(std::nullopt);
    }

    const Widget& widget() const { return m_w; }
    QString direction() const {
        return settingString(m_w.settings(), QStringLiteral("direction"), QStringLiteral("x"));
    }
    double lowerPosition() const {
        return settingNumber(m_w.settings(), QStringLiteral("lowerPosition"), 0);
    }
    double upperPosition() const {
        return settingNumber(m_w.settings(), QStringLiteral("upperPosition"), 1);
    }
    bool usesAutoRange() const { return m_minAuto || m_maxAuto; }

    // Veusz Axis3D.setAutoRange()
    void setAutoRange(std::optional<std::array<double, 2>> autorange) {
        if (autorange) {
            const double scale = settingNumber(m_w.settings(), QStringLiteral("datascale"), 1);
            m_autorange = {(*autorange)[0] * scale, (*autorange)[1] * scale};
            if (m_log)
                m_autorange[0] = std::max(1e-99, m_autorange[0]);
        } else {
            m_autorange = m_log ? std::array<double, 2>{1e-2, 1.} : std::array<double, 2>{0., 1.};
        }
    }

    // Veusz Axis3D.computePlottedRange()
    void computePlottedRange() {
        if (m_computed)
            return;
        m_computed = true;
        const SettingsGroup& s = m_w.settings();
        m_range = {m_minAuto ? m_autorange[0] : *floatOrAuto(s, QStringLiteral("min")),
                   m_maxAuto ? m_autorange[1] : *floatOrAuto(s, QStringLiteral("max"))};

        // tweak range to make sure things don't blow up further down the line
        if (std::abs(m_range[0] - m_range[1]) <
            (std::abs(m_range[0]) + std::abs(m_range[1])) * 1e-8)
            m_range[1] = m_range[0] + std::max(1., m_range[0] * 0.1);

        // handle axis values round the wrong way
        const bool invertaxis = m_range[0] > m_range[1];
        if (invertaxis)
            std::swap(m_range[0], m_range[1]);

        // make sure log axes don't blow up
        if (m_log) {
            m_range[0] = std::max(m_range[0], 1e-99);
            m_range[1] = std::max(m_range[1], 1e-99);
            if (m_range[0] == m_range[1])
                m_range[1] = m_range[0] * 2;
        }

        // Veusz AutoRange.adjustPlottedRange()
        const QString rng =
            settingString(s, QStringLiteral("autoRange"), QStringLiteral("next-tick"));
        if (const auto fracs = autoRangeFracs(rng)) {
            const auto orig = m_range;
            if (m_log) {
                const double logrng = std::abs(std::log(m_range[1]) - std::log(m_range[0]));
                if (m_minAuto)
                    m_range[0] /= std::exp(logrng * fracs->first);
                if (m_maxAuto)
                    m_range[1] *= std::exp(logrng * fracs->second);
            } else {
                const double r = m_range[1] - m_range[0];
                if (m_minAuto)
                    m_range[0] -= r * fracs->first;
                if (m_maxAuto)
                    m_range[1] += r * fracs->second;
            }
            if (m_range[1] <= m_range[0])
                m_range = orig;
        }

        computeTicks();

        // invert bounds if axis was inverted
        if (invertaxis)
            std::swap(m_range[0], m_range[1]);
    }

    // What Feusz cannot draw (empty if it can)
    QString unsupported() {
        computePlottedRange();
        return m_ticksOk ? QString() : QStringLiteral("axis3d (dates out of range)");
    }

    // Veusz Axis3D.dataToLogicalCoords()
    Vec dataToLogicalCoords(const Vec& vals, bool scaling = true) {
        computePlottedRange();
        const double datascale = settingNumber(m_w.settings(), QStringLiteral("datascale"), 1);
        const double lower = lowerPosition();
        const double upper = upperPosition();
        Vec out(vals.size());
        for (size_t i = 0; i < vals.size(); ++i) {
            const double v = scaling ? vals[i] * datascale : vals[i];
            double frac;
            if (m_log) {
                const double log1 = std::log(m_range[0]);
                const double log2 = std::log(m_range[1]);
                frac = (std::log(std::clamp(v, 1e-99, 1e99)) - log1) / (log2 - log1);
            } else {
                frac = (v - m_range[0]) / (m_range[1] - m_range[0]);
            }
            out[i] = lower + frac * (upper - lower);
        }
        return out;
    }

    // Veusz Axis3D.drawToObject()
    Object* drawToObject(DrawTarget& target) {
        computePlottedRange();
        const SettingsGroup& s = m_w.settings();
        const QString dirn = direction();

        auto* cont = new ObjectContainer();
        const auto linecoords = addAxisLine(cont, dirn);
        addAxisTicks(target, cont, dirn, linecoords, group(s, QStringLiteral("MajorTicks")),
                     &group(s, QStringLiteral("TickLabels")), m_major);
        addAxisTicks(target, cont, dirn, linecoords, group(s, QStringLiteral("MinorTicks")),
                     nullptr, m_minor);
        addGridLines(cont, dirn, group(s, QStringLiteral("GridLines")), m_major);
        addGridLines(cont, dirn, group(s, QStringLiteral("MinorGridLines")), m_minor);
        return cont;
    }

private:
    using Point = std::array<double, 3>;

    // Veusz Axis3D.computeTicks()
    void computeTicks() {
        const SettingsGroup& s = m_w.settings();
        const SettingsGroup& major = group(s, QStringLiteral("MajorTicks"));
        const SettingsGroup& minor = group(s, QStringLiteral("MinorTicks"));
        const bool nexttick =
            settingString(s, QStringLiteral("autoRange"), QStringLiteral("next-tick")) ==
            QLatin1String("next-tick");
        const QString mode = settingString(s, QStringLiteral("mode"), QStringLiteral("numeric"));
        if (mode == QLatin1String("datetime")) {
            DateTicks t;
            t.minval = m_range[0];
            t.maxval = m_range[1];
            t.numticks = int(settingNumber(major, QStringLiteral("number"), 6));
            t.numminorticks = int(settingNumber(minor, QStringLiteral("number"), 20));
            t.extendmin = nexttick && m_minAuto;
            t.extendmax = nexttick && m_maxAuto;
            m_ticksOk = t.compute();
            m_range = {t.minval, t.maxval};
            m_major = t.tickvals;
            m_minor = t.minorticks;
            m_autoformat = t.autoformat;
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

        // override values if requested
        const Vec manual = floatList(major, QStringLiteral("manualTicks"));
        if (!manual.empty()) {
            m_major.clear();
            for (double v : manual)
                if (v >= m_range[0] && v <= m_range[1])
                    m_major.push_back(v);
        }
    }

    // Veusz Axis3D.getAutoMirrorCombs()
    std::vector<std::pair<double, double>> autoMirrorCombs() const {
        const SettingsGroup& s = m_w.settings();
        const double op1 = settingNumber(s, QStringLiteral("otherPosition1"), 0);
        const double op2 = settingNumber(s, QStringLiteral("otherPosition2"), 0);
        if (!settingBool(s, QStringLiteral("autoMirror"), true))
            return {{op1, op2}};
        const Vec op1list = (op1 == 0 || op1 == 1) ? Vec{1, 0} : Vec{op1};
        const Vec op2list = (op2 == 0 || op2 == 1) ? Vec{1, 0} : Vec{op2};
        std::vector<std::pair<double, double>> out;
        for (double a : op1list) // (itertools.product)
            for (double b : op2list)
                out.emplace_back(a, b);
        return out;
    }

    // a point on the axis line: `along` the axis, at others in the other
    // directions
    static Point place(const QString& dirn, double along, double o1, double o2) {
        if (dirn == QLatin1String("x"))
            return {along, o1, o2};
        if (dirn == QLatin1String("y"))
            return {o1, along, o2};
        return {o1, o2, along};
    }

    static void append(ValVector& v, const Point& p) { v.insert(v.end(), p.begin(), p.end()); }

    // Veusz Axis3D.addAxisLine()
    std::vector<std::pair<Point, Point>> addAxisLine(ObjectContainer* cont, const QString& dirn) {
        const double lower = lowerPosition();
        const double upper = upperPosition();
        std::vector<std::pair<Point, Point>> out;
        ValVector startpts, endpts;
        for (const auto& [op1, op2] : autoMirrorCombs()) {
            out.emplace_back(place(dirn, lower, op1, op2), place(dirn, upper, op1, op2));
            append(startpts, out.back().first);
            append(endpts, out.back().second);
        }
        const SettingsGroup& line = group(m_w, QStringLiteral("Line"));
        if (!settingBool(line, QStringLiteral("hide")))
            cont->addObject(new LineSegments(startpts, endpts, makeLineProp(m_ctx, line)));
        return out;
    }

    // Veusz Axis3D.addLabels()
    void addLabels(DrawTarget& target, ObjectContainer* cont,
                   const std::vector<std::pair<Point, Point>>& linecoords,
                   const SettingsGroup& ticklabelsprop, const Vec& tickfracs, const Vec& tickvals) {
        if (settingBool(ticklabelsprop, QStringLiteral("hide")))
            return;
        // make strings for labels
        QString fmt = settingString(ticklabelsprop, QStringLiteral("format"), QStringLiteral("Auto"));
        if (fmt.compare(QLatin1String("auto"), Qt::CaseInsensitive) == 0)
            fmt = m_autoformat;
        const double scale = settingNumber(ticklabelsprop, QStringLiteral("scale"), 1);
        QStringList ticklabels;
        for (double v : tickvals)
            ticklabels << formatNumber(v * scale, fmt, m_ctx.decimalPoint());

        // disable drawing of label
        const SettingsGroup& axislabelprop = group(m_w, QStringLiteral("Label"));
        QString axislabel = settingString(m_w.settings(), QStringLiteral("label"));
        double axislabelposn = -1;
        if (settingBool(axislabelprop, QStringLiteral("hide"))) {
            axislabel.clear();
        } else {
            const QString pos =
                settingString(axislabelprop, QStringLiteral("position"), QStringLiteral("centre"));
            axislabelposn = pos == QLatin1String("at-minimum")   ? 0
                            : pos == QLatin1String("at-maximum") ? 1
                                                                 : 0.5;
        }

        // this is to get the z ordering of the ends of axes correct
        // where two axes join together
        ValVector tf = tickfracs;
        for (double& f : tf) {
            if (f == 0.)
                f = 0.00001;
            else if (f == 1.)
                f = 0.99999;
        }
        auto* atl = new AxisLabels3D(target, Vec3(0, 0, 0), Vec3(1, 1, 1), tf, ticklabels,
                                     ticklabelsprop, axislabel, axislabelposn, axislabelprop);
        for (const auto& [start, end] : linecoords)
            atl->addAxisChoice(Vec3(start[0], start[1], start[2]), Vec3(end[0], end[1], end[2]));
        cont->addObject(atl);
    }

    // Veusz Axis3D.addAxisTicks()
    void addAxisTicks(DrawTarget& target, ObjectContainer* cont, const QString& dirn,
                      const std::vector<std::pair<Point, Point>>& linecoords,
                      const SettingsGroup& tickprops, const SettingsGroup* ticklabelsprop,
                      const Vec& tickvals) {
        const double ticklen = settingNumber(tickprops, QStringLiteral("length"), 20) * 1e-3;
        const Vec tfracs = dataToLogicalCoords(tickvals, false);

        // (N.ravel(N.column_stack(...)) of each set, concatenated)
        ValVector startpts, endpts;
        for (const auto& [op1, op2] : autoMirrorCombs()) {
            const double op1b = op1 + ticklen * (op1 < 0.5 ? 1 : -1);
            const double op2b = op2 + ticklen * (op2 < 0.5 ? 1 : -1);
            for (double f : tfracs) {
                append(startpts, place(dirn, f, op1, op2));
                append(endpts, place(dirn, f, op1b, op2));
            }
            for (double f : tfracs) {
                append(startpts, place(dirn, f, op1, op2));
                append(endpts, place(dirn, f, op1, op2b));
            }
        }

        // add labels for ticks and axis label
        if (ticklabelsprop)
            addLabels(target, cont, linecoords, *ticklabelsprop, tfracs, tickvals);

        // add ticks themselves
        if (!settingBool(tickprops, QStringLiteral("hide")))
            cont->addObject(new LineSegments(startpts, endpts, makeLineProp(m_ctx, tickprops)));
    }

    // Veusz Axis3D.addGridLines()
    void addGridLines(ObjectContainer* cont, const QString& dirn, const SettingsGroup& gridprops,
                      const Vec& tickvals) {
        if (settingBool(gridprops, QStringLiteral("hide")))
            return;
        const Vec tfracs = dataToLogicalCoords(tickvals, false);

        // positions of grid lines for an x axis (other coordinates), and
        // the norm of each face, so only the back of the cube is drawn
        static const double pts1[4][2] = {{0, 0}, {0, 0}, {1, 1}, {1, 1}};
        static const double pts2[4][2] = {{0, 1}, {1, 0}, {0, 1}, {1, 0}};
        static const double norms[4][3] = {{0, 1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}};

        // swap coordinates for other axes: (a, b, c) -> (c, a, b) for y,
        // (b, c, a) for z
        auto swap = [&](const Point& p) -> Point {
            if (dirn == QLatin1String("y"))
                return {p[2], p[0], p[1]};
            if (dirn == QLatin1String("z"))
                return {p[1], p[2], p[0]};
            return p;
        };

        // add lines on each face
        for (int face = 0; face < 4; ++face) {
            const Point n = swap({norms[face][0], norms[face][1], norms[face][2]});
            auto* fc = new FacingContainer(Vec3(n[0], n[1], n[2]));
            ValVector c1, c2;
            for (double f : tfracs) {
                append(c1, swap({f, pts1[face][0], pts1[face][1]}));
                append(c2, swap({f, pts2[face][0], pts2[face][1]}));
            }
            fc->addObject(new LineSegments(c1, c2, makeLineProp(m_ctx, gridprops)));
            cont->addObject(fc);
        }
    }

    const Context& m_ctx;
    const Widget& m_w;
    bool m_log = false;
    bool m_minAuto = true, m_maxAuto = true;
    std::array<double, 2> m_autorange{0, 1};
    std::array<double, 2> m_range{0, 1};
    bool m_computed = false;
    bool m_ticksOk = true;
    Vec m_major, m_minor;
    QString m_autoformat = QStringLiteral("%Vg");
};

bool isAxis3D(const Widget& w) {
    return w.typeName() == QLatin1String("axis3d");
}

bool isPlotter3D(const Widget& w) {
    const QString t = w.typeName();
    return t == QLatin1String("point3d") || t == QLatin1String("function3d") ||
           t == QLatin1String("surface3d") || t == QLatin1String("volume3d");
}

// Veusz Graph3D
class Graph3D {
public:
    Graph3D(DrawTarget& target, const Widget& w, QStringList& skipped)
        : m_target(target), m_ctx(target.ctx), m_w(w), m_skipped(skipped) {}

    // Veusz Graph3D.drawToObject()
    Object* drawToObject() {
        const SettingsGroup& s = m_w.settings();

        findAxisRanges();

        auto* cont = new ObjectContainer();
        cont->objM =
            // graph position
            translationM4(Vec3(settingNumber(s, QStringLiteral("xPos"), 0.5) -
                                   0.5 * settingNumber(s, QStringLiteral("xSize"), 1),
                               settingNumber(s, QStringLiteral("yPos"), 0.5) -
                                   0.5 * settingNumber(s, QStringLiteral("ySize"), 1),
                               settingNumber(s, QStringLiteral("zPos"), 0.5) -
                                   0.5 * settingNumber(s, QStringLiteral("zSize"), 1))) *
            // graph size
            scaleM4(Vec3(settingNumber(s, QStringLiteral("xSize"), 1),
                         settingNumber(s, QStringLiteral("ySize"), 1),
                         settingNumber(s, QStringLiteral("zSize"), 1)));

        // add graph box
        addBorder(cont);
        // add graph behind fill
        addBackSurface(cont);

        // build 3d scene from children
        for (const auto& c : m_w.children()) {
            if (isAxis3D(*c)) {
                Axis3D& axis = *m_axes.at(c.get());
                if (m_unknownRange.count(c.get())) {
                    m_skipped << QStringLiteral("axis3d (range from %1)")
                                     .arg(m_unknownRange.at(c.get()));
                    continue;
                }
                if (const QString why = axis.unsupported(); !why.isEmpty()) {
                    m_skipped << why;
                    continue;
                }
                cont->addObject(axis.drawToObject(m_target));
            } else if (isPlotter3D(*c)) {
                if (!settingBool(c->settings(), QStringLiteral("hide")))
                    m_skipped << c->typeName();
            } else {
                m_skipped << c->typeName();
            }
        }
        return cont;
    }

private:
    // Veusz PaintHelper's axis ranges (page.py AxisDependHelper) for the
    // axes of this graph
    void findAxisRanges() {
        for (const auto& c : m_w.children())
            if (isAxis3D(*c))
                m_axes[c.get()] = std::make_unique<Axis3D>(m_ctx, *c);
        for (const auto& c : m_w.children()) {
            if (!isPlotter3D(*c))
                continue;
            // (plotters are not drawn yet: the ranges they give are not
            // known)
            for (const QString name : {QStringLiteral("xAxis"), QStringLiteral("yAxis"),
                                       QStringLiteral("zAxis")}) {
                const QString axname = settingString(c->settings(), name);
                for (const auto& [w, axis] : m_axes)
                    if (w->name() == axname && axis->usesAutoRange())
                        m_unknownRange.emplace(w, c->typeName());
            }
        }
    }

    // Veusz Graph3D.addBorder()
    void addBorder(ObjectContainer* root) {
        const SettingsGroup& border = group(m_w, QStringLiteral("Border"));
        if (settingBool(border, QStringLiteral("hide")))
            return;
        // start and end points of edges of cube
        static const int edges[12][2][3] = {
            {{0, 0, 0}, {0, 0, 1}}, {{0, 0, 0}, {0, 1, 0}}, {{0, 0, 0}, {1, 0, 0}},
            {{0, 0, 1}, {0, 1, 1}}, {{0, 0, 1}, {1, 0, 1}}, {{0, 1, 0}, {0, 1, 1}},
            {{0, 1, 0}, {1, 1, 0}}, {{0, 1, 1}, {1, 1, 1}}, {{1, 0, 0}, {1, 0, 1}},
            {{1, 0, 0}, {1, 1, 0}}, {{1, 0, 1}, {1, 1, 1}}, {{1, 1, 0}, {1, 1, 1}},
        };
        ValVector starts, ends;
        for (const auto& e : edges)
            for (int k = 0; k < 3; ++k) {
                starts.push_back(e[0][k]);
                ends.push_back(e[1][k]);
            }
        root->addObject(new LineSegments(starts, ends, makeLineProp(m_ctx, border)));
    }

    // Veusz Graph3D.addBackSurface()
    void addBackSurface(ObjectContainer* root) {
        const SettingsGroup& back = group(m_w, QStringLiteral("Back"));
        if (settingBool(back, QStringLiteral("hide"), true))
            return;
        SurfaceProp* prop = makeSurfaceProp(m_ctx, back);
        // triangles with the correct orientation of the norm vector
        // not to draw the surface if it is pointing towards the viewer
        static const int tris[12][3][3] = {
            {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}}, {{0, 0, 1}, {0, 0, 0}, {0, 1, 0}},
            {{0, 1, 0}, {0, 1, 1}, {0, 0, 1}}, {{0, 1, 0}, {1, 1, 0}, {0, 1, 1}},
            {{0, 1, 0}, {0, 0, 0}, {1, 0, 0}}, {{0, 1, 1}, {1, 0, 1}, {0, 0, 1}},
            {{0, 1, 1}, {1, 1, 1}, {1, 0, 1}}, {{1, 0, 0}, {1, 1, 0}, {0, 1, 0}},
            {{1, 0, 1}, {1, 0, 0}, {0, 0, 1}}, {{1, 0, 1}, {1, 1, 0}, {1, 0, 0}},
            {{1, 0, 1}, {1, 1, 1}, {1, 1, 0}}, {{1, 1, 0}, {1, 1, 1}, {0, 1, 1}},
        };
        for (const auto& t : tris)
            root->addObject(new TriangleFacing(Vec3(t[0][0], t[0][1], t[0][2]),
                                               Vec3(t[1][0], t[1][1], t[1][2]),
                                               Vec3(t[2][0], t[2][1], t[2][2]), prop));
    }

    DrawTarget& m_target;
    const Context& m_ctx;
    const Widget& m_w;
    QStringList& m_skipped;
    std::map<const Widget*, std::unique_ptr<Axis3D>> m_axes;
    std::map<const Widget*, QString> m_unknownRange; // axis -> plotter type
};

} // namespace

QStringList drawScene3D(const Context& ctx, DisplayList& out, const Widget& scene,
                        const QRectF& bounds) {
    QStringList skipped;
    const SettingsGroup& s = scene.settings();
    DrawTarget target{ctx, out, {}};

    // Veusz Scene3D.makeObjects()
    ObjectContainer root;
    root.objM = rotate3M4(settingNumber(s, QStringLiteral("xRotation")) / 180. * pi,
                          settingNumber(s, QStringLiteral("yRotation")) / 180. * pi,
                          settingNumber(s, QStringLiteral("zRotation")) / 180. * pi);
    // build 3d scene from children
    for (const auto& c : scene.children()) {
        if (c->typeName() == QLatin1String("graph3d")) {
            if (settingBool(c->settings(), QStringLiteral("hide")))
                continue;
            Graph3D graph(target, *c, skipped);
            root.addObject(graph.drawToObject());
        } else {
            skipped << c->typeName();
        }
    }

    // Veusz Scene3D.makeScene(): the camera makes x,y,z coordinates point
    // in the right direction, with the origin in the lower left towards
    // the viewer
    Camera camera;
    camera.setPointing(Vec3(0, 0, -settingNumber(s, QStringLiteral("distance"), 5)),
                       Vec3(0, 0, 0), Vec3(0, -1, 0));
    camera.setPerspective(90, 1, 100);

    Scene scene3(settingString(s, QStringLiteral("rendermode")) == QLatin1String("bsp")
                     ? Scene::RENDER_BSP
                     : Scene::RENDER_PAINTERS);
    scene3.devicepixel = kDevicePixel;

    // add lighting if enabled
    for (const QString name :
         {QStringLiteral("Lighting1"), QStringLiteral("Lighting2"), QStringLiteral("Lighting3")}) {
        const SettingsGroup& light = group(s, name);
        if (!settingBool(light, QStringLiteral("enable")))
            continue;
        // (Veusz: z and y negative to make direction correct relative to
        // camera origin)
        scene3.addLight(Vec3(settingNumber(light, QStringLiteral("x")),
                             -settingNumber(light, QStringLiteral("y")),
                             -settingNumber(light, QStringLiteral("z"))),
                        ctx.color(settingString(light, QStringLiteral("color"))),
                        settingNumber(light, QStringLiteral("intensity"), 100) * 0.01);
    }

    // finally render the scene
    const double scale = floatOrAuto(s, QStringLiteral("size")).value_or(-1);
    DisplayListDevice device(out, ctx.pageSize(), kDevicePixel);
    QPainter painter(&device);
    scene3.render(&root, &painter, camera, bounds.left(), bounds.top(), bounds.right(),
                  bounds.bottom(), scale);
    painter.end();
    skipped.removeDuplicates();
    return skipped;
}

} // namespace feusz::render
