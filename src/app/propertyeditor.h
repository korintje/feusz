// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QTextEdit>
#include <QTreeWidget>

#include <functional>
#include <memory>

class QComboBox;

namespace feusz {
class Document;
class Setting;
class SettingsGroup;
class Widget;
struct SettingSpec;
} // namespace feusz

namespace feusz::render {
class DocColors;
}

namespace feusz::app {

// Editor for the settings of one widget (Veusz "Properties" and
// "Formatting" panels). In Properties mode it lists the widget's
// non-formatting settings; in Formatting mode the formatting settings
// and setting groups (Line, Fill, Label, ...).
// A text box for several lines that tells when it loses the focus
class MultiLineEdit : public QTextEdit {
    Q_OBJECT

public:
    using QTextEdit::QTextEdit;

signals:
    void focusLost();

protected:
    void focusOutEvent(QFocusEvent* event) override;
};

class PropertyEditor : public QTreeWidget {
    Q_OBJECT

public:
    enum class Mode { Properties, Formatting };

    PropertyEditor(Document* doc, Mode mode, QWidget* parent = nullptr);
    ~PropertyEditor() override;

    // Path of the widget being edited ("" for none).
    void setWidgetPath(const QString& path);
    // Several widgets edited together (Veusz SettingsProxyMulti): the
    // settings and groups all of them have, shown as the first has them;
    // a change is made to each (one undo step, "change settings").
    void setWidgetPaths(const QStringList& paths);
    // Edit only the settings group `group` ("StyleSheet/xy": a path of
    // group names) of the widget at `path` (Veusz SettingsProxySingle,
    // as the stylesheet dialog uses); an empty group is the whole widget.
    void setGroup(const QString& path, const QString& group);

    // The editor in a value cell (`cell`, as itemWidget() gives it): the
    // cell itself, or the editor beside its Δ button
    static QWidget* valueEditor(QWidget* cell);
    // Owner decision D13 (deltainput.h): setting `settingPath` (of the
    // first widget edited) changed by `delta`, in each widget edited by
    // its own value, in one undo step; done after returning
    void applyDeltaTo(const QString& settingPath, const QString& delta);

signals:
    void errorMessage(const QString& msg);

protected:
    // (PR #840) Ctrl+B, I and U in the text editors
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void rebuild();
    // Veusz widget actions: a button for each (the fit's Fit function)
    void addActions(const Widget& w);
    void addGroup(QTreeWidgetItem* parentItem, const SettingsGroup& group);
    void addSetting(QTreeWidgetItem* parentItem, Setting* s);
    QWidget* makeEditor(Setting* s);
    // the editor with a Δ button beside it, for settings that take a change
    QWidget* withDelta(const QString& path, QWidget* editor);
    QWidget* sliderEditor(const QString& path, const SettingSpec& sp, const QString& text);
    QWidget* multiLineEditor(const QString& path, const QString& text, bool wrap);
    // Veusz controls String: the text, and a button for a larger editor
    QWidget* stringEditor(const QString& path, const SettingSpec& sp, const QString& text);
    // `editor` with a "…" button for editing its text (current()) in a
    // larger popup
    QWidget* withTextBox(const QString& path, QWidget* editor, std::function<QString()> current,
                         bool readOnly);
    // Veusz controls LineSet and FillSet: a row for each line or fill
    QWidget* styleSetEditor(const QString& path, const Setting& s);
    // Veusz controls Datasets and Strings: a row for each item
    QWidget* listEditor(const QString& path, const SettingSpec& sp, const QStringList& values);
    // a new value for the setting, of each widget edited (one step)
    void commitValue(const QString& settingPath, const QVariant& value);
    // Veusz controls Filename: the name, and a button to browse for a file
    QWidget* filenameEditor(const QString& path, const SettingSpec& sp, const QString& text);
    // Veusz setting/controls.py Color: a list of the document's colours
    // and a button for any colour
    QWidget* colorEditor(const QString& path, const QString& text);
    // an editable list (Veusz controls Choice with free text)
    QComboBox* textCombo(const QString& path, const QStringList& items, const QString& text);
    // Veusz controls Dataset: the datasets a setting may name
    QStringList datasetNames(const SettingSpec& spec) const;
    // Veusz controls Distance: the distance `text` in other units
    static QStringList distanceChoices(const QString& text, bool allowAuto, bool physical);
    // Veusz controls Axis: names of the axes up the tree from `s`
    QStringList axisNames(const Setting& s) const;
    void commit(const QString& settingPath, const QString& text);
    // the same setting of the other widgets edited (`settingPath` is the
    // first's); empty if only one is
    QStringList otherSettingPaths(const QString& settingPath) const;
    // do all the other widgets have the setting or group at `relPath`
    // (relative to the widget, of class `cls` for a setting)?
    bool othersHave(const QString& relPath, const QString* cls) const;
    void resetToDefault(const QString& settingPath);
    void showContextMenu(const QPoint& pos);

    Document* m_doc;
    Mode m_mode;
    QString m_widgetPath;
    QStringList m_others; // the other widgets edited with it
    QString m_group;
    QStringList m_expanded;                      // relative group paths kept open across rebuilds
    std::unique_ptr<render::DocColors> m_colors; // the document's, per rebuild
};

} // namespace feusz::app
