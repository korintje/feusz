// SPDX-License-Identifier: GPL-3.0-or-later
#include "databrowser.h"

#include "core/clipboard.h"
#include "core/dataset.h"
#include "core/datasetedit.h"
#include "core/datasetrename.h"
#include "core/document.h"
#include "core/error.h"
#include "core/linkedfile.h"
#include "core/operations.h"
#include "core/preferences.h"
#include "core/setting.h"
#include "core/spec.h"
#include "core/widget.h"
#include "dataeditor.h"
#include "icons.h"

#include <QAction>
#include <QActionGroup>
#include <QClipboard>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <functional>
#include <map>

namespace feusz::app {

namespace {

enum Column { Name, Dims, Type, Size, Tags, ColumnCount };

// the dataset a row is (empty for a group), and a group's file
constexpr int kNameRole = Qt::UserRole;
constexpr int kFileRole = Qt::UserRole + 1;

// Veusz datasetLinkFile(): "/" if not linked to a file
QString linkFile(const DatasetEntry& e) {
    return e.link ? e.link->filename() : QStringLiteral("/");
}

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

QString DataBrowser::typeName(const Dataset& ds) {
    // Veusz dstype
    static const QHash<QString, QString> names{
        {QStringLiteral("DatasetRange"), QStringLiteral("Range")},
        {QStringLiteral("DatasetText"), QStringLiteral("Text")},
        {QStringLiteral("DatasetDateTime"), QStringLiteral("Date")},
        {QStringLiteral("DatasetND"), QStringLiteral("nD")},
        {QStringLiteral("DatasetHistoBins"), QStringLiteral("Histogram")},
        {QStringLiteral("DatasetHistoValues"), QStringLiteral("Histogram")},
        {QStringLiteral("DatasetFiltered"), QStringLiteral("Filtered")},
        {QStringLiteral("DatasetExpression"), QStringLiteral("Expression")},
        {QStringLiteral("Dataset2DXYFunc"), QStringLiteral("2D f(x,y)")},
        {QStringLiteral("Dataset2DExpression"), QStringLiteral("2D Expr")},
        {QStringLiteral("Dataset2DXYZExpression"), QStringLiteral("2D XYZ")},
    };
    if (const auto it = names.constFind(ds.veuszClass()); it != names.constEnd())
        return *it;
    // (plain data and plugins' by their kind)
    if (ds.dataType() == QLatin1String("text"))
        return QStringLiteral("Text");
    if (ds.dataType() == QLatin1String("date"))
        return QStringLiteral("Date");
    if (ds.dimensions() == 2)
        return QStringLiteral("2D");
    return ds.dimensions() < 0 ? QStringLiteral("nD") : QStringLiteral("1D");
}

DataBrowser::DataBrowser(Document* doc, QWidget* parent, bool checkable)
    : QWidget(parent), m_doc(doc), m_view(new QTreeWidget), m_checkable(checkable) {
    m_view->setObjectName(QStringLiteral("DatasetList"));
    m_grouping = Preferences::instance().value(QStringLiteral("navtree_grouping")).toString();

    // Veusz DatasetBrowser: a Group button and the filter
    m_groupButton = new QPushButton(tr("Group"), this);
    m_groupButton->setObjectName(QStringLiteral("GroupButton"));
    m_groupButton->setToolTip(tr("Group datasets with property given"));
    auto* groupMenu = new QMenu(m_groupButton);
    auto* groups = new QActionGroup(groupMenu);
    const std::pair<const char*, QString> kinds[] = {{"none", tr("None")},
                                                     {"filename", tr("Filename")},
                                                     {"type", tr("Type")},
                                                     {"size", tr("Size")},
                                                     {"tags", tr("Tags")}};
    for (const auto& [kind, text] : kinds) {
        QAction* a = groupMenu->addAction(text);
        a->setCheckable(true);
        a->setData(QLatin1String(kind));
        a->setChecked(m_grouping == QLatin1String(kind));
        groups->addAction(a);
    }
    connect(groups, &QActionGroup::triggered, this, [this](QAction* a) {
        setGrouping(a->data().toString());
        Preferences::instance().setValue(QStringLiteral("navtree_grouping"), m_grouping);
    });
    m_groupButton->setMenu(groupMenu);
    m_filter = new QLineEdit(this);
    m_filter->setObjectName(QStringLiteral("DatasetFilter"));
    m_filter->setClearButtonEnabled(true);
    m_filter->setToolTip(tr("Search for dataset names"));
    connect(m_filter, &QLineEdit::textChanged, this, &DataBrowser::setFilterText);
    auto* options = new QHBoxLayout;
    options->addWidget(m_groupButton);
    auto* search = new QLabel(this);
    search->setPixmap(icon(QStringLiteral("kde-search-jss")).pixmap(18, 18));
    options->addWidget(search);
    options->addWidget(m_filter, 1);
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
    if (!checkable) {
        // Feusz (dataset_editor.md E9): F2 renames, in the row
        m_view->setEditTriggers(QAbstractItemView::EditKeyPressed);
        auto* rename = new QAction(tr("&Rename"), m_view);
        rename->setShortcut(QKeySequence(Qt::Key_F2));
        rename->setShortcutContext(Qt::WidgetShortcut);
        connect(rename, &QAction::triggered, this, &DataBrowser::editName);
        m_view->addAction(rename);
        // (dataset_editor.md §4) its values shown in the Data mode
        connect(m_view, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
            if (const QString n = item->data(Name, kNameRole).toString(); !n.isEmpty())
                emit editDataRequested(n);
        });
    } else {
        m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    }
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
    layout->addLayout(options);
    layout->addWidget(m_view);

