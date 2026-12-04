// SPDX-License-Identifier: GPL-3.0-or-later
#include "databrowser.h"

#include "core/dataset.h"
#include "core/document.h"
#include "core/error.h"
#include "core/operations.h"

#include <QAction>
#include <QHeaderView>
#include <QSignalBlocker>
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

DataBrowser::DataBrowser(Document* doc, QWidget* parent, bool checkable)
    : QWidget(parent), m_doc(doc), m_view(new QTreeWidget), m_checkable(checkable) {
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
    connect(m_view, &QTreeWidget::itemSelectionChanged, this, &DataBrowser::emitSelected);
    connect(m_view, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (!m_checkable || column != Name)
            return;
        const QString name = item->text(Name);
        m_checked.removeAll(name);
        if (item->checkState(Name) == Qt::Checked)
            m_checked << name;
    });
    rebuild();
}

QStringList DataBrowser::selectedNames() const {
    QStringList names;
    for (const QTreeWidgetItem* i : m_view->selectedItems())
        names << i->text(Name);
    names.sort();
    return names;
}

void DataBrowser::select(const QStringList& names) {
    {
        const QSignalBlocker block(m_view);
        m_view->clearSelection();
        QTreeWidgetItem* first = nullptr;
        for (int i = 0; i < m_view->topLevelItemCount(); ++i) {
            QTreeWidgetItem* item = m_view->topLevelItem(i);
            if (names.contains(item->text(Name))) {
                item->setSelected(true);
                if (!first)
                    first = item;
            }
        }
        if (first)
            m_view->setCurrentItem(first, 0, QItemSelectionModel::NoUpdate);
    }
    emitSelected();
}

QStringList DataBrowser::checkedNames() const {
    QStringList names;
    for (const QString& n : m_checked)
        if (m_doc->dataset(n))
            names << n;
    names.sort();
    return names;
}

void DataBrowser::setCheckedNames(const QStringList& names) {
    m_checked = names;
    const QSignalBlocker block(m_view);
    for (int i = 0; i < m_view->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = m_view->topLevelItem(i);
        if (m_checkable)
            item->setCheckState(Name,
                                names.contains(item->text(Name)) ? Qt::Checked : Qt::Unchecked);
    }
}

void DataBrowser::emitSelected() {
    const QStringList names = selectedNames();
    if (names == m_selected)
        return;
    m_selected = names;
    emit selectedChanged(names);
}

void DataBrowser::rebuild() {
    const QSignalBlocker block(m_view);
    const QStringList selected = selectedNames();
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
        if (m_checkable)
            item->setCheckState(Name, m_checked.contains(name) ? Qt::Checked : Qt::Unchecked);
    }
    // (after the blocker: datasets deleted while selected)
    QMetaObject::invokeMethod(this, &DataBrowser::emitSelected, Qt::QueuedConnection);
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
