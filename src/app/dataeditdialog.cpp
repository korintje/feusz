// SPDX-License-Identifier: GPL-3.0-or-later
#include "dataeditdialog.h"

#include "core/datasetedit.h"
#include "core/dates.h"
#include "core/document.h"
#include "core/error.h"
#include "core/operations.h"
#include "core/pyrepr.h"
#include "databrowser.h"
#include "datacreate2ddialog.h"
#include "datacreatedialog.h"
#include "filterdialog.h"
#include "histodatadialog.h"
#include "plugindialog.h"
#include "render/data2d.h"
#include "tabletext.h"

#include <QAbstractTableModel>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QTableView>
#include <QVBoxLayout>

#include <cmath>
#include <functional>
#include <tuple>

namespace feusz::app {

namespace {

// Veusz uiConvertToDataItem() for numbers: text in the user's locale
std::optional<double> uiNumber(const QVariant& value) {
    if (value.metaType().id() == QMetaType::QString) {
        bool ok = false;
        const double v = QLocale().toDouble(value.toString(), &ok);
        return ok ? std::optional(v) : std::nullopt;
    }
    bool ok = false;
    const double v = value.toDouble(&ok);
    return ok ? std::optional(v) : std::nullopt;
}

// Veusz DatasetDateTimeBase.uiConvertToDataItem(): a date, or else a
// number of seconds, or else NaN
double uiDate(const QVariant& value) {
    const QString text = value.toString();
    double v = dateStringToDate(text);
    if (!std::isfinite(v)) {
        bool ok = false;
        const double d = QLocale::c().toDouble(text.trimmed(), &ok);
        if (ok)
            v = d;
    }
    return v;
}

// The base of the editor's table models: the document's changes as
// layout changes, so that the view keeps its current cell (as Veusz'
// models emit layoutChanged)
class TableModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit TableModel(Document* doc, QObject* parent) : QAbstractTableModel(parent), m_doc(doc) {
        connect(doc, &Document::aboutToChange, this, [this] { emit layoutAboutToBeChanged(); });
        connect(doc, &Document::changed, this, &TableModel::finishChange);
        connect(doc, &Document::changeAborted, this, &TableModel::finishChange);
    }

    // `text` typed into the cell at `row` and `column`, which may be the
    // row after the last (or further, where the model adds rows up to it),
    // in a batch of the document (pasting)
    bool pasteCell(int row, int column, const QString& text) {
        if (column < 0 || column >= columnCount() || row < 0)
            return false;
        const bool done = setData(createIndex(row, column), text, Qt::EditRole);
        refresh(); // (rows added: the batch tells the view at its end)
        return done;
    }

protected:
    // apply an operation, false if it failed
    bool apply(std::unique_ptr<Operation> op) {
        try {
            m_doc->applyOperation(std::move(op));
            return true;
        } catch (const Error&) {
            return false;
        }
    }
    std::shared_ptr<const Dataset> stored(const QString& name) const {
        return m_doc->dataset(name);
    }
    std::shared_ptr<const Dataset> values(const QString& name) const {
        return m_doc->evaluated(name);
    }
    Qt::ItemFlags editFlags(const QModelIndex& index, const QString& name) const {
        Qt::ItemFlags f = QAbstractTableModel::flags(index);
        const auto ds = stored(name);
        if (ds && datasetEditable(*ds))
            f |= Qt::ItemIsEditable;
        return f;
    }
    virtual void refresh() {}

