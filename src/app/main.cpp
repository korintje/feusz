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
    // (for Feusz' OLE server, which starts Feusz to edit a plot: see
    // MainWindow::editOlePlot)
    QCommandLineOption oleEdit(QStringLiteral("ole-edit"), QString(), QStringLiteral("name"));
    QCommandLineOption oleKey(QStringLiteral("ole-key"), QString(), QStringLiteral("key"));
    oleEdit.setFlags(QCommandLineOption::HiddenFromHelp);
    oleKey.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(oleEdit);
    parser.addOption(oleKey);
    parser.process(app);

    feusz::app::applyColorScheme();
    feusz::app::MainWindow w;
    w.show();
    if (parser.isSet(oleEdit)) {
        // (once the event loop runs, as a document below)
        const QString name = parser.value(oleEdit), key = parser.value(oleKey);
        QTimer::singleShot(0, &w, [&w, name, key] { w.editOlePlot(name, key); });
    } else if (!parser.positionalArguments().isEmpty()) {
        // (once the event loop runs: the window's saved layout, restored
        // above, is kept pending until it is first laid out, with pointers
        // to the docks that opening a document deletes; opened now, the
        // pending layout was applied to deleted docks, crashing Feusz when
        // started by the OLE server)
        const QString file = parser.positionalArguments().constFirst();
        QTimer::singleShot(0, &w, [&w, file] { w.openFile(file); });
    }
    // (in the background: the window does not wait for it)
    if (!testMode)
        w.startUpdateCheck();
    return QApplication::exec();
}
