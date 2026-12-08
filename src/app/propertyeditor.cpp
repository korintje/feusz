// SPDX-License-Identifier: GPL-3.0-or-later
#include "propertyeditor.h"

#include "core/commandinterface.h"
#include "core/dataset.h"
#include "core/document.h"
#include "core/error.h"
#include "core/operations.h"
#include "core/pyrepr.h"
#include "core/setting.h"
#include "core/spec.h"
#include "core/widget.h"
#include "deltainput.h"
#include "render/colormap.h"
#include "render/style.h"
#include "settingicons.h"
#include "textformat.h"
#include "translation.h"

#include <QAbstractTextDocumentLayout>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QCompleter>
#include <QFileDialog>
#include <QFileSystemModel>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QImage>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <functional>

namespace feusz::app {

void MultiLineEdit::focusOutEvent(QFocusEvent* event) {
    QTextEdit::focusOutEvent(event);
    emit focusLost();
}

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
    setWidgetPaths(path.isEmpty() ? QStringList() : QStringList{path});
}

void PropertyEditor::setWidgetPaths(const QStringList& paths) {
    const QStringList others = paths.mid(1);
    if (others == m_others && paths.value(0) == m_widgetPath && m_group.isEmpty())
        return;
    m_others = others;
    m_widgetPath = paths.value(0);
    m_group.clear();
    rebuild();
}

namespace {
// where a widget's settings start ("/" for the root's)
QString settingPrefix(const QString& widgetPath) {
    return widgetPath == QLatin1String("/") ? widgetPath : widgetPath + QLatin1Char('/');
}
} // namespace

bool PropertyEditor::othersHave(const QString& relPath, const QString* cls) const {
    for (const QString& other : m_others) {
        try {
            const ResolvedNode n = m_doc->resolve(nullptr, settingPrefix(other) + relPath);
            if (cls ? !n.setting || n.setting->spec().cls != *cls : !n.group)
                return false;
        } catch (const Error&) {
            return false;
        }
    }
    return true;
}

QStringList PropertyEditor::otherSettingPaths(const QString& settingPath) const {
    QStringList out;
    const QString prefix = settingPrefix(m_widgetPath);
    if (!settingPath.startsWith(prefix))
        return out;
    const QString rel = settingPath.mid(prefix.size());
    for (const QString& other : m_others)
        out << settingPrefix(other) + rel;
    return out;
}

void PropertyEditor::setGroup(const QString& path, const QString& group) {
    if (path == m_widgetPath && group == m_group && m_others.isEmpty())
        return;
    m_others.clear();
    m_widgetPath = path;
    m_group = group;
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

    const SettingsGroup* top = &w->settings();
    for (const QString& name : m_group.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        const SettingsGroup* next = nullptr;
        for (const auto& node : top->children())
            if (node->isGroup() && node->name() == name)
                next = static_cast<const SettingsGroup*>(node.get());
        if (!next)
            return;
        top = next;
    }
    if (m_mode == Mode::Properties && m_group.isEmpty())
        addActions(*w);
    for (const auto& node : top->children()) {
        if (node->isGroup()) {
            // StyleSheet is edited through its own dialog in Veusz
            if (m_mode == Mode::Formatting &&
                !(w->isRoot() && m_group.isEmpty() &&
                  node->name() == QLatin1String("StyleSheet")) &&
                othersHave(static_cast<SettingsGroup*>(node.get())->relativePath(), nullptr))
                addGroup(nullptr, *static_cast<SettingsGroup*>(node.get()));
        } else {
            auto* s = static_cast<Setting*>(node.get());
            if (s->spec().hidden)
                continue;
            if (s->spec().formatting == (m_mode == Mode::Formatting) &&
                othersHave(s->relativePath(), &s->spec().cls))
                addSetting(nullptr, s);
        }
    }
    if (verticalScrollBar())
        verticalScrollBar()->setValue(scroll);
}

void PropertyEditor::addActions(const Widget& w) {
    // Veusz widget actions (Widget.addAction() in widgets/fit.py and
    // grid.py), shown first by its PropertyList._addActions(); run on each
    // widget edited (Veusz SettingsProxyMulti.onAction())
    struct WidgetActionInfo {
        const char* type;
        const char* name;
        const char* usertext;
        const char* descr;
    };
    static const WidgetActionInfo actions[] = {
        {"fit", "fit", QT_TR_NOOP("Fit function"), QT_TR_NOOP("Fit function")},
        {"grid", "zeroMargins", QT_TR_NOOP("Zero margins"),
         QT_TR_NOOP("Zero margins of graphs in grid")},
    };
    for (const WidgetActionInfo& a : actions) {
        if (w.typeName() != QLatin1String(a.type))
            continue;
        const QStringList paths = QStringList{m_widgetPath} + m_others;
        bool all = true;
        for (const QString& p : m_others) {
            try {
                all = all && m_doc->resolveWidget(nullptr, p)->typeName() == w.typeName();
            } catch (const Error&) {
                all = false;
            }
        }
        if (!all)
            continue;
        auto* item = new QTreeWidgetItem(this);
        item->setText(0, tr(a.usertext));
        auto* button = new QPushButton(tr(a.usertext));
        button->setToolTip(tr(a.descr));
        const QString name = QString::fromLatin1(a.name);
        connect(button, &QPushButton::clicked, this, [this, paths, name] {
            // (after the click: the action rebuilds this editor)
            QTimer::singleShot(0, this, [this, paths, name] {
                CommandInterface ci(*m_doc);
                for (const QString& p : paths) {
                    try {
                        ci.Action(name, p);
                    } catch (const Error& e) {
                        emit errorMessage(e.message());
                    }
                }
            });
        });
        setItemWidget(item, 1, button);
    }
}

