// SPDX-License-Identifier: GPL-3.0-or-later
#include "pageview.h"

#include "core/document.h"
#include "core/error.h"
#include "core/widget.h"

#include <QPainter>
#include <QRegularExpression>

#include <algorithm>

namespace feusz::app {

double physicalDistanceToPt(const QString& dist) {
    static const QRegularExpression re(
        QStringLiteral(R"(^\s*([0-9]*\.?[0-9]+(?:[eE][-+]?[0-9]+)?)\s*(cm|mm|pt|inch|in|")\s*$)"));
    const QRegularExpressionMatch m = re.match(dist);
    if (!m.hasMatch())
        return -1.0;
    const double v = m.captured(1).toDouble();
    const QString u = m.captured(2);
    if (u == QLatin1String("cm"))
        return v * 720.0 / 25.4;
    if (u == QLatin1String("mm"))
        return v * 72.0 / 25.4;
    if (u == QLatin1String("pt"))
        return v;
    return v * 72.0; // in, inch, "
}

PageView::PageView(Document* doc, QWidget* parent) : QWidget(parent), m_doc(doc) {
    setAutoFillBackground(true);
    setBackgroundRole(QPalette::Mid);
    connect(doc, &Document::changed, this, qOverload<>(&QWidget::update));
}

void PageView::setPagePath(const QString& path) {
    m_pagePath = path;
    update();
}

void PageView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    const Widget* page = nullptr;
    try {
        if (!m_pagePath.isEmpty())
            page = m_doc->resolveWidget(nullptr, m_pagePath);
    } catch (const Error&) {
        page = nullptr;
    }
    if (!page) {
        p.drawText(rect(), Qt::AlignCenter, tr("No page"));
        return;
    }

    auto dist = [&](const QString& name) {
        try {
            return physicalDistanceToPt(page->settings().setting(name)->value().toString());
        } catch (const Error&) {
            return -1.0;
        }
    };
    double wpt = dist(QStringLiteral("width"));
    double hpt = dist(QStringLiteral("height"));
    if (wpt <= 0 || hpt <= 0) // relative to the document size
        wpt = hpt = 15.0 * 720.0 / 25.4;

    const double margin = 24.0;
    const double scale = std::min((width() - 2 * margin) / wpt, (height() - 2 * margin) / hpt);
    const QSizeF size(wpt * scale, hpt * scale);
    const QRectF pageRect(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size);

    p.fillRect(pageRect.translated(3, 3), QColor(0, 0, 0, 60));
    p.fillRect(pageRect, Qt::white);
    p.setPen(QPen(Qt::darkGray, 1));
    p.drawRect(pageRect);
    p.setPen(Qt::gray);
    p.drawText(pageRect, Qt::AlignCenter,
               tr("%1\n(plot rendering is not implemented yet)").arg(page->name()));
}

} // namespace feusz::app
