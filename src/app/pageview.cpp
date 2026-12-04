// SPDX-License-Identifier: GPL-3.0-or-later
#include "pageview.h"

#include "core/document.h"
#include "core/error.h"
#include "core/widget.h"
#include "render/painter.h"
#include "render/renderer.h"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

namespace feusz::app {

PageView::PageView(Document* doc, QWidget* parent) : QWidget(parent), m_doc(doc) {
    setAutoFillBackground(true);
    setBackgroundRole(QPalette::Mid);
    connect(doc, &Document::changed, this, [this] {
        rebuild();
        update();
    });
}

void PageView::setPagePath(const QString& path) {
    m_pagePath = path;
    rebuild();
    update();
}

void PageView::rebuild() {
    const Widget* page = nullptr;
    try {
        if (!m_pagePath.isEmpty())
            page = m_doc->resolveWidget(nullptr, m_pagePath);
    } catch (const Error&) {
        page = nullptr;
    }
    m_hasPage = page && page->typeName() == QLatin1String("page");
    m_list = m_hasPage ? render::renderPage(*m_doc, *page).list : render::DisplayList();
}

void PageView::setSelectedPath(const QString& path) {
    if (path == m_selected)
        return;
    m_selected = path;
    update();
}

double PageView::scale() const {
    const QSizeF pt = m_list.pageSize();
    if (pt.isEmpty())
        return 1;
    const double margin = 24.0;
    return std::max(
        0.01, std::min((width() - 2 * margin) / pt.width(), (height() - 2 * margin) / pt.height()));
}

QRectF PageView::pageRect() const {
    const QSizeF pt = m_list.pageSize();
    const double s = scale();
    const QSizeF size(pt.width() * s, pt.height() * s);
    return QRectF(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size);
}

QString PageView::widgetAtPos(QPointF pos) const {
    if (!m_hasPage || !pageRect().contains(pos))
        return QString();
    const double s = scale();
    const QPointF point = (pos - pageRect().topLeft()) / s;
    const QString path = render::widgetAt(m_list, point, s * devicePixelRatioF());
    return path.isEmpty() ? m_pagePath : path;
}

void PageView::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton)
        return QWidget::mousePressEvent(event);
    const QString path = widgetAtPos(event->position());
    if (!path.isEmpty())
        emit widgetClicked(path);
}

void PageView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    if (!m_hasPage) {
        p.drawText(rect(), Qt::AlignCenter, tr("No page"));
        return;
    }
    const QSizeF pt = m_list.pageSize();
    const double scale = this->scale();
    const QRectF pageRect = this->pageRect();

    // paper: a shadow, white where the page's own background is hidden
    p.fillRect(pageRect.translated(3, 3), QColor(0, 0, 0, 60));
    p.fillRect(pageRect, Qt::white);

    p.save();
    p.translate(pageRect.topLeft());
    p.scale(scale, scale);
    p.setClipRect(QRectF(QPointF(0, 0), pt));
    render::replay(m_list, p);
    p.restore();

    p.setPen(QPen(Qt::darkGray, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(pageRect);

    // the selected widget (not the page itself)
    if (!m_selected.isEmpty() && m_selected != m_pagePath) {
        const QRectF box = render::drawnBounds(m_list, m_selected);
        if (!box.isNull()) {
            const QRectF view(pageRect.topLeft() + box.topLeft() * scale, box.size() * scale);
            p.setPen(QPen(palette().color(QPalette::Highlight), 1, Qt::DashLine));
            p.drawRect(view.adjusted(-2, -2, 2, 2));
        }
    }
}

} // namespace feusz::app