    connect(m_doc, &Document::changed, this, &DataBrowser::rebuild);
    connect(m_view, &QTreeWidget::itemSelectionChanged, this, &DataBrowser::emitSelected);
    connect(m_view, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        const QString was = item->data(Name, kNameRole).toString();
        if (!m_checkable && column == Name && !was.isEmpty() && item->text(Name) != was) {
            // (after the editor is done: renaming rebuilds the list)
            const QString to = item->text(Name);
            QMetaObject::invokeMethod(
                this,
                [this, was, to] {
                    if (!renameDataset(was, to))
                        rebuild(); // (the old name back)
                },
                Qt::QueuedConnection);
            return;
        }
        if (!m_checkable || column != Name || was.isEmpty())
            return;
        const QString name = item->text(Name);
        m_checked.removeAll(name);
        if (item->checkState(Name) == Qt::Checked)
            m_checked << name;
    });
    rebuild();
}

QList<QTreeWidgetItem*> DataBrowser::datasetItems() const {
    QList<QTreeWidgetItem*> out;
    for (QTreeWidgetItemIterator it(m_view); *it; ++it)
        if (!(*it)->data(Name, kNameRole).toString().isEmpty())
            out << *it;
    return out;
}

void DataBrowser::setGrouping(const QString& grouping) {
    if (grouping == m_grouping)
        return;
    m_grouping = grouping;
    for (QAction* a : m_groupButton->menu()->actions())
        a->setChecked(a->data().toString() == grouping);
    rebuild();
}

void DataBrowser::setFilterText(const QString& text) {
    if (m_filter->text() != text)
        m_filter->setText(text); // (comes back here)
    else
        rebuild();
}

QStringList DataBrowser::selectedNames() const {
    QStringList names;
    for (const QTreeWidgetItem* i : m_view->selectedItems()) {
        const QString n = i->data(Name, kNameRole).toString();
        if (!n.isEmpty() && !names.contains(n))
            names << n;
    }
    names.sort();
    return names;
}

