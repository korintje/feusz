// SPDX-License-Identifier: GPL-3.0-or-later
// Dataset plugins from the Data > Operations menu (Veusz
// dialogs/plugin.py): a dialog with a control for each input field of a
// plugin, which makes the plugin's datasets; and re-editing them.
#pragma once

#include "core/expression.h"

#include <QDialog>

#include <vector>

class QLabel;

namespace feusz {
class Document;
} // namespace feusz

namespace feusz::app {

class PluginDialog : public QDialog {
    Q_OBJECT

public:
    using Info = ExpressionEvaluator::PluginInfo;

    PluginDialog(Document* doc, Info plugin, QWidget* parent = nullptr);
    ~PluginDialog() override;

    const QString& pluginName() const { return m_plugin.name; }

    // The dataset plugins, read once (empty, with `error` set, without
    // Python)
    static const std::vector<Info>& plugins(QString* error = nullptr);
    static const Info* plugin(const QString& name);

    // Veusz reEditDataset(): the fields of the plugin call that made
    // `name`; false for datasets not made by this plugin
    bool reEdit(const QString& name);
    // the name of the plugin that made dataset `name`, or empty
    static QString pluginOf(const Document& doc, const QString& name);

    // Veusz runPlugin(): runs `plugin` with `fields`, showing problems in
    // a message box; the status text ("Created datasets: ...") or empty
    static QString run(QWidget* window, Document& doc, const QString& plugin,
                       const QVariantMap& fields);

private:
    struct Control;
    void addFields();
    void apply();

    Document* m_doc;
    Info m_plugin;
    QWidget* m_fieldBox;
    std::vector<Control> m_controls;
    QLabel* m_status;
};

} // namespace feusz::app
