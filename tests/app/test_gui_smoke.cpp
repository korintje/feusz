// SPDX-License-Identifier: GPL-3.0-or-later
// Offscreen smoke test of the main window. Set FEUSZ_SMOKE_SCREENSHOT to
// a file path to save a rendering of the window for visual review.
#include "mainwindow.h"
#include "propertyeditor.h"

#include <QAction>
#include <QApplication>
#include <QTest>
#include <QTreeView>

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

        auto* tree = w.findChild<QTreeView*>();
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
};

QTEST_MAIN(TestGuiSmoke)
#include "test_gui_smoke.moc"
