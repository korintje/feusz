// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/renderer.h"

#include "render/axis.h"
#include "render/plotters.h"
#include "render/style.h"
#include "render/xyplot.h"

#include "core/document.h"
#include "core/setting.h"
#include "core/widget.h"

#include <functional>
#include <map>
#include <memory>
#include <set>

namespace feusz::render {

std::vector<const Widget*> pages(const Document& doc) {
    std::vector<const Widget*> out;
    for (const auto& c : doc.root()->children())
        if (c->typeName() == QLatin1String("page"))
            out.push_back(c.get());
    return out;
}

QSizeF pageSize(const Document& doc, const Widget& page) {
    // physical distances only (Veusz DistancePhysical): no page fraction
    auto dim = [&](const QString& name) {
        const auto v = distanceToPt(settingString(page.settings(), name), 0);
        if (v && *v > 0)
            return *v;
        const auto d = distanceToPt(settingString(doc.root()->settings(), name), 0);
        return d && *d > 0 ? *d : 15.0 * 720.0 / 25.4;
    };
    return {dim(QStringLiteral("width")), dim(QStringLiteral("height"))};
}

namespace {

using Bounds = QRectF;

class PageRenderer {
public:
    PageRenderer(const Document& doc, QSizeF size, const RenderOptions& options)
        : m_ctx(doc, size), m_out(size) {
        if (options.metrics)
            m_ctx.setMetrics(*options.metrics);
    }

    RenderResult finish() {
        while (m_out.openClips() > 0)
            m_out.endClip();
        return {std::move(m_out), QStringList(m_skipped.begin(), m_skipped.end())};
    }

    // Veusz Widget.draw(): the widget, then its children in reverse order
    // (the first child is drawn last, on top). `outer` is the space axes
    // may spread into.
    void draw(const Widget& w, const Bounds& parent, const Bounds& outer) {
        if (settingBool(w.settings(), QStringLiteral("hide")))
            return;
        const QString type = w.typeName();
        Bounds bounds = parent;
        if (type == QLatin1String("page")) {
            findAxisRanges(w);
            bounds = drawPage(w);
            drawChildren(w, bounds, bounds);
            return;
        }
        if (type == QLatin1String("grid")) {
            drawGrid(w, parent);
            return;
        }
        if (type == QLatin1String("graph")) {
            drawGraph(w, parent, outer);
            return;
        }
        if (isAxisWidget(w)) {
            if (Axis* a = drawableAxis(w))
                a->draw(m_out, parent, outer);
            return;
        }
        if (type == QLatin1String("xy")) {
            drawPlotter(w, parent);
            return;
        }
        m_skipped.insert(type);
        drawChildren(w, bounds, outer);
    }

private:
    static bool isAxis(const Widget& w) {
        const QString t = w.typeName();
        return t == QLatin1String("axis") || t == QLatin1String("axis-broken") ||
               t == QLatin1String("axis-function");
    }

    void drawChildren(const Widget& w, const Bounds& bounds, const Bounds& outer) {
        const auto& children = w.children();
        for (auto it = children.rbegin(); it != children.rend(); ++it)
            draw(**it, bounds, outer);
    }

    // Veusz Widget.computeBounds(): the parent's bounds less the margins
    Bounds withMargins(const SettingsGroup& s, const Bounds& parent) const {
        return Bounds(QPointF(parent.left() + m_ctx.distance(s, QStringLiteral("leftMargin")),
                              parent.top() + m_ctx.distance(s, QStringLiteral("topMargin"))),
                      QPointF(parent.right() - m_ctx.distance(s, QStringLiteral("rightMargin")),
                              parent.bottom() - m_ctx.distance(s, QStringLiteral("bottomMargin"))));
    }

    static std::vector<double> scalings(const SettingsGroup& s, const QString& name, int n) {
        std::vector<double> out;
        if (const Setting* st = s.setting(name))
            for (const QVariant& v : st->value().toList())
                if (int(out.size()) < n)
                    out.push_back(v.toDouble());
        while (int(out.size()) < n)
            out.push_back(1.0);
        return out;
    }

