// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/commandinterface.h"

#include "core/document.h"
#include "core/error.h"
#include "core/widget.h"

namespace feusz {

CommandInterface::CommandInterface(Document& doc) : m_doc(doc) {}

Widget* CommandInterface::currentWidget() const {
    try {
        return m_doc.resolveWidget(nullptr, m_currentPath);
    } catch (const Error&) {
        return m_doc.root();
    }
}

QString CommandInterface::Add(const QString& widgetType, const KwArgs& kwargs) {
    Widget* at = currentWidget();
    QString name;
    bool autoadd = true;
    int index = -1;
    KwArgs settings;
    for (const auto& kv : kwargs) {
        if (kv.first == QLatin1String("name")) {
            if (!kv.second.isNull())
                name = kv.second.toString();
        } else if (kv.first == QLatin1String("autoadd")) {
            autoadd = kv.second.toBool();
        } else if (kv.first == QLatin1String("widget")) {
            at = m_doc.resolveWidget(at, kv.second.toString());
        } else if (kv.first == QLatin1String("index")) {
            index = kv.second.toInt();
        } else {
            settings.append(kv);
        }
    }
    return m_doc
        .applyOperation(std::make_unique<OperationWidgetAdd>(
            at->path(), widgetType, name, autoadd, index, settings))
        .toString();
}

void CommandInterface::To(const QString& where) {
    m_currentPath = m_doc.resolveWidget(currentWidget(), where)->path();
}

QString CommandInterface::CurrentPath() const { return currentWidget()->path(); }

void CommandInterface::Set(const QString& settingPath, const QVariant& value) {
    Setting* s = m_doc.resolveSetting(currentWidget(), settingPath);
    m_doc.applyOperation(OperationSettingSet::value(s->path(), value));
}

void CommandInterface::SetToReference(const QString& settingPath, const QString& reference) {
    Setting* s = m_doc.resolveSetting(currentWidget(), settingPath);
    m_doc.applyOperation(OperationSettingSet::reference(s->path(), reference));
}

QVariant CommandInterface::Get(const QString& path) const {
    return m_doc.resolveSetting(currentWidget(), path)->value();
}

void CommandInterface::Remove(const QString& path) {
    Widget* w = m_doc.resolveWidget(currentWidget(), path);
    m_doc.applyOperation(std::make_unique<OperationWidgetDelete>(w->path()));
}

void CommandInterface::Rename(const QString& path, const QString& newName) {
    Widget* w = m_doc.resolveWidget(currentWidget(), path);
    const bool wasCurrent = (w == currentWidget());
    const QString newPath =
        m_doc.applyOperation(std::make_unique<OperationWidgetRename>(w->path(), newName)).toString();
    if (wasCurrent)
        m_currentPath = newPath;
}

void CommandInterface::MoveWidget(const QString& path, const QString& newParent, int index) {
    Widget* w = m_doc.resolveWidget(currentWidget(), path);
    Widget* p = m_doc.resolveWidget(currentWidget(), newParent);
    m_doc.applyOperation(std::make_unique<OperationWidgetMove>(w->path(), p->path(), index));
}

QString CommandInterface::WidgetType(const QString& path) const {
    return m_doc.resolveWidget(currentWidget(), path)->typeName();
}

QString CommandInterface::NodeType(const QString& path) const {
    return m_doc.resolve(currentWidget(), path).nodeType();
}

QStringList CommandInterface::NodeChildren(const QString& path, const QString& types) const {
    const ResolvedNode n = m_doc.resolve(currentWidget(), path);
    const bool all = types == QLatin1String("all");
    QStringList out;
    if (n.widget) {
        if (all || types == QLatin1String("widget"))
            out << n.widget->childNames();
        for (const auto& c : n.widget->settings().children()) {
            if ((all || types == QLatin1String("setting")) && !c->isGroup())
                out << c->name();
            if ((all || types == QLatin1String("settings")) && c->isGroup())
                out << c->name();
        }
    } else if (n.group) {
        for (const auto& c : n.group->children()) {
            if ((all || types == QLatin1String("setting")) && !c->isGroup())
                out << c->name();
            if ((all || types == QLatin1String("settings")) && c->isGroup())
                out << c->name();
        }
    }
    return out;
}

QStringList CommandInterface::GetChildren(const QString& where) const {
    return m_doc.resolveWidget(currentWidget(), where)->childNames();
}

} // namespace feusz
