// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "render/displaylist.h"
#include "render/renderer.h"

#include <QWidget>

#include <optional>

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
    // Where a point of the page (in points) is in the view, and back
    QPointF viewPos(QPointF point) const { return pageRect().topLeft() + point * scale(); }
    QPointF pagePos(QPointF pos) const { return (pos - pageRect().topLeft()) / scale(); }

    // Veusz ControlMarginBox: the box (points) of the selected widget if
    // it is placed by margins (a graph, grid or scene), as dragged so far;
    // its corners resize it and its edges move it
    std::optional<QRectF> marginBox() const;
    // Veusz ControlMovableBox: the text boxes (points) of the selected
    // label's positions that may be dragged, as dragged so far
    std::vector<QRectF> labelBoxes() const;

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
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void rebuild();
    const render::MarginBox* selectedBox() const;
    // what dragging from `pos` does: a corner (0 to 3, as Veusz
    // _GraphMarginBox.mapcornertoposn), 4 to move a margin box, 5 to move
    // the label box `*label` (an index into m_labels), or -1
    int handleAt(QPointF pos, int* label = nullptr) const;
    // Veusz TextLabel.updateControlItem(): the label at `cross`
    void applyLabel(const render::LabelBox& box, QPointF cross);
    // Veusz ControlMarginBox.setWidgetMargins()
    void applyMargins(const render::MarginBox& box, const QRectF& moved);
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
    std::vector<render::MarginBox> m_boxes;
    std::vector<render::LabelBox> m_labels;
    int m_dragLabel = -1; // the label box dragged (with m_drag 5)
    int m_drag = -1;      // handle dragged (handleAt()), or -1
    QPointF m_dragStart;  // where (points)
    QRectF m_dragBox;     // the box so far
    Fit m_fit = Fit::Page;
    double m_zoom = 1;
    double m_lastZoom = 0; // as last told by zoomChanged
    int m_wheelDelta = 0;
};

} // namespace feusz::app
