// SPDX-License-Identifier: GPL-3.0-or-later
// The embedded Python runtime: running documents that are Python
// programs. (The Veusz examples that are programs are compared with
// Veusz in test_golden.)
#include "core/dataset.h"
#include "core/document.h"
#include "core/vszreader.h"
#include "core/vszwriter.h"
#include "core/widget.h"
#include "python/runtime.h"

#include <QTest>

using namespace feusz;

namespace {

LoadResult run(Document& doc, const QString& script) {
    return python::runCommandScript(doc, script, QStringLiteral("test.vsz"), QString());
}

} // namespace

class TestPython : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QString error;
        QVERIFY2(python::initialize(&error), qPrintable(error));
        QVERIFY(python::diagnostics().contains(QLatin1String("numpy")));
    }

    // numpy arrays, tuples and dicts reach the commands as literals would
    void values() {
        Document doc;
        const LoadResult r = run(doc, QStringLiteral(
            "x = linspace(0, 1, 3)\n"
            "SetData('x', x, symerr=0.5*ones(3))\n"
            "SetData2D('m', array([[1, 2], [3, 4]]), xrange=(0, 2), yrange=(float64(1), 3))\n"
            "SetDataText('t', ['a', 'b'])\n"
            "ImportString('n', '1\\n2\\n')\n"
            "ImportStringND('nd', '1 2\\n3 4\\n', shape=(4,))\n"
            "SetData('big', [2**70])\n"));
        QVERIFY2(r.ok, qPrintable(r.error + QLatin1Char('\n') + r.details));
        QVERIFY(r.warnings.isEmpty());
        QCOMPARE(dataSaveText(doc).section(QLatin1Char('\n'), 0, 0),
                 QStringLiteral("ImportString('big(numeric)','''"));
        const auto* x = dynamic_cast<const Dataset1D*>(doc.dataset(QStringLiteral("x")).get());
        QVERIFY(x);
        QCOMPARE(x->data(), (Column{0.0, 0.5, 1.0}));
        QCOMPARE(*x->serr(), (Column{0.5, 0.5, 0.5}));
        QCOMPARE(doc.dataset(QStringLiteral("m"))->veuszClass(), QStringLiteral("Dataset2D"));
        QCOMPARE(doc.dataset(QStringLiteral("nd"))->size(), 4);
        QVERIFY(!doc.isModified());
        QVERIFY(!doc.canUndo());
    }

    // commands return what Veusz returns, so programs can use them
    void queries() {
        Document doc;
        const LoadResult r = run(doc, QStringLiteral(
            "p = Add('page')\n"
            "assert p == 'page1', p\n"
            "To(p)\n"
            "g = Add('graph', name='g')\n"
            "assert GetChildren() == ['g']\n"
            "assert sorted(GetChildren('g')) == ['x', 'y'], GetChildren('g')\n"
            "assert WidgetType('g') == 'graph'\n"
            "assert Get('g/y/direction') == 'vertical'\n"
            "SetData('a', [1, 2], poserr=[0.1, 0.2])\n"
            "d, s, n, pe = GetData('a')\n"
            "assert d == [1.0, 2.0] and s is None and pe == [0.1, 0.2], (d, s, n, pe)\n"
            "assert GetDatasets() == ['a']\n"
            "Set('g/leftMargin', '%dcm' % len(GetDatasets()))\n"));
        QVERIFY2(r.ok, qPrintable(r.error + QLatin1Char('\n') + r.details));
        QVERIFY(widgetSaveText(*doc.root()).contains(QLatin1String("Set('leftMargin', '1cm')")));
    }

    // data commands Feusz does not model yet are kept as their call
    void preserved() {
        Document doc;
        const LoadResult r = run(doc, QStringLiteral(
            "for i in range(2):\n"
            "    SetDataExpression('e%d' % i, 'x*%d' % i, linked=True)\n"));
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.preservedCount, 2);
        QCOMPARE(doc.preservedStatements(),
                 (QStringList{QStringLiteral("SetDataExpression('e0', 'x*0', linked=True)"),
                              QStringLiteral("SetDataExpression('e1', 'x*1', linked=True)")}));
    }

    // errors give the document's line, and leave the document empty
    void errors() {
        Document doc;
        LoadResult r = run(doc, QStringLiteral("Add('page')\n\nx = 1/0\n"));
        QVERIFY(!r.ok);
        QCOMPARE(r.errorLine, 3);
        QVERIFY2(r.error.contains(QLatin1String("ZeroDivisionError")), qPrintable(r.error));
        QVERIFY(r.details.contains(QLatin1String("Traceback")));
        QVERIFY(doc.root()->children().empty());

        // a failing command is a Python exception the program can catch
        r = run(doc, QStringLiteral("try:\n"
                                    "    Add('nosuchwidget')\n"
                                    "except RuntimeError as e:\n"
                                    "    Add('page', name=str(e)[:7].replace(' ', '_'))\n"));
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(doc.root()->children().front()->name(), QStringLiteral("Unknown"));

        r = run(doc, QStringLiteral("GetColormap('heat')\n"));
        QVERIFY(!r.ok);
        QCOMPARE(r.errorLine, 1);
        QVERIFY2(r.error.contains(QLatin1String("not supported")), qPrintable(r.error));

        r = run(doc, QStringLiteral("SetData('x', object())\n"));
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("TypeError")), qPrintable(r.error));

        r = run(doc, QStringLiteral("Add('page'\n"));
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QLatin1String("SyntaxError")), qPrintable(r.error));
    }

    // Export, Print and Save are skipped, as in a plain command file
    void unsafe() {
        Document doc;
        const LoadResult r = run(doc, QStringLiteral("Add('page')\nExport('x.pdf')\n"));
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(r.warnings.join(QLatin1Char('\n')).contains(QLatin1String("Export")));
    }
};

QTEST_GUILESS_MAIN(TestPython)
#include "test_python.moc"
