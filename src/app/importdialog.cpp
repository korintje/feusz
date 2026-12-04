// SPDX-License-Identifier: GPL-3.0-or-later
#include "importdialog.h"

#include "core/commandinterface.h"
#include "core/dataset.h"
#include "core/document.h"
#include "core/error.h"
#include "core/linkedfile.h"
#include "core/readcsv.h"
#include "render/data2d.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

namespace feusz::app {

namespace {

// how much of a file previews read
constexpr qint64 kPreviewBytes = 65536;

// Veusz utils.encodings: Python's standard codecs
const QStringList& encodings() {
    static const QStringList list =
        QStringLiteral(
            "ascii big5hkscs big5 charmap cp037 cp424 cp437 cp500 cp737 cp775 cp850 cp852 cp855 "
            "cp856 cp857 cp860 cp861 cp862 cp863 cp864 cp865 cp866 cp869 cp874 cp875 cp932 cp949 "
            "cp950 cp1006 cp1026 cp1140 cp1250 cp1251 cp1252 cp1253 cp1254 cp1255 cp1256 cp1257 "
            "cp1258 euc_jis_2004 euc_jisx0213 euc_jp euc_kr gb18030 gb2312 gbk hp_roman8 hz "
            "iso2022_jp_1 iso2022_jp_2004 iso2022_jp_2 iso2022_jp_3 iso2022_jp_ext iso2022_jp "
            "iso2022_kr iso8859_10 iso8859_11 iso8859_13 iso8859_14 iso8859_15 iso8859_16 "
            "iso8859_1 "
            "iso8859_2 iso8859_3 iso8859_4 iso8859_5 iso8859_6 iso8859_7 iso8859_8 iso8859_9 johab "
            "koi8_r koi8_u latin_1 mac_arabic mac_centeuro mac_croatian mac_cyrillic mac_farsi "
            "mac_greek mac_iceland mac_latin2 mac_romanian mac_roman mac_turkish ptcp154 "
            "shift_jis_2004 shift_jis shift_jisx0213 tis_620 utf_16_be utf_16_le utf_16 utf_32_be "
            "utf_32_le utf_32 utf_7 utf_8 utf_8_sig")
            .split(QLatin1Char(' '));
    return list;
}

QComboBox* editableCombo(const QStringList& items, const QString& name, QWidget* parent) {
    auto* c = new QComboBox(parent);
    c->setEditable(true);
    c->addItems(items);
    c->setObjectName(name);
    return c;
}

QComboBox* choiceCombo(const QStringList& items, const QString& name, QWidget* parent) {
    auto* c = new QComboBox(parent);
    c->addItems(items);
    c->setObjectName(name);
    return c;
}

// Veusz dialog_standard.ImportTabStandard
class StandardTab final : public ImportTab {
public:
    explicit StandardTab(QWidget* parent) : ImportTab(parent) {
        setObjectName(QStringLiteral("StandardTab"));
        m_descriptor = editableCombo({}, QStringLiteral("Descriptor"), this);
        m_descriptor->setToolTip(
            tr("How to read the columns: names and types, e.g. \"x,+- y\" (empty: one dataset "
               "a column)"));
        m_blocks = new QCheckBox(tr("Read data in bloc&ks"), this);
        m_blocks->setObjectName(QStringLiteral("Blocks"));
        m_ignoreText = new QCheckBox(tr("I&gnore text"), this);
        m_ignoreText->setObjectName(QStringLiteral("IgnoreText"));
        m_preview = new QPlainTextEdit(this);
        m_preview->setObjectName(QStringLiteral("Preview"));
        m_preview->setReadOnly(true);
        m_preview->setLineWrapMode(QPlainTextEdit::NoWrap);

        auto* form = new QFormLayout;
        form->addRow(tr("&Descriptor"), m_descriptor);
        auto* checks = new QHBoxLayout;
        checks->addWidget(m_blocks);
        checks->addWidget(m_ignoreText);
        checks->addStretch();
        auto* layout = new QVBoxLayout(this);
        layout->addLayout(form);
        layout->addLayout(checks);
        layout->addWidget(m_preview, 1);
        reset();
    }

