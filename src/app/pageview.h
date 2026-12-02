// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "render/displaylist.h"

#include <QWidget>

namespace feusz {
class Document;
}

namespace feusz::app {

// Central page view: the current page's display list, replayed with
// QPainter and scaled to fit the view (plan §5.6).
class PageView : public QWidget {
    Q_OBJECT

public:
    explicit PageView(Document* doc, QWidget* parent = nullptr);

    void setPagePath(const QString& path);
    QSize sizeHint() const override { return {640, 480}; }

    // The display list of the current page (empty if there is none).
    const render::DisplayList& displayList() const { return m_list; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void rebuild();

    Document* m_doc;
    QString m_pagePath;
    render::DisplayList m_list;
    bool m_hasPage = false;
};

} // namespace feusz::app