    Document* m_doc;

private:
    void finishChange() {
        refresh();
        // indexes beyond the new size are dropped
        const int rows = rowCount(), columns = columnCount();
        for (const QModelIndex& i : persistentIndexList())
            if (i.row() >= rows || i.column() >= columns)
                changePersistentIndex(i, QModelIndex());
        emit layoutChanged();
    }
};

// A column's value of a 1D dataset's values, for display
QVariant cell(const Dataset& ds, int column, qsizetype row) {
    if (row < 0 || row >= ds.size())
        return {};
    if (const auto* d = dynamic_cast<const Dataset1D*>(&ds)) {
        const std::optional<Column>* cols[] = {nullptr, &d->serr(), &d->nerr(), &d->perr()};
        if (column == 0)
            return d->data()[size_t(row)];
        if (column < 4 && *cols[column])
            return (**cols[column])[size_t(row)];
        return {};
    }
    if (column != 0)
        return {};
    if (const auto* t = dynamic_cast<const DatasetText*>(&ds))
        return t->data()[row];
    if (const auto* t = dynamic_cast<const DatasetDateTime*>(&ds))
        return dateFloatToString(t->data()[size_t(row)]);
    return {};
}

QString columnLabel(const Dataset& ds, int column) {
    static const char* const labels[] = {"Data", "Sym. errors", "Neg. errors", "Pos. errors"};
    return dynamic_cast<const Dataset1D*>(&ds) && column < 4 ? QObject::tr(labels[column])
                                                             : QObject::tr("Data");
}

// Veusz uiConvertToDataItem(): the value typed for a cell of `ds`
std::optional<QVariant> uiValue(const Dataset& ds, const QVariant& value) {
    if (dynamic_cast<const DatasetText*>(&ds))
        return value.toString();
    if (dynamic_cast<const DatasetDateTime*>(&ds))
        return uiDate(value);
    if (const auto v = uiNumber(value))
        return *v;
    return std::nullopt;
}

// Veusz DatasetTableModel1D: the columns of one 1D dataset, with a
// blank row at the end for adding values
class Model1D final : public TableModel {
    Q_OBJECT

public:
    Model1D(Document* doc, QString name, QObject* parent)
        : TableModel(doc, parent), m_name(std::move(name)) {}

