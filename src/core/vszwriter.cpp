// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/vszwriter.h"

#include "core/document.h"
#include "core/pyrepr.h"
#include "core/setting.h"
#include "core/widget.h"

#include <QCoreApplication>
#include <QDateTime>

namespace feusz {

namespace {

// Veusz Setting.saveText() (veusz/setting/setting.py).
QString settingSaveText(const Setting& s, const QString& rootname, bool saveAll) {
    const SettingSpec& sp = s.spec();
    // SettingBackwardCompat.saveText() returns '' and readonly settings
    // are never written.
    if (sp.isBackwardCompat() || sp.readonly)
        return {};
    if (!saveAll && s.isDefault())
        return {};

    const QString path = rootname + sp.name;
    const SettingState& st = s.state();
    if (st.reference)
        return QStringLiteral("SetToReference('%1', %2)\n").arg(path, pyReprString(*st.reference));
    if (st.value)
        return QStringLiteral("Set('%1', %2)\n").arg(path, pyRepr(*st.value));

    // saveAll of a setting in its default state: write the default link
    const DefaultSpec def = s.effectiveDefault();
    if (s.stylesheetSetting()) {
        if (def.ref.startsWith(QLatin1String(".."))) {
            QVariantList paths{s.stylesheetPath(), def.ref};
            return QStringLiteral("SetToReference('%1', %2)\n").arg(path, pyRepr(paths));
        }
        return QStringLiteral("SetToReference('%1', %2)\n")
            .arg(path, pyReprString(s.stylesheetPath()));
    }
    if (!def.ref.isEmpty())
        return QStringLiteral("SetToReference('%1', %2)\n").arg(path, pyReprString(def.ref));
    return QStringLiteral("Set('%1', %2)\n").arg(path, pyRepr(def.value));
}

} // namespace

QString settingsSaveText(const SettingsGroup& group, const QString& rootname, bool saveAll) {
    QString text;
    for (const auto& node : group.children()) {
        if (node->isGroup())
            text += settingsSaveText(*static_cast<const SettingsGroup*>(node.get()),
                                     rootname + node->name() + QLatin1Char('/'), saveAll);
        else
            text += settingSaveText(*static_cast<const Setting*>(node.get()), rootname, saveAll);
    }
    return text;
}

QString widgetSaveText(const Widget& widget, bool saveAll) {
    QString text = settingsSaveText(widget.settings(), {}, saveAll);
    for (const auto& c : widget.children()) {
        const QString name = pyReprString(c->name());
        text += QStringLiteral("Add('%1', name=%2, autoadd=False)\n").arg(c->typeName(), name);
        const QString ctext = widgetSaveText(*c, saveAll);
        if (!ctext.isEmpty())
            text += QStringLiteral("To(%1)\n%2To('..')\n").arg(name, ctext);
    }
    return text;
}

QString documentSaveText(const Document& doc) {
    QString text;
    // Veusz Document._writeFileHeader(); the version comment is informative.
    text += QStringLiteral("# Feusz saved document (version %1, Veusz %2 compatible)\n")
                .arg(QCoreApplication::applicationVersion().isEmpty()
                         ? QStringLiteral("dev")
                         : QCoreApplication::applicationVersion(),
                     doc.spec().veuszVersion());
    text += QStringLiteral("# Saved at %1\n\n")
                .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    text += QStringLiteral("SetCompatLevel(%1)\n").arg(doc.compatLevel());

    // Data commands are not modelled yet: they are kept verbatim from the
    // loaded file, in their original order (Veusz writes data first).
    for (const QString& stmt : doc.preservedStatements()) {
        text += stmt;
        if (!stmt.endsWith(QLatin1Char('\n')))
            text += QLatin1Char('\n');
    }

    text += widgetSaveText(*doc.root());
    return text;
}

} // namespace feusz
