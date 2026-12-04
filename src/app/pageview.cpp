// SPDX-License-Identifier: GPL-3.0-or-later
#include "pageview.h"

#include "core/document.h"
#include "core/error.h"
#include "core/widget.h"
#include "render/painter.h"
#include "render/renderer.h"

#include <QAbstractScrollArea>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace feusz::app {

PageView::PageView(Document* doc, QWidget* parent) : QWidget(parent), m_doc(doc) {
    setAutoFillBackground(true);
    setBackgroundRole(QPalette::Mid);
    connect(doc, &Document::changed, this, [this] {
        rebuild();
        updateSize(); // (the page size may have changed)
        update();
    });
}

namespace {
constexpr double kMargin = 24.0; // around the page, in view pixels
} // namespace

QAbstractScrollArea* PageView::scrollArea() const {
    // a scroll area's widget is a child of its viewport
    return parentWidget() ? qobject_cast<QAbstractScrollArea*>(parentWidget()->parentWidget())
                          : nullptr;
}

void PageView::setFit(Fit fit) {
    m_fit = fit;
    updateSize();
    update();
}

double PageView::zoomFactor() const {
    return scale() / (logicalDpiX() / 72.0);
}

void PageView::setZoomFactor(double factor) {
    m_zoom = std::clamp(factor, 0.05, 20.0);
    setFit(Fit::None);
}

void PageView::zoomIn() {
    setZoomFactor(zoomFactor() * std::sqrt(2.0));
}

void PageView::zoomOut() {
    setZoomFactor(zoomFactor() / std::sqrt(2.0));
}

void PageView::updateSize() {
    QSize min(0, 0);
    const QSizeF pt = m_list.pageSize();
    if (m_hasPage && !pt.isEmpty()) {
        const double s = scale();
        const QSize content(int(std::ceil(pt.width() * s + 2 * kMargin)),
                            int(std::ceil(pt.height() * s + 2 * kMargin)));
        // (fitted sides follow the view; the others may scroll)
        if (m_fit == Fit::None || m_fit == Fit::Height)
            min.setWidth(content.width());
        if (m_fit == Fit::None || m_fit == Fit::Width)
            min.setHeight(content.height());
    }
    if (minimumSize() != min)
        setMinimumSize(min);
    const double zoom = m_hasPage ? zoomFactor() : 0;
    if (zoom != m_lastZoom) {
        m_lastZoom = zoom;
        emit zoomChanged(zoom);
    }
}

void PageView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    updateSize();
}

void PageView::wheelEvent(QWheelEvent* event) {
    // Veusz PlotWindow.wheelEvent(): Ctrl zooms, by a step every 120
    if (!(event->modifiers() & Qt::ControlModifier))
        return QWidget::wheelEvent(event); // (the scroll area scrolls)
    const QPoint d = event->angleDelta();
    m_wheelDelta += d.x() != 0 ? d.x() : d.y();
    for (; m_wheelDelta <= -120; m_wheelDelta += 120)
        zoomOut();
    for (; m_wheelDelta >= 120; m_wheelDelta -= 120)
        zoomIn();
    event->accept();
}

void PageView::setPagePath(const QString& path) {
    m_pagePath = path;
    rebuild();
    updateSize();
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
    if (m_fit == Fit::None)
        return m_zoom * logicalDpiX() / 72.0;
    // Veusz slotViewZoomPage(), slotViewZoomWidth(), slotViewZoomHeight():
    // the space without scroll bars, less one where the other side scrolls
    const QAbstractScrollArea* area = scrollArea();
    const QSizeF space = area ? QSizeF(area->maximumViewportSize()) : QSizeF(size());
    const double bar = style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    const double w = space.width() - 2 * kMargin, h = space.height() - 2 * kMargin;
    double s = std::min(w / pt.width(), h / pt.height());
    if (m_fit == Fit::Width) {
        s = w / pt.width();
        if (area && pt.height() * s > h)
            s = (w - bar) / pt.width();
    } else if (m_fit == Fit::Height) {
        s = h / pt.height();
        if (area && pt.width() * s > w)
            s = (h - bar) / pt.height();
    }
    return std::max(0.01, s);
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