    // Veusz Grid.draw(): children other than axes in cells, row by row
    void drawGrid(const Widget& grid, const Bounds& parent) {
        const SettingsGroup& s = grid.settings();
        const int columns = int(settingNumber(s, QStringLiteral("columns"), 2));
        std::vector<const Widget*> children;
        for (const auto& c : grid.children())
            if (!isAxis(*c))
                children.push_back(c.get());

        // Veusz _gridengine with 1x1 blocks
        std::vector<std::pair<int, int>> cells; // (column, row)
        int col = 0, row = 0, ncols = 0;
        for (size_t i = 0; i < children.size(); ++i) {
            if (col + 1 > columns && columns >= 1) {
                col = 0;
                ++row;
            }
            cells.emplace_back(col, row);
            ncols = std::max(ncols, col + 1);
            ++col;
        }
        const int nrows = cells.empty() ? 0 : cells.back().second + 1;
        if (ncols == 0 || nrows == 0)
            return;

        auto starts = [](const std::vector<double>& scale) {
            double total = 0;
            for (double v : scale)
                total += v;
            if (total == 0)
                total = 1;
            std::vector<double> out{0};
            double last = 0;
            for (double v : scale)
                out.push_back(last += v / total);
            return out;
        };
        const auto startcols = starts(scalings(s, QStringLiteral("scaleCols"), ncols));
        const auto startrows = starts(scalings(s, QStringLiteral("scaleRows"), nrows));

        const Bounds bounds = withMargins(s, parent);
        for (size_t i = 0; i < children.size(); ++i) {
            const auto [cx, cy] = cells[i];
            double intmargin = m_ctx.distance(s, QStringLiteral("internalMargin"));
            double dx = bounds.width(), dy = bounds.height();
            const double marx = intmargin * std::max(0, ncols - 1);
            const double mary = intmargin * std::max(0, nrows - 1);
            if (dx > marx && dy > mary) {
                dx -= marx;
                dy -= mary;
            } else {
                intmargin = 0;
            }
            const double x0 = bounds.left() + dx * startcols[size_t(cx)] + intmargin * cx;
            const double y0 = bounds.top() + dy * startrows[size_t(cy)] + intmargin * cy;
            const double x1 = bounds.left() + dx * startcols[size_t(cx) + 1] + intmargin * cx;
            const double y1 = bounds.top() + dy * startrows[size_t(cy) + 1] + intmargin * cy;
            const Bounds cell(QPointF(x0, y0), QPointF(x1, y1));
            double ox0 = x0, oy0 = y0, ox1 = x1, oy1 = y1;
            if (cx > 0)
                ox0 -= intmargin / 2;
            if (cy > 0)
                oy0 -= intmargin / 2;
            if (cx < ncols - 1)
                ox1 += intmargin / 2;
            if (cy < nrows - 1)
                oy1 += intmargin / 2;
            if (cx == 0)
                ox0 = parent.left();
            if (cy == 0)
                oy0 = parent.top();
            if (cx == ncols - 1)
                ox1 = parent.right();
            if (cy == nrows - 1)
                oy1 = parent.bottom();
            draw(*children[i], cell, Bounds(QPointF(ox0, oy0), QPointF(ox1, oy1)));
        }
    }

    // Veusz Page.draw()
    Bounds drawPage(const Widget& page) {
        const Bounds bounds(QPointF(0, 0), m_ctx.pageSize());
        if (const SettingsGroup* bg = page.settings().group(QStringLiteral("Background"))) {
            QPainterPath path;
            path.addRect(bounds);
            if (!settingBool(*bg, QStringLiteral("hide")))
                m_ctx.fillPath(m_out, *bg, path);
        }
        return bounds;
    }

