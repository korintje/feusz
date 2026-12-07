// SPDX-License-Identifier: GPL-3.0-or-later
// The plot Feusz puts on the clipboard for OLE containers (plan §7.5
// stage 3): its "Embed Source" is loaded by the OLE server's object as a
// container loads it, and its "Object Descriptor" says what it is.
#include "ole/nativeserver.h"
#include "ole/oleplot.h"
#include "oleclipboard.h"

#include <QApplication>
#include <QMimeData>
#include <QTest>

#include <cstdlib>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
using namespace feusz::ole;
using feusz::app::addOlePlot;
using feusz::app::olePlotFormats;
using feusz::app::renderOlePlot;

namespace {
const QString kDocument = QStringLiteral("Add('page', name='page1', autoadd=False)\nTo('page1')\n"
                                         "Set('width', '12cm')\nSet('height', '6cm')\n"
                                         "Add('label', name='label1', label='copied')\n");

// the EMF the object presents (IDataObject::GetData)
QByteArray presentationOf(IOleObject* object) {
    ComPtr<IDataObject> data;
    if (FAILED(object->QueryInterface(IID_PPV_ARGS(&data))))
        return {};
    FORMATETC format{CF_ENHMETAFILE, nullptr, DVASPECT_CONTENT, -1, TYMED_ENHMF};
    STGMEDIUM medium{};
    if (FAILED(data->GetData(&format, &medium)))
        return {};
    QByteArray bytes(GetEnhMetaFileBits(medium.hEnhMetaFile, 0, nullptr), Qt::Uninitialized);
    GetEnhMetaFileBits(medium.hEnhMetaFile, static_cast<UINT>(bytes.size()),
                       reinterpret_cast<BYTE*>(bytes.data()));
    ReleaseStgMedium(&medium);
    return bytes;
}
} // namespace

class TestOleClipboard : public QObject {
    Q_OBJECT

    // (as Feusz draws it: a picture this server cannot tell from its own)
    QByteArray m_presentation;

private slots:
    void initTestCase() {
        QVERIFY(SUCCEEDED(OleInitialize(nullptr)));
        OlePlot drawn;
        drawn.setDocument(kDocument);
        m_presentation = drawn.enhancedMetafile();
        QVERIFY(isPresentableMetafile(m_presentation));
    }
    void embedSource() {
        QMimeData mime;
        addOlePlot(&mime, kDocument, m_presentation);
        const QList<FORMATETC> formats = olePlotFormats();
        QCOMPARE(formats.size(), 2);
        STGMEDIUM medium{};
        QVERIFY(renderOlePlot(&mime, formats[0], &medium));
        QCOMPARE(medium.tymed, DWORD(TYMED_ISTORAGE));
        CLSID clsid{};
        QCOMPARE(ReadClassStg(medium.pstg, &clsid), S_OK);
        QVERIFY(IsEqualCLSID(clsid, plotClassId));
        // (loaded as a container loads an object it embeds)
        ComPtr<IOleObject> object;
        QCOMPARE(createPlotObject(IID_PPV_ARGS(&object)), S_OK);
        ComPtr<IPersistStorage> persist;
        QCOMPARE(object.As(&persist), S_OK);
        QCOMPARE(persist->Load(medium.pstg), S_OK);
        SIZEL extent{};
        QCOMPARE(object->GetExtent(DVASPECT_CONTENT, &extent), S_OK);
        QVERIFY(std::abs(extent.cx - 12000) <= 1);
        QVERIFY(std::abs(extent.cy - 6000) <= 1);
        QCOMPARE(presentationOf(object.Get()), m_presentation);
        QCOMPARE(persist->HandsOffStorage(), S_OK);
        ReleaseStgMedium(&medium);
    }

    void objectDescriptor() {
        QMimeData mime;
        addOlePlot(&mime, kDocument, m_presentation);
        STGMEDIUM medium{};
        QVERIFY(renderOlePlot(&mime, olePlotFormats()[1], &medium));
        QCOMPARE(medium.tymed, DWORD(TYMED_HGLOBAL));
        const auto* bytes = static_cast<const char*>(GlobalLock(medium.hGlobal));
        QVERIFY(bytes);
        const auto* descriptor = reinterpret_cast<const OBJECTDESCRIPTOR*>(bytes);
        QCOMPARE(descriptor->cbSize, ULONG(GlobalSize(medium.hGlobal)));
        QVERIFY(IsEqualCLSID(descriptor->clsid, plotClassId));
        QCOMPARE(descriptor->dwDrawAspect, DWORD(DVASPECT_CONTENT));
        const SIZEL extent = metafileExtent(m_presentation);
        QCOMPARE(descriptor->sizel.cx, extent.cx);
        QCOMPARE(descriptor->sizel.cy, extent.cy);
        QCOMPARE(descriptor->dwStatus, plotMiscStatus);
        QCOMPARE(QString::fromWCharArray(
                     reinterpret_cast<const wchar_t*>(bytes + descriptor->dwFullUserTypeName)),
                 QStringLiteral("Feusz Plot"));
        QCOMPARE(QString::fromWCharArray(
                     reinterpret_cast<const wchar_t*>(bytes + descriptor->dwSrcOfCopy)),
                 QStringLiteral("Feusz"));
        GlobalUnlock(medium.hGlobal);
        ReleaseStgMedium(&medium);
    }

    // Nothing without a plot, with a picture that cannot be presented, or
    // in a form not offered
    void refused() {
        STGMEDIUM medium{};
        const FORMATETC embed = olePlotFormats()[0];
        QMimeData none;
        QVERIFY(!renderOlePlot(&none, embed, &medium));
        QMimeData unpresentable;
        addOlePlot(&unpresentable, kDocument, QByteArray("not an EMF"));
        QVERIFY(!renderOlePlot(&unpresentable, embed, &medium));
        QMimeData mime;
        addOlePlot(&mime, kDocument, m_presentation);
        FORMATETC other = embed;
        other.tymed = TYMED_HGLOBAL;
        QVERIFY(!renderOlePlot(&mime, other, &medium));
        other = embed;
        other.dwAspect = DVASPECT_ICON;
        QVERIFY(!renderOlePlot(&mime, other, &medium));
        QCOMPARE(medium.tymed, DWORD(TYMED_NULL));
    }
};

QTEST_MAIN(TestOleClipboard)
#include "test_ole_clipboard.moc"
