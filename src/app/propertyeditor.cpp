// SPDX-License-Identifier: GPL-3.0-or-later
#include "propertyeditor.h"

#include "core/document.h"
#include "core/error.h"
#include "core/operations.h"
#include "core/setting.h"
#include "core/widget.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QScrollBar>

namespace feusz::app {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;   // absolute setting path
constexpr int kGroupRole = Qt::UserRole + 2;  // relative group path

bool isChoiceLike(const SettingSpec& sp) { return !sp.choices.isEmpty(); }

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

void PropertyEditor::setWidgetPath(const QString& path) {
    if (path == m_widgetPath)
        return;
    m_widgetPath = path;
    rebuild();
}

void PropertyEditor::rebuild() {
    const int scroll = verticalScrollBar() ? verticalScrollBar()->value() : 0;
    clear();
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
            if (m_mode == Mode::Formatting && !(w->isRoot() && node->name() == QLatin1String("StyleSheet")))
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
            combo->addItem(c.toString());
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
