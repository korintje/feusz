// SPDX-License-Identifier: GPL-3.0-or-later
#include "propertyeditor.h"

#include "core/dataset.h"
#include "core/document.h"
#include "core/error.h"
#include "core/operations.h"
#include "core/setting.h"
#include "core/spec.h"
#include "core/widget.h"
#include "render/style.h"
#include "settingicons.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QImage>
#include <QLineEdit>
#include <QMenu>
#include <QPixmap>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSpinBox>
#include <QToolButton>

namespace feusz::app {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;  // absolute setting path
constexpr int kGroupRole = Qt::UserRole + 2; // relative group path

bool isChoiceLike(const SettingSpec& sp) {
    return !sp.choices.isEmpty();
}

bool isEditableChoice(const SettingSpec& sp) {
    // ChoiceOrMore-style settings accept values outside the list
    static const QStringList open = {QStringLiteral("ChoiceOrMore"), QStringLiteral("Color"),
                                     QStringLiteral("FloatChoice")};
    return open.contains(sp.cls);
}

} // namespace

PropertyEditor::PropertyEditor(Document* doc, Mode mode, QWidget* parent)
    : QTreeWidget(parent), m_doc(doc), m_mode(mode) {
    setColumnCount(2);
    setHeaderLabels({tr("Setting"), tr("Value")});
    header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    header()->setStretchLastSection(true);
    setRootIsDecorated(mode == Mode::Formatting);
    setUniformRowHeights(true);
    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QWidget::customContextMenuRequested, this, &PropertyEditor::showContextMenu);
    connect(this, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem* it) {
        const QString g = it->data(0, kGroupRole).toString();
        if (!g.isEmpty() && !m_expanded.contains(g))
            m_expanded << g;
    });
    connect(this, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem* it) {
        m_expanded.removeAll(it->data(0, kGroupRole).toString());
    });
    connect(doc, &Document::changed, this, &PropertyEditor::rebuild);
}

PropertyEditor::~PropertyEditor() = default;

void PropertyEditor::setWidgetPath(const QString& path) {
    if (path == m_widgetPath)
        return;
    m_widgetPath = path;
    rebuild();
}

void PropertyEditor::rebuild() {
    const int scroll = verticalScrollBar() ? verticalScrollBar()->value() : 0;
    clear();
    m_colors = std::make_unique<render::DocColors>(*m_doc);
    if (m_widgetPath.isEmpty())
        return;
    Widget* w = nullptr;
    try {
        w = m_doc->resolveWidget(nullptr, m_widgetPath);
    } catch (const Error&) {
        m_widgetPath.clear();
        return;
    }

    for (const auto& node : w->settings().children()) {
        if (node->isGroup()) {
            // StyleSheet is edited through its own dialog in Veusz
            if (m_mode == Mode::Formatting &&
                !(w->isRoot() && node->name() == QLatin1String("StyleSheet")))
                addGroup(nullptr, *static_cast<SettingsGroup*>(node.get()));
        } else {
            auto* s = static_cast<Setting*>(node.get());
            if (s->spec().hidden)
                continue;
            if (s->spec().formatting == (m_mode == Mode::Formatting))
                addSetting(nullptr, s);
        }
    }
    if (verticalScrollBar())
        verticalScrollBar()->setValue(scroll);
}

void PropertyEditor::addGroup(QTreeWidgetItem* parentItem, const SettingsGroup& group) {
    auto* item = parentItem ? new QTreeWidgetItem(parentItem) : new QTreeWidgetItem(this);
    item->setText(0, group.usertext().isEmpty() ? group.name() : group.usertext());
    item->setData(0, kGroupRole, group.relativePath());
    QFont f = item->font(0);
    f.setBold(true);
    item->setFont(0, f);
    item->setFirstColumnSpanned(true);
    for (const auto& node : group.children()) {
        if (node->isGroup())
            addGroup(item, *static_cast<SettingsGroup*>(node.get()));
        else if (!static_cast<Setting*>(node.get())->spec().hidden)
            addSetting(item, static_cast<Setting*>(node.get()));
    }
    item->setExpanded(m_expanded.contains(group.relativePath()));
}

