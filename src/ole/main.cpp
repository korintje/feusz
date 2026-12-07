// SPDX-License-Identifier: GPL-3.0-or-later
// feusz_ole: Feusz plots as insertable OLE objects (plan §7.5 stage 3; a
// technical prototype). An ActiveQt server: register it with
// `feusz_ole -regserverperuser`, then insert "Feusz Plot" with Insert >
// Object in Word or PowerPoint. The document is kept in the containing
// file (the property `document`); double-clicking opens it in the Feusz
// beside this program.
#include "ole/oleplot.h"

#include <QApplication>

#include <ActiveQt/QAxBindable>
#include <ActiveQt/QAxFactory>

namespace feusz::ole {

class FeuszPlot : public OlePlot, public QAxBindable {
    Q_OBJECT
    Q_CLASSINFO("ClassID", "{070e864c-12a9-4515-838f-455fc402f887}")
    Q_CLASSINFO("InterfaceID", "{f199a596-9471-45c9-9794-3dc286de6dcf}")
    Q_CLASSINFO("EventsID", "{31d4c07f-4fd0-4cba-90b4-521ad8477b6a}")
    Q_CLASSINFO("Description", "Feusz Plot")
    Q_CLASSINFO("Insertable", "yes")
    Q_CLASSINFO("ToSuperClass", "feusz::ole::FeuszPlot")
    Q_PROPERTY(QString document READ document WRITE setDocument)

public:
    explicit FeuszPlot(QWidget* parent = nullptr) : OlePlot(parent) {}

protected:
    bool mayChangeDocument() override { return requestPropertyChange("document"); }
    void documentChanged() override { propertyChanged("document"); }
};

} // namespace feusz::ole

namespace feusz::ole {

// ActiveQt's factory of FeuszPlot (QAXCLASS), with its registration
// adjusted for Insert > Object
class FeuszPlotFactory : public QAxClass<FeuszPlot> {
public:
    FeuszPlotFactory(const QUuid& lib, const QUuid& app)
        : QAxClass<FeuszPlot>(lib.toString(), app.toString()) {
        qRegisterMetaType<FeuszPlot*>("FeuszPlot*");
    }

    void registerClass(const QString& key, QSettings* settings) const override {
        QAxClass<FeuszPlot>::registerClass(key, settings);
        adjustRegistration(*settings, classID(key).toString());
    }

    void unregisterClass(const QString& key, QSettings* settings) const override {
        QAxClass<FeuszPlot>::unregisterClass(key, settings);
        settings->remove(QStringLiteral("/CLSID/") + classID(key).toString() +
                         QStringLiteral("/AuxUserType"));
        settings->remove(QStringLiteral("/CLSID/") + classID(key).toString() +
                         QStringLiteral("/InprocHandler32"));
    }
};

} // namespace feusz::ole

QAXFACTORY_EXPORT(feusz::ole::FeuszPlotFactory, "{0329cf94-1b59-4882-8a44-c52a312215fe}",
                  "{6988fe6c-8db1-4b8b-a840-7476b742a3fc}")

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    return app.exec();
}

#include "main.moc"