void DataBrowser::select(const QStringList& names) {
    {
        const QSignalBlocker block(m_view);
        m_view->clearSelection();
        QTreeWidgetItem* first = nullptr;
        for (QTreeWidgetItem* item : datasetItems()) {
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
    for (QTreeWidgetItem* item : datasetItems()) {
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
    // Veusz makeGrpTree(): the groups, sorted, each with its datasets
    std::map<QString, QTreeWidgetItem*> groups;
    auto groupItem = [&](const QString& key, const QString& file) {
        auto& g = groups[key];
        if (!g) {
            g = new QTreeWidgetItem;
            // (Veusz FilenameNode: the file's name, the path as tip)
            g->setText(Name, file.isEmpty() || file == QLatin1String("/")
                                 ? key
                                 : QFileInfo(file).fileName());
            g->setToolTip(Name, file.isEmpty() ? QString() : file);
            g->setData(Name, kFileRole, file);
            QFont f = g->font(Name);
            f.setBold(true);
            g->setFont(Name, f);
            g->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            g->setFirstColumnSpanned(true);
        }
        return g;
    };
    const QString filter = m_filter->text();
    for (const auto& [name, entry] : m_doc->datasets()) {
        const Dataset& ds = *entry.dataset;
        const QString size = sizeText(*m_doc->evaluated(name));
        const QString file = linkFile(entry);
        // Veusz datasetFilterOut(): the text in its name, size, type,
        // file or tags
        if (!filter.isEmpty()) {
            bool keep = name.contains(filter) || size.contains(filter) ||
                        typeName(ds).contains(filter) || file.contains(filter);
            for (const QString& t : entry.tags)
                keep = keep || t.contains(filter);
            if (!keep)
                continue;
        }
        QList<QTreeWidgetItem*> parents;
        if (m_grouping == QLatin1String("filename"))
            parents << groupItem(file, file);
        else if (m_grouping == QLatin1String("type"))
            parents << groupItem(typeName(ds), QString());
        else if (m_grouping == QLatin1String("size"))
            parents << groupItem(size, QString());
        else if (m_grouping == QLatin1String("tags")) {
            if (entry.tags.isEmpty())
                parents << groupItem(tr("None"), QString());
            for (const QString& t : entry.tags)
                parents << groupItem(t, QString());
        } else
            parents << nullptr;
        for (QTreeWidgetItem* parent : parents) {
            auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_view);
            item->setData(Name, kNameRole, name);
            item->setText(Name, name);
            item->setText(Dims, ds.dimensions() < 0 ? tr("nD") : QString::number(ds.dimensions()));
            item->setText(Type, ds.dataType());
            item->setText(Size, sizeText(*m_doc->evaluated(name)));
            item->setText(Tags, entry.tags.join(QLatin1Char(' ')));
            item->setSelected(selected.contains(name));
            if (!m_checkable)
                item->setFlags(item->flags() | Qt::ItemIsEditable);
            if (m_checkable)
                item->setCheckState(Name, m_checked.contains(name) ? Qt::Checked : Qt::Unchecked);
        }
    }
    for (const auto& [key, g] : groups) {
        m_view->addTopLevelItem(g);
        g->setExpanded(true);
    }
    m_view->setRootIsDecorated(!groups.empty());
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
    QStringList files;
    for (const QTreeWidgetItem* i : m_view->selectedItems())
        if (const QString f = i->data(Name, kFileRole).toString();
            !f.isEmpty() && f != QLatin1String("/"))
            files << f;
    // (Veusz: Paste whenever the clipboard has datasets)
    const QMimeData* clip = QGuiApplication::clipboard()->mimeData();
    const bool canPaste = clip && clip->hasFormat(QLatin1String(kDataMimeType));
    if (names.isEmpty() && files.isEmpty() && !canPaste)
        return nullptr;
    auto* menu = new QMenu(this);
    if (names.isEmpty()) {
        if (!files.isEmpty())
            fileMenu(menu, files);
        if (canPaste)
            menu->addAction(tr("Paste"), this, &DataBrowser::paste);
        return menu;
    }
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
        (DataEditor::canRecreate(*m_doc, n) ? recreate : plain) << n;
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
    if (names.size() == 1)
        menu->addAction(tr("Rename"), QKeySequence(Qt::Key_F2), this, &DataBrowser::editName);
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
    menu->addAction(tr("Copy"), this, &DataBrowser::copySelected);

    // the settings it could be used in
    if (names.size() == 1) {
        QMenu* useAs = menu->addMenu(tr("Use as"));
        for (const QString& path : useAsPaths(names.front()))
            useAs->addAction(path, this, [apply, path, name = names.front()] {
                apply(OperationSettingSet::value(path, name));
            });
    }
    if (canPaste)
        menu->addAction(tr("Paste"), this, &DataBrowser::paste);
    return menu;
}

void DataBrowser::copySelected() {
    // Veusz _copy(): generateDatasetsMime()
    const QStringList names = selectedNames();
    if (names.isEmpty())
        return;
    auto* mime = new QMimeData;
    mime->setText(datasetsPlainText(*m_doc, names));
    mime->setData(QLatin1String(kDataMimeType), datasetsMimeText(*m_doc, names).toUtf8());
    QGuiApplication::clipboard()->setMimeData(mime);
}

void DataBrowser::paste() {
    // Veusz _paste(): OperationDataPaste
    const QMimeData* clip = QGuiApplication::clipboard()->mimeData();
    if (!clip || !clip->hasFormat(QLatin1String(kDataMimeType)))
        return;
    try {
        pasteDatasets(*m_doc, QString::fromUtf8(clip->data(QLatin1String(kDataMimeType))));
    } catch (const Error& e) {
        emit errorMessage(e.message());
    }
}

void DataBrowser::fileMenu(QMenu* menu, const QStringList& files) {
    // Veusz filenameContextMenu(): the datasets linked to the files
    auto linkedTo = [this, files] {
        QStringList out;
        for (const auto& [n, entry] : m_doc->datasets())
            if (entry.link && files.contains(entry.link->filename()))
                out << n;
        return out;
    };
    menu->addAction(tr("Reload"), this, [this, files] { emit reloadRequested(files); });
    menu->addAction(tr("Unlink all"), this, [this, linkedTo] {
        auto op = std::make_unique<OperationMultiple>(tr("unlink by file"));
        for (const QString& n : linkedTo())
            op->add(std::make_unique<OperationDatasetUnlink>(n));
        try {
            m_doc->applyOperation(std::move(op));
        } catch (const Error& e) {
            emit errorMessage(e.message());
        }
    });
    menu->addAction(tr("Delete all"), this, [this, linkedTo] {
        OperationDatasetsSet::Datasets sets;
        for (const QString& n : linkedTo())
            sets[n] = nullptr;
        try {
            m_doc->applyOperation(
                std::make_unique<OperationDatasetsSet>(std::move(sets), tr("delete by file")));
        } catch (const Error& e) {
            emit errorMessage(e.message());
        }
    });
}

void DataBrowser::editName() {
    QTreeWidgetItem* item = m_view->currentItem();
    if (!item || !item->isSelected() || item->data(Name, kNameRole).toString().isEmpty())
        return;
    m_view->editItem(item, Name);
}

namespace {

// The references, one per line, for the user
QString referenceList(const std::vector<DatasetReference>& refs) {
    QStringList lines;
    for (const DatasetReference& r : refs) {
        QString line = r.where;
        if (!r.what.isEmpty() && !r.where.endsWith(QLatin1Char('/') + r.what))
            line += QStringLiteral(" (%1)").arg(r.what);
        if (!r.changeable)
            line += QStringLiteral(" - ") + DataBrowser::tr("not changed: %1").arg(r.why);
        lines << line;
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace

bool DataBrowser::renameDataset(const QString& from, const QString& to) {
    if (from == to)
        return false;
    try {
        // (a name that cannot be used: said before asking anything)
        datasetRenameOperation(*m_doc, from, to, false);
        const std::vector<DatasetReference> refs = datasetReferences(*m_doc, from, to);
        const QString caveat = datasetRenameCaveat(*m_doc, from);
        // (references to a name that is not a dataset: they find it now)
        const size_t joined = m_doc->dataset(to) ? 0 : datasetReferences(*m_doc, to).size();
        bool references = false;
        if (!refs.empty() || !caveat.isEmpty()) {
            QMessageBox box(QMessageBox::Question, tr("Rename dataset"), QString(),
                            QMessageBox::NoButton, this);
            box.setObjectName(QStringLiteral("RenameDatasetBox"));
            QPushButton* update = nullptr;
            QPushButton* only = nullptr;
            if (!refs.empty()) {
                box.setText(tr("Dataset '%1' is used in %n place(s). Change them to use '%2'?",
                               nullptr, int(refs.size()))
                                .arg(from, to));
                box.setDetailedText(referenceList(refs));
                update = box.addButton(tr("Rename and change them"), QMessageBox::AcceptRole);
                update->setObjectName(QStringLiteral("RenameUpdate"));
                only = box.addButton(tr("Rename only"), QMessageBox::AcceptRole);
                only->setObjectName(QStringLiteral("RenameOnly"));
                box.setDefaultButton(update);
            } else {
                box.setText(tr("Rename dataset '%1' to '%2'?").arg(from, to));
                only = box.addButton(tr("Rename"), QMessageBox::AcceptRole);
                only->setObjectName(QStringLiteral("RenameOnly"));
                box.setDefaultButton(only);
            }
            box.setInformativeText(caveat);
            box.addButton(QMessageBox::Cancel);
            box.exec();
            if (box.clickedButton() != update && box.clickedButton() != only)
                return false;
            references = box.clickedButton() == update;
        }
        m_doc->applyOperation(datasetRenameOperation(*m_doc, from, to, references));
        if (joined)
            emit message(
                tr("%n place(s) that referred to '%1' now use the dataset.", nullptr, int(joined))
                    .arg(to));
        select({to});
        return true;
    } catch (const Error& e) {
        emit errorMessage(e.message());
        return false;
    }
}

void DataBrowser::deleteSelected() {
    OperationDatasetsSet::Datasets sets;
    for (const QString& n : selectedNames())
        sets[n] = nullptr;
    if (sets.empty())
        return;
    // Feusz (dataset_editor.md §7.4): told what uses them first
    std::vector<DatasetReference> refs;
    for (const auto& [n, ds] : sets)
        for (DatasetReference& r : datasetReferences(*m_doc, n))
            refs.push_back(std::move(r));
    if (!refs.empty()) {
        QMessageBox box(
            QMessageBox::Question, tr("Delete datasets"),
            tr("The datasets are used in %n place(s). Delete them?", nullptr, int(refs.size())),
            QMessageBox::Yes | QMessageBox::Cancel, this);
        box.setObjectName(QStringLiteral("DeleteDatasetBox"));
        box.setDetailedText(referenceList(refs));
        box.setDefaultButton(QMessageBox::Cancel);
        if (box.exec() != QMessageBox::Yes)
            return;
    }
    const QString descr = sets.size() == 1 ? tr("delete dataset") : tr("delete datasets");
    try {
        m_doc->applyOperation(std::make_unique<OperationDatasetsSet>(std::move(sets), descr));
    } catch (const Error& e) {
        emit errorMessage(e.message());
    }
}

} // namespace feusz::app
