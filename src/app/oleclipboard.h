// SPDX-License-Identifier: GPL-3.0-or-later
// Plots put on the clipboard as OLE objects (plan §7.5 stage 3): copied
// in Feusz and pasted into Word or another OLE container, a plot is
// embedded, shown as Feusz drew it, and edited in Feusz (through the OLE
// server, feusz_ole, which must be registered for that). On Windows only:
// elsewhere nothing is added.
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <QtGlobal>

class QMimeData;
#ifdef Q_OS_WIN
struct tagFORMATETC;
struct tagSTGMEDIUM;
#endif

namespace feusz::app {

// The mime type holding the plot (Feusz' own; the formats OLE reads are
// made from it)
inline constexpr char kOlePlotMimeType[] = "application/x-feusz-ole-plot";

// Adds the plot of `document` (Veusz commands of a one-page document),
// presented as `presentation` (its page as an EMF), to `mime`
void addOlePlot(QMimeData* mime, const QString& document, const QByteArray& presentation);
// Makes the clipboard offer what addOlePlot adds as OLE's "Embed Source"
// and "Object Descriptor" (with the Windows platform)
void registerOlePlotClipboardFormats();

#ifdef Q_OS_WIN
// (for the converter and tests) the formats OLE reads, and one of them
// made from `mime`, owned by the caller
QList<tagFORMATETC> olePlotFormats();
bool renderOlePlot(const QMimeData* mime, const tagFORMATETC& format, tagSTGMEDIUM* medium);
#endif

} // namespace feusz::app
