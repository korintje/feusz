// SPDX-License-Identifier: GPL-3.0-or-later
#include "oleclipboard.h"

#include <QDataStream>
#include <QGuiApplication>
#include <QIODevice>
#include <QMimeData>

#ifdef Q_OS_WIN
#include "olestorage/plotstorage.h"

#include <QWindowsMimeConverter>
#endif

namespace feusz::app {

void addOlePlot(QMimeData* mime, const QString& document, const QByteArray& presentation) {
#ifdef Q_OS_WIN
    QByteArray bytes;
    QDataStream output(&bytes, QIODevice::WriteOnly);
    output.setVersion(QDataStream::Qt_6_8);
    output << document << presentation;
    mime->setData(QLatin1String(kOlePlotMimeType), bytes);
#else
    Q_UNUSED(mime);
    Q_UNUSED(document);
    Q_UNUSED(presentation);
#endif
}

#ifdef Q_OS_WIN
namespace {

CLIPFORMAT embedSourceFormat() {
    static const auto format = CLIPFORMAT(RegisterClipboardFormatW(L"Embed Source"));
    return format;
}

CLIPFORMAT objectDescriptorFormat() {
    static const auto format = CLIPFORMAT(RegisterClipboardFormatW(L"Object Descriptor"));
    return format;
}

bool offered(const FORMATETC& f) {
    return f.dwAspect == DVASPECT_CONTENT &&
           ((f.cfFormat == embedSourceFormat() && (f.tymed & TYMED_ISTORAGE)) ||
            (f.cfFormat == objectDescriptorFormat() && (f.tymed & TYMED_HGLOBAL)));
}

class OlePlotConverter final : public QWindowsMimeConverter {
public:
    bool canConvertFromMime(const FORMATETC& f, const QMimeData* mime) const override {
        return offered(f) && mime->hasFormat(QLatin1String(kOlePlotMimeType));
    }
    bool convertFromMime(const FORMATETC& f, const QMimeData* mime,
                         STGMEDIUM* medium) const override {
        return renderOlePlot(mime, f, medium);
    }
    QList<FORMATETC> formatsForMime(const QString& mimeType, const QMimeData*) const override {
        return mimeType == QLatin1String(kOlePlotMimeType) ? olePlotFormats() : QList<FORMATETC>();
    }
    bool canConvertToMime(const QString&, IDataObject*) const override { return false; }
    QVariant convertToMime(const QString&, IDataObject*, QMetaType) const override { return {}; }
    QString mimeForFormat(const FORMATETC&) const override { return {}; }
};

} // namespace

QList<FORMATETC> olePlotFormats() {
    // (the order OLE containers look for: the object, then what it is)
    FORMATETC embed{embedSourceFormat(), nullptr, DVASPECT_CONTENT, -1, TYMED_ISTORAGE};
    FORMATETC descriptor{objectDescriptorFormat(), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    return {embed, descriptor};
}

bool renderOlePlot(const QMimeData* mime, const FORMATETC& format, STGMEDIUM* medium) {
    if (!medium || !offered(format) || !mime->hasFormat(QLatin1String(kOlePlotMimeType)))
        return false;
    QDataStream input(mime->data(QLatin1String(kOlePlotMimeType)));
    input.setVersion(QDataStream::Qt_6_8);
    ole::StoredPlot plot;
    input >> plot.document >> plot.presentation;
    if (input.status() != QDataStream::Ok || !ole::isPresentableMetafile(plot.presentation))
        return false;
    plot.extent = ole::metafileExtent(plot.presentation);
    *medium = {};
    if (format.cfFormat == embedSourceFormat()) {
        IStorage* storage = nullptr;
        if (FAILED(ole::newPlotStorage(plot, &storage)))
            return false;
        medium->tymed = TYMED_ISTORAGE;
        medium->pstg = storage;
    } else {
        const HGLOBAL descriptor = ole::newPlotObjectDescriptor(plot.extent);
        if (!descriptor)
            return false;
        medium->tymed = TYMED_HGLOBAL;
        medium->hGlobal = descriptor;
    }
    medium->pUnkForRelease = nullptr;
    return true;
}
#endif

void registerOlePlotClipboardFormats() {
#ifdef Q_OS_WIN
    // (only with the Windows platform, whose clipboard uses converters)
    if (QGuiApplication::platformName() == QLatin1String("windows")) {
        // Never destroyed: a converter unregisters itself from the platform integration,
        // which is gone by the time statics are destroyed (Qt asserts then), and the
        // clipboard is flushed while the integration is torn down, which needs it
        static const auto* const converter = new OlePlotConverter;
        Q_UNUSED(converter);
    }
#endif
}

} // namespace feusz::app
