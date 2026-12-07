// SPDX-License-Identifier: GPL-3.0-or-later
#include "ole/nativeserver.h"

#include <QDataStream>
#include <QImage>
#include <QTemporaryDir>
#include <QTest>

#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
using namespace feusz::ole;

class Sink final : public IAdviseSink {
public:
    ULONG refs = 1;
    int changes = 0;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IAdviseSink)
            return E_NOINTERFACE;
        *out = static_cast<IAdviseSink*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { return --refs; }
    void STDMETHODCALLTYPE OnDataChange(FORMATETC*, STGMEDIUM*) override { ++changes; }
    void STDMETHODCALLTYPE OnViewChange(DWORD, LONG) override { ++changes; }
    void STDMETHODCALLTYPE OnRename(IMoniker*) override {}
    void STDMETHODCALLTYPE OnSave() override {}
    void STDMETHODCALLTYPE OnClose() override {}
};

class TestNativeOle : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QVERIFY(SUCCEEDED(OleInitialize(nullptr))); }
    void cleanupTestCase() { OleUninitialize(); }
    void registration() {
        QTemporaryDir directory;
        QSettings settings(directory.filePath("classes.ini"), QSettings::IniFormat);
        registerNativeServer(settings, QStringLiteral("test server.exe"));
        const QString key = "/CLSID/{070e864c-12a9-4515-838f-455fc402f887}";
        QCOMPARE(settings.value(key + "/LocalServer32/.").toString(),
                 QStringLiteral("\"test server.exe\" -Embedding"));
        QVERIFY(settings.contains(key + "/Insertable/."));
        QVERIFY(!settings.contains(key + "/Control/."));
        QCOMPARE(settings.value(key + "/InprocHandler32/.").toString(), "ole32.dll");
        unregisterNativeServer(settings);
        QVERIFY(settings.allKeys().isEmpty());
    }
    void roundTrip() {
        ComPtr<IOleObject> original;
        QCOMPARE(createPlotObject(IID_PPV_ARGS(&original)), S_OK);
        ComPtr<IPersistStorage> persist;
        QCOMPARE(original.As(&persist), S_OK);
        ComPtr<IStorage> storage;
        QCOMPARE(StgCreateDocfile(nullptr,
                                  STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE |
                                      STGM_DELETEONRELEASE,
                                  0, &storage),
                 S_OK);
        QCOMPARE(persist->InitNew(storage.Get()), S_OK);
        SIZEL size{12000, 8000};
        QCOMPARE(original->SetExtent(DVASPECT_CONTENT, &size), S_OK);
        QCOMPARE(persist->IsDirty(), S_OK);
        QCOMPARE(persist->Save(storage.Get(), TRUE), S_OK);
        QCOMPARE(persist->SaveCompleted(nullptr), S_OK);
        QCOMPARE(persist->IsDirty(), S_FALSE);
        ComPtr<IOleObject> restored;
        QCOMPARE(createPlotObject(IID_PPV_ARGS(&restored)), S_OK);
        ComPtr<IPersistStorage> other;
        QCOMPARE(restored.As(&other), S_OK);
        QCOMPARE(other->Load(storage.Get()), S_OK);
        SIZEL actual{};
        QCOMPARE(restored->GetExtent(DVASPECT_CONTENT, &actual), S_OK);
        QCOMPARE(actual.cx, size.cx);
        QCOMPARE(actual.cy, size.cy);
        ComPtr<IDataObject> data;
        QCOMPARE(restored.As(&data), S_OK);
        FORMATETC format{CF_ENHMETAFILE, nullptr, DVASPECT_CONTENT, -1, TYMED_ENHMF};
        STGMEDIUM medium{};
        QCOMPARE(data->GetData(&format, &medium), S_OK);
        QVERIFY(GetEnhMetaFileBits(medium.hEnhMetaFile, 0, nullptr) > 1000);
        ENHMETAHEADER header{};
        QVERIFY(GetEnhMetaFileHeader(medium.hEnhMetaFile, sizeof(header), &header));
        QCOMPARE(header.rclFrame.right, size.cx);
        QCOMPARE(header.rclFrame.bottom, size.cy);
        // Exercise actual GDI playback, including the right edge. An inconsistent
        // frame/reference-device resolution silently crops the presentation.
        BITMAPINFO bitmap{};
        bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bitmap.bmiHeader.biWidth = 400;
        bitmap.bmiHeader.biHeight = -300;
        bitmap.bmiHeader.biPlanes = 1;
        bitmap.bmiHeader.biBitCount = 32;
        void* pixels = nullptr;
        HDC dc = CreateCompatibleDC(nullptr);
        HBITMAP dib = CreateDIBSection(dc, &bitmap, DIB_RGB_COLORS, &pixels, nullptr, 0);
        QVERIFY(dib);
        const HGDIOBJ previous = SelectObject(dc, dib);
        RECT rectangle{0, 0, 400, 300};
        FillRect(dc, &rectangle, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        QVERIFY(PlayEnhMetaFile(dc, medium.hEnhMetaFile, &rectangle));
        GdiFlush();
        QImage image(static_cast<uchar*>(pixels), 400, 300, QImage::Format_RGB32);
        int rightInk = 0;
        for (int y = 5; y < 260; ++y)
            for (int x = 390; x < 400; ++x)
                rightInk += qGray(image.pixel(x, y)) < 128;
        SelectObject(dc, previous);
        DeleteObject(dib);
        DeleteDC(dc);
        QVERIFY2(rightInk > 100, "Right axis was cropped during EMF playback");
        ReleaseStgMedium(&medium);
        format.cfFormat = CF_METAFILEPICT;
        format.tymed = TYMED_MFPICT;
        QCOMPARE(data->GetData(&format, &medium), S_OK);
        auto* picture = static_cast<METAFILEPICT*>(GlobalLock(medium.hMetaFilePict));
        QVERIFY(picture);
        QVERIFY(GetMetaFileBitsEx(picture->hMF, 0, nullptr) > 1000);
        GlobalUnlock(medium.hMetaFilePict);
        ReleaseStgMedium(&medium);
        format.tymed = TYMED_HGLOBAL;
        QCOMPARE(data->QueryGetData(&format), DV_E_TYMED);
        format.dwAspect = DVASPECT_ICON;
        QCOMPARE(data->QueryGetData(&format), DV_E_DVASPECT);
        QCOMPARE(persist->HandsOffStorage(), S_OK);
    }
    void malformedStorage() {
        ComPtr<IPersistStorage> persist;
        QCOMPARE(createPlotObject(IID_PPV_ARGS(&persist)), S_OK);
        ComPtr<IStorage> storage;
        QCOMPARE(StgCreateDocfile(nullptr,
                                  STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE |
                                      STGM_DELETEONRELEASE,
                                  0, &storage),
                 S_OK);
        ComPtr<IStream> stream;
        QCOMPARE(storage->CreateStream(L"FeuszDocument",
                                       STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0,
                                       &stream),
                 S_OK);
        const char bad[] = "bad";
        QCOMPARE(stream->Write(bad, sizeof(bad), nullptr), S_OK);
        stream.Reset();
        QCOMPARE(persist->Load(storage.Get()), STG_E_INVALIDHEADER);
        // Valid framing must not turn embedded text into an executable Python program.
        QByteArray bytes;
        QDataStream output(&bytes, QIODevice::WriteOnly);
        output.setVersion(QDataStream::Qt_6_8);
        output << quint32(0x46535a31) << qint32(10000) << qint32(10000)
               << QByteArray("import os\nos.system('echo unsafe')\n");
        QCOMPARE(storage->CreateStream(L"FeuszDocument",
                                       STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0,
                                       &stream),
                 S_OK);
        QCOMPARE(stream->Write(bytes.constData(), static_cast<ULONG>(bytes.size()), nullptr), S_OK);
        stream.Reset();
        QCOMPARE(persist->Load(storage.Get()), STG_E_INVALIDHEADER);
        // A tiny file advertising a huge string must be rejected before allocation.
        bytes.resize(16);
        bytes[12] = char(0x7f);
        bytes[13] = bytes[14] = bytes[15] = char(-1);
        QCOMPARE(storage->CreateStream(L"FeuszDocument",
                                       STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0,
                                       &stream),
                 S_OK);
        QCOMPARE(stream->Write(bytes.constData(), static_cast<ULONG>(bytes.size()), nullptr), S_OK);
        stream.Reset();
        QCOMPARE(persist->Load(storage.Get()), STG_E_INVALIDHEADER);
    }
    void notificationsAndPendingSave() {
        ComPtr<IOleObject> object;
        QCOMPARE(createPlotObject(IID_PPV_ARGS(&object)), S_OK);
        ComPtr<IViewObject2> view;
        QCOMPARE(object.As(&view), S_OK);
        Sink sink;
        QCOMPARE(view->SetAdvise(DVASPECT_CONTENT, ADVF_PRIMEFIRST | ADVF_ONLYONCE, &sink), S_OK);
        QCOMPARE(sink.changes, 1);
        QCOMPARE(sink.refs, 1UL);
        ComPtr<IDataObject> data;
        QCOMPARE(object.As(&data), S_OK);
        FORMATETC format{CF_ENHMETAFILE, nullptr, DVASPECT_CONTENT, -1, TYMED_ENHMF};
        DWORD connection = 0;
        QCOMPARE(data->DAdvise(&format, ADVF_NODATA, &sink, &connection), S_OK);
        SIZEL extent{9000, 9000};
        QCOMPARE(object->SetExtent(DVASPECT_CONTENT, &extent), S_OK);
        QCOMPARE(sink.changes, 2);
        QCOMPARE(data->DUnadvise(connection), S_OK);
        QCOMPARE(sink.refs, 1UL);
        ComPtr<IStorage> storage;
        QCOMPARE(StgCreateDocfile(nullptr,
                                  STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE |
                                      STGM_DELETEONRELEASE,
                                  0, &storage),
                 S_OK);
        ComPtr<IPersistStorage> persist;
        QCOMPARE(object.As(&persist), S_OK);
        QCOMPARE(persist->InitNew(storage.Get()), S_OK);
        QCOMPARE(persist->Save(storage.Get(), TRUE), S_OK);
        extent.cx = 11000;
        QCOMPARE(object->SetExtent(DVASPECT_CONTENT, &extent), S_OK);
        QCOMPARE(persist->SaveCompleted(nullptr), S_OK);
        // A change arriving during a container save must still need saving.
        QCOMPARE(persist->IsDirty(), S_OK);
    }
};
QTEST_MAIN(TestNativeOle)
#include "test_native_ole.moc"