void PropertyEditor::addSetting(QTreeWidgetItem* parentItem, Setting* s) {
    auto* item = parentItem ? new QTreeWidgetItem(parentItem) : new QTreeWidgetItem(this);
    const SettingSpec& sp = s->spec();
    item->setText(0, sp.usertext.isEmpty() ? sp.name : sp.usertext);
    item->setToolTip(0, QStringLiteral("%1\n(%2: %3)").arg(sp.descr, sp.name, sp.cls));
    item->setData(0, kPathRole, s->path());
    if (!s->isDefault()) {
        QFont f = item->font(0);
        f.setItalic(true);
        item->setFont(0, f);
    }
    setItemWidget(item, 1, makeEditor(s));
}

QWidget* PropertyEditor::makeEditor(Setting* s) {
    const SettingSpec& sp = s->spec();
    const QString path = s->path();
    QString text;
    try {
        text = s->toUIText();
    } catch (const Error& e) {
        text = e.message();
    }

    if (sp.cls == QLatin1String("Color"))
        return colorEditor(path, text);

    if (sp.cls == QLatin1String("Int")) {
        // Veusz controls Int: a spin box within the setting's limits
        auto* spin = new QSpinBox;
        spin->setRange(sp.minval.isValid() ? sp.minval.toInt() : -1000000000,
                       sp.maxval.isValid() ? sp.maxval.toInt() : 1000000000);
        spin->setValue(text.toInt());
        spin->setKeyboardTracking(false); // (typed numbers count when done)
        spin->setFrame(false);
        connect(spin, &QSpinBox::valueChanged, this,
                [this, path](int v) { commit(path, QString::number(v)); });
        return spin;
    }

    if (sp.cls == QLatin1String("Dataset") || sp.cls == QLatin1String("DatasetExtended") ||
        sp.cls == QLatin1String("DatasetOrStr"))
        return textCombo(path, datasetNames(sp), text);

    if (sp.cls == QLatin1String("Axis"))
        return textCombo(path, axisNames(*s), text);

    if (sp.cls == QLatin1String("DistancePt")) {
        // Veusz controls DistancePt: common sizes in points
        static const QStringList points{
            QStringLiteral("0pt"),  QStringLiteral("0.25pt"), QStringLiteral("0.5pt"),
            QStringLiteral("1pt"),  QStringLiteral("1.5pt"),  QStringLiteral("2pt"),
            QStringLiteral("3pt"),  QStringLiteral("4pt"),    QStringLiteral("5pt"),
            QStringLiteral("6pt"),  QStringLiteral("8pt"),    QStringLiteral("10pt"),
            QStringLiteral("12pt"), QStringLiteral("14pt"),   QStringLiteral("16pt"),
            QStringLiteral("18pt"), QStringLiteral("20pt"),   QStringLiteral("22pt"),
            QStringLiteral("24pt"), QStringLiteral("26pt"),   QStringLiteral("28pt"),
            QStringLiteral("30pt"), QStringLiteral("34pt"),   QStringLiteral("40pt"),
            QStringLiteral("44pt"), QStringLiteral("50pt"),   QStringLiteral("60pt"),
            QStringLiteral("70pt")};
        return textCombo(path, points, text);
    }

    if (sp.cls == QLatin1String("Distance") || sp.cls == QLatin1String("DistanceOrAuto") ||
        sp.cls == QLatin1String("DistancePhysical"))
        return textCombo(path,
                         distanceChoices(text, sp.cls == QLatin1String("DistanceOrAuto"),
                                         sp.cls == QLatin1String("DistancePhysical")),
                         text);

    if (sp.cls == QLatin1String("FontFamily")) {
        // Veusz controls FontFamily: the fonts installed
        return textCombo(path, QFontDatabase::families(), text);
    }

    if (sp.cls == QLatin1String("Bool") || sp.cls == QLatin1String("BoolSwitch")) {
        auto* cb = new QCheckBox;
        cb->setChecked(text == QLatin1String("True"));
        connect(cb, &QCheckBox::toggled, this, [this, path](bool on) {
            commit(path, on ? QStringLiteral("True") : QStringLiteral("False"));
        });
        return cb;
    }

    if (isChoiceLike(sp) || sp.cls == QLatin1String("FloatOrAuto") ||
        sp.cls == QLatin1String("AxisBound")) {
        auto* combo = new QComboBox;
        for (const QVariant& c : sp.choices)
            combo->addItem(settingIcon(*m_doc, sp.cls, c.toString()), c.toString());
        combo->setIconSize(settingIconSize(sp.cls));
        if (sp.cls == QLatin1String("FloatOrAuto") || sp.cls == QLatin1String("AxisBound"))
            combo->addItem(QStringLiteral("Auto"));
        const bool editable = isEditableChoice(sp) || sp.cls == QLatin1String("FloatOrAuto") ||
                              sp.cls == QLatin1String("AxisBound");
        combo->setEditable(editable);
        if (combo->findText(text) < 0 && editable)
            combo->addItem(text);
        combo->setCurrentIndex(combo->findText(text));
        if (editable) {
            connect(combo->lineEdit(), &QLineEdit::editingFinished, this,
                    [this, path, combo] { commit(path, combo->currentText()); });
        }
        connect(combo, &QComboBox::activated, this,
                [this, path, combo](int) { commit(path, combo->currentText()); });
        return combo;
    }

    auto* edit = new QLineEdit(text);
    edit->setFrame(false);
    connect(edit, &QLineEdit::editingFinished, this, [this, path, edit] {
        if (edit->isModified())
            commit(path, edit->text());
    });
    return edit;
}

