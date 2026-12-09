// SPDX-License-Identifier: GPL-3.0-or-later
// The dataset editor (Veusz dialogs/dataeditdialog.py): the document's
// datasets, the values of those selected as a table to edit, and
// buttons to delete, duplicate, unlink and add datasets.
#pragma once

#include <QDialog>

#include <memory>

class QPlainTextEdit;
class QPushButton;
class QTableView;

namespace feusz {
class Document;
class Operation;
} // namespace feusz

namespace feusz::app {

class DataBrowser;

class DataEditDialog : public QDialog {
    Q_OBJECT

public:
    explicit DataEditDialog(Document* doc, QWidget* parent = nullptr);
    ~DataEditDialog() override;

    // Veusz recreate_register: datasets a dialog can show again as they
    // were made (expressions, ranges, ...)
    static bool canRecreate(const Document& doc, const QString& name);

    // Veusz selectDataset()
    void selectDatasets(const QStringList& names);

    DataBrowser* browser() const { return m_browser; }
    QTableView* table() const { return m_table; }
    QPlainTextEdit* linkedInfo() const { return m_linked; }

signals:
    // the Import… button (Veusz slotDatasetImport)
    void importRequested();
    // the Create… button (Veusz slotDatasetCreate)
    void createRequested();
    // the Edit button: dataset `name` to re-edit in the dialog that made
    // it (Veusz slotDatasetEdit)
    void editRequested(const QString& name);

private:
    void datasetsSelected(const QStringList& names);
    void updateButtons();
    void deleteDatasets();
    void unlinkDatasets();
    void duplicateDatasets();
    void newDataset(int kind);
    // Veusz slotCopy(), and Feusz (dataset_editor.md E12): the selected
    // cells as text and as an HTML table, with the columns' names first
    // if `names`
    void copyCells(bool names = false);
    // Feusz (dataset_editor.md E5): the clipboard's table pasted at the
    // current cell, adding rows as needed; one value fills the selection.
    // One undo step.
    void pasteCells();
    void deleteRow();
    void insertRow();
    void apply(std::unique_ptr<Operation> op);

    Document* m_doc;
    DataBrowser* m_browser;
    QTableView* m_table;
    QPlainTextEdit* m_linked;
    QPushButton *m_unlink, *m_edit, *m_delete, *m_duplicate;
    QStringList m_names; // shown in the table
};

} // namespace feusz::app
