// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QSettings>
#include <qt_windows.h>

#include <ole2.h>

namespace feusz::ole {
inline constexpr CLSID plotClassId = {
    0x070e864c, 0x12a9, 0x4515, {0x83, 0x8f, 0x45, 0x5f, 0xc4, 0x02, 0xf8, 0x87}};
// Creates an STA object; callers must initialize OLE and run a Qt event loop.
HRESULT createPlotObject(REFIID iid, void** object);
void registerNativeServer(QSettings& settings, const QString& executable);
void unregisterNativeServer(QSettings& settings);
HRESULT registerPlotFactory(DWORD* cookie);
} // namespace feusz::ole