    // Veusz AxisDependHelper (page.py): the automatic ranges of the axes
    // from the data of the plotters using them. Axes whose range depends
    // on a plotter Feusz cannot measure yet are not drawn.
    void findAxisRanges(const Widget& page) {
        struct Dep {
            const Widget* plotter;
            QString dep;
        };
        std::vector<std::pair<const Widget*, std::vector<Dep>>> deps;
        std::function<void(const Widget&)> search = [&](const Widget& w) {
            if (isPlotter(w)) {
                for (const auto& [axname, dep] : affectedAxes(w)) {
                    const Widget* axis = lookupAxis(w, axname);
                    if (!axis)
                        continue;
                    Axis* a = axisFor(*axis);
                    if (!a || !a->usesAutoRange())
                        continue;
                    auto it = std::find_if(deps.begin(), deps.end(),
                                           [&](const auto& d) { return d.first == axis; });
                    if (it == deps.end()) {
                        deps.emplace_back(axis, std::vector<Dep>{});
                        it = deps.end() - 1;
                    }
                    it->second.push_back(Dep{&w, dep});
                }
            } else if (isAxisWidget(w)) {
                axisFor(w);
            }
            for (const auto& c : w.children())
                search(*c);
        };
        search(page);
        for (const auto& [axisWidget, list] : deps) {
            Axis* a = axisFor(*axisWidget);
            std::array<double, 2> range = kDefaultRange;
            for (const Dep& d : list) {
                if (settingBool(d.plotter->settings(), QStringLiteral("hide")))
                    continue;
                if (!plotterRange(m_ctx.document(), *d.plotter, d.dep, a->log(), range))
                    m_unknownRange[axisWidget] = d.plotter->typeName();
            }
            if (range != kDefaultRange)
                a->setAutoRange(range);
        }
    }

    Axis* axisFor(const Widget& w) {
        auto it = m_axes.find(&w);
        if (it == m_axes.end())
            it = m_axes.emplace(&w, std::make_unique<Axis>(m_ctx, w)).first;
        return it->second.get();
    }

    // The axis, if Feusz can draw it (otherwise it is reported)
    Axis* drawableAxis(const Widget& w) {
        Axis* a = axisFor(w);
        QString why = a->unsupported();
        if (why.isEmpty() && m_unknownRange.count(&w))
            why = QStringLiteral("axis (range from %1)").arg(m_unknownRange.at(&w));
        if (!why.isEmpty()) {
            m_skipped.insert(why);
            return nullptr;
        }
        return a;
    }

    // Veusz GenericPlotter.draw(): the plotter against its axes
    void drawPlotter(const Widget& w, const Bounds& posn) {
        if (settingBool(w.settings(), QStringLiteral("hide")))
            return;
        const QStringList names = plotterAxes(w);
        const Widget* xw = names.size() == 2 ? lookupAxis(w, names[0]) : nullptr;
        const Widget* yw = names.size() == 2 ? lookupAxis(w, names[1]) : nullptr;
        if (!xw || !yw)
            return;
        Axis* xa = axisFor(*xw);
        Axis* ya = axisFor(*yw);
        // Veusz fetchAxes(): drawn only against an x and a y axis
        if (!xa->horizontal() || ya->horizontal())
            return;
        if (!drawableAxis(*xw) || !drawableAxis(*yw)) {
            m_skipped.insert(w.typeName() + QStringLiteral(" (on an axis not drawn)"));
            return;
        }
        xa->computePlottedRange();
        ya->computePlottedRange();
        const auto it = m_autoIndex.find(&w);
        m_ctx.setAutoColor(it == m_autoIndex.end() ? QStringLiteral("foreground")
                                                   : m_ctx.colors().indexName(it->second + 1));
        const QString why = drawXY(m_ctx, m_out, w, *xa, *ya, posn);
        m_ctx.setAutoColor(QStringLiteral("foreground"));
        if (!why.isEmpty())
            m_skipped.insert(why);
    }

    // Veusz Graph.draw() setupAutoColor(): plotters take the automatic
    // colours in order, starting again in each graph
    void numberAutoColors(const Widget& graph) {
        int count = 0;
        for (const auto& c : graph.children()) {
            if (!isPlotter(*c))
                continue;
            int n = 1;
            if (c->typeName() == QLatin1String("bar")) {
                const Setting* l = c->settings().setting(QStringLiteral("lengths"));
                n = l ? int(l->value().toList().size()) : 0;
            }
            if (n > 0 && !m_autoIndex.count(c.get()))
                m_autoIndex[c.get()] = count;
            count += n;
        }
    }

