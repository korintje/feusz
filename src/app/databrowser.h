// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The Data dock: datasets of the document with their dimensions, type,
// size and tags (cf. Veusz' data navigator).

#include <QStringList>
#include <QWidget>

class QMenu;
class QTreeWidget;

namespace feusz {
class Document;
} // namespace feusz

namespace feusz::app {

using feusz::Document;

class DataBrowser : public QWidget {
    Q_OBJECT

public:
    // `checkable`: each dataset has a check box (Veusz DatasetBrowser
    // checkable=True, used to choose datasets in dialogs)
    explicit DataBrowser(Document* doc, QWidget* parent = nullptr, bool checkable = false);

    QTreeWidget* view() const { return m_view; }
    // the names of the selected datasets, sorted
    QStringList selectedNames() const;
    void select(const QStringList& names);
    // Veusz checkedDatasets() / setCheckedDatasets(): sorted names of the
    // checked datasets that exist; checks kept while the list is rebuilt
    QStringList checkedNames() const;
    void setCheckedNames(const QStringList& names);
    // Veusz showContextMenu(): the menu for the selected datasets (the
    // caller owns it; null if none is selected)
    QMenu* createContextMenu();
    // Veusz getMenuUseAs(): the dataset settings in the document that
    // dataset `name` could be used in (their paths, the style sheet's left
    // out)
    QStringList useAsPaths(const QString& name) const;

signals:
    void errorMessage(const QString& message);
    // The selected datasets changed (not emitted while the list is
    // rebuilt after a change to the document, unless the selection did)
    void selectedChanged(const QStringList& names);
    // Veusz _edit() and _edit_data(): dataset `name` to make again in the
    // dialog that made it, or to edit in the data editor
    void editRequested(const QString& name);
    void editDataRequested(const QString& name);

private:
    void rebuild();
    void deleteSelected();

    void emitSelected();

    Document* m_doc;
    QTreeWidget* m_view;
    QStringList m_selected; // as last emitted
    bool m_checkable;
    QStringList m_checked;
};

} // namespace feusz::app