    QStringList fileTypes() const override {
        return {QStringLiteral(".dat"), QStringLiteral(".txt")};
    }
    void reset() override {
        m_blocks->setChecked(false);
        m_ignoreText->setChecked(true);
        m_descriptor->setEditText(QString());
    }
    bool preview(const QString& filename, const QString& encoding) override {
        // Veusz doPreview(): the start of the text
        try {
            QString text = readTextFile(filename, encoding, kPreviewBytes);
            const bool more = QFileInfo(filename).size() > kPreviewBytes || text.size() > 4096;
            text = text.left(4096) + QLatin1Char('\n');
            if (more)
                text += QStringLiteral("…\n");
            m_preview->setPlainText(text);
            return true;
        } catch (const Error&) {
            m_preview->setPlainText(QString());
            return false;
        }
    }
    QStringList import(CommandInterface& ci, const Args& a, QStringList& notes) override {
        const QStringList names =
            ci.ImportFile(a.filename, m_descriptor->currentText(), m_blocks->isChecked(), a.linked,
                          a.prefix, a.suffix, m_ignoreText->isChecked(), a.encoding);
        // failures in conversion
        const QHash<QString, int>& invalid = ci.lastInvalidConversions();
        QStringList vars = invalid.keys();
        vars.sort();
        for (const QString& var : vars)
            if (invalid.value(var) != 0)
                notes << tr("%1 conversions failed for dataset \"%2\"")
                             .arg(invalid.value(var))
                             .arg(var);
        if (!notes.isEmpty())
            notes << QString();
        return names;
    }
    void showResult(const QStringList& lines) override {
        m_preview->setPlainText(lines.join(QLatin1Char('\n')));
    }

private:
    QComboBox* m_descriptor;
    QCheckBox* m_blocks;
    QCheckBox* m_ignoreText;
    QPlainTextEdit* m_preview;
};

// Veusz dialog_csv.ImportTabCSV
class CsvTab final : public ImportTab {
public:
    explicit CsvTab(QWidget* parent) : ImportTab(parent) {
        setObjectName(QStringLiteral("CsvTab"));
        m_delimiter =
            editableCombo({QStringLiteral(","), QStringLiteral("{tab}"), QStringLiteral("{space}"),
                           QStringLiteral("|"), QStringLiteral(":"), QStringLiteral(";")},
                          QStringLiteral("Delimiter"), this);
        m_textDelimiter = editableCombo({QStringLiteral("\""), QStringLiteral("'")},
                                        QStringLiteral("TextDelimiter"), this);
        m_direction = choiceCombo({tr("Columns"), tr("Rows")}, QStringLiteral("Direction"), this);
        m_headerIgnore = new QSpinBox(this);
        m_headerIgnore->setObjectName(QStringLiteral("HeaderIgnore"));
        m_rowsIgnore = new QSpinBox(this);
        m_rowsIgnore->setObjectName(QStringLiteral("RowsIgnore"));
        for (QSpinBox* s : {m_headerIgnore, m_rowsIgnore})
            s->setRange(0, 1000000);
        m_skipWhitespace = new QCheckBox(tr("&Skip whitespace after delimiter"), this);
        m_skipWhitespace->setObjectName(QStringLiteral("SkipWhitespace"));
        m_blanks = new QCheckBox(tr("&Blanks are data"), this);
        m_blanks->setObjectName(QStringLiteral("BlanksAreData"));
        m_locale = choiceCombo({tr("System"), tr("English"), tr("European")},
                               QStringLiteral("NumericLocale"), this);
        m_dateFormat = editableCombo({QStringLiteral("YYYY-MM-DD|T|hh:mm:ss"),
                                      QStringLiteral("DD/MM/YY| |hh:mm:ss"),
                                      QStringLiteral("M/D/YY| |hh:mm:ss")},
                                     QStringLiteral("DateFormat"), this);
        m_headerMode = choiceCombo({tr("Multiple"), tr("1st row"), tr("None")},
                                   QStringLiteral("HeaderMode"), this);
        m_preview = new QTableWidget(this);
        m_preview->setObjectName(QStringLiteral("CsvPreview"));
        m_preview->setEditTriggers(QAbstractItemView::NoEditTriggers);

        auto* grid = new QGridLayout;
        const auto row = [&](int r, int c, const QString& label, QWidget* w) {
            auto* l = new QLabel(label, this);
            l->setBuddy(w);
            grid->addWidget(l, r, c * 2);
            grid->addWidget(w, r, c * 2 + 1);
        };
        row(0, 0, tr("&Delimiter"), m_delimiter);
        row(0, 1, tr("&Text delimiter"), m_textDelimiter);
        row(1, 0, tr("Di&rection"), m_direction);
        row(1, 1, tr("&Header mode"), m_headerMode);
        row(2, 0, tr("Ignore lines after &header"), m_headerIgnore);
        row(2, 1, tr("Ignore lines at t&op"), m_rowsIgnore);
        row(3, 0, tr("&Numerical format"), m_locale);
        row(3, 1, tr("D&ate format"), m_dateFormat);
        grid->addWidget(m_skipWhitespace, 4, 0, 1, 2);
        grid->addWidget(m_blanks, 4, 2, 1, 2);
        auto* layout = new QVBoxLayout(this);
        layout->addLayout(grid);
        layout->addWidget(m_preview, 1);

        connect(m_delimiter, &QComboBox::editTextChanged, this, &ImportTab::previewChanged);
        connect(m_textDelimiter, &QComboBox::editTextChanged, this, &ImportTab::previewChanged);
        connect(m_skipWhitespace, &QCheckBox::toggled, this, &ImportTab::previewChanged);
        reset();
    }

