// SPDX-License-Identifier: GPL-3.0-or-later
// Offscreen smoke test of the main window. Set FEUSZ_SMOKE_SCREENSHOT to
// a file path to save a rendering of the window for visual review.
#include "mainwindow.h"
#include "propertyeditor.h"

#include <QAction>
#include <QApplication>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeView>
#include <QTreeWidget>

using feusz::app::MainWindow;
using feusz::app::PropertyEditor;

class TestGuiSmoke : public QObject {
    Q_OBJECT

private:
    static QAction* action(QWidget* w, const QString& text) {
        for (QAction* a : w->findChildren<QAction*>())
            if (a->text() == text)
                return a;
        return nullptr;
    }

    static int countRows(const QAbstractItemModel* m, const QModelIndex& parent = {}) {
        int n = m->rowCount(parent);
        int total = n;
        for (int r = 0; r < n; ++r)
            total += countRows(m, m->index(r, 0, parent));
        return total;
    }

private slots:
    void newDocumentAndInsert() {
        MainWindow w;
        w.resize(1200, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));

        auto* tree = w.findChild<QTreeView*>(QStringLiteral("WidgetTree"));
        QVERIFY(tree);
        // root + page1 + graph1 + x + y
        QCOMPARE(countRows(tree->model()), 5);

        // graph1 is selected: insert an xy plotter and a function
        QAction* addXy = action(&w, QStringLiteral("Add xy"));
        QVERIFY(addXy);
        QVERIFY(addXy->isEnabled());
        addXy->trigger();
        action(&w, QStringLiteral("Add function"))->trigger();
        QCOMPARE(countRows(tree->model()), 7);

        // property editors show the selected widget's settings
        const auto editors = w.findChildren<PropertyEditor*>();
        QCOMPARE(editors.size(), 2);
        for (PropertyEditor* e : editors)
            QVERIFY(e->topLevelItemCount() > 0);

        // undo both insertions
        QAction* undo = action(&w, QStringLiteral("&Undo add"));
        QVERIFY(undo);
        undo->trigger();
        action(&w, QStringLiteral("&Undo add"))->trigger();
        QCOMPARE(countRows(tree->model()), 5);

        const QString shot = qEnvironmentVariable("FEUSZ_SMOKE_SCREENSHOT");
        if (!shot.isEmpty()) {
            action(&w, QStringLiteral("&Redo add"))->trigger();
            QTest::qWait(50);
            QVERIFY(w.grab().save(shot));
        }
    }

    void openSaveReopen() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* tree = w.findChild<QTreeView*>(QStringLiteral("WidgetTree"));

        const QString example = QStringLiteral(FEUSZ_GOLDEN_DIR "/sin.vsz");
        QVERIFY(w.openFile(example, /*interactive=*/false));
        tree = w.findChild<QTreeView*>(QStringLiteral("WidgetTree")); // views are rebuilt per document
        const int rows = countRows(tree->model());
        QVERIFY(rows > 5);
        QVERIFY(w.windowTitle().startsWith(QLatin1String("sin.vsz")));
        // Save does not overwrite the Veusz file; it suggests a .fsz
        QVERIFY(!MainWindow::savesInPlace(w.fileName()));
        QCOMPARE(MainWindow::suggestedSaveName(w.fileName()),
                 QFileInfo(example).absolutePath() + QStringLiteral("/sin.fsz"));
        QVERIFY(MainWindow::savesInPlace(QStringLiteral("/a/b.FSZ")));
        QVERIFY(!MainWindow::savesInPlace(QStringLiteral("/a/b.vszh5")));
        QCOMPARE(MainWindow::suggestedSaveName(QString()), QStringLiteral("untitled.fsz"));
        const QString shot = qEnvironmentVariable("FEUSZ_SMOKE_SCREENSHOT");
        if (!shot.isEmpty()) {
            QTest::qWait(50);
            QVERIFY(w.grab().save(QString(shot).replace(QLatin1String(".png"),
                                                       QLatin1String("-open.png"))));
        }

        // the page shown exports through its display list
        for (const char* ext : {"pdf", "svg", "png"}) {
            const QString file = tmp.filePath(QStringLiteral("page.") + QLatin1String(ext));
            QCOMPARE(w.exportPage(file), QString());
            QVERIFY(QFileInfo(file).size() > 100);
        }

        const QString out = tmp.filePath(QStringLiteral("copy.fsz"));
        QVERIFY(w.saveFile(out));
        QCOMPARE(w.fileName(), out);

        MainWindow w2;
        QVERIFY(w2.openFile(out, false));
        QCOMPARE(countRows(w2.findChild<QTreeView*>(QStringLiteral("WidgetTree"))->model()), rows);

        // the Data dock lists the datasets; deleting there is undoable
        auto* data = w2.findChild<QTreeWidget*>(QStringLiteral("DatasetList"));
        QVERIFY(data);
        QCOMPARE(data->topLevelItemCount(), 2); // x, y
        QCOMPARE(data->topLevelItem(0)->text(0), QStringLiteral("x"));
        QCOMPARE(data->topLevelItem(0)->text(3), QStringLiteral("16"));
        data->topLevelItem(1)->setSelected(true);
        data->setFocus();
        data->actions().constFirst()->trigger();
        QCOMPARE(data->topLevelItemCount(), 1);
        QVERIFY(w2.isWindowModified());
        for (QAction* a : w2.findChildren<QAction*>())
            if (a->shortcut() == QKeySequence(QKeySequence::Undo))
                a->trigger();
        QCOMPARE(data->topLevelItemCount(), 2);

        // Python programs are refused rather than executed
        QVERIFY(!w2.openFile(QStringLiteral(FEUSZ_GOLDEN_DIR "/mandelbrot.vsz"), false));
        QCOMPARE(w2.fileName(), out); // the open document is kept
    }
};

QTEST_MAIN(TestGuiSmoke)
#include "test_gui_smoke.moc"
