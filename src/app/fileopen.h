// SPDX-License-Identifier: GPL-3.0-or-later
// Documents the system asks Feusz to open while it runs (Veusz
// VeuszApp.event(): on macOS, from the Finder or the Dock).
#pragma once

#include <QObject>
#include <QString>

namespace feusz::app {

class MainWindow;

// Veusz openMainWindow(): `file` opened in a window that has no document
// of its own yet (MainWindow::isBlank()), or else in a new one. Returns
// that window.
MainWindow* openInWindow(const QString& file);

// Installed on the application: each QFileOpenEvent's file is opened
// with openInWindow().
class FileOpenHandler : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
};

} // namespace feusz::app