    int rowCount(const QModelIndex& parent = {}) const override {
        const auto ds = values(m_name);
        return parent.isValid() || !ds ? 0 : int(ds->size()) + 1;
    }
    int columnCount(const QModelIndex& parent = {}) const override {
        const auto ds = values(m_name);
        return parent.isValid() || !ds ? 0 : datasetedit::columnCount(*ds);
    }
    QVariant data(const QModelIndex& index, int role) const override {
        if (role != Qt::DisplayRole && role != Qt::EditRole)
            return {};
        const auto ds = values(m_name);
        return ds ? cell(*ds, index.column(), index.row()) : QVariant();
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        const auto ds = values(m_name);
        if (!ds || role != Qt::DisplayRole)
            return {};
        if (orientation == Qt::Horizontal)
            return columnLabel(*ds, section);
        return section == ds->size() ? QVariant(QStringLiteral("+")) : QVariant(section + 1);
    }
    Qt::ItemFlags flags(const QModelIndex& index) const override {
        return index.isValid() ? editFlags(index, m_name) : Qt::ItemIsEnabled;
    }
    bool setData(const QModelIndex& index, const QVariant& value, int role) override {
        // Veusz setData(): adds the column or row if needed
        const auto ds = stored(m_name);
        if (!index.isValid() || role != Qt::EditRole || !ds)
            return false;
        const auto v = uiValue(*ds, value);
        if (!v)
            return false;
        try {
            return apply(std::make_unique<OperationDatasetEdit>(
                m_name, datasetedit::withValue(*ds, index.column(), index.row(), *v),
                tr("set value")));
        } catch (const Error&) {
            return false;
        }
    }
    bool insertRows(int row, int count, const QModelIndex& = {}) override {
        const auto ds = stored(m_name);
        try {
            return ds && apply(std::make_unique<OperationDatasetEdit>(
                             m_name, datasetedit::withRowsInserted(*ds, row, count),
                             tr("insert dataset row")));
        } catch (const Error&) {
            return false;
        }
    }
    bool removeRows(int row, int count, const QModelIndex& = {}) override {
        const auto ds = stored(m_name);
        try {
            return ds && apply(std::make_unique<OperationDatasetEdit>(
                             m_name, datasetedit::withRowsDeleted(*ds, row, count),
                             tr("delete dataset row")));
        } catch (const Error&) {
            return false;
        }
    }

private:
    QString m_name;
};

// Veusz DatasetTableModelMulti: the columns of several 1D datasets side
// by side
class ModelMulti final : public TableModel {
    Q_OBJECT

public:
    ModelMulti(Document* doc, QStringList names, QObject* parent)
        : TableModel(doc, parent), m_names(std::move(names)) {
        refresh();
    }

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : m_rows;
    }
    int columnCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : int(m_columns.size());
    }
    QVariant data(const QModelIndex& index, int role) const override {
        if ((role != Qt::DisplayRole && role != Qt::EditRole) || !valid(index))
            return {};
        const Col& c = m_columns[size_t(index.column())];
        const auto ds = values(c.name);
        return ds ? cell(*ds, c.column, index.row()) : QVariant();
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (role != Qt::DisplayRole)
            return {};
        if (orientation == Qt::Horizontal) {
            if (section < 0 || section >= int(m_columns.size()))
                return {};
            const Col& c = m_columns[size_t(section)];
            const auto ds = values(c.name);
            return ds ? c.name + QLatin1Char('\n') + columnLabel(*ds, c.column) : QVariant();
        }
        return section == m_rows - 1 ? QVariant(QStringLiteral("+")) : QVariant(section + 1);
    }
    Qt::ItemFlags flags(const QModelIndex& index) const override {
        return valid(index) ? editFlags(index, m_columns[size_t(index.column())].name)
                            : Qt::ItemIsEnabled;
    }
    bool setData(const QModelIndex& index, const QVariant& value, int role) override {
        // Veusz setData(): rows are added up to the one edited
        if (!valid(index) || role != Qt::EditRole)
            return false;
        const Col& c = m_columns[size_t(index.column())];
        auto ds = stored(c.name);
        if (!ds)
            return false;
        const auto v = uiValue(*ds, value);
        if (!v)
            return false;
        try {
            if (index.row() > ds->size())
                ds = datasetedit::withRowsInserted(*ds, ds->size(), index.row() - ds->size());
            return apply(std::make_unique<OperationDatasetEdit>(
                c.name, datasetedit::withValue(*ds, c.column, index.row(), *v), tr("set value")));
        } catch (const Error&) {
            return false;
        }
    }
    bool insertRows(int row, int count, const QModelIndex& = {}) override {
        return editRows(row, count, true);
    }
    bool removeRows(int row, int count, const QModelIndex& = {}) override {
        return editRows(row, count, false);
    }

protected:
    // Veusz updateCounts()
    void refresh() override {
        m_columns.clear();
        m_rows = 0;
        for (const QString& name : m_names) {
            const auto ds = values(name);
            if (!ds || ds->dimensions() != 1)
                continue;
            m_rows = std::max(m_rows, int(ds->size()) + 1);
            // (the columns that exist)
            m_columns.push_back({name, 0});
            if (const auto* d = dynamic_cast<const Dataset1D*>(ds.get())) {
                const bool has[] = {bool(d->serr()), bool(d->nerr()), bool(d->perr())};
                for (int c = 1; c < 4; ++c)
                    if (has[c - 1])
                        m_columns.push_back({name, c});
            }
        }
    }

private:
    struct Col {
        QString name;
        int column;
    };
    bool valid(const QModelIndex& index) const {
        return index.isValid() && index.column() < int(m_columns.size());
    }
    // Veusz insertRows(), removeRows(): the datasets reaching `row`
    bool editRows(int row, int count, bool insert) {
        auto op =
            std::make_unique<OperationMultiple>(insert ? tr("insert rows") : tr("delete rows"));
        for (const QString& name : m_names) {
            const auto ds = stored(name);
            if (!ds || ds->dimensions() != 1 || !datasetEditable(*ds) || ds->size() < row)
                continue;
            op->add(std::make_unique<OperationDatasetEdit>(
                name,
                insert ? datasetedit::withRowsInserted(*ds, row, count)
                       : datasetedit::withRowsDeleted(*ds, row, count),
                op->description()));
        }
        return !op->isEmpty() && apply(std::move(op));
    }

    QStringList m_names;
    std::vector<Col> m_columns;
    int m_rows = 0;
};

