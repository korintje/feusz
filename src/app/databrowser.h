// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The Data dock: datasets of the document with their dimensions, type,
// size and tags (cf. Veusz' data navigator).

#include <QStringList>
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
    // the names of the selected datasets, sorted
    QStringList selectedNames() const;
    void select(const QStringList& names);

signals:
    void errorMessage(const QString& message);
    // The selected datasets changed (not emitted while the list is
    // rebuilt after a change to the document, unless the selection did)
    void selectedChanged(const QStringList& names);

private:
    void rebuild();
    void deleteSelected();

    void emitSelected();

    Document* m_doc;
    QTreeWidget* m_view;
    QStringList m_selected; // as last emitted
};

} // namespace feusz::app