void PropertyEditor::addGroup(QTreeWidgetItem* parentItem, const SettingsGroup& group) {
    auto* item = parentItem ? new QTreeWidgetItem(parentItem) : new QTreeWidgetItem(this);
    item->setText(0, group.usertext().isEmpty() ? group.name() : specText(group.usertext()));
    item->setData(0, kGroupRole, group.relativePath());
    QFont f = item->font(0);
    f.setBold(true);
    item->setFont(0, f);
    item->setFirstColumnSpanned(true);
    for (const auto& node : group.children()) {
        if (node->isGroup()) {
            if (othersHave(static_cast<SettingsGroup*>(node.get())->relativePath(), nullptr))
                addGroup(item, *static_cast<SettingsGroup*>(node.get()));
        } else if (const auto* s = static_cast<Setting*>(node.get());
                   !s->spec().hidden && othersHave(s->relativePath(), &s->spec().cls)) {
            addSetting(item, static_cast<Setting*>(node.get()));
        }
    }
    item->setExpanded(m_expanded.contains(group.relativePath()));
}

void PropertyEditor::addSetting(QTreeWidgetItem* parentItem, Setting* s) {
    auto* item = parentItem ? new QTreeWidgetItem(parentItem) : new QTreeWidgetItem(this);
    const SettingSpec& sp = s->spec();
    item->setText(0, sp.usertext.isEmpty() ? sp.name : specText(sp.usertext));
    item->setToolTip(0, QStringLiteral("%1\n(%2: %3)").arg(specText(sp.descr), sp.name, sp.cls));
    item->setData(0, kPathRole, s->path());
    if (!s->isDefault()) {
        QFont f = item->font(0);
        f.setItalic(true);
        item->setFont(0, f);
    }
    QWidget* editor = makeEditor(s);
    if (canApplyDelta(sp.cls))
        editor = withDelta(s->path(), editor);
    setItemWidget(item, 1, editor);
}

QWidget* PropertyEditor::valueEditor(QWidget* cell) {
    if (cell)
        if (auto* inner = cell->property("valueEditor").value<QWidget*>())
            return inner;
    return cell;
}

QWidget* PropertyEditor::withDelta(const QString& path, QWidget* editor) {
    // D13: a Δ button; pressed, a small field for the change appears to
    // the right of the value, and goes once the change is made (Return)
    // or the field is left
    auto* cell = new QWidget;
    cell->setProperty("valueEditor", QVariant::fromValue(editor));
    auto* layout = new QHBoxLayout(cell);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(editor, 1);
    auto* field = new QLineEdit;
    field->setObjectName(QStringLiteral("DeltaEdit"));
    field->setPlaceholderText(QStringLiteral("+1"));
    field->setToolTip(tr("Change by: +x, -x, *x or /x (a distance may have a unit: +2mm)"));
    field->setMaximumWidth(fontMetrics().horizontalAdvance(QLatin1Char('0')) * 8);
    field->hide();
    layout->addWidget(field);
    auto* button = new QToolButton;
    button->setObjectName(QStringLiteral("DeltaButton"));
    button->setText(QStringLiteral("Δ"));
    button->setToolTip(tr("Change the value by an amount"));
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(button);
    connect(button, &QToolButton::clicked, field, [field] {
        field->show();
        field->setFocus();
    });
    connect(field, &QLineEdit::returnPressed, this, [this, path, field] {
        const QString delta = field->text();
        field->clear();
        field->hide();
        if (!delta.trimmed().isEmpty())
            applyDeltaTo(path, delta);
    });
    connect(field, &QLineEdit::editingFinished, field, [field] {
        // (left without Return: nothing changed)
        field->clear();
        field->hide();
    });
    return cell;
}

