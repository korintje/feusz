// SPDX-License-Identifier: GPL-3.0-or-later
#include "databrowser.h"

#include "core/dataset.h"
#include "core/document.h"
#include "core/error.h"
#include "core/operations.h"

#include <QAction>
#include <QHeaderView>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace feusz::app {

namespace {

enum Column { Name, Dims, Type, Size, Tags, ColumnCount };

QString sizeText(const Dataset& ds) {
    if (const auto* d2 = dynamic_cast<const Dataset2D*>(&ds))
        return QStringLiteral("%1×%2").arg(d2->rowCount()).arg(d2->columnCount());
    if (const auto* nd = dynamic_cast<const DatasetND*>(&ds)) {
        QStringList dims;
        for (qsizetype d : nd->shape())
            dims << QString::number(d);
        return dims.join(QStringLiteral("×"));
    }
    return QString::number(ds.size());
}

} // namespace

DataBrowser::DataBrowser(Document* doc, QWidget* parent)
    : QWidget(parent), m_doc(doc), m_view(new QTreeWidget) {
    m_view->setObjectName(QStringLiteral("DatasetList"));
    m_view->setColumnCount(ColumnCount);
    m_view->setHeaderLabels({tr("Name"), tr("Dims"), tr("Type"), tr("Size"), tr("Tags")});
    m_view->setRootIsDecorated(false);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setSortingEnabled(false);
    m_view->header()->setSectionResizeMode(Name, QHeaderView::Stretch);
    for (int c = Dims; c < ColumnCount; ++c)
        m_view->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);

    auto* del = new QAction(tr("&Delete"), m_view);
    del->setShortcut(QKeySequence::Delete);
    del->setShortcutContext(Qt::WidgetShortcut);
    connect(del, &QAction::triggered, this, &DataBrowser::deleteSelected);
    m_view->addAction(del);
    m_view->setContextMenuPolicy(Qt::ActionsContextMenu);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_view);

    connect(m_doc, &Document::changed, this, &DataBrowser::rebuild);
    rebuild();
}

void DataBrowser::rebuild() {
    QStringList selected;
    for (const QTreeWidgetItem* i : m_view->selectedItems())
        selected << i->text(Name);
    m_view->clear();
    for (const auto& [name, entry] : m_doc->datasets()) {
        const Dataset& ds = *entry.dataset;
        auto* item = new QTreeWidgetItem(m_view);
        item->setText(Name, name);
        item->setText(Dims, ds.dimensions() < 0 ? tr("nD") : QString::number(ds.dimensions()));
        item->setText(Type, ds.dataType());
        item->setText(Size, sizeText(*m_doc->evaluated(name)));
        item->setText(Tags, entry.tags.join(QLatin1Char(' ')));
        item->setSelected(selected.contains(name));
    }
}

void DataBrowser::deleteSelected() {
    OperationDatasetsSet::Datasets sets;
    for (const QTreeWidgetItem* i : m_view->selectedItems())
        sets[i->text(Name)] = nullptr;
    if (sets.empty())
        return;
    const QString descr = sets.size() == 1 ? tr("delete dataset") : tr("delete datasets");
    try {
        m_doc->applyOperation(std::make_unique<OperationDatasetsSet>(std::move(sets), descr));
    } catch (const Error& e) {
        emit errorMessage(e.message());
    }
}

} // namespace feusz::app
