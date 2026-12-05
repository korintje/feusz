// SPDX-License-Identifier: GPL-3.0-or-later
#include "databrowser.h"

#include "core/dataset.h"
#include "core/datasetedit.h"
#include "core/document.h"
#include "core/error.h"
#include "core/operations.h"
#include "core/setting.h"
#include "core/spec.h"
#include "core/widget.h"
#include "dataeditdialog.h"

#include <QAction>
#include <QHeaderView>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <functional>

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
    if (checkable) {
        m_view->setContextMenuPolicy(Qt::ActionsContextMenu);
    } else {
        // Veusz showContextMenu()
        m_view->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(m_view, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
            if (QMenu* menu = createContextMenu()) {
                menu->exec(m_view->viewport()->mapToGlobal(pos));
                delete menu;
            }
        });
    }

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

QStringList DataBrowser::useAsPaths(const QString& name) const {
    // Veusz getMenuUseAs(): Dataset settings taking its dimensions and type
    QStringList out;
    const auto ds = m_doc->dataset(name);
    if (!ds)
        return out;
    std::function<void(const SettingsGroup&)> group = [&](const SettingsGroup& g) {
        for (const auto& node : g.children()) {
            if (node->isGroup()) {
                group(*static_cast<const SettingsGroup*>(node.get()));
                continue;
            }
            const auto* s = static_cast<const Setting*>(node.get());
            const SettingSpec& sp = s->spec();
            // (Veusz: Dataset and its subclasses)
            const bool dataset = sp.cls == QLatin1String("Dataset") ||
                                 sp.cls == QLatin1String("DatasetExtended") ||
                                 sp.cls == QLatin1String("DatasetOrStr");
            if (dataset && sp.dimensions == ds->dimensions() &&
                (sp.datatype == ds->dataType() || sp.datatype == QLatin1String("all")) &&
                !s->path().startsWith(QLatin1String("/StyleSheet/")))
                out << s->path();
        }
    };
    std::function<void(const Widget&)> widget = [&](const Widget& w) {
        group(w.settings());
        for (const auto& c : w.children())
            widget(*c);
    };
    widget(*m_doc->root());
    return out;
}

QMenu* DataBrowser::createContextMenu() {
    // Veusz datasetContextMenu()
    const QStringList names = selectedNames();
    if (names.isEmpty())
        return nullptr;
    auto* menu = new QMenu(this);
    auto apply = [this](std::unique_ptr<Operation> op) {
        try {
            m_doc->applyOperation(std::move(op));
        } catch (const Error& e) {
            emit errorMessage(e.message());
        }
    };

    // editing: again in the dialog that made it, or the values
    QStringList recreate, plain;
    for (const QString& n : names)
        (DataEditDialog::canRecreate(*m_doc, n) ? recreate : plain) << n;
    if (!recreate.isEmpty())
        menu->addAction(tr("Edit"), this, [this, recreate] {
            for (const QString& n : recreate)
                emit editRequested(n);
        });
    if (!plain.isEmpty())
        menu->addAction(tr("Edit data"), this, [this, plain] {
            for (const QString& n : plain)
                emit editDataRequested(n);
        });
    menu->addAction(tr("Delete"), this, &DataBrowser::deleteSelected);

    // linking
    QStringList unlinkFile, unlinkRelation;
    for (const QString& n : names) {
        const auto it = m_doc->datasets().find(n);
        if (it == m_doc->datasets().end() || !datasetCanUnlink(it->second))
            continue;
        (it->second.link ? unlinkFile : unlinkRelation) << n;
    }
    auto unlink = [this, apply](const QStringList& which) {
        auto op = std::make_unique<OperationMultiple>(tr("unlink datasets"));
        for (const QString& n : which)
            op->add(std::make_unique<OperationDatasetUnlink>(n));
        apply(std::move(op));
    };
    if (!unlinkFile.isEmpty())
        menu->addAction(tr("Unlink file"), this, [unlink, unlinkFile] { unlink(unlinkFile); });
    if (!unlinkRelation.isEmpty())
        menu->addAction(tr("Unlink relation"), this,
                        [unlink, unlinkRelation] { unlink(unlinkRelation); });

    // tags: those of the document, checked if all have it
    QMenu* tags = menu->addMenu(tr("Tags"));
    QStringList allTags;
    for (const auto& [n, entry] : m_doc->datasets())
        for (const QString& t : entry.tags)
            if (!allTags.contains(t))
                allTags << t;
    allTags.sort();
    for (const QString& tag : allTags) {
        bool all = true;
        for (const QString& n : names)
            all = all && m_doc->datasets().at(n).tags.contains(tag);
        QAction* a = tags->addAction(tag, this, [apply, tag, names, all] {
            if (all)
                apply(std::make_unique<OperationDataUntag>(tag, names));
            else
                apply(std::make_unique<OperationDataTag>(tag, names));
        });
        a->setCheckable(true);
        a->setChecked(all);
    }
    tags->addAction(tr("Add…"), this, [this, apply, names] {
        bool ok = false;
        QString tag = QInputDialog::getText(this, tr("New tag"), tr("Enter new tag"),
                                            QLineEdit::Normal, QString(), &ok);
        tag = tag.trimmed().remove(QLatin1Char(' '));
        if (ok && !tag.isEmpty())
            apply(std::make_unique<OperationDataTag>(tag, names));
    });

    // the settings it could be used in
    if (names.size() == 1) {
        QMenu* useAs = menu->addMenu(tr("Use as"));
        for (const QString& path : useAsPaths(names.front()))
            useAs->addAction(path, this, [apply, path, name = names.front()] {
                apply(OperationSettingSet::value(path, name));
            });
    }
    return menu;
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
