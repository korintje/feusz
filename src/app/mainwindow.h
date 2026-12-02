// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QMainWindow>

#include <memory>

class QAction;
class QTreeView;

namespace feusz {
class CommandInterface;
class Document;
class Widget;
} // namespace feusz

namespace feusz::app {

class PageView;
class PropertyEditor;
class WidgetTreeModel;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

private:
    void setDocument(std::unique_ptr<Document> doc);
    void createDocks();
    void createActions();
    void newDocument();
    void insertWidget(const QString& type);
    void deleteSelected();
    void renameSelected();
    void selectPath(const QString& path);
    void onSelectionChanged();
    void updateActions();
    void showError(const QString& msg);
    void about();

    // Nearest widget, from the selection upwards, that accepts `type`.
    Widget* insertionParent(const QString& type) const;
    Widget* selectedWidget() const;

    std::unique_ptr<Document> m_doc;
    std::unique_ptr<CommandInterface> m_ci;
    WidgetTreeModel* m_treeModel = nullptr;
    QTreeView* m_tree = nullptr;
    PropertyEditor* m_properties = nullptr;
    PropertyEditor* m_formatting = nullptr;
    PageView* m_pageView = nullptr;
    QString m_selectedPath;

    QAction* m_undo = nullptr;
    QAction* m_redo = nullptr;
    QAction* m_delete = nullptr;
    QAction* m_rename = nullptr;
    QList<QAction*> m_insertActions;
};

} // namespace feusz::app