void PropertyEditor::applyDeltaTo(const QString& settingPath, const QString& delta) {
    try {
        auto op = std::make_unique<OperationMultiple>(tr("change settings"));
        for (const QString& path : QStringList{settingPath} + otherSettingPaths(settingPath)) {
            Setting* s = m_doc->resolveSetting(nullptr, path);
            const QString text = s->toUIText();
            const QString changed = applyDelta(s->spec().cls, text, delta);
            if (changed != text)
                op->add(OperationSettingSet::value(path, s->fromUIText(changed)));
        }
        if (op->isEmpty())
            return;
        auto shared = std::make_shared<std::unique_ptr<OperationMultiple>>(std::move(op));
        // (deferred: the field is in an editor that rebuild() deletes)
        QMetaObject::invokeMethod(
            this,
            [this, shared] {
                try {
                    m_doc->applyOperation(std::move(*shared));
                } catch (const Error& e) {
                    emit errorMessage(e.message());
                }
            },
            Qt::QueuedConnection);
    } catch (const Error& e) {
        emit errorMessage(e.message());
    }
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

    if (sp.cls == QLatin1String("Colormap")) {
        // Veusz controls Colormap: the maps, with previews
        QComboBox* combo = textCombo(path, render::colorMapNames(*m_doc), text);
        combo->setIconSize(settingIconSize(sp.cls));
        for (int i = 0; i < combo->count(); ++i)
            combo->setItemIcon(i, settingIcon(*m_doc, sp.cls, combo->itemText(i)));
        return combo;
    }

    if (sp.cls == QLatin1String("Color"))
        return colorEditor(path, text);

    if (sp.cls == QLatin1String("FloatSlider"))
        return sliderEditor(path, sp, text);

    if (sp.cls == QLatin1String("Notes") || sp.cls == QLatin1String("FloatDict"))
        return multiLineEditor(path, text, sp.cls == QLatin1String("Notes"));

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

    if (sp.cls == QLatin1String("DatasetOrStr")) {
        // Veusz controls DatasetOrString: a dataset, or text in a larger
        // editor
        QComboBox* combo = textCombo(path, datasetNames(sp), text);
        return withTextBox(path, combo, [combo] { return combo->currentText(); }, sp.readonly);
    }

    if (sp.cls == QLatin1String("Dataset") || sp.cls == QLatin1String("DatasetExtended"))
        return textCombo(path, datasetNames(sp), text);

    if (sp.cls == QLatin1String("Axis"))
        return textCombo(path, axisNames(*s), text);

    if (sp.cls == QLatin1String("WidgetChoice")) {
        // Veusz controls WidgetChoice: the widgets it may name
        QStringList names;
        try {
            if (const Widget* w = m_doc->resolveWidget(nullptr, m_widgetPath))
                for (const auto& [name, widget] : widgetChoices(*w, sp.widgetTypes))
                    names << name;
        } catch (const Error&) {
        }
        return textCombo(path, names, text);
    }

    if (sp.cls == QLatin1String("Str"))
        return stringEditor(path, sp, text);

    if (sp.cls == QLatin1String("LineSet") || sp.cls == QLatin1String("FillSet"))
        return styleSetEditor(path, *s);

    if (sp.cls == QLatin1String("Datasets") || sp.cls == QLatin1String("Strings")) {
        QVariantList items;
        pySequence(s->value(), &items);
        QStringList values;
        for (const QVariant& v : items)
            values << v.toString();
        return listEditor(path, sp, values);
    }

    if (sp.cls == QLatin1String("ImageFilename") || sp.cls == QLatin1String("SVGFilename") ||
        sp.cls == QLatin1String("Filename"))
        return filenameEditor(path, sp, text);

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

namespace {} // namespace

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

QWidget* PropertyEditor::sliderEditor(const QString& path, const SettingSpec& sp,
                                      const QString& text) {
    // Veusz controls FloatSlider: a slider (positions of `scale`) and the
    // value as text
    auto* box = new QWidget;
    auto* layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    const double scale = sp.slider.scale != 0 ? sp.slider.scale : 1;
    auto* slider = new QSlider(Qt::Horizontal);
    slider->setMinimum(int(sp.minval.toDouble() / scale));
    slider->setMaximum(int(sp.maxval.toDouble() / scale));
    slider->setPageStep(int(sp.slider.step / scale));
    slider->setTickInterval(int(sp.slider.tick / scale));
    slider->setTickPosition(QSlider::TicksAbove);
    bool ok = false;
    const double value = text.toDouble(&ok);
    if (ok)
        slider->setValue(int(std::lround(value / scale)));
    layout->addWidget(slider, 2);
    auto* edit = new QLineEdit(text);
    edit->setFrame(false);
    layout->addWidget(edit, 1);
    // Veusz movedPosition(): the position times the scale
    connect(slider, &QSlider::valueChanged, this,
            [this, path, scale](int pos) { commit(path, QString::number(pos * scale)); });
    connect(edit, &QLineEdit::editingFinished, this, [this, path, edit] {
        if (edit->isModified())
            commit(path, edit->text());
    });
    return box;
}

namespace {

// Veusz utils.positionFloatingPopup(): `popup` below `anchor`, on the
// screen
void placeBelow(QWidget* popup, QWidget* anchor) {
    if (!anchor)
        return;
    QPoint p =
        anchor->mapToGlobal(QPoint(anchor->width(), anchor->height())) - QPoint(popup->width(), 0);
    if (const QScreen* screen = anchor->screen()) {
        const QRect avail = screen->availableGeometry();
        p.setX(std::clamp(p.x(), avail.left(),
                          std::max(avail.left(), avail.right() - popup->width())));
        p.setY(std::clamp(p.y(), avail.top(),
                          std::max(avail.top(), avail.bottom() - popup->height())));
    }
    popup->move(p);
}

// Veusz controls _FillBox: a popup editing all the options of one fill of a
// list (Veusz BrushExtended); the row is given when it closes
class FillPopup : public QFrame {
    Q_OBJECT

public:
    FillPopup(const Document& doc, const render::DocColors& colors, QVariantList row,
              QWidget* anchor, std::function<void(const QVariantList&)> closing)
        : QFrame(anchor), m_closing(std::move(closing)) {
        setObjectName(QStringLiteral("FillPopup"));
        setWindowFlags(Qt::Popup);
        setAttribute(Qt::WA_DeleteOnClose);
        setFrameShape(QFrame::StyledPanel);
        // (Veusz returnBrushExtended(): the BrushExtended defaults for
        // options not given)
        if (row.size() != 10)
            row = row.mid(0, 3) + QVariantList{0,
                                               QStringLiteral("0.5pt"),
                                               QStringLiteral("solid"),
                                               QStringLiteral("5pt"),
                                               QStringLiteral("background"),
                                               0,
                                               true};
        m_row = row;
        auto* form = new QFormLayout(this);
        auto combo = [&](const QString& cls, const QStringList& items, bool typed, int col) {
            auto* c = new QComboBox;
            c->setEditable(typed);
            c->setInsertPolicy(QComboBox::NoInsert);
            const bool color = cls == QLatin1String("Color");
            c->setIconSize(color ? QSize(16, 12) : settingIconSize(cls));
            for (const QString& item : items)
                c->addItem(color ? colorIcon(colors, item) : settingIcon(doc, cls, item),
                           cls == QLatin1String("LineStyle") ? QString() : item, item);
            if (typed) {
                c->setEditText(m_row[col].toString());
                connect(c, &QComboBox::currentTextChanged, this,
                        [this, col](const QString& t) { m_row[col] = t; });
            } else {
                c->setCurrentIndex(c->findData(m_row[col]));
                connect(c, &QComboBox::activated, this,
                        [this, c, col](int i) { m_row[col] = c->itemData(i); });
            }
            return c;
        };
        auto check = [&](int col) {
            auto* c = new QCheckBox;
            c->setChecked(m_row[col].toBool());
            connect(c, &QCheckBox::toggled, this, [this, col](bool on) { m_row[col] = on; });
            return c;
        };
        auto percent = [&](int col) {
            auto* s = new QSpinBox;
            s->setRange(0, 100);
            s->setValue(m_row[col].toInt());
            connect(s, &QSpinBox::valueChanged, this,
                    [this, col](int v) { m_row[col] = qlonglong(v); });
            return s;
        };
        auto distance = [&](int col) {
            auto* e = new QLineEdit(m_row[col].toString());
            connect(e, &QLineEdit::textChanged, this, [this, col](const QString& t) {
                if (isDistance(t))
                    m_row[col] = t;
            });
            return e;
        };
        QStringList styles, lineStyles;
        for (const QVariant& v : settingClassChoices(QStringLiteral("FillStyleExtended")))
            styles << v.toString();
        for (const QVariant& v : settingClassChoices(QStringLiteral("LineStyle")))
            lineStyles << v.toString();
        // (in the order of Veusz BrushExtended)
        const std::pair<QString, QWidget*> rows[] = {
            {tr("Style"), combo(QStringLiteral("FillStyleExtended"), styles, false, 0)},
            {tr("Color"), combo(QStringLiteral("Color"), colors.names(), true, 1)},
            {tr("Hide"), check(2)},
            {tr("Transparency"), percent(3)},
            {tr("Line width"), distance(4)},
            {tr("Line style"), combo(QStringLiteral("LineStyle"), lineStyles, false, 5)},
            {tr("Spacing"), distance(6)},
            {tr("Back color"), combo(QStringLiteral("Color"), colors.names(), true, 7)},
            {tr("Back trans."), percent(8)},
            {tr("Back hide"), check(9)}};
        static const char* const names[] = {
            "style",     "color",          "hide",      "transparency",     "linewidth",
            "linestyle", "patternspacing", "backcolor", "backtransparency", "backhide"};
        for (size_t i = 0; i < std::size(rows); ++i) {
            rows[i].second->setObjectName(QString::fromLatin1(names[i]));
            form->addRow(rows[i].first, rows[i].second);
        }
        adjustSize();
        placeBelow(this, anchor);
    }

protected:
    void keyPressEvent(QKeyEvent* event) override {
        // (Veusz: Escape closes, keeping the changes)
        if (event->key() == Qt::Key_Escape) {
            close();
            return;
        }
        QFrame::keyPressEvent(event);
    }
    void closeEvent(QCloseEvent* event) override {
        // (Veusz onSettingChanged(): the options beyond the first three
        // only for a pattern or a transparent fill)
        QVariantList row = m_row;
        if (row[0].toString() == QLatin1String("solid") && row[3].toInt() <= 0)
            row = row.mid(0, 3);
        if (m_closing)
            m_closing(row);
        m_closing = nullptr;
        event->accept();
    }

private:
    QVariantList m_row;
    std::function<void(const QVariantList&)> m_closing;
};

// Veusz controls _EditBox: a popup editor for long text; Return keeps the
// text, Escape the original, a click outside closes it (keeping it)
// the text being edited in TextPopup: Escape puts it back, Return or
// Enter closes it, Ctrl+B, I and U format it
class TextPopupEdit : public QTextEdit {
public:
    TextPopupEdit(QWidget* parent, std::function<void(bool)> done)
        : QTextEdit(parent), m_done(std::move(done)) {}

protected:
    void keyPressEvent(QKeyEvent* event) override {
        if (event->key() == Qt::Key_Escape) {
            m_done(false);
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            m_done(true);
            return;
        }
        if (TextFormatBar::formatKey(this, event))
            return;
        QTextEdit::keyPressEvent(event);
    }

private:
    std::function<void(bool)> m_done;
};

// Veusz _EditBox, with PR #840's formatting buttons above the text
class TextPopup : public QFrame {
public:
    TextPopup(const QString& text, bool readOnly, QWidget* parent,
              std::function<void(const QString&)> closing)
        : QFrame(parent), m_orig(text), m_closing(std::move(closing)) {
        setObjectName(QStringLiteral("TextPopupFrame"));
        setWindowFlags(Qt::Popup);
        setAttribute(Qt::WA_DeleteOnClose);
        setFrameShape(QFrame::StyledPanel);
        m_edit = new TextPopupEdit(this, [this](bool keep) {
            if (!keep)
                m_edit->setPlainText(m_orig);
            close();
        });
        m_edit->setObjectName(QStringLiteral("TextPopup"));
        m_edit->setPlainText(text);
        m_edit->moveCursor(QTextCursor::End);
        m_edit->setReadOnly(readOnly);
        auto* bar = new TextFormatBar(m_edit, this);
        bar->setEnabled(!readOnly);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(1, 1, 1, 1);
        layout->setSpacing(0);
        layout->addWidget(bar);
        layout->addWidget(m_edit, 1);
        const int h = fontMetrics().height();
        resize(h * 40, h * 3 + bar->sizeHint().height());
        placeBelow(this, parent);
        setFocusProxy(m_edit);
    }

protected:
    void closeEvent(QCloseEvent* event) override {
        // (Veusz: one line)
        if (m_closing)
            m_closing(m_edit->toPlainText().remove(QLatin1Char('\n')));
        m_closing = nullptr;
        event->accept();
    }

private:
    QString m_orig;
    TextPopupEdit* m_edit;
    std::function<void(const QString&)> m_closing;
};

} // namespace

QWidget* PropertyEditor::stringEditor(const QString& path, const SettingSpec& sp,
                                      const QString& text) {
    // Veusz controls String: the text, and a button for a larger editor
    auto* edit = new QLineEdit(text);
    edit->setFrame(false);
    edit->setReadOnly(sp.readonly);
    // (PR #840: Ctrl+B, I and U format the text here too)
    edit->installEventFilter(this);
    edit->setProperty("formatKeys", true);
    connect(edit, &QLineEdit::editingFinished, this, [this, path, edit] {
        if (edit->isModified())
            commit(path, edit->text());
    });
    return withTextBox(path, edit, [edit] { return edit->text(); }, sp.readonly);
}

bool PropertyEditor::eventFilter(QObject* watched, QEvent* event) {
    auto* edit = qobject_cast<QLineEdit*>(watched);
    if (edit && edit->property("formatKeys").toBool() &&
        (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
        auto* key = static_cast<QKeyEvent*>(event);
        const bool format =
            key->modifiers() == Qt::ControlModifier &&
            (key->key() == Qt::Key_B || key->key() == Qt::Key_I || key->key() == Qt::Key_U);
        if (format && event->type() == QEvent::ShortcutOverride) {
            // (taken here, not by the window's shortcuts)
            event->accept();
            return true;
        }
        if (format && TextFormatBar::formatKey(edit, key))
            return true;
    }
    return QTreeWidget::eventFilter(watched, event);
}

QWidget* PropertyEditor::withTextBox(const QString& path, QWidget* editor,
                                     std::function<QString()> current, bool readOnly) {
    // Veusz DotDotButton and _EditBox
    auto* cell = new QWidget;
    auto* more = new QToolButton;
    more->setObjectName(QStringLiteral("EditTextButton"));
    more->setText(QStringLiteral("…"));
    more->setToolTip(tr("Edit text"));
    more->setAutoRaise(true);
    connect(more, &QToolButton::clicked, this, [this, path, current, more, readOnly] {
        const QString before = current();
        auto* popup =
            new TextPopup(before, readOnly, more, [this, path, before, readOnly](const QString& t) {
                // (Veusz boxClosing())
                if (!readOnly && t != before)
                    commit(path, t);
            });
        popup->show();
        popup->setFocus();
    });
    auto* layout = new QHBoxLayout(cell);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(editor, 1);
    layout->addWidget(more);
    cell->setProperty("valueEditor", QVariant::fromValue<QWidget*>(editor));
    return cell;
}

QWidget* PropertyEditor::listEditor(const QString& path, const SettingSpec& sp,
                                    const QStringList& values) {
    // Veusz controls MultiSettingWidget (Datasets and Strings): a row for
    // each item, a dataset list or text, with + (a new item after it) and -
    auto* cell = new QWidget;
    auto* grid = new QGridLayout(cell);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(0);
    grid->setVerticalSpacing(1);
    // (an empty list shown as one empty item, to type into)
    const QStringList shown = values.isEmpty() ? QStringList{QString()} : values;
    const bool datasets = sp.cls == QLatin1String("Datasets");
    auto set = [this, path](const QStringList& list) {
        QVariantList items;
        for (const QString& v : list)
            items << v;
        commitValue(path, QVariant::fromValue(PyTuple{items}));
    };
    for (int row = 0; row < shown.size(); ++row) {
        QWidget* control;
        if (datasets) {
            auto* combo = new QComboBox;
            combo->setEditable(true);
            combo->addItems(datasetNames(sp));
            combo->setEditText(shown[row]);
            connect(combo->lineEdit(), &QLineEdit::editingFinished, this, [set, shown, row, combo] {
                if (combo->currentText() == shown[row])
                    return;
                QStringList list = shown;
                list[row] = combo->currentText();
                set(list);
            });
            connect(combo, &QComboBox::activated, this, [set, shown, row, combo](int) {
                QStringList list = shown;
                list[row] = combo->currentText();
                if (list != shown)
                    set(list);
            });
            control = combo;
        } else {
            auto* edit = new QLineEdit(shown[row]);
            edit->setFrame(false);
            connect(edit, &QLineEdit::editingFinished, this, [set, shown, row, edit] {
                if (!edit->isModified())
                    return;
                QStringList list = shown;
                list[row] = edit->text();
                set(list);
            });
            control = edit;
        }
        control->setObjectName(QStringLiteral("ListItem"));
        auto* add = new QToolButton;
        add->setObjectName(QStringLiteral("ListAdd"));
        add->setText(QStringLiteral("+"));
        add->setToolTip(tr("Add another item"));
        add->setAutoRaise(true);
        connect(add, &QToolButton::clicked, this, [set, shown, row] {
            QStringList list = shown;
            list.insert(row + 1, QString());
            set(list);
        });
        auto* sub = new QToolButton;
        sub->setObjectName(QStringLiteral("ListRemove"));
        sub->setText(QStringLiteral("−"));
        sub->setToolTip(tr("Remove item"));
        sub->setAutoRaise(true);
        sub->setEnabled(shown.size() > 1);
        connect(sub, &QToolButton::clicked, this, [set, shown, row] {
            QStringList list = shown;
            list.removeAt(row);
            set(list);
        });
        grid->addWidget(control, row, 0);
        grid->addWidget(add, row, 1);
        grid->addWidget(sub, row, 2);
    }
    grid->setColumnStretch(0, 1);
    return cell;
}

void PropertyEditor::commitValue(const QString& settingPath, const QVariant& value) {
    // (as commit(), for a value rather than text)
    try {
        std::unique_ptr<Operation> op;
        if (const QStringList others = otherSettingPaths(settingPath); others.isEmpty()) {
            op = OperationSettingSet::value(settingPath, value);
        } else {
            auto multi = std::make_unique<OperationMultiple>(tr("change settings"));
            for (const QString& path : QStringList{settingPath} + others)
                multi->add(OperationSettingSet::value(path, value));
            op = std::move(multi);
        }
        auto shared = std::make_shared<std::unique_ptr<Operation>>(std::move(op));
        QMetaObject::invokeMethod(
            this,
            [this, shared] {
                try {
                    m_doc->applyOperation(std::move(*shared));
                } catch (const Error& e) {
                    emit errorMessage(e.message());
                }
            },
            Qt::QueuedConnection);
    } catch (const Error& e) {
        emit errorMessage(e.message());
    }
}

QWidget* PropertyEditor::filenameEditor(const QString& path, const SettingSpec& sp,
                                        const QString& text) {
    // Veusz controls Filename: the name, completed from the files there,
    // and a button to browse for one
    auto* cell = new QWidget;
    auto* edit = new QLineEdit(text);
    edit->setFrame(false);
    edit->setReadOnly(sp.readonly);
    auto* completer = new QCompleter(edit);
    auto* files = new QFileSystemModel(completer);
    files->setRootPath(QString());
    completer->setModel(files);
    edit->setCompleter(completer);
    connect(edit, &QLineEdit::editingFinished, this, [this, path, edit] {
        if (edit->isModified())
            commit(path, edit->text());
    });
    auto* browse = new QToolButton;
    browse->setObjectName(QStringLiteral("BrowseButton"));
    browse->setText(QStringLiteral("…"));
    browse->setToolTip(tr("Browse for file"));
    browse->setAutoRaise(true);
    browse->setEnabled(!sp.readonly);
    const QString cls = sp.cls;
    connect(browse, &QToolButton::clicked, this, [this, path, edit, cls] {
        // Veusz buttonClicked()
        QString title = tr("Choose file");
        QString filter = tr("All files (*)");
        if (cls == QLatin1String("ImageFilename")) {
            title = tr("Choose image");
            filter = tr("Images (*.png *.jpg *.jpeg *.bmp *.svg *.tiff *.tif *.gif *.xbm "
                        "*.xpm);;") +
                     filter;
        } else if (cls == QLatin1String("SVGFilename")) {
            title = tr("Choose SVG file");
            filter = tr("Images (*.svg);;") + filter;
        }
        const QString file = QFileDialog::getOpenFileName(this, title, edit->text(), filter);
        if (!file.isEmpty())
            commit(path, file);
    });
    auto* layout = new QHBoxLayout(cell);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(edit, 1);
    layout->addWidget(browse);
    cell->setProperty("valueEditor", QVariant::fromValue<QWidget*>(edit));
    return cell;
}

QWidget* PropertyEditor::multiLineEditor(const QString& path, const QString& text, bool wrap) {
    // Veusz controls MultiLine (Notes wraps words): as high as its text,
    // set when it loses the focus
    auto* edit = new MultiLineEdit;
    edit->setPlainText(text);
    edit->setWordWrapMode(wrap ? QTextOption::WordWrap : QTextOption::NoWrap);
    edit->setTabChangesFocus(true);
    edit->setFrameShape(QFrame::NoFrame);
    auto fit = [edit] {
        const QMargins m = edit->contentsMargins();
        const double h = edit->document()->size().height() + m.top() + m.bottom();
        edit->setFixedHeight(int(std::clamp(h, double(edit->fontMetrics().height() + 8), 2048.0)));
    };
    connect(edit->document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged,
            edit, fit);
    fit();
    connect(edit, &MultiLineEdit::focusLost, this,
            [this, path, edit] { commit(path, edit->toPlainText()); });
    return edit;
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

QWidget* PropertyEditor::styleSetEditor(const QString& path, const Setting& s) {
    // Veusz controls ListSet, LineSet and FillSet: a row for each line
    // (style, width, colour, hidden) or fill (style, colour, hidden), and
    // Add (a copy of the last) and Delete (the last)
    const bool lines = s.spec().cls == QLatin1String("LineSet");
    QVariantList rows;
    pySequence(s.value(), &rows);
    std::vector<QVariantList> items;
    for (const QVariant& r : rows) {
        QVariantList f;
        pySequence(r, &f);
        items.push_back(f);
    }
    auto set = [this, path](std::vector<QVariantList> list) {
        QVariantList out;
        for (const QVariantList& f : list)
            out << QVariant::fromValue(PyTuple{f});
        commitValue(path, out);
    };
    auto change = [set, items](int row, int col, const QVariant& v) {
        std::vector<QVariantList> list = items;
        if (list[size_t(row)][col] == v)
            return;
        list[size_t(row)][col] = v;
        set(list);
    };

    auto* frame = new QFrame;
    frame->setFrameShape(QFrame::Box);
    auto* grid = new QGridLayout(frame);
    grid->setContentsMargins(2, 2, 2, 2);
    grid->setSpacing(2);
    const QString styleCls =
        lines ? QStringLiteral("LineStyle") : QStringLiteral("FillStyleExtended");
    const QVariantList& styles = settingClassChoices(styleCls);
    for (int row = 0; row < int(items.size()); ++row) {
        const QVariantList& f = items[size_t(row)];
        if (f.size() < (lines ? 4 : 3))
            continue;
        int col = 0;
        auto* style = new QComboBox;
        style->setObjectName(QStringLiteral("SetStyle"));
        style->setToolTip(lines ? tr("Line style") : tr("Fill style"));
        style->setIconSize(settingIconSize(styleCls));
        for (const QVariant& v : styles)
            style->addItem(settingIcon(*m_doc, styleCls, v.toString()),
                           lines ? QString() : v.toString(), v);
        style->setCurrentIndex(style->findData(f[0]));
        connect(style, &QComboBox::activated, this,
                [change, row, style](int i) { change(row, 0, style->itemData(i)); });
        grid->addWidget(style, row, col++);
        if (lines) {
            auto* width = new QLineEdit(f[1].toString());
            width->setObjectName(QStringLiteral("SetWidth"));
            width->setToolTip(tr("Line width"));
            connect(width, &QLineEdit::editingFinished, this, [this, change, row, width] {
                // (Veusz onWidthChanged(): only a distance)
                if (!width->isModified())
                    return;
                if (isDistance(width->text()))
                    change(row, 1, width->text());
                else
                    emit errorMessage(tr("'%1' is not a distance").arg(width->text()));
            });
            grid->addWidget(width, row, col++);
        }
        const int colorCol = lines ? 2 : 1;
        auto* color = new QToolButton;
        color->setObjectName(QStringLiteral("SetColor"));
        color->setToolTip(lines ? tr("Line color") : tr("Fill color"));
        color->setAutoRaise(true);
        color->setIcon(colorIcon(*m_colors, f[colorCol].toString()));
        const QColor current = m_colors->get(f[colorCol].toString());
        connect(color, &QToolButton::clicked, this, [this, change, row, colorCol, current] {
            // (Veusz onColorClicked(): with its transparency)
            const QColor c = QColorDialog::getColor(current, this, tr("Choose color"),
                                                    QColorDialog::ShowAlphaChannel);
            if (c.isValid())
                change(row, colorCol,
                       c.alpha() == 255
                           ? c.name(QColor::HexRgb)
                           : c.name(QColor::HexRgb) +
                                 QStringLiteral("%1").arg(c.alpha(), 2, 16, QLatin1Char('0')));
        });
        grid->addWidget(color, row, col++);
        const int hideCol = lines ? 3 : 2;
        auto* hide = new QCheckBox;
        hide->setObjectName(QStringLiteral("SetHide"));
        hide->setToolTip(lines ? tr("Hide line") : tr("Hide fill"));
        hide->setChecked(f[hideCol].toBool());
        connect(hide, &QCheckBox::toggled, this,
                [change, row, hideCol](bool on) { change(row, hideCol, on); });
        grid->addWidget(hide, row, col++);
        if (!lines) {
            // Veusz FillSet: "..." for the other options of the fill
            auto* more = new QToolButton;
            more->setObjectName(QStringLiteral("SetMore"));
            more->setText(QStringLiteral("…"));
            more->setToolTip(tr("More options"));
            more->setAutoRaise(true);
            connect(more, &QToolButton::clicked, this, [this, set, items, row, more] {
                auto* popup = new FillPopup(*m_doc, *m_colors, items[size_t(row)], more,
                                            [set, items, row](const QVariantList& f) {
                                                if (f == items[size_t(row)])
                                                    return;
                                                std::vector<QVariantList> list = items;
                                                list[size_t(row)] = f;
                                                set(list);
                                            });
                popup->show();
            });
            grid->addWidget(more, row, col++);
        }
    }
    auto* buttons = new QHBoxLayout;
    auto* add = new QPushButton(tr("Add"));
    add->setObjectName(QStringLiteral("SetAdd"));
    connect(add, &QPushButton::clicked, this, [set, items, lines] {
        std::vector<QVariantList> list = items;
        list.push_back(!list.empty() ? list.back()
                       : lines
                           ? QVariantList{QStringLiteral("solid"), QStringLiteral("1pt"),
                                          QStringLiteral("black"), false}
                           : QVariantList{QStringLiteral("solid"), QStringLiteral("black"), false});
        set(list);
    });
    auto* del = new QPushButton(tr("Delete"));
    del->setObjectName(QStringLiteral("SetDelete"));
    del->setEnabled(!items.empty());
    connect(del, &QPushButton::clicked, this, [set, items] {
        std::vector<QVariantList> list = items;
        list.pop_back();
        set(list);
    });
    buttons->addWidget(add);
    buttons->addWidget(del);
    grid->addLayout(buttons, int(items.size()), 0, 1, -1);
    return frame;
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
    if (const QStringList others = otherSettingPaths(settingPath); !others.isEmpty()) {
        // Veusz SettingsProxyMulti.onSettingChanged(): each widget's that
        // differs, in one step
        try {
            auto op = std::make_unique<OperationMultiple>(tr("change settings"));
            for (const QString& path : QStringList{settingPath} + others) {
                Setting* s = m_doc->resolveSetting(nullptr, path);
                if (s->toUIText() != text)
                    op->add(OperationSettingSet::value(path, s->fromUIText(text)));
            }
            if (op->isEmpty())
                return;
            auto shared = std::make_shared<std::unique_ptr<OperationMultiple>>(std::move(op));
            QMetaObject::invokeMethod(
                this,
                [this, shared] {
                    try {
                        m_doc->applyOperation(std::move(*shared));
                    } catch (const Error& e) {
                        emit errorMessage(e.message());
                    }
                },
                Qt::QueuedConnection);
        } catch (const Error& e) {
            emit errorMessage(e.message());
            rebuild();
        }
        return;
    }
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
        if (const QStringList others = otherSettingPaths(settingPath); !others.isEmpty()) {
            auto op = std::make_unique<OperationMultiple>(tr("change settings"));
            for (const QString& path : QStringList{settingPath} + others)
                op->add(OperationSettingSet::reset(path));
            m_doc->applyOperation(std::move(op));
            return;
        }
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

#include "propertyeditor.moc"
