// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/displaylist.h"

namespace feusz::render {

void DisplayList::add(Item item) {
    if (const auto* c = std::get_if<ClipBegin>(&item))
        m_clips.push_back(c->path);
    else if (std::holds_alternative<ClipEnd>(item) && !m_clips.empty())
        m_clips.pop_back();
    m_items.push_back(std::move(item));
}

void DisplayList::fillPath(const QPainterPath& path, const QColor& color) {
    drawPath(path, Fill{color}, std::nullopt);
}

void DisplayList::strokePath(const QPainterPath& path, const Stroke& stroke) {
    drawPath(path, std::nullopt, stroke);
}

void DisplayList::drawPath(const QPainterPath& path, std::optional<Fill> fill,
                           std::optional<Stroke> stroke) {
    // nothing visible: leave it out, so outputs do not differ in empty
    // elements
    if (fill && fill->color.alpha() == 0)
        fill.reset();
    if (stroke && (stroke->color.alpha() == 0 || stroke->width <= 0))
        stroke.reset();
    if ((!fill && !stroke) || path.isEmpty())
        return;
    add(PathItem{path, std::move(fill), std::move(stroke)});
}

void DisplayList::drawImage(const QImage& image, const QRectF& target, bool smooth) {
    if (image.isNull() || target.isEmpty())
        return;
    add(ImageItem{image, target, smooth});
}

void DisplayList::beginClip(const QPainterPath& path) { add(ClipBegin{path}); }

void DisplayList::endClip() {
    if (!m_clips.empty())
        add(ClipEnd{});
}

void DisplayList::append(const DisplayList& other) {
    for (const Item& item : other.m_items)
        add(item);
}

} // namespace feusz::render