// Veusz DatasetTableModel2D: the grid with the highest y at the top; the
// headers give pixel numbers and centres, tool tips the pixels' edges
class Model2D final : public TableModel {
    Q_OBJECT

public:
    Model2D(Document* doc, QString name, QObject* parent)
        : TableModel(doc, parent), m_name(std::move(name)) {
        refresh();
    }

    int rowCount(const QModelIndex& parent = {}) const override {
        const auto d = grid();
        return parent.isValid() || !d ? 0 : int(d->rowCount());
    }
    int columnCount(const QModelIndex& parent = {}) const override {
        const auto d = grid();
        return parent.isValid() || !d ? 0 : int(d->columnCount());
    }
    QVariant data(const QModelIndex& index, int role) const override {
        const auto d = grid();
        if ((role != Qt::DisplayRole && role != Qt::EditRole) || !d || !index.isValid())
            return {};
        return d->rows()[size_t(d->rowCount() - index.row() - 1)][size_t(index.column())];
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        const bool x = orientation == Qt::Horizontal;
        const std::vector<double>& cent = x ? m_xcent : m_ycent;
        const std::vector<double>& edge = x ? m_xedge : m_yedge;
        const int n = int(cent.size());
        if (section < 0 || section >= n || edge.size() != cent.size() + 1)
            return {};
        // (y upside down: high y at the top)
        const int i = x ? section : n - section - 1;
        // (Veusz numbers the x pixels as it does the y ones, from the
        // right: len(ycent)-section; here they are counted from the left)
        if (role == Qt::DisplayRole)
            return QStringLiteral("%1 (%2)").arg(i + 1).arg(uiFloatToString(cent[size_t(i)], 4));
        if (role == Qt::ToolTipRole)
            return QStringLiteral("%1–%2").arg(uiFloatToString(edge[size_t(i)]),
                                               uiFloatToString(edge[size_t(i) + 1]));
        return {};
    }
    Qt::ItemFlags flags(const QModelIndex& index) const override {
        return index.isValid() ? editFlags(index, m_name) : Qt::ItemIsEnabled;
    }
    bool setData(const QModelIndex& index, const QVariant& value, int role) override {
        const auto d = std::dynamic_pointer_cast<const Dataset2D>(stored(m_name));
        const auto v = uiNumber(value);
        if (!index.isValid() || role != Qt::EditRole || !d || !v || !datasetEditable(*d))
            return false;
        try {
            return apply(std::make_unique<OperationDatasetEdit>(
                m_name,
                datasetedit::with2DValue(*d, d->rowCount() - index.row() - 1, index.column(), *v),
                tr("change 2D dataset value")));
        } catch (const Error&) {
            return false;
        }
    }

protected:
    // Veusz updatePixelCoords()
    void refresh() override {
        m_xcent.clear();
        m_ycent.clear();
        m_xedge.clear();
        m_yedge.clear();
        if (const auto d = grid()) {
            m_xcent = render::pixelCentres(d->xAxis(), d->columnCount());
            m_ycent = render::pixelCentres(d->yAxis(), d->rowCount());
            m_xedge = render::pixelEdges(d->xAxis(), d->columnCount());
            m_yedge = render::pixelEdges(d->yAxis(), d->rowCount());
        }
    }

private:
    std::shared_ptr<const Dataset2D> grid() const {
        return std::dynamic_pointer_cast<const Dataset2D>(values(m_name));
    }

    QString m_name;
    std::vector<double> m_xcent, m_ycent, m_xedge, m_yedge;
};

// Veusz DatasetTableModelND: the values in order, with their indices
class ModelND final : public TableModel {
    Q_OBJECT

public:
    ModelND(Document* doc, QString name, QObject* parent)
        : TableModel(doc, parent), m_name(std::move(name)) {}

