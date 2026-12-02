// SPDX-License-Identifier: GPL-3.0-or-later
// Datasets: reading (ImportString & co.), saving and undo.
//
// The data_cases test replays edge cases recorded from Veusz itself
// (tests/data/data_cases.txt, made by tools/spec_extract/make_data_cases.py).
#include "core/commandinterface.h"
#include "core/dates.h"
#include "core/document.h"
#include "core/error.h"
#include "core/simpleread.h"
#include "core/vszreader.h"
#include "core/vszwriter.h"

#include <QFile>
#include <QTest>

#include <cmath>

using namespace feusz;

namespace {

struct DataCase {
    QString name, commands, expected;
};

QList<DataCase> readCases() {
    QFile f(QStringLiteral(FEUSZ_DATA_CASES));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QString text = QString::fromUtf8(f.readAll());
    QList<DataCase> cases;
    const QStringList parts = text.split(QStringLiteral("=== "), Qt::SkipEmptyParts);
    for (const QString& part : parts) {
        const qsizetype nl = part.indexOf(QLatin1Char('\n'));
        const qsizetype sep = part.indexOf(QStringLiteral("\n---\n"));
        cases.append({part.left(nl), part.mid(nl + 1, sep - nl - 1), part.mid(sep + 5)});
    }
    return cases;
}

} // namespace

class TestDatasets : public QObject {
    Q_OBJECT

private slots:
    void dataCases_data() {
        QTest::addColumn<QString>("commands");
        QTest::addColumn<QString>("expected");
        const QList<DataCase> cases = readCases();
        QVERIFY2(cases.size() >= 15, "data cases missing");
        for (const DataCase& c : cases)
            QTest::newRow(c.name.toUtf8().constData()) << c.commands << c.expected;
    }

    // The same commands produce the same saved data as in Veusz.
    void dataCases() {
        QFETCH(QString, commands);
        QFETCH(QString, expected);
        Document doc;
        const LoadResult r = loadCommandScript(doc, commands);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(dataSaveText(doc), expected);

        // and saving is stable
        Document again;
        QVERIFY(loadCommandScript(again, dataSaveText(doc)).ok);
        QCOMPARE(dataSaveText(again), expected);
    }

    void importUndoRedo() {
        Document doc;
        CommandInterface ci(doc);
        ci.SetData(QStringLiteral("x"), QVariantList{1, 2, 3});
        ci.TagDatasets(QStringLiteral("t"), QVariantList{QStringLiteral("x")});
        const QStringList names =
            ci.ImportString(QStringLiteral("x y(text)"), QStringLiteral("5 a\n6 b\n"));
        QCOMPARE(names, (QStringList{QStringLiteral("x"), QStringLiteral("y")}));
        QCOMPARE(doc.dataset(QStringLiteral("x"))->size(), 2);
        QVERIFY(doc.datasets().at(QStringLiteral("x")).tags.isEmpty());
        QCOMPARE(doc.dataset(QStringLiteral("y"))->dataType(), QStringLiteral("text"));

        doc.undo();
        QCOMPARE(ci.GetDatasets(), QStringList{QStringLiteral("x")});
        QCOMPARE(doc.dataset(QStringLiteral("x"))->size(), 3);
        QCOMPARE(doc.datasets().at(QStringLiteral("x")).tags, QStringList{QStringLiteral("t")});
        doc.undo(); // tag
        QVERIFY(doc.datasets().at(QStringLiteral("x")).tags.isEmpty());
        doc.redo();
        doc.redo();
        QCOMPARE(ci.GetDatasets(), (QStringList{QStringLiteral("x"), QStringLiteral("y")}));

        doc.applyOperation(OperationDatasetsSet::remove(QStringLiteral("y")));
        QCOMPARE(ci.GetDatasets(), QStringList{QStringLiteral("x")});
        doc.undo();
        QCOMPARE(ci.GetDatasets(), (QStringList{QStringLiteral("x"), QStringLiteral("y")}));
    }

    void errors() {
        Document doc;
        CommandInterface ci(doc);
        QVERIFY_THROWS_EXCEPTION(Error, ci.SetData(QStringLiteral("x"), QVariantList{1, 2},
                                                   QVariantList{1}));
        QVERIFY_THROWS_EXCEPTION(Error, ci.SetData(QStringLiteral("x"),
                                                   QVariantList{QStringLiteral("a")}));
        QVERIFY_THROWS_EXCEPTION(Error, ci.SetDataRange(QStringLiteral("r"), 0,
                                                        QVariantList{0, 1}));
        QVERIFY_THROWS_EXCEPTION(Error, ci.TagDatasets(QStringLiteral("t"),
                                                       QVariantList{QStringLiteral("nope")}));
        QVERIFY(ci.GetDatasets().isEmpty());
        QVERIFY(!doc.canUndo());
    }

    void invalidConversions() {
        const SimpleReadResult r =
            simpleRead(QStringLiteral("x"), QStringLiteral("1\nfoo\nbar\n2\n"));
        QCOMPARE(r.invalidConversions.value(QStringLiteral("x")), 2);
        QCOMPARE(r.datasets.at(QStringLiteral("x"))->size(), 4);
    }

    void pythonFloat() {
        QCOMPARE(*pyFloatFromString(QStringLiteral(" 1_000.5 ")), 1000.5);
        QCOMPARE(*pyFloatFromString(QStringLiteral("-Infinity")), -INFINITY);
        QVERIFY(std::isnan(*pyFloatFromString(QStringLiteral("NaN"))));
        QCOMPARE(*pyFloatFromString(QStringLiteral("1e999")), INFINITY);
        QCOMPARE(*pyFloatFromString(QStringLiteral(".5")), 0.5);
        QCOMPARE(*pyFloatFromString(QStringLiteral("5.")), 5.0);
        QVERIFY(!pyFloatFromString(QStringLiteral("1__0")));
        QVERIFY(!pyFloatFromString(QStringLiteral("_1")));
        QVERIFY(!pyFloatFromString(QStringLiteral("0x10")));
        QVERIFY(!pyFloatFromString(QStringLiteral("")));
    }

    void dates() {
        QCOMPARE(dateStringToDate(QStringLiteral("2009-01-01")), 0.0);
        QCOMPARE(dateStringToDate(QStringLiteral("2009-01-02T00:00:01.25")), 86401.25);
        QCOMPARE(dateStringToDate(QStringLiteral("2008-12-31")), -86400.0);
        QVERIFY(std::isnan(dateStringToDate(QStringLiteral("2009-02-30"))));
        QCOMPARE(dateFloatToString(-0.5), QStringLiteral("2008-12-31T23:59:59.500000"));
        QCOMPARE(dateFloatToString(86401.25), QStringLiteral("2009-01-02T00:00:01.250000"));
        QCOMPARE(dateFloatToString(NAN), QStringLiteral("nan"));
        QVERIFY(isDateTime(QStringLiteral("12:00:00")));
        QVERIFY(!isDateTime(QStringLiteral("")));
    }
};

QTEST_GUILESS_MAIN(TestDatasets)
#include "test_datasets.moc"
