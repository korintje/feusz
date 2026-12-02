// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QTreeWidget>

namespace feusz {
class Document;
class Setting;
class SettingsGroup;
} // namespace feusz

namespace feusz::app {

// Editor for the settings of one widget (Veusz "Properties" and
// "Formatting" panels). In Properties mode it lists the widget's
// non-formatting settings; in Formatting mode the formatting settings
// and setting groups (Line, Fill, Label, ...).
class PropertyEditor : public QTreeWidget {
    Q_OBJECT

public:
    enum class Mode { Properties, Formatting };

    PropertyEditor(Document* doc, Mode mode, QWidget* parent = nullptr);

    // Path of the widget being edited ("" for none).
    void setWidgetPath(const QString& path);

signals:
    void errorMessage(const QString& msg);

private:
    void rebuild();
    void addGroup(QTreeWidgetItem* parentItem, const SettingsGroup& group);
    void addSetting(QTreeWidgetItem* parentItem, Setting* s);
    QWidget* makeEditor(Setting* s);
    void commit(const QString& settingPath, const QString& text);
    void resetToDefault(const QString& settingPath);
    void showContextMenu(const QPoint& pos);

    Document* m_doc;
    Mode m_mode;
    QString m_widgetPath;
    QStringList m_expanded; // relative group paths kept open across rebuilds
};

} // namespace feusz::app
