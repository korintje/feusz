// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "render/displaylist.h"

#include <QWidget>

class QAbstractScrollArea;

namespace feusz {
class Document;
}

namespace feusz::app {

// Central page view: the current page's display list, replayed with
// QPainter (plan §5.6), in a scroll area. Clicking selects the widget
// drawn there (Veusz PlotWindow.mousePressEvent()); the selected widget is
// outlined. The page is fitted to the view, or zoomed by a factor of its
// natural size (Veusz PlotWindow zoom actions; Ctrl and the mouse wheel).
class PageView : public QWidget {
    Q_OBJECT

public:
    explicit PageView(Document* doc, QWidget* parent = nullptr);

    void setPagePath(const QString& path);
    QString pagePath() const { return m_pagePath; }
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

    // How the page's size follows the view's
    enum class Fit { None, Page, Width, Height };
    Fit fit() const { return m_fit; }
    void setFit(Fit fit);
    // Veusz PlotWindow.setZoomFactor(): the page's size on screen,
    // relative to its printed size (1: as large); fixed from then on,
    // within 0.05 and 20
    double zoomFactor() const;
    void setZoomFactor(double factor);
    // Veusz slotViewZoomIn(), slotViewZoomOut(): by a factor of √2
    void zoomIn();
    void zoomOut();

signals:
    void widgetClicked(const QString& path);
    void zoomChanged(double factor);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void rebuild();
    // the size the view gets for the page's size: minimum sizes make the
    // scroll area show scroll bars where the page is larger than it
    void updateSize();
    // the scroll area the view is in, if any
    QAbstractScrollArea* scrollArea() const;
    // where the page is drawn, and view pixels per point
    QRectF pageRect() const;
    double scale() const;

    Document* m_doc;
    QString m_pagePath;
    render::DisplayList m_list;
    bool m_hasPage = false;
    QString m_selected;
    Fit m_fit = Fit::Page;
    double m_zoom = 1;
    double m_lastZoom = 0; // as last told by zoomChanged
    int m_wheelDelta = 0;
};

} // namespace feusz::app
