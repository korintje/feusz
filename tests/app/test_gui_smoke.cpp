// SPDX-License-Identifier: GPL-3.0-or-later
// Offscreen smoke test of the main window. Set FEUSZ_SMOKE_SCREENSHOT to
// a file path to save a rendering of the window for visual review.
#include "mainwindow.h"
#include "pageview.h"
#include "propertyeditor.h"

#include <QAction>
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeView>
#include <QTreeWidget>

#include <optional>

using feusz::app::MainWindow;
using feusz::app::PageView;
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

    // clicking the page selects the widget drawn there (Veusz
    // PlotWindow.mousePressEvent()), and the selection is outlined
    void clickSelects() {
        MainWindow w;
        w.resize(1000, 700);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        // a plot every build draws (no Python)
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString file = tmp.filePath(QStringLiteral("plot.vsz"));
        {
            QFile f(file);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("SetData('x', [0.0, 1.0, 2.0, 3.0, 4.0])\n"
                    "SetData('y', [0.0, 1.0, 4.0, 9.0, 16.0])\n"
                    "Add('page', name='page1', autoadd=False)\nTo('page1')\n"
                    "Add('graph', name='graph1', autoadd=False)\nTo('graph1')\n"
                    "Add('axis', name='x', autoadd=False)\n"
                    "Add('axis', name='y', autoadd=False)\nTo('y')\nSet('direction', 'vertical')\n"
                    "To('..')\nAdd('xy', name='xy1', autoadd=False)\n");
        }
        QVERIFY(w.openFile(file, false));
        auto* view = w.findChild<PageView*>();
        QVERIFY(view);
        // (the view is new with the document: wait until it is laid out)
        QTRY_VERIFY(view->width() > 300 && view->height() > 300);
        const auto& list = view->displayList();

        // a point on the line of each widget, away from others: a vertex in
        // the middle of the first stroked path it owns (not the plot line's
        // start, on the axes), or a quarter along a single segment
        auto pointOf = [&](const QString& path) -> std::optional<QPointF> {
            for (size_t i = 0; i < list.items().size(); ++i)
                if (const auto* p = std::get_if<feusz::render::PathItem>(&list.items()[i]);
                    p && p->stroke && list.ownerOf(i) == path && p->path.elementCount() > 1) {
                    const int n = p->path.elementCount();
                    if (n > 2)
                        return QPointF(p->path.elementAt(n / 2));
                    return (3 * QPointF(p->path.elementAt(0)) + QPointF(p->path.elementAt(1))) / 4;
                }
            return std::nullopt;
        };
        auto* tree = w.findChild<QTreeView*>(QStringLiteral("WidgetTree"));
        for (const QString path :
             {QStringLiteral("/page1/graph1/xy1"), QStringLiteral("/page1/graph1/y")}) {
            const auto point = pointOf(path);
            QVERIFY2(point, qPrintable(path));
            QTest::mouseClick(view, Qt::LeftButton, {}, view->viewPos(*point).toPoint());
            QCOMPARE(view->selectedPath(), path);
            QCOMPARE(tree->currentIndex().data().toString(), path.section(QLatin1Char('/'), -1));
        }
        // nothing drawn there: the page
        QTest::mouseClick(view, Qt::LeftButton, {}, view->viewPos(QPointF(2, 2)).toPoint());
        QCOMPARE(view->selectedPath(), QStringLiteral("/page1"));
        // outside the page: the selection stays
        QTest::mouseClick(view, Qt::LeftButton, {}, QPoint(1, 1));
        QCOMPARE(view->selectedPath(), QStringLiteral("/page1"));

        const QString shot = qEnvironmentVariable("FEUSZ_SMOKE_SCREENSHOT");
        if (!shot.isEmpty()) {
            QTest::mouseClick(
                view, Qt::LeftButton, {},
                view->viewPos(*pointOf(QStringLiteral("/page1/graph1/xy1"))).toPoint());
            QTest::qWait(50);
            QVERIFY(w.grab().save(
                QString(shot).replace(QLatin1String(".png"), QLatin1String("-click.png"))));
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
        tree =
            w.findChild<QTreeView*>(QStringLiteral("WidgetTree")); // views are rebuilt per document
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
            QVERIFY(w.grab().save(
                QString(shot).replace(QLatin1String(".png"), QLatin1String("-open.png"))));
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