    // Veusz Graph.draw(): margins, aspect ratio, background and border;
    // grid lines, children, axes
    void drawGraph(const Widget& graph, const Bounds& parent, const Bounds& outer) {
        const SettingsGroup& s = graph.settings();
        const Bounds b = adjustForAspect(s, withMargins(s, parent));
        drawGraphFrame(s, b);

        // the axes of the plotters, and the graph's own axes, by name
        std::map<QString, const Widget*> axestodraw;
        for (const auto& c : graph.children()) {
            if (isPlotter(*c)) {
                for (const QString& name : plotterAxes(*c))
                    if (const Widget* a = lookupAxis(*c, name))
                        axestodraw[name] = a;
            } else if (isAxisWidget(*c)) {
                axestodraw[c->name()] = c.get();
            }
        }
        // in reverse order of name, as Veusz
        // (all of them count for the auto mirror, even those not drawn)
        std::vector<Axis*> axes, allAxes;
        for (auto it = axestodraw.rbegin(); it != axestodraw.rend(); ++it) {
            allAxes.push_back(axisFor(*it->second));
            if (Axis* a = drawableAxis(*it->second))
                axes.push_back(a);
        }
        for (Axis* a : axes)
            a->drawGrid(m_out, b, false);

        numberAutoColors(graph);
        std::set<const Axis*> drawn;
        const auto& children = graph.children();
        for (auto it = children.rbegin(); it != children.rend(); ++it) {
            const Widget& c = **it;
            if (isAxisWidget(c)) {
                if (Axis* a = drawableAxis(c)) {
                    a->draw(m_out, b, outer);
                    drawn.insert(a);
                    a->drawAutoMirror(m_out, b, allAxes);
                }
            } else {
                draw(c, b, outer);
            }
        }
        for (Axis* a : axes)
            a->drawGrid(m_out, b, true);
        for (Axis* a : axes) {
            if (!drawn.count(a)) {
                a->draw(m_out, b, outer);
                a->drawAutoMirror(m_out, b, allAxes);
            }
        }
    }

    void drawGraphFrame(const SettingsGroup& s, const Bounds& b) {
        QPainterPath path;
        path.addRect(b);
        const SettingsGroup* bg = s.group(QStringLiteral("Background"));
        const SettingsGroup* border = s.group(QStringLiteral("Border"));
        const std::optional<Stroke> outline = border ? m_ctx.stroke(*border) : std::nullopt;
        if (bg)
            m_ctx.fillPath(m_out, *bg, path, outline);
        else if (outline)
            m_out.strokePath(path, *outline);
    }

    // Veusz Graph.adjustBoundsForAspect()
    static Bounds adjustForAspect(const SettingsGroup& s, Bounds b) {
        const Setting* aspect = s.setting(QStringLiteral("aspect"));
        bool ok = false;
        const double want = aspect ? aspect->value().toDouble(&ok) : 0;
        if (!ok || aspect->value().typeId() == QMetaType::QString || b.height() == 0)
            return b;
        const double have = b.width() / b.height();
        if (want > have) {
            const double delta = (b.height() - b.width() / want) / 2;
            b.adjust(0, delta, 0, -delta);
        } else {
            const double delta = (b.width() - b.height() * want) / 2;
            b.adjust(delta, 0, -delta, 0);
        }
        return b;
    }

    Context m_ctx;
    DisplayList m_out;
    std::set<QString> m_skipped;
    std::map<const Widget*, std::unique_ptr<Axis>> m_axes;
    std::map<const Widget*, QString> m_unknownRange;
    std::map<const Widget*, int> m_autoIndex;
};

} // namespace

RenderResult renderPage(const Document& doc, const Widget& page, const RenderOptions& options) {
    PageRenderer r(doc, pageSize(doc, page), options);
    const QRectF all(QPointF(0, 0), pageSize(doc, page));
    r.draw(page, all, all);
    return r.finish();
}

} // namespace feusz::render