    int rowCount(const QModelIndex& parent = {}) const override {
        const auto d = array();
        return parent.isValid() || !d ? 0 : int(d->size());
    }
    int columnCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() || !array() ? 0 : 1;
    }
    QVariant data(const QModelIndex& index, int role) const override {
        const auto d = array();
        if (role != Qt::DisplayRole || !d || !index.isValid() || index.row() >= d->size())
            return {};
        return d->data()[size_t(index.row())];
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        const auto d = array();
        if (role != Qt::DisplayRole || !d)
            return {};
        if (orientation == Qt::Horizontal)
            return tr("Value");
        // N.unravel_index(), counted from 1
        QStringList idx;
        qsizetype rest = section;
        for (auto it = d->shape().rbegin(); it != d->shape().rend(); ++it) {
            const qsizetype n = std::max<qsizetype>(*it, 1);
            idx.prepend(QString::number(rest % n + 1));
            rest /= n;
        }
        return idx.join(QLatin1Char(','));
    }

private:
    std::shared_ptr<const DatasetND> array() const {
        return std::dynamic_pointer_cast<const DatasetND>(values(m_name));
    }

    QString m_name;
};

// Veusz ViewDelegate: numbers edited as text, as uiFloatToString() gives
// them (not with a spin box)
class ViewDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option,
                          const QModelIndex& index) const override {
        if (index.data().metaType().id() == QMetaType::Double)
            return new QLineEdit(parent);
        return QStyledItemDelegate::createEditor(parent, option, index);
    }
    void setEditorData(QWidget* editor, const QModelIndex& index) const override {
        const QVariant v = index.data();
        if (auto* e = qobject_cast<QLineEdit*>(editor); e && v.metaType().id() == QMetaType::Double)
            e->setText(uiFloatToString(v.toDouble()));
        else
            QStyledItemDelegate::setEditorData(editor, index);
    }
};

} // namespace

