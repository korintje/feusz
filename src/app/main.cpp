// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"

#include <QApplication>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Feusz"));
    QApplication::setOrganizationName(QStringLiteral("Feusz"));
    QApplication::setOrganizationDomain(QStringLiteral("feusz.github.io"));
    QApplication::setApplicationVersion(QStringLiteral(FEUSZ_VERSION));

    feusz::app::MainWindow w;
    w.show();
    return QApplication::exec();
}
