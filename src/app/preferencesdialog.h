// SPDX-License-Identifier: GPL-3.0-or-later
// The preferences dialog (Veusz dialogs/preferences.py), for the
// preferences Feusz has so far: antialiasing the page, where files are
// looked for and exports go, what new documents start with, and where the
// data picker puts the points it reads, and the trusted folders.
#pragma once

#include <QDialog>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QSpinBox;

namespace feusz::app {

class PreferencesDialog : public QDialog {
    Q_OBJECT

public:
    explicit PreferencesDialog(QWidget* parent = nullptr);

    // Veusz accept(): the preferences shown are kept
    void accept() override;

private:
    QCheckBox* m_antialias;
    QComboBox* m_iconSize;
    QCheckBox* m_noVersionCheck;
    QButtonGroup* m_docDir;
    QLineEdit* m_templateSingle;
    QLineEdit* m_templateMulti;
    QButtonGroup* m_exportDir;
    QLineEdit* m_stylesheet;
    QLineEdit* m_custom;
    QComboBox* m_theme;
    QCheckBox* m_pickerConsole;
    QCheckBox* m_pickerClipboard;
    QSpinBox* m_pickerSigFigs;
    QSpinBox* m_undoSteps;
    QSpinBox* m_undoMemory;
    QListWidget* m_secureDirs;
};

} // namespace feusz::app