DataEditDialog::DataEditDialog(Document* doc, QWidget* parent)
    : QDialog(parent), m_doc(doc), m_browser(new DataBrowser(doc, this)),
      m_table(new QTableView(this)), m_linked(new QPlainTextEdit(this)) {
    setObjectName(QStringLiteral("DataEditDialog"));
    setWindowTitle(tr("Dataset editor"));
    m_browser->setToolTip(tr("Select multiple datasets to edit simultaneously"));
    m_table->setObjectName(QStringLiteral("DataTable"));
    m_table->setItemDelegate(new ViewDelegate(m_table));

    // actions for the table
    const std::tuple<QString, QKeySequence, std::function<void()>> actions[] = {
        {tr("Copy"), QKeySequence::Copy, [this] { copyCells(); }},
        {tr("Copy with names"), {}, [this] { copyCells(true); }},
        {tr("Paste"), QKeySequence::Paste, [this] { pasteCells(); }},
        {tr("Delete row"), {}, [this] { deleteRow(); }},
        {tr("Insert row"), {}, [this] { insertRow(); }},
    };
    for (const auto& [text, key, slot] : actions) {
        auto* a = new QAction(text, m_table);
        a->setShortcut(key);
        a->setShortcutContext(Qt::WidgetShortcut);
        connect(a, &QAction::triggered, this, slot);
        m_table->addAction(a);
    }
    m_table->setContextMenuPolicy(Qt::ActionsContextMenu);

    // (not looking editable)
    m_linked->setObjectName(QStringLiteral("LinkedInfo"));
    m_linked->setReadOnly(true);
    m_linked->setFrameShape(QFrame::NoFrame);
    m_linked->viewport()->setBackgroundRole(QPalette::Window);
    m_linked->setMaximumHeight(fontMetrics().height() * 4);
    m_unlink = new QPushButton(tr("Unlink"), this);
    m_unlink->setObjectName(QStringLiteral("UnlinkButton"));
    m_unlink->setToolTip(tr("Remove any links to the file or other datasets"));
    connect(m_unlink, &QPushButton::clicked, this, &DataEditDialog::unlinkDatasets);
    m_edit = new QPushButton(tr("Edit"), this);
    m_edit->setObjectName(QStringLiteral("EditButton"));
    m_edit->setToolTip(tr("Edit the expressions or ranges that made the dataset"));
    connect(m_edit, &QPushButton::clicked, this, [this] {
        // Veusz slotDatasetEdit(): each that can be re-edited
        for (const QString& n : m_browser->selectedNames())
            if (canRecreate(*m_doc, n))
                emit editRequested(n);
    });

    auto* right = new QWidget(this);
    auto* rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->addWidget(m_table, 1);
    auto* linkRow = new QHBoxLayout;
    linkRow->addWidget(m_linked, 1);
    auto* linkButtons = new QVBoxLayout;
    linkButtons->addWidget(m_edit);
    linkButtons->addWidget(m_unlink);
    linkButtons->addStretch(1);
    linkRow->addLayout(linkButtons);
    rl->addLayout(linkRow);

    auto* splitter = new QSplitter(this);
    splitter->addWidget(m_browser);
    splitter->addWidget(right);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 4);

    m_delete = new QPushButton(tr("&Delete"), this);
    m_delete->setObjectName(QStringLiteral("DeleteButton"));
    connect(m_delete, &QPushButton::clicked, this, &DataEditDialog::deleteDatasets);
    m_duplicate = new QPushButton(tr("D&uplicate"), this);
    m_duplicate->setObjectName(QStringLiteral("DuplicateButton"));
    connect(m_duplicate, &QPushButton::clicked, this, &DataEditDialog::duplicateDatasets);
    auto* newButton = new QPushButton(tr("New"), this);
    newButton->setObjectName(QStringLiteral("NewButton"));
    auto* newMenu = new QMenu(newButton);
    const QString kinds[] = {tr("Numerical dataset"), tr("Text dataset"), tr("Date/time dataset")};
    for (int k = 0; k < 3; ++k)
        connect(newMenu->addAction(kinds[k]), &QAction::triggered, this,
                [this, k] { newDataset(k); });
    newButton->setMenu(newMenu);
    auto* createButton = new QPushButton(tr("Crea&te…"), this);
    createButton->setObjectName(QStringLiteral("CreateButton"));
    connect(createButton, &QPushButton::clicked, this, &DataEditDialog::createRequested);
    auto* importButton = new QPushButton(tr("&Import…"), this);
    importButton->setObjectName(QStringLiteral("ImportButton"));
    connect(importButton, &QPushButton::clicked, this, &DataEditDialog::importRequested);
    auto* close = new QPushButton(tr("&Close"), this);
    connect(close, &QPushButton::clicked, this, &QDialog::close);

    auto* buttons = new QHBoxLayout;
    for (QPushButton* b : {m_delete, m_duplicate, newButton, createButton, importButton})
        buttons->addWidget(b);
    buttons->addStretch(1);
    buttons->addWidget(close);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(splitter, 1);
    layout->addLayout(buttons);
    resize(800, 500);

    connect(m_browser, &DataBrowser::selectedChanged, this, &DataEditDialog::datasetsSelected);
    connect(m_doc, &Document::changed, this, &DataEditDialog::updateButtons);
    // the first dataset, if any
    if (!m_doc->datasets().empty())
        selectDatasets({m_doc->datasets().begin()->first});
    else
        datasetsSelected({});
}

DataEditDialog::~DataEditDialog() = default;

bool DataEditDialog::canRecreate(const Document& doc, const QString& name) {
    return DataCreateDialog::canReEdit(doc, name) || DataCreate2DDialog::canReEdit(doc, name) ||
           HistoDataDialog::canReEdit(doc, name) || FilterDialog::canReEdit(doc, name) ||
           !PluginDialog::pluginOf(doc, name).isEmpty();
}