namespace {

// Veusz ColorModel.makeIcon(): a swatch; checks for "auto" and
// "transparent"
QIcon colorIcon(const render::DocColors& colors, const QString& name) {
    constexpr int xw = 16, yw = 12;
    QImage image(xw, yw, QImage::Format_ARGB32);
    const QString lower = name.toLower();
    if (lower == QLatin1String("auto") || lower == QLatin1String("transparent")) {
        const QList<QColor> cols =
            lower == QLatin1String("auto")
                ? QList<QColor>{QColor(QStringLiteral("orange")), QColor(QStringLiteral("skyblue")),
                                QColor(QStringLiteral("green"))}
                : QList<QColor>{QColor(QStringLiteral("lightgrey")),
                                QColor(QStringLiteral("darkgrey"))};
        for (int x = 0; x < xw; ++x)
            for (int y = 0; y < yw; ++y)
                image.setPixelColor(x, y, cols[(x / 4 + y / 4) % cols.size()]);
    } else {
        image.fill(colors.get(name));
    }
    return QIcon(QPixmap::fromImage(image));
}

} // namespace

QStringList PropertyEditor::distanceChoices(const QString& text, bool allowAuto, bool physical) {
    // Veusz controls Distance.updateComboList(): the number in other units
    static const QRegularExpression stripnum(QStringLiteral("[0-9]*/|[^0-9.,]"));
    QString num = text;
    num.remove(stripnum);
    QStringList out{num + QStringLiteral("pt"), num + QStringLiteral("cm"),
                    num + QStringLiteral("mm"), num + QStringLiteral("in")};
    if (!physical)
        out << num + QStringLiteral("%") << QStringLiteral("1/") + num;
    if (allowAuto)
        out.prepend(QStringLiteral("Auto"));
    return out;
}

QWidget* PropertyEditor::colorEditor(const QString& path, const QString& text) {
    auto* box = new QWidget;
    auto* layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    QStringList names = m_colors->names();
    if (!names.contains(text))
        names << text; // (a colour typed in, as "#ff8000")
    QComboBox* combo = textCombo(path, names, text);
    for (int i = 0; i < combo->count(); ++i)
        combo->setItemIcon(i, colorIcon(*m_colors, combo->itemText(i)));
    layout->addWidget(combo, 1);

    // Veusz Color.slotButtonClicked(): QColorDialog, giving #rrggbb
    auto* button = new QToolButton;
    button->setText(QStringLiteral("..."));
    button->setToolTip(tr("Choose a colour"));
    button->setAutoRaise(true);
    const QColor current = m_colors->get(text);
    connect(button, &QToolButton::clicked, this, [this, path, current] {
        const QColor c = QColorDialog::getColor(current, this);
        if (c.isValid())
            commit(path, c.name());
    });
    layout->addWidget(button);
    return box;
}

