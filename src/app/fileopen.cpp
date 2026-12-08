// SPDX-License-Identifier: GPL-3.0-or-later
#include "fileopen.h"

#include "mainwindow.h"

#include <QApplication>
#include <QFileOpenEvent>

namespace feusz::app {

MainWindow* openInWindow(const QString& file) {
    MainWindow* into = nullptr;
    for (QWidget* w : QApplication::topLevelWidgets()) {
        auto* m = qobject_cast<MainWindow*>(w);
        if (m && m->isBlank()) {
            into = m;
            break;
        }
    }
    if (!into) {
        into = new MainWindow;
        into->setAttribute(Qt::WA_DeleteOnClose);
        into->show();
    }
    into->openFile(file);
    return into;
}

bool FileOpenHandler::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::FileOpen) {
        openInWindow(static_cast<QFileOpenEvent*>(event)->file());
        return true;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace feusz::app
