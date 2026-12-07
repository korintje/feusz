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
    // MainWindow::setPresentationFile)
    QCommandLineOption presentation(QStringLiteral("ole-presentation"), QString(),
                                    QStringLiteral("emf"));
    presentation.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(presentation);
    parser.process(app);

    feusz::app::applyColorScheme();
    feusz::app::MainWindow w;
    w.show();
    if (!parser.positionalArguments().isEmpty()) {
        // (once the event loop runs: the window's saved layout, restored
        // above, is kept pending until it is first laid out, with pointers
        // to the docks that opening a document deletes; opened now, the
        // pending layout was applied to deleted docks, crashing Feusz when
        // started with a document from the OLE server)
        const QString file = parser.positionalArguments().constFirst();
        if (parser.isSet(presentation))
            w.setPresentationFile(file, parser.value(presentation));
        QTimer::singleShot(0, &w, [&w, file] { w.openFile(file); });
    }
    // (in the background: the window does not wait for it)
    if (!testMode)
        w.startUpdateCheck();
    return QApplication::exec();
}