QComboBox* PropertyEditor::textCombo(const QString& path, const QStringList& items,
                                     const QString& text) {
    auto* combo = new QComboBox;
    combo->setEditable(true);
    combo->setInsertPolicy(QComboBox::NoInsert);
    combo->addItems(items);
    if (combo->findText(text) < 0)
        combo->addItem(text);
    combo->setCurrentIndex(combo->findText(text));
    connect(combo->lineEdit(), &QLineEdit::editingFinished, this,
            [this, path, combo] { commit(path, combo->currentText()); });
    connect(combo, &QComboBox::activated, this,
            [this, path, combo](int) { commit(path, combo->currentText()); });
    return combo;
}

QStringList PropertyEditor::datasetNames(const SettingSpec& sp) const {
    // Veusz Dataset._populateEntries(): of the dimensions and type wanted
    QStringList out;
    for (const auto& [name, entry] : m_doc->datasets()) {
        const Dataset& ds = *entry.dataset;
        const bool okdims = sp.dimensions == 0 || ds.dimensions() == sp.dimensions;
        const bool oktype = sp.datatype.isEmpty() || sp.datatype == QLatin1String("all") ||
                            ds.dataType() == sp.datatype;
        if (okdims && oktype)
            out << name;
    }
    out.sort();
    return out;
}

QStringList PropertyEditor::axisNames(const Setting& s) const {
    // Veusz Axis._populateEntries(): the children of the widget and its
    // ancestors that are axes in the setting's direction
    QStringList out;
    const Widget* w = nullptr;
    try {
        w = m_doc->resolveWidget(nullptr, m_widgetPath);
    } catch (const Error&) {
        return out;
    }
    const QString direction = s.spec().direction;
    for (; w; w = w->parent())
        for (const auto& c : w->children()) {
            const QString t = c->typeName();
            if (t != QLatin1String("axis") && t != QLatin1String("axis-broken") &&
                t != QLatin1String("axis-function") && t != QLatin1String("axis3d"))
                continue;
            const Setting* d = c->settings().setting(QStringLiteral("direction"));
            if ((direction.isEmpty() || direction == QLatin1String("both") ||
                 (d && d->value().toString() == direction)) &&
                !out.contains(c->name()))
                out << c->name();
        }
    out.sort();
    return out;
}

void PropertyEditor::commit(const QString& settingPath, const QString& text) {
    try {
        Setting* s = m_doc->resolveSetting(nullptr, settingPath);
        if (s->toUIText() == text)
            return;
        const QVariant v = s->fromUIText(text);
        // Defer: the edit may come from an editor that rebuild() deletes.
        QMetaObject::invokeMethod(
            this,
            [this, settingPath, v] {
                try {
                    m_doc->applyOperation(OperationSettingSet::value(settingPath, v));
                } catch (const Error& e) {
                    emit errorMessage(e.message());
                }
            },
            Qt::QueuedConnection);
    } catch (const Error& e) {
        emit errorMessage(e.message());
        rebuild();
    }
}

void PropertyEditor::resetToDefault(const QString& settingPath) {
    try {
        m_doc->applyOperation(OperationSettingSet::reset(settingPath));
    } catch (const Error& e) {
        emit errorMessage(e.message());
    }
}

void PropertyEditor::showContextMenu(const QPoint& pos) {
    QTreeWidgetItem* item = itemAt(pos);
    if (!item)
        return;
    const QString path = item->data(0, kPathRole).toString();
    if (path.isEmpty())
        return;
    QMenu menu;
    QAction* reset = menu.addAction(tr("Reset to default"));
    if (menu.exec(viewport()->mapToGlobal(pos)) == reset)
        resetToDefault(path);
}

} // namespace feusz::app
