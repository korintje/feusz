// SPDX-License-Identifier: GPL-3.0-or-later
// The OLE plot prototype (plan §7.5 stage 3), without COM: its document,
// drawing, and editing through a file.
#include "ole/oleplot.h"

#include <QFile>
#include <QImage>
#include <QPainter>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using feusz::ole::OlePlot;

class TestOle : public QObject {
    Q_OBJECT

    static int inkPixels(const OlePlot& plot) {
        QImage image(300, 200, QImage::Format_RGB32);
        QPainter painter(&image);
        plot.paintPlot(painter, QRectF(0, 0, 300, 200));
        painter.end();
        int ink = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                ink += image.pixel(x, y) != qRgb(255, 255, 255);
        return ink;
    }

private slots:
    // A presentation (the editing Feusz' EMF) is kept with the document
    // and drawn instead; one that is no EMF, or with no document, is not
    void presentation() {
        OlePlot drawn;
        drawn.setDocument(QStringLiteral("Add('page', name='page1')\n"));
        const QByteArray emf = drawn.enhancedMetafile();
        QVERIFY(feusz::ole::isPresentableMetafile(emf));
        QVERIFY(!feusz::ole::isPresentableMetafile(emf.left(emf.size() - 4)));
        QVERIFY(!feusz::ole::isPresentableMetafile(QByteArray(100, 'x')));
        QByteArray other = emf;
        other[40] = 'X'; // (not " EMF")
        QVERIFY(!feusz::ole::isPresentableMetafile(other));
        OlePlot plot;
        plot.setDocument(QStringLiteral("Add('page', name='page1')\nSet('width', '3cm')\n"), emf);
        QCOMPARE(plot.presentation(), emf);
        QCOMPARE(plot.enhancedMetafile(), emf);
        QCOMPARE(plot.pageExtent(), drawn.pageExtent());
        // (editing: kept, by the edit's files too, until Feusz saves)
        QSignalSpy edited(&plot, &OlePlot::documentEdited);
        QVERIFY(!plot.edit({}).isEmpty());
        plot.reloadEdited();
        QCOMPARE(plot.presentation(), emf);
        QCOMPARE(edited.count(), 0);
        plot.setDocument(QStringLiteral("Add('page', name='page1')\n"), QByteArray(100, 'x'));
        QVERIFY(plot.presentation().isEmpty());
        plot.setDocument({}, emf);
        QVERIFY(plot.presentation().isEmpty());
    }

    // An edit read back replaces the document: what it changes, data and
    // settings alike, is drawn as a document read afresh would be
    void reloadReplaces() {
        const auto plot = [](const char* y, const char* marker) {
            return QString::fromLatin1(
                       "Add('page', name='page1', autoadd=False)\nTo('page1')\n"
                       "Add('graph', name='graph1', autoadd=False)\nTo('graph1')\n"
                       "Add('axis', name='x', autoadd=False)\n"
                       "Add('axis', name='y', autoadd=False)\nSet('y/direction', 'vertical')\n"
                       "ImportString('x(numeric)','''\n1\n2\n3\n''')\n"
                       "ImportString('y(numeric)','''\n%1\n''')\n"
                       "Add('xy', name='xy1', autoadd=False)\nTo('xy1')\n"
                       "Set('marker', '%2')\n")
                .arg(QString::fromLatin1(y), QString::fromLatin1(marker));
        };
        OlePlot edited;
        edited.setDocument(plot("2\n4\n8", "circle"));
        QVERIFY(edited.error().isEmpty());
        edited.setDocument(plot("1\n1\n5", "square"));
        QVERIFY2(edited.error().isEmpty(), qPrintable(edited.error()));
        OlePlot fresh;
        fresh.setDocument(plot("1\n1\n5", "square"));
        QCOMPARE(edited.enhancedMetafile(), fresh.enhancedMetafile());
        // (a widget the edit removed goes)
        const QString without = plot("1\n1\n5", "square").section(QStringLiteral("Add('xy'"), 0, 0);
        edited.setDocument(without);
        OlePlot none;
        none.setDocument(without);
        QCOMPARE(edited.enhancedMetafile(), none.enhancedMetafile());
    }

    void newPlot() {
        OlePlot plot;
        QVERIFY(plot.document().contains(QLatin1String("Add('graph'")));
        QVERIFY(plot.error().isEmpty());
        QVERIFY(inkPixels(plot) > 200); // (the graph's axes)
        QVERIFY(plot.sizeHint().width() > 100);
    }

    // the document comes from another program's file: commands only
    void untrustedText() {
        OlePlot plot;
        plot.setDocument(QStringLiteral("import os\nos.system('echo no')\n"));
        QVERIFY(!plot.error().isEmpty());
        plot.setDocument(QStringLiteral("Add('page', name='p')\n"));
        QVERIFY(plot.error().isEmpty());
    }

    void editing() {
        OlePlot plot;
        QSignalSpy edited(&plot, &OlePlot::documentEdited);
        const QString file = plot.edit({}); // (no Feusz started)
        QVERIFY(!file.isEmpty());
        QFile f(file);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(f.readAll()), plot.document());
        f.close();
        // as Feusz saves it
        const QString changed =
            plot.document() + QStringLiteral("Set('/page1/graph1/x/label', 'Time')\n");
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(changed.toUtf8());
        f.close();
        QTRY_COMPARE(edited.count(), 1);
        QCOMPARE(plot.document(), changed);
        QVERIFY(plot.error().isEmpty());
    }
};

QTEST_MAIN(TestOle)
#include "test_ole.moc"
