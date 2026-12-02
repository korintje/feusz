// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/renderer.h"

#include "render/style.h"

#include "core/document.h"
#include "core/setting.h"
#include "core/widget.h"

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
    PageRenderer(const Document& doc, QSizeF size) : m_ctx(doc, size), m_out(size) {}

    RenderResult finish() {
        while (m_out.openClips() > 0)
            m_out.endClip();
        return {std::move(m_out), QStringList(m_skipped.begin(), m_skipped.end())};
    }

    // Veusz Widget.draw(): the widget, then its children in reverse order
    // (the first child is drawn last, on top)
    void draw(const Widget& w, const Bounds& parent) {
        if (settingBool(w.settings(), QStringLiteral("hide")))
            return;
        const QString type = w.typeName();
        Bounds bounds = parent;
        if (type == QLatin1String("page"))
            bounds = drawPage(w);
        else if (type == QLatin1String("graph"))
            bounds = drawGraph(w, parent);
        else
            m_skipped.insert(type);
        drawChildren(w, bounds);
    }

private:
    void drawChildren(const Widget& w, const Bounds& bounds) {
        const auto& children = w.children();
        for (auto it = children.rbegin(); it != children.rend(); ++it)
            draw(**it, bounds);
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

    // Veusz Graph.draw(): margins, aspect ratio, background and border
    Bounds drawGraph(const Widget& graph, const Bounds& parent) {
        const SettingsGroup& s = graph.settings();
        Bounds b(QPointF(parent.left() + m_ctx.distance(s, QStringLiteral("leftMargin")),
                         parent.top() + m_ctx.distance(s, QStringLiteral("topMargin"))),
                 QPointF(parent.right() - m_ctx.distance(s, QStringLiteral("rightMargin")),
                         parent.bottom() - m_ctx.distance(s, QStringLiteral("bottomMargin"))));
        b = adjustForAspect(s, b);
        QPainterPath path;
        path.addRect(b);
        const SettingsGroup* bg = s.group(QStringLiteral("Background"));
        const SettingsGroup* border = s.group(QStringLiteral("Border"));
        const std::optional<Stroke> outline = border ? m_ctx.stroke(*border) : std::nullopt;
        if (bg)
            m_ctx.fillPath(m_out, *bg, path, outline);
        else if (outline)
            m_out.strokePath(path, *outline);
        return b;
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
};

} // namespace

RenderResult renderPage(const Document& doc, const Widget& page) {
    PageRenderer r(doc, pageSize(doc, page));
    r.draw(page, QRectF(QPointF(0, 0), pageSize(doc, page)));
    return r.finish();
}

} // namespace feusz::render
