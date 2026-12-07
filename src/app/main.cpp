// SPDX-License-Identifier: GPL-3.0-or-later
#include "icons.h"
#include "mainwindow.h"
#include "uicolors.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QStandardPaths>
#include <QTimer>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    const bool testMode = qEnvironmentVariableIsSet("FEUSZ_TEST_MODE");
    if (testMode)
        QStandardPaths::setTestModeEnabled(true);
    QApplication::setApplicationName(QStringLiteral("Feusz"));
    QApplication::setOrganizationName(QStringLiteral("Feusz"));
    QApplication::setOrganizationDomain(QStringLiteral("feusz.github.io"));
    QApplication::setApplicationVersion(QStringLiteral(FEUSZ_VERSION));
    QApplication::setWindowIcon(feusz::app::appIcon());

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Feusz scientific plotting"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("file"),
                                 QStringLiteral("Document to open (.fsz or .vsz)."),
                                 QStringLiteral("[file]"));
    parser.process(app);

    feusz::app::applyColorScheme();
    feusz::app::MainWindow w;
    w.show();
    if (!parser.positionalArguments().isEmpty()) {
        // Let initial widget layout finish before replacing its document.
        const QString file = parser.positionalArguments().constFirst();
        QTimer::singleShot(0, &w, [&w, file] { w.openFile(file); });
    }
    // (in the background: the window does not wait for it)
    if (!testMode)
        w.startUpdateCheck();
    return QApplication::exec();
}
