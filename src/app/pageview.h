// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "render/displaylist.h"

#include <QWidget>

namespace feusz {
class Document;
}

namespace feusz::app {

// Central page view: the current page's display list, replayed with
// QPainter and scaled to fit the view (plan §5.6). Clicking selects the
// widget drawn there (Veusz PlotWindow.mousePressEvent()); the selected
// widget is outlined.
class PageView : public QWidget {
    Q_OBJECT

public:
    explicit PageView(Document* doc, QWidget* parent = nullptr);

    void setPagePath(const QString& path);
    QSize sizeHint() const override { return {640, 480}; }

    // The display list of the current page (empty if there is none).
    const render::DisplayList& displayList() const { return m_list; }

    // The widget outlined (by path; empty for none)
    void setSelectedPath(const QString& path);
    QString selectedPath() const { return m_selected; }

    // The path of the widget drawn at `pos` (view coordinates), or of
    // the page where nothing is; empty outside the page
    QString widgetAtPos(QPointF pos) const;
    // Where a point of the page (in points) is in the view
    QPointF viewPos(QPointF point) const { return pageRect().topLeft() + point * scale(); }

signals:
    void widgetClicked(const QString& path);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    void rebuild();
    // where the page is drawn, and its points per view pixel
    QRectF pageRect() const;
    double scale() const;

    Document* m_doc;
    QString m_pagePath;
    render::DisplayList m_list;
    bool m_hasPage = false;
    QString m_selected;
};

} // namespace feusz::app
