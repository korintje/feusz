// SPDX-License-Identifier: GPL-3.0-or-later
// Native local OLE server. Registration is an explicit user action, never a build step.
#include "ole/nativeserver.h"

#include <QApplication>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    const QStringList args = app.arguments();
    QSettings classes(QStringLiteral("HKEY_CURRENT_USER\\Software\\Classes"),
                      QSettings::NativeFormat);
    for (const QString& argument : args.mid(1)) {
        if (argument.compare("-regserverperuser", Qt::CaseInsensitive) == 0) {
            feusz::ole::registerNativeServer(classes, app.applicationFilePath());
            return classes.status() == QSettings::NoError ? 0 : 1;
        }
        if (argument.compare("-unregserverperuser", Qt::CaseInsensitive) == 0) {
            feusz::ole::unregisterNativeServer(classes);
            return classes.status() == QSettings::NoError ? 0 : 1;
        }
    }
    const HRESULT initialized = OleInitialize(nullptr);
    if (FAILED(initialized))
        return 1;
    DWORD cookie = 0;
    const HRESULT registered = feusz::ole::registerPlotFactory(&cookie);
    int result = 1;
    if (SUCCEEDED(registered)) {
        result = app.exec();
        CoRevokeClassObject(cookie);
    }
    OleUninitialize();
    return result;
}