    QStringList fileTypes() const override {
        return {QStringLiteral(".csv"), QStringLiteral(".tsv")};
    }
    void reset() override {
        m_delimiter->setEditText(QStringLiteral(","));
        m_skipWhitespace->setChecked(false);
        m_textDelimiter->setEditText(QStringLiteral("\""));
        m_direction->setCurrentIndex(0);
        m_headerIgnore->setValue(0);
        m_rowsIgnore->setValue(0);
        m_blanks->setChecked(false);
        m_locale->setCurrentIndex(0);
        m_dateFormat->setEditText(QStringLiteral("YYYY-MM-DD|T|hh:mm:ss"));
        m_headerMode->setCurrentIndex(0);
    }
    // Veusz getCSVDelimiter(): with friendly names
    QString delimiter() const {
        const QString d = m_delimiter->currentText();
        if (d == QLatin1String("{tab}"))
            return QStringLiteral("\t");
        if (d == QLatin1String("{space}"))
            return QStringLiteral(" ");
        return d;
    }
    bool preview(const QString& filename, const QString& encoding) override {
        // Veusz doPreview(): the first ten rows, as read
        QTableWidget* t = m_preview;
        t->verticalHeader()->show(); // (after a result)
        t->horizontalHeader()->show();
        t->horizontalHeader()->setStretchLastSection(false);
        t->clear();
        t->setColumnCount(0);
        t->setRowCount(0);
        const QString delim = delimiter(), quote = m_textDelimiter->currentText();
        if (delim.size() != 1 || quote.size() != 1)
            return false;
        std::vector<QStringList> rows;
        try {
            QString text = readTextFile(filename, encoding, kPreviewBytes);
            const bool more = QFileInfo(filename).size() > kPreviewBytes;
            // (whole lines only, if cut)
            if (more)
                text.truncate(text.lastIndexOf(QLatin1Char('\n')) + 1);
            rows = parsePythonCsv(text, delim[0], quote[0], m_skipWhitespace->isChecked());
            if (rows.size() > 10 || more) {
                rows.resize(std::min<size_t>(rows.size(), 10));
                rows.push_back({QStringLiteral("…")});
            }
        } catch (const Error&) {
            return false;
        }
        int columns = 0;
        for (const QStringList& r : rows)
            columns = std::max(columns, int(r.size()));
        t->setColumnCount(columns);
        t->setRowCount(int(rows.size()));
        for (int r = 0; r < int(rows.size()); ++r)
            for (int c = 0; c < int(rows[size_t(r)].size()); ++c)
                t->setItem(r, c, new QTableWidgetItem(rows[size_t(r)][c]));
        return true;
    }
    QStringList import(CommandInterface& ci, const Args& a, QStringList&) override {
        CommandInterface::CsvImport args;
        CsvOptions& o = args.csv;
        o.readRows = m_direction->currentIndex() == 1;
        o.delimiter = delimiter();
        o.skipWhitespace = m_skipWhitespace->isChecked();
        o.textDelimiter = m_textDelimiter->currentText();
        o.headerIgnore = m_headerIgnore->value();
        o.rowsIgnore = m_rowsIgnore->value();
        o.blanksAreData = m_blanks->isChecked();
        // Veusz csvLocaleIndexToLocale()
        const QString locales[3] = {QLocale().name(), QStringLiteral("en_US"),
                                    QStringLiteral("de_DE")};
        o.numericLocale = locales[m_locale->currentIndex()];
        o.dateFormat = m_dateFormat->currentText();
        const char* modes[3] = {"multi", "1st", "none"};
        o.headerMode = QLatin1String(modes[m_headerMode->currentIndex()]);
        o.prefix = a.prefix;
        o.suffix = a.suffix;
        args.encoding = a.encoding;
        args.linked = a.linked;
        return ci.ImportFileCSV(a.filename, args);
    }
    void showResult(const QStringList& lines) override {
        QTableWidget* t = m_preview;
        t->verticalHeader()->hide();
        t->horizontalHeader()->hide();
        t->horizontalHeader()->setStretchLastSection(true);
        t->clear();
        t->setColumnCount(1);
        t->setRowCount(int(lines.size()));
        for (int i = 0; i < int(lines.size()); ++i)
            t->setItem(i, 0, new QTableWidgetItem(lines[i]));
    }

private:
    QComboBox* m_delimiter;
    QComboBox* m_textDelimiter;
    QComboBox* m_direction;
    QSpinBox* m_headerIgnore;
    QSpinBox* m_rowsIgnore;
    QCheckBox* m_skipWhitespace;
    QCheckBox* m_blanks;
    QComboBox* m_locale;
    QComboBox* m_dateFormat;
    QComboBox* m_headerMode;
    QTableWidget* m_preview;
};

} // namespace

QString datasetDescription(const Dataset& ds) {
    if (const auto* d = dynamic_cast<const Dataset1D*>(&ds)) {
        if (d->serr())
            return QObject::tr("1D (length %1, symmetric errors)").arg(ds.size());
        if (d->perr() || d->nerr())
            return QObject::tr("1D (length %1, asymmetric errors)").arg(ds.size());
        return QObject::tr("1D (length %1)").arg(ds.size());
    }
    if (dynamic_cast<const DatasetText*>(&ds))
        return QObject::tr("Text (length %1)").arg(ds.size());
    if (dynamic_cast<const DatasetDateTime*>(&ds))
        return QObject::tr("Date/time (length %1)").arg(ds.size());
    if (const auto* d = dynamic_cast<const Dataset2D*>(&ds)) {
        // (Python "%.4g")
        const auto [x0, x1] = render::edgeRange(d->xAxis(), d->columnCount());
        const auto [y0, y1] = render::edgeRange(d->yAxis(), d->rowCount());
        const auto g = [](double v) { return QString::number(v, 'g', 4); };
        return QObject::tr("2D (%1×%2), numeric, x=%3->%4, y=%5->%6")
            .arg(d->rowCount())
            .arg(d->columnCount())
            .arg(g(x0), g(x1), g(y0), g(y1));
    }
    if (const auto* d = dynamic_cast<const DatasetND*>(&ds)) {
        QStringList dims;
        for (qsizetype n : d->shape())
            dims << QString::number(n);
        return QObject::tr("ND (%1), numeric").arg(dims.join(QChar(0x00d7)));
    }
    return {};
}

ImportDialog::ImportDialog(Document* doc, QWidget* parent)
    : QDialog(parent), m_doc(doc), m_ci(std::make_unique<CommandInterface>(*doc)) {
    setWindowTitle(tr("Import data"));
    setObjectName(QStringLiteral("ImportDialog"));

    m_file = new QComboBox(this);
    m_file->setEditable(true);
    m_file->setObjectName(QStringLiteral("FileName"));
    m_file->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* browse = new QPushButton(tr("&Browse…"), this);
    m_encoding = choiceCombo(encodings(), QStringLiteral("Encoding"), this);

    m_tabs = new QTabWidget(this);
    m_tabs->addTab(new StandardTab(m_tabs), tr("&Standard"));
    m_tabs->addTab(new CsvTab(m_tabs), tr("CS&V"));

    m_linked = new QCheckBox(tr("&Link datasets to file"), this);
    m_linked->setObjectName(QStringLiteral("Linked"));
    m_linked->setToolTip(tr("Linked datasets are read again from the file when the document "
                            "is opened or reloaded"));
    m_prefix = editableCombo({}, QStringLiteral("Prefix"), this);
    m_suffix = editableCombo({}, QStringLiteral("Suffix"), this);
    m_tags = editableCombo({}, QStringLiteral("Tags"), this);
    for (QComboBox* c : {m_prefix, m_suffix})
        c->setToolTip(tr("Added to the names of the datasets; $FILENAME is the file's name"));
    m_tags->setToolTip(tr("Tags the datasets get, separated by spaces"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Reset | QDialogButtonBox::Close, this);
    m_import = buttons->addButton(tr("&Import"), QDialogButtonBox::ApplyRole);
    m_import->setObjectName(QStringLiteral("ImportButton"));

    auto* top = new QHBoxLayout;
    auto* fileLabel = new QLabel(tr("&Filename"), this);
    fileLabel->setBuddy(m_file);
    top->addWidget(fileLabel);
    top->addWidget(m_file, 1);
    top->addWidget(browse);
    auto* encLabel = new QLabel(tr("&Encoding"), this);
    encLabel->setBuddy(m_encoding);
    top->addWidget(encLabel);
    top->addWidget(m_encoding);

    auto* shared = new QGridLayout;
    shared->addWidget(m_linked, 0, 0, 1, 2);
    const auto add = [&](int r, int c, const QString& text, QWidget* w) {
        auto* l = new QLabel(text, this);
        l->setBuddy(w);
        shared->addWidget(l, r, c * 2);
        shared->addWidget(w, r, c * 2 + 1);
    };
    add(1, 0, tr("&Prefix"), m_prefix);
    add(1, 1, tr("S&uffix"), m_suffix);
    add(2, 0, tr("&Tags"), m_tags);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(m_tabs, 1);
    layout->addLayout(shared);
    layout->addWidget(buttons);
    resize(720, 560);

    connect(browse, &QPushButton::clicked, this, &ImportDialog::browse);
    connect(m_file, &QComboBox::editTextChanged, this, &ImportDialog::updatePreview);
    connect(m_encoding, &QComboBox::currentIndexChanged, this, &ImportDialog::updatePreview);
    connect(m_tabs, &QTabWidget::currentChanged, this, &ImportDialog::updatePreview);
    for (int i = 0; i < m_tabs->count(); ++i)
        connect(static_cast<ImportTab*>(m_tabs->widget(i)), &ImportTab::previewChanged, this,
                &ImportDialog::updatePreview);
    connect(m_import, &QPushButton::clicked, this, &ImportDialog::doImport);
    connect(buttons->button(QDialogButtonBox::Reset), &QPushButton::clicked, this,
            &ImportDialog::reset);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    reset();
}

ImportDialog::~ImportDialog() = default;

QString ImportDialog::fileName() const {
    return m_file->currentText();
}

void ImportDialog::setFileName(const QString& name) {
    m_file->setEditText(name);
}

void ImportDialog::reset() {
    // Veusz slotReset()
    m_file->setEditText(QString());
    m_encoding->setCurrentIndex(int(encodings().indexOf(QStringLiteral("utf_8"))));
    m_linked->setChecked(true);
    m_prefix->setEditText(QString());
    m_suffix->setEditText(QString());
    m_tags->setEditText(QString());
    static_cast<ImportTab*>(m_tabs->currentWidget())->reset();
    updatePreview();
}

void ImportDialog::guessTab() {
    // (the last tab reading the extension; .gz and .bz2 ignored)
    QString name = fileName();
    QString ext = QFileInfo(name).suffix().toLower();
    while ((ext == QLatin1String("gz") || ext == QLatin1String("bz2")) &&
           name.contains(QLatin1Char('.'))) {
        name = name.left(name.lastIndexOf(QLatin1Char('.')));
        ext = QFileInfo(name).suffix().toLower();
    }
    for (int i = 0; i < m_tabs->count(); ++i)
        if (static_cast<ImportTab*>(m_tabs->widget(i))
                ->fileTypes()
                .contains(QLatin1Char('.') + ext))
            m_tabs->setCurrentIndex(i);
}

void ImportDialog::browse() {
    // (filters for each tab's types)
    QStringList filters;
    for (int i = 0; i < m_tabs->count(); ++i) {
        QStringList globs;
        for (const QString& t : static_cast<ImportTab*>(m_tabs->widget(i))->fileTypes())
            globs << QLatin1Char('*') + t;
        filters << QStringLiteral("%1 (%2)").arg(m_tabs->tabText(i).remove(QLatin1Char('&')),
                                                 globs.join(QLatin1Char(' ')));
    }
    filters << tr("All files (*)");
    const QString name = QFileDialog::getOpenFileName(this, tr("Browse data file"), fileName(),
                                                      filters.join(QStringLiteral(";;")));
    if (name.isEmpty())
        return;
    setFileName(name);
    guessTab();
}

void ImportDialog::updatePreview() {
    auto* tab = static_cast<ImportTab*>(m_tabs->currentWidget());
    const QString name = fileName();
    m_import->setEnabled(!name.isEmpty() && tab->preview(name, m_encoding->currentText()));
}

QString ImportDialog::substituted(const QString& text) const {
    // Veusz cleanDatasetName() of the file's name
    QString f = QFileInfo(fileName()).fileName();
    f = f.replace(QLatin1Char('`'), QLatin1Char('_')).trimmed();
    return QString(text).replace(QStringLiteral("$FILENAME"), f);
}

void ImportDialog::doImport() {
    // Veusz slotImport()
    auto* tab = static_cast<ImportTab*>(m_tabs->currentWidget());
    ImportTab::Args a;
    a.filename = QFileInfo(fileName()).absoluteFilePath();
    a.linked = m_linked->isChecked();
    a.encoding = m_encoding->currentText();
    a.prefix = substituted(m_prefix->currentText());
    a.suffix = substituted(m_suffix->currentText());
    m_ci->setImportTags(m_tags->currentText().split(QLatin1Char(' '), Qt::SkipEmptyParts));
    QStringList notes, names;
    try {
        names = tab->import(*m_ci, a, notes);
    } catch (const Error& e) {
        m_ci->setImportTags({});
        QMessageBox::warning(this, tr("Feusz"), e.message());
        return;
    }
    m_ci->setImportTags({});

    // Veusz retnDatasetInfo()
    QStringList lines = notes;
    lines << tr("Imported data for datasets:");
    names.sort();
    for (const QString& n : names)
        if (const auto ds = m_doc->evaluated(n))
            lines << tr("%1: %2").arg(n, datasetDescription(*ds));
    if (a.linked) {
        lines << QString();
        lines << tr("Datasets were linked to file \"%1\"").arg(a.filename);
    }
    m_result = lines;
    tab->showResult(lines);
}

} // namespace feusz::app