void DataEditDialog::selectDatasets(const QStringList& names) {
    m_browser->select(names);
    datasetsSelected(m_browser->selectedNames());
}

void DataEditDialog::datasetsSelected(const QStringList& names) {
    // Veusz slotDatasetsSelected(): a model for the datasets' kind
    if (names == m_names && m_table->model())
        return;
    m_names = names;
    QAbstractItemModel* model = nullptr;
    if (names.size() == 1) {
        const auto ds = m_doc->dataset(names[0]);
        if (ds && ds->dimensions() == 1)
            model = new Model1D(m_doc, names[0], this);
        else if (ds && ds->dimensions() == 2)
            model = new Model2D(m_doc, names[0], this);
        else if (ds && ds->dimensions() == -1)
            model = new ModelND(m_doc, names[0], this);
    } else if (names.size() > 1) {
        model = new ModelMulti(m_doc, names, this);
    }
    for (QAction* a : m_table->actions())
        a->setEnabled(model != nullptr);
    QAbstractItemModel* old = m_table->model();
    m_table->setModel(model);
    if (old)
        old->deleteLater();
    updateButtons();
}

void DataEditDialog::updateButtons() {
    // Veusz setUnlinkState()
    QStringList info;
    bool canUnlink = false, canEdit = false;
    for (const QString& name : m_names) {
        const auto it = m_doc->datasets().find(name);
        if (it == m_doc->datasets().end())
            continue;
        canUnlink = canUnlink || datasetCanUnlink(it->second);
        canEdit = canEdit || canRecreate(*m_doc, name);
        if (m_names.size() > 1)
            info << name;
        info << datasetLinkedInformation(*m_doc, name);
    }
    m_unlink->setEnabled(canUnlink);
    m_edit->setVisible(canEdit);
    m_linked->setPlainText(info.join(QLatin1Char('\n')));
    m_delete->setEnabled(!m_names.isEmpty());
    m_duplicate->setEnabled(!m_names.isEmpty());
}

void DataEditDialog::apply(std::unique_ptr<Operation> op) {
    try {
        m_doc->applyOperation(std::move(op));
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Feusz"), e.message());
    }
}

void DataEditDialog::deleteDatasets() {
    OperationDatasetsSet::Datasets sets;
    for (const QString& n : m_browser->selectedNames())
        sets[n] = nullptr;
    if (!sets.empty())
        apply(std::make_unique<OperationDatasetsSet>(std::move(sets), tr("delete datasets")));
}

void DataEditDialog::unlinkDatasets() {
    // Veusz slotDatasetUnlink()
    auto op = std::make_unique<OperationMultiple>(tr("unlink datasets"));
    for (const QString& n : m_browser->selectedNames())
        if (const auto it = m_doc->datasets().find(n);
            it != m_doc->datasets().end() && datasetCanUnlink(it->second))
            op->add(std::make_unique<OperationDatasetUnlink>(n));
    if (!op->isEmpty())
        apply(std::move(op));
}

void DataEditDialog::duplicateDatasets() {
    // Veusz slotDatasetDuplicate(): copies named name_2, name_3, ...
    // without links or tags
    OperationDatasetsSet::Datasets sets;
    for (const QString& n : m_browser->selectedNames()) {
        QString copy;
        for (int i = 2;; ++i) {
            copy = QStringLiteral("%1_%2").arg(n).arg(i);
            if (!m_doc->datasets().count(copy))
                break;
        }
        sets[copy] = datasetCopy(*m_doc, n);
    }
    if (!sets.empty())
        apply(std::make_unique<OperationDatasetsSet>(std::move(sets), tr("duplicate datasets")));
}

