// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Undoable document operations (cf. veusz/document/operations.py).
//
// Operations refer to widgets and settings by *path*, never by pointer,
// so that they stay valid while other operations are undone and redone.

#include "core/setting.h"

#include <QList>
#include <QPair>
#include <QString>
#include <QVariant>

#include <memory>
#include <vector>

namespace feusz {

class Document;
class Widget;

// Ordered keyword arguments, e.g. settings passed to Add().
using KwArgs = QList<QPair<QString, QVariant>>;

class Operation {
public:
    virtual ~Operation() = default;
    // Short user-visible description, e.g. "add", "change setting".
    virtual QString description() const = 0;
    // Perform the operation; may throw feusz::Error, in which case the
    // document must be left unchanged. Returns an operation-specific result.
    virtual QVariant apply(Document& doc) = 0;
    // Exactly reverse a successful apply().
    virtual void revert(Document& doc) = 0;
};

// Add a widget of a given type to a parent (OperationWidgetAdd).
class OperationWidgetAdd final : public Operation {
public:
    OperationWidgetAdd(QString parentPath, QString type, QString name = {},
                       bool autoadd = true, int index = -1, KwArgs settings = {});
    QString description() const override;
    QVariant apply(Document& doc) override; // returns new widget name
    void revert(Document& doc) override;

private:
    QString m_parentPath;
    QString m_type;
    QString m_name;
    bool m_autoadd;
    int m_index;
    KwArgs m_settings;
    QString m_createdName;
};

// Remove a widget (OperationWidgetDelete).
class OperationWidgetDelete final : public Operation {
public:
    explicit OperationWidgetDelete(QString path);
    QString description() const override;
    QVariant apply(Document& doc) override;
    void revert(Document& doc) override;

private:
    QString m_path;
    QString m_parentPath;
    int m_index = -1;
    std::unique_ptr<Widget> m_removed;
};

// Rename a widget (OperationWidgetRename).
class OperationWidgetRename final : public Operation {
public:
    OperationWidgetRename(QString path, QString newName);
    QString description() const override;
    QVariant apply(Document& doc) override; // returns new path
    void revert(Document& doc) override;

private:
    QString m_path;
    QString m_newName;
    QString m_oldName;
};

// Move a widget among its siblings, or to a new parent
// (OperationWidgetMove / OperationWidgetMoveUpDown).
class OperationWidgetMove final : public Operation {
public:
    OperationWidgetMove(QString path, QString newParentPath, int newIndex);
    QString description() const override;
    QVariant apply(Document& doc) override; // returns new path
    void revert(Document& doc) override;

private:
    QString m_path;
    QString m_newParentPath;
    int m_newIndex;
    QString m_oldParentPath;
    int m_oldIndex = -1;
    QString m_movedPath;
};

// Set a setting to a value or reference (OperationSettingSet).
class OperationSettingSet final : public Operation {
public:
    static std::unique_ptr<OperationSettingSet> value(QString path, QVariant v);
    static std::unique_ptr<OperationSettingSet> reference(QString path, QString ref);
    static std::unique_ptr<OperationSettingSet> reset(QString path);

    QString description() const override;
    QVariant apply(Document& doc) override;
    void revert(Document& doc) override;

private:
    OperationSettingSet(QString path, SettingState newState);
    QString m_path;
    SettingState m_new;
    SettingState m_old;
    bool m_ignored = false;
};

// Several operations applied and undone as one (OperationMultiple).
class OperationMultiple final : public Operation {
public:
    explicit OperationMultiple(QString descr);
    void add(std::unique_ptr<Operation> op) { m_ops.push_back(std::move(op)); }
    bool isEmpty() const { return m_ops.empty(); }
    QString description() const override { return m_descr; }
    QVariant apply(Document& doc) override;
    void revert(Document& doc) override;

private:
    QString m_descr;
    std::vector<std::unique_ptr<Operation>> m_ops;
    size_t m_applied = 0;
};

} // namespace feusz
