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
    // the registration: named, and not an ActiveX control (else Word's
    // Insert > Object does not list it)
    void registration() {
        QTemporaryDir dir;
        QSettings settings(dir.filePath(QStringLiteral("reg.ini")), QSettings::IniFormat);
        const QString clsid = QStringLiteral("{070e864c-12a9-4515-838f-455fc402f887}");
        const QString key = QStringLiteral("/CLSID/") + clsid;
        settings.setValue(key + QStringLiteral("/."), QStringLiteral("feuszoleFeuszPlot Class"));
        settings.setValue(key + QStringLiteral("/Control/."), QString());
        settings.setValue(key + QStringLiteral("/Insertable/."), QString());
        feusz::ole::adjustRegistration(settings, clsid);
        QVERIFY(!settings.contains(key + QStringLiteral("/Control/.")));
        QVERIFY(settings.contains(key + QStringLiteral("/Insertable/.")));
        QCOMPARE(settings.value(key + QStringLiteral("/InprocHandler32/.")).toString(),
                 QStringLiteral("ole32.dll"));
        QCOMPARE(settings.value(key + QStringLiteral("/.")).toString(),
                 QStringLiteral("Feusz Plot"));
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
