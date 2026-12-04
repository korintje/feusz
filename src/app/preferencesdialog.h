// SPDX-License-Identifier: GPL-3.0-or-later
// The preferences dialog (Veusz dialogs/preferences.py), for the
// preferences Feusz has so far: what new documents start with.
#pragma once

#include <QDialog>

class QComboBox;
class QLineEdit;

namespace feusz::app {

class PreferencesDialog : public QDialog {
    Q_OBJECT

public:
    explicit PreferencesDialog(QWidget* parent = nullptr);

    // Veusz accept(): the preferences shown are kept
    void accept() override;

private:
    QLineEdit* m_stylesheet;
    QLineEdit* m_custom;
    QComboBox* m_theme;
};

} // namespace feusz::app
