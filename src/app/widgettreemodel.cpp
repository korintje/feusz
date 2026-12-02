// SPDX-License-Identifier: GPL-3.0-or-later
#include "widgettreemodel.h"

#include "core/document.h"
#include "core/widget.h"

namespace feusz::app {

WidgetTreeModel::WidgetTreeModel(Document* doc, QObject* parent)
    : QAbstractItemModel(parent), m_doc(doc) {
    connect(doc, &Document::aboutToChange, this, [this] { beginResetModel(); });
    connect(doc, &Document::changed, this, [this] { endResetModel(); });
    connect(doc, &Document::changeAborted, this, [this] { endResetModel(); });
}

Widget* WidgetTreeModel::widgetAt(const QModelIndex& index) const {
    return index.isValid() ? static_cast<Widget*>(index.internalPointer()) : nullptr;
}

QModelIndex WidgetTreeModel::index(int row, int column, const QModelIndex& parent) const {
    if (!parent.isValid()) {
        // single top-level item: the document root
        return (row == 0 && column >= 0 && column < 2) ? createIndex(0, column, m_doc->root())
                                                       : QModelIndex();
    }
    const Widget* p = widgetAt(parent);
    if (row < 0 || row >= static_cast<int>(p->children().size()) || column < 0 || column >= 2)
        return {};
    return createIndex(row, column, p->children()[static_cast<size_t>(row)].get());
}

QModelIndex WidgetTreeModel::parent(const QModelIndex& child) const {
    const Widget* w = widgetAt(child);
    if (!w || !w->parent())
        return {};
    const Widget* p = w->parent();
    const int row = p->parent() ? p->parent()->childIndex(p) : 0;
    return createIndex(row, 0, const_cast<Widget*>(p));
}

int WidgetTreeModel::rowCount(const QModelIndex& parent) const {
    if (!parent.isValid())
        return 1;
    if (parent.column() != 0)
        return 0;
    return static_cast<int>(widgetAt(parent)->children().size());
}

int WidgetTreeModel::columnCount(const QModelIndex&) const { return 2; }

QVariant WidgetTreeModel::data(const QModelIndex& index, int role) const {
    const Widget* w = widgetAt(index);
    if (!w || role != Qt::DisplayRole)
        return {};
    if (index.column() == 0)
        return w->isRoot() ? tr("Document") : w->name();
    return w->typeName();
}

QVariant WidgetTreeModel::headerData(int section, Qt::Orientation o, int role) const {
    if (o != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    return section == 0 ? tr("Name") : tr("Type");
}

QModelIndex WidgetTreeModel::indexForPath(const QString& path) const {
    QModelIndex idx = index(0, 0);
    const QStringList parts = path.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString& p : parts) {
        const Widget* w = widgetAt(idx);
        const Widget* c = w ? w->child(p) : nullptr;
        if (!c)
            return {};
        idx = index(w->childIndex(c), 0, idx);
    }
    return idx;
}

} // namespace feusz::app
