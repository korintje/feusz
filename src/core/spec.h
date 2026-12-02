// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Declarative specification of Veusz-compatible widget types and
// settings, loaded from the JSON produced by
// tools/spec_extract/extract_veusz_spec.py.

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <memory>
#include <vector>

namespace feusz {

// One setting (leaf) of a widget's settings tree.
struct SettingSpec {
    QString name;
    QString cls;        // Veusz setting class, e.g. "Bool", "DistancePt"
    QString typeName;   // Veusz setting typename, e.g. "bool"
    QString usertext;
    QString descr;
    bool formatting = false;
    bool hidden = false;
    QVariant defaultValue;   // invalid if the default is a reference
    QString defaultRef;      // path of referenced setting, if any
    QVariantList choices;    // Veusz vallist (Choice-like settings)
    QVariant minval;
    QVariant maxval;
};

// A node of the settings tree: either a setting or a group of settings.
struct SpecNode {
    bool isGroup = false;
    SettingSpec setting;             // valid if !isGroup
    QString groupName;               // valid if isGroup
    QString groupClass;
    QString groupUsertext;
    std::vector<SpecNode> children;  // valid if isGroup (ordered)

    const QString& name() const { return isGroup ? groupName : setting.name; }
};

struct DefaultChild {
    QString name;
    QString type;
};

struct WidgetTypeSpec {
    QString name;          // Veusz typename, e.g. "xy"
    QString className;
    QString description;
    bool allowUserCreation = false;
    bool isPlotter = false;
    QStringList allowedParents;
    SpecNode settings;     // root settings group
    std::vector<DefaultChild> defaultChildren;
};

struct CommandSpec {
    QString name;
    QString signature;
    QString doc;
};

class Spec {
public:
    // Parse a spec JSON document; throws feusz::Error on malformed input.
    static std::shared_ptr<const Spec> fromJson(const QByteArray& json);

    // The bundled Veusz 4.2.1 compatibility spec (loaded once).
    static std::shared_ptr<const Spec> veusz();

    QString veuszVersion() const { return m_veuszVersion; }
    const WidgetTypeSpec* widgetType(const QString& name) const;
    QStringList widgetTypeNames() const;
    const SpecNode& rootSettings() const { return m_rootSettings; }
    const QHash<QString, CommandSpec>& commands() const { return m_commands; }

    // Can a widget of type `child` be placed in a widget of type `parent`?
    bool isAllowedParent(const QString& child, const QString& parent) const;

private:
    QString m_veuszVersion;
    QHash<QString, WidgetTypeSpec> m_widgets;
    SpecNode m_rootSettings;
    QHash<QString, CommandSpec> m_commands;
};

} // namespace feusz
