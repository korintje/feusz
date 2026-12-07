// SPDX-License-Identifier: GPL-3.0-or-later
// A local OLE server of Feusz plots (plan §7.5 stage 3), for Word,
// PowerPoint and other OLE containers: plots are embedded (never linked
// or activated in place), presented as the first page's EMF at the
// page's size, and edited in Feusz through a temporary file.
#pragma once
#include <QSettings>
#include <QStringList>
#include <qt_windows.h>

#include <ole2.h>

namespace feusz::ole {
inline constexpr CLSID plotClassId = {
    0x070e864c, 0x12a9, 0x4515, {0x83, 0x8f, 0x45, 0x5f, 0xc4, 0x02, 0xf8, 0x87}};
// Creates an STA object; callers must initialize OLE and run a Qt event loop.
HRESULT createPlotObject(REFIID iid, void** object);
// Registration in `settings` (the registry's Software\Classes), removing
// what the ActiveQt prototype registered as well
void registerNativeServer(QSettings& settings, const QString& executable);
void unregisterNativeServer(QSettings& settings);
HRESULT registerPlotFactory(DWORD* cookie);
// The program (and its first arguments) that opening a plot starts, with
// the document's file last; by default the feusz beside this program
void setEditor(const QString& program, const QStringList& arguments = {});
} // namespace feusz::ole
