// SPDX-License-Identifier: GPL-3.0-or-later
#include "preferencesdialog.h"

#include "core/preferences.h"
#include "core/spec.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

namespace feusz::app {

namespace {

// a file name and a button to browse for one
QWidget* fileRow(QLineEdit* edit, const QString& title, const QString& filter, QWidget* parent) {
    auto* row = new QWidget(parent);
    auto* browse = new QPushButton(QObject::tr("Browse…"), row);
    QObject::connect(browse, &QPushButton::clicked, row, [edit, title, filter, row] {
        const QString f = QFileDialog::getOpenFileName(row, title, edit->text(), filter);
        if (!f.isEmpty())
            edit->setText(f);
    });
    auto* l = new QHBoxLayout(row);
    l->setContentsMargins(0, 0, 0, 0);
    l->addWidget(edit, 1);
    l->addWidget(browse);
    return row;
}

} // namespace

PreferencesDialog::PreferencesDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("PreferencesDialog"));
    setWindowTitle(tr("Preferences - Feusz"));
    const Preferences& prefs = Preferences::instance();

    // Veusz "New documents" tab
    auto* tabs = new QTabWidget(this);
    auto* newDocs = new QWidget(tabs);
    auto* files = new QGroupBox(
        tr("Default stylesheet and custom definition files to load in new documents"), newDocs);
    m_stylesheet = new QLineEdit(prefs.value(QStringLiteral("stylesheet_default")).toString());
    m_stylesheet->setObjectName(QStringLiteral("StylesheetDefault"));
    m_stylesheet->setToolTip(tr("A stylesheet file name specified here will be automatically "
                                "loaded when creating a new document."));
    m_custom = new QLineEdit(prefs.value(QStringLiteral("custom_default")).toString());
    m_custom->setObjectName(QStringLiteral("CustomDefault"));
    m_custom->setToolTip(tr("A custom definition file name specified here will be "
                            "automatically loaded when creating a new document."));
    auto* form = new QFormLayout(files);
    form->addRow(tr("Stylesheet"), fileRow(m_stylesheet, tr("Choose stylesheet"),
                                           tr("Veusz stylesheet (*.vst)"), files));
    form->addRow(tr("Custom definitions"), fileRow(m_custom, tr("Choose custom definitions"),
                                                   tr("Veusz document (*.vsz)"), files));

    // Veusz colorThemeDefCombo: the themes, sorted
    m_theme = new QComboBox(newDocs);
    m_theme->setObjectName(QStringLiteral("ColorThemeDefault"));
    QStringList themes;
    for (const auto& node : Spec::veusz()->rootSettings().children)
        if (!node.isGroup && node.name() == QLatin1String("colorTheme"))
            for (const QVariant& v : node.setting.choices)
                themes << v.toString();
    themes.sort();
    m_theme->addItems(themes);
    m_theme->setCurrentText(prefs.value(QStringLiteral("colortheme_default")).toString());
    auto* themeBox = new QGroupBox(tr("Document color theme"), newDocs);
    (new QFormLayout(themeBox))->addRow(tr("Default theme"), m_theme);

    auto* l = new QVBoxLayout(newDocs);
    l->addWidget(files);
    l->addWidget(themeBox);
    l->addStretch();
    tabs->addTab(newDocs, tr("New documents"));

    // Veusz "Picker" tab
    auto* picker = new QWidget(tabs);
    m_pickerConsole = new QCheckBox(tr("Print picked points to internal console"), picker);
    m_pickerConsole->setObjectName(QStringLiteral("PickerToConsole"));
    m_pickerConsole->setChecked(prefs.value(QStringLiteral("picker_to_console")).toBool());
#ifndef FEUSZ_WITH_PYTHON
    m_pickerConsole->setEnabled(false); // (no console in this build)
#endif
    m_pickerClipboard = new QCheckBox(tr("Copy picked points to clipboard"), picker);
    m_pickerClipboard->setObjectName(QStringLiteral("PickerToClipboard"));
    m_pickerClipboard->setChecked(prefs.value(QStringLiteral("picker_to_clipboard")).toBool());
    m_pickerSigFigs = new QSpinBox(picker);
    m_pickerSigFigs->setObjectName(QStringLiteral("PickerSigFigs"));
    m_pickerSigFigs->setRange(1, 20);
    m_pickerSigFigs->setValue(prefs.value(QStringLiteral("picker_sig_figs")).toInt());
    auto* figs = new QHBoxLayout;
    figs->addWidget(new QLabel(tr("Number of significant figures to show"), picker));
    figs->addWidget(m_pickerSigFigs);
    auto* pl = new QVBoxLayout(picker);
    pl->addWidget(m_pickerConsole);
    pl->addWidget(m_pickerClipboard);
    pl->addLayout(figs);
    pl->addStretch();
    tabs->addTab(picker, tr("Picker"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs, 1);
    layout->addWidget(buttons);
}

void PreferencesDialog::accept() {
    Preferences& prefs = Preferences::instance();
    prefs.setValue(QStringLiteral("stylesheet_default"), m_stylesheet->text().trimmed());
    prefs.setValue(QStringLiteral("custom_default"), m_custom->text().trimmed());
    prefs.setValue(QStringLiteral("colortheme_default"), m_theme->currentText());
    prefs.setValue(QStringLiteral("picker_to_console"), m_pickerConsole->isChecked());
    prefs.setValue(QStringLiteral("picker_to_clipboard"), m_pickerClipboard->isChecked());
    prefs.setValue(QStringLiteral("picker_sig_figs"), m_pickerSigFigs->value());
    QDialog::accept();
}

} // namespace feusz::app
