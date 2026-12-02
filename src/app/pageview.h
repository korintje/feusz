// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QWidget>

namespace feusz {
class Document;
}

namespace feusz::app {

// Central page view. For this milestone it draws the current page frame
// at its physical size; plot rendering arrives with the render module.
class PageView : public QWidget {
    Q_OBJECT

public:
    explicit PageView(Document* doc, QWidget* parent = nullptr);

    void setPagePath(const QString& path);
    QSize sizeHint() const override { return {640, 480}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    Document* m_doc;
    QString m_pagePath;
};

// Convert a physical Veusz distance ("15cm", "6in", "12pt", "100mm")
// to points; returns a negative value for non-physical distances.
double physicalDistanceToPt(const QString& dist);

} // namespace feusz::app