void DataEditDialog::newDataset(int kind) {
    // Veusz newDataset(): "new dataset", "new dataset 1", ...
    QString name = tr("new dataset");
    for (int i = 1; m_doc->datasets().count(name); ++i)
        name = tr("new dataset %1").arg(i);
    std::shared_ptr<const Dataset> ds;
    if (kind == 0)
        ds = std::make_shared<Dataset1D>(Column{0.0});
    else if (kind == 1)
        ds = std::make_shared<DatasetText>(QStringList{QString()});
    else
        ds = std::make_shared<DatasetDateTime>(Column{});
    apply(OperationDatasetsSet::one(name, ds));
    selectDatasets({name});
}

void DataEditDialog::copyCells(bool names) {
    // Veusz slotCopy(): the selected cells, rows by lines and cells by
    // tabs, numbers as Python str() gives them (all their digits). Feusz
    // leaves empty cells blank where Veusz writes None, so that
    // spreadsheets see no value, and adds an HTML table (E12).
    QAbstractItemModel* model = m_table->model();
    if (!model)
        return;
    QModelIndexList indexes = m_table->selectionModel()->selectedIndexes();
    if (indexes.isEmpty())
        return;
    std::sort(indexes.begin(), indexes.end(), [](const QModelIndex& a, const QModelIndex& b) {
        return std::pair(a.row(), a.column()) < std::pair(b.row(), b.column());
    });
    TableCells rows;
    int last = -1;
    for (const QModelIndex& i : indexes) {
        if (i.row() != last)
            rows << QStringList();
        last = i.row();
        const QVariant v = i.data();
        rows.last() << (!v.isValid()                             ? QString()
                        : v.metaType().id() == QMetaType::Double ? pyReprFloat(v.toDouble())
                                                                 : v.toString());
    }
    if (names) {
        // the columns of the first row's cells
        QStringList header;
        for (const QModelIndex& i : indexes)
            if (i.row() == indexes.front().row())
                header << model->headerData(i.column(), Qt::Horizontal)
                              .toString()
                              .replace(QLatin1Char('\n'), QLatin1Char(' '));
        rows.prepend(header);
    }
    auto* mime = new QMimeData;
    mime->setText(tableToText(rows));
    mime->setHtml(tableToHtml(rows));
    QApplication::clipboard()->setMimeData(mime);
}

void DataEditDialog::pasteCells() {
    auto* model = dynamic_cast<TableModel*>(m_table->model());
    if (!model)
        return;
    const TableCells rows =
        tableFromText(QApplication::clipboard()->text(), QLocale().decimalPoint().front());
    if (rows.isEmpty())
        return;
    // where: the current cell; one value fills the selected cells
    QModelIndexList targets;
    const QModelIndexList selected = m_table->selectionModel()->selectedIndexes();
    if (rows.size() == 1 && rows.front().size() == 1 && selected.size() > 1)
        targets = selected;
    QModelIndex at = m_table->currentIndex();
    if (!at.isValid() && !selected.isEmpty())
        at = selected.front();
    if (!at.isValid() && targets.isEmpty())
        return;
    m_doc->beginBatch(tr("paste values"));
    int refused = 0;
    if (!targets.isEmpty()) {
        for (const QModelIndex& i : targets)
            refused += !model->pasteCell(i.row(), i.column(), rows.front().front());
    } else {
        for (qsizetype r = 0; r < rows.size(); ++r)
            for (qsizetype c = 0; c < rows[r].size(); ++c)
                if (!rows[r][c].isEmpty()) // (an empty cell leaves the value)
                    refused +=
                        !model->pasteCell(at.row() + int(r), at.column() + int(c), rows[r][c]);
    }
    m_doc->endBatch();
    if (refused)
        QMessageBox::warning(this, tr("Paste"),
                             tr("%n value(s) could not be pasted (not a number, or no column "
                                "there).",
                                nullptr, refused));
}

void DataEditDialog::deleteRow() {
    if (QAbstractItemModel* model = m_table->model())
        model->removeRows(m_table->currentIndex().row(), 1);
}

void DataEditDialog::insertRow() {
    if (QAbstractItemModel* model = m_table->model())
        model->insertRows(m_table->currentIndex().row(), 1);
}

} // namespace feusz::app

#include "dataeditdialog.moc"
