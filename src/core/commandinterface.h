// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Veusz-compatible command interface (veusz/document/commandinterface.py).
//
// This is the compatibility contract shared by .vsz/.fsz files, the
// console, the Python API and the embedding API. Method names
// intentionally keep Veusz' CamelCase spelling.

#include "core/operations.h"

#include <QString>
#include <QStringList>
#include <QVariant>

namespace feusz {

class Document;
class Widget;

class CommandInterface {
public:
    explicit CommandInterface(Document& doc);

    Document& document() const { return m_doc; }

    // Current widget (Veusz keeps a "current directory" in the tree).
    // Stored as a path so that undo cannot leave a dangling pointer;
    // falls back to the root if the widget no longer exists.
    Widget* currentWidget() const;

    // Add(widgettype, name=None, autoadd=True, widget=None, index=-1, **settings)
    // Keyword args: "name", "autoadd", "widget", "index" are options; the
    // rest are setting paths ("__" separates groups, e.g. Label__color).
    QString Add(const QString& widgetType, const KwArgs& kwargs = {});
    void To(const QString& where);
    QString CurrentPath() const;
    void Set(const QString& settingPath, const QVariant& value);
    void SetToReference(const QString& settingPath, const QString& reference);
    QVariant Get(const QString& path) const;
    void Remove(const QString& path);
    void Rename(const QString& path, const QString& newName);
    // Move widget (MoveWidget in later Veusz versions); index -1 = append.
    void MoveWidget(const QString& path, const QString& newParent, int index = -1);

    QString WidgetType(const QString& path) const;
    QString NodeType(const QString& path) const;
    // NodeChildren(path, types='all'): types is "all", "widget",
    // "setting" or "settings".
    QStringList NodeChildren(const QString& path, const QString& types = QStringLiteral("all")) const;
    QStringList GetChildren(const QString& where = QStringLiteral(".")) const;

private:
    Document& m_doc;
    QString m_currentPath = QStringLiteral("/");
};

} // namespace feusz
