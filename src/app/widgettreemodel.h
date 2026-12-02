// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractItemModel>

namespace feusz {
class Document;
class Widget;
} // namespace feusz

namespace feusz::app {

// Item model exposing the document's widget tree (Name, Type columns).
// The model is reset on every document change; incremental updates are
// a later optimisation once measured (docs/plan principle 3).
class WidgetTreeModel : public QAbstractItemModel {
    Q_OBJECT

public:
    explicit WidgetTreeModel(Document* doc, QObject* parent = nullptr);

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    QModelIndex parent(const QModelIndex& child) const override;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation o, int role = Qt::DisplayRole) const override;

    Widget* widgetAt(const QModelIndex& index) const;
    QModelIndex indexForPath(const QString& path) const;

private:
    Document* m_doc;
};

} // namespace feusz::app
