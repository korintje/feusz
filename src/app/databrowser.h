// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The Data dock: datasets of the document with their dimensions, type,
// size and tags (cf. Veusz' data navigator).

#include <QWidget>

class QTreeWidget;

namespace feusz {
class Document;
} // namespace feusz

namespace feusz::app {

using feusz::Document;

class DataBrowser : public QWidget {
    Q_OBJECT

public:
    explicit DataBrowser(Document* doc, QWidget* parent = nullptr);

    QTreeWidget* view() const { return m_view; }

signals:
    void errorMessage(const QString& message);

private:
    void rebuild();
    void deleteSelected();

    Document* m_doc;
    QTreeWidget* m_view;
};

} // namespace feusz::app
