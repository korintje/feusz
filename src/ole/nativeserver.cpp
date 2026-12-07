// SPDX-License-Identifier: GPL-3.0-or-later
#include "ole/nativeserver.h"

#include "ole/oleplot.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QMessageBox>
#include <QProcess>
#include <QTimer>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <shlobj.h>
#include <vector>

namespace feusz::ole {
namespace {
constexpr wchar_t streamName[] = L"FeuszDocument";
constexpr auto classKey = "/CLSID/{070e864c-12a9-4515-838f-455fc402f887}";
constexpr auto progId = "/Feusz.Plot.1";
bool runningServer = false;
constexpr DWORD maxDocumentBytes = 64 * 1024 * 1024;
QString editorProgram;
QStringList editorArguments;

// What the ActiveQt prototype registered (its ProgIDs, type library,
// application and interfaces), under the same CLSID
constexpr const char* legacyKeys[] = {
    "/feusz_ole.feuszoleFeuszPlot",
    "/feusz_ole.feuszoleFeuszPlot.1",
    "/TypeLib/{0329cf94-1b59-4882-8a44-c52a312215fe}",
    "/AppID/{6988fe6c-8db1-4b8b-a840-7476b742a3fc}",
    "/AppID/feusz_ole.EXE",
    "/Interface/{f199a596-9471-45c9-9794-3dc286de6dcf}",
    "/Interface/{31d4c07f-4fd0-4cba-90b4-521ad8477b6a}",
};

template <typename T> void replace(T*& target, T* value) {
    if (value)
        value->AddRef();
    if (target)
        target->Release();
    target = value;
}

class PlotObject final : public IOleObject,
                         public IDataObject,
                         public IPersistStorage,
                         public IViewObject2 {
public:
    PlotObject() {
        CoAddRefServerProcess();
        QObject::connect(&plot, &OlePlot::documentEdited, &plot, [this] {
            ++revision;
            dirty = true;
            if (closed) {
                warnClosed();
                return;
            }
            notify();
            if (site)
                site->SaveObject();
        });
    }
    ~PlotObject() {
        replace(site, static_cast<IOleClientSite*>(nullptr));
        replace(storage, static_cast<IStorage*>(nullptr));
        replace(oleAdvice, static_cast<IOleAdviseHolder*>(nullptr));
        replace(dataAdvice, static_cast<IDataAdviseHolder*>(nullptr));
        replace(viewAdvice, static_cast<IAdviseSink*>(nullptr));
        if (CoReleaseServerProcess() == 0 && runningServer)
            QTimer::singleShot(250, QCoreApplication::instance(), [] {
                // New activation may have arrived while the shutdown was queued.
                if (CoAddRefServerProcess() == 1)
                    QCoreApplication::quit();
                CoReleaseServerProcess();
            });
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (iid == IID_IUnknown || iid == IID_IOleObject)
            *out = static_cast<IOleObject*>(this);
        else if (iid == IID_IDataObject)
            *out = static_cast<IDataObject*>(this);
        else if (iid == IID_IPersist || iid == IID_IPersistStorage)
            *out = static_cast<IPersistStorage*>(this);
        else if (iid == IID_IViewObject || iid == IID_IViewObject2)
            *out = static_cast<IViewObject2*>(this);
        else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --refs;
        if (!left)
            delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE SetClientSite(IOleClientSite* value) override {
        replace(site, value);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetClientSite(IOleClientSite** out) override {
        if (!out)
            return E_POINTER;
        *out = site;
        if (site)
            site->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetHostNames(LPCOLESTR, LPCOLESTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Close(DWORD option) override {
        // (an edit saved just now, before its notice arrived)
        if (editor)
            plot.reloadEdited();
        if (option != OLECLOSE_NOSAVE && dirty && site) {
            const HRESULT hr = site->SaveObject();
            if (FAILED(hr))
                return hr;
        }
        if (oleAdvice)
            oleAdvice->SendOnClose();
        if (editor) {
            // The container is done with the object, but its editor is
            // open: later edits reach the container no more (the user is
            // told), and the container is let go of
            closed = true;
            replace(site, static_cast<IOleClientSite*>(nullptr));
            AddRef();
            QTimer::singleShot(0, &plot, [this] {
                CoDisconnectObject(static_cast<IOleObject*>(this), 0);
                Release();
            });
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetMoniker(DWORD, IMoniker*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetMoniker(DWORD, DWORD, IMoniker** out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        return OLE_E_CANT_BINDTOSOURCE;
    }
    HRESULT STDMETHODCALLTYPE InitFromData(IDataObject*, BOOL, DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetClipboardData(DWORD, IDataObject** out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE DoVerb(LONG verb, LPMSG, IOleClientSite* active, LONG, HWND,
                                     LPCRECT) override {
        if (verb == OLEIVERB_HIDE)
            return S_OK;
        if (verb != OLEIVERB_PRIMARY && verb != OLEIVERB_SHOW && verb != OLEIVERB_OPEN)
            return OLEOBJ_E_INVALIDVERB;
        if (closed)
            return OLE_E_NOTRUNNING;
        if (active)
            SetClientSite(active);
        if (editor)
            return S_OK;
        const QString file = plot.edit({});
        if (file.isEmpty())
            return E_FAIL;
        editor = new QProcess(&plot);
        // Keep the document and temporary file alive until its own editor exits.
        AddRef();
        QObject::connect(editor, &QProcess::finished, &plot, [this](int, QProcess::ExitStatus) {
            plot.reloadEdited();
            if (site) {
                site->SaveObject();
                site->OnShowWindow(FALSE);
            }
            editor->deleteLater();
            editor = nullptr;
            Release();
        });
        if (editorProgram.isEmpty())
            editor->start(QDir(QCoreApplication::applicationDirPath()).filePath("feusz.exe"),
                          {file});
        else
            editor->start(editorProgram, editorArguments + QStringList{file});
        if (!editor->waitForStarted(5000)) {
            delete editor;
            editor = nullptr;
            Release();
            return E_FAIL;
        }
        if (site) {
            site->ShowObject();
            site->OnShowWindow(TRUE);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumVerbs(IEnumOLEVERB** out) override {
        return OleRegEnumVerbs(plotClassId, out);
    }
    HRESULT STDMETHODCALLTYPE Update() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE IsUpToDate() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetUserClassID(CLSID* out) override { return GetClassID(out); }
    HRESULT STDMETHODCALLTYPE GetUserType(DWORD, LPOLESTR* out) override {
        if (!out)
            return E_POINTER;
        constexpr wchar_t name[] = L"Feusz Plot";
        *out = static_cast<wchar_t*>(CoTaskMemAlloc(sizeof(name)));
        if (!*out)
            return E_OUTOFMEMORY;
        std::memcpy(*out, name, sizeof(name));
        return S_OK;
    }
    // The object's size is its page's (owner's decision, 2026-12-07): a
    // container resizing it scales the presentation, as it does a
    // picture, and the page's layout (in lengths, as in Veusz) is kept.
    // OLE lets an object of fixed size refuse other sizes (E_FAIL).
    HRESULT STDMETHODCALLTYPE SetExtent(DWORD aspect, SIZEL* value) override {
        if (!value)
            return E_POINTER;
        if (aspect != DVASPECT_CONTENT)
            return DV_E_DVASPECT;
        const SIZEL own = extent();
        return std::abs(value->cx - own.cx) <= 1 && std::abs(value->cy - own.cy) <= 1 ? S_OK
                                                                                      : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE GetExtent(DWORD aspect, SIZEL* out) override {
        if (!out)
            return E_POINTER;
        if (aspect != DVASPECT_CONTENT)
            return DV_E_DVASPECT;
        *out = extent();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Advise(IAdviseSink* sink, DWORD* connection) override {
        if (!oleAdvice) {
            const HRESULT hr = CreateOleAdviseHolder(&oleAdvice);
            if (FAILED(hr))
                return hr;
        }
        return oleAdvice->Advise(sink, connection);
    }
    HRESULT STDMETHODCALLTYPE Unadvise(DWORD connection) override {
        return oleAdvice ? oleAdvice->Unadvise(connection) : OLE_E_NOCONNECTION;
    }
    HRESULT STDMETHODCALLTYPE EnumAdvise(IEnumSTATDATA** out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        return oleAdvice ? oleAdvice->EnumAdvise(out) : S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetMiscStatus(DWORD aspect, DWORD* out) override {
        if (!out)
            return E_POINTER;
        *out = 0;
        if (aspect != DVASPECT_CONTENT)
            return DV_E_DVASPECT;
        *out = OLEMISC_SETCLIENTSITEFIRST | OLEMISC_CANTLINKINSIDE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetColorScheme(LOGPALETTE*) override { return S_OK; }

    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* f) override {
        if (!f)
            return E_POINTER;
        if (f->dwAspect != DVASPECT_CONTENT)
            return DV_E_DVASPECT;
        if (f->lindex != -1)
            return DV_E_LINDEX;
        if (f->cfFormat != CF_ENHMETAFILE && f->cfFormat != CF_METAFILEPICT)
            return DV_E_FORMATETC;
        const DWORD medium = f->cfFormat == CF_ENHMETAFILE ? TYMED_ENHMF : TYMED_MFPICT;
        return (f->tymed & medium) ? S_OK : DV_E_TYMED;
    }
    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* f, STGMEDIUM* out) override {
        if (!out)
            return E_POINTER;
        *out = {};
        const HRESULT hr = QueryGetData(f);
        if (FAILED(hr))
            return hr;
        HENHMETAFILE emf = presentation();
        if (!emf)
            return E_FAIL;
        if (f->cfFormat == CF_ENHMETAFILE) {
            out->tymed = TYMED_ENHMF;
            out->hEnhMetaFile = emf;
            return S_OK;
        }
        const HDC screen = GetDC(nullptr);
        const UINT count = GetWinMetaFileBits(emf, 0, nullptr, MM_ANISOTROPIC, screen);
        std::vector<BYTE> bits(count);
        const UINT copied =
            count ? GetWinMetaFileBits(emf, count, bits.data(), MM_ANISOTROPIC, screen) : 0;
        ReleaseDC(nullptr, screen);
        DeleteEnhMetaFile(emf);
        if (!copied)
            return E_FAIL;
        HMETAFILE wmf = SetMetaFileBitsEx(copied, bits.data());
        if (!wmf)
            return E_FAIL;
        HGLOBAL handle = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(METAFILEPICT));
        auto* picture = handle ? static_cast<METAFILEPICT*>(GlobalLock(handle)) : nullptr;
        if (!picture) {
            if (handle)
                GlobalFree(handle);
            DeleteMetaFile(wmf);
            return E_OUTOFMEMORY;
        }
        const SIZEL size = extent();
        *picture = {MM_ANISOTROPIC, size.cx, size.cy, wmf};
        GlobalUnlock(handle);
        out->tymed = TYMED_MFPICT;
        out->hMetaFilePict = handle;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override {
        if (!out)
            return E_POINTER;
        out->ptd = nullptr;
        return DATA_S_SAMEFORMATETC;
    }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (direction != DATADIR_GET)
            return E_NOTIMPL;
        FORMATETC formats[] = {{CF_ENHMETAFILE, nullptr, DVASPECT_CONTENT, -1, TYMED_ENHMF},
                               {CF_METAFILEPICT, nullptr, DVASPECT_CONTENT, -1, TYMED_MFPICT}};
        return SHCreateStdEnumFmtEtc(2, formats, out);
    }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC* f, DWORD flags, IAdviseSink* sink,
                                      DWORD* connection) override {
        if (!dataAdvice) {
            const HRESULT hr = CreateDataAdviseHolder(&dataAdvice);
            if (FAILED(hr))
                return hr;
        }
        return dataAdvice->Advise(this, f, flags, sink, connection);
    }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD connection) override {
        return dataAdvice ? dataAdvice->Unadvise(connection) : OLE_E_NOCONNECTION;
    }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA** out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        return dataAdvice ? dataAdvice->EnumAdvise(out) : S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetClassID(CLSID* out) override {
        if (!out)
            return E_POINTER;
        *out = plotClassId;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE IsDirty() override { return dirty ? S_OK : S_FALSE; }
    HRESULT STDMETHODCALLTYPE InitNew(IStorage* value) override {
        if (!value)
            return E_POINTER;
        replace(storage, value);
        plot.setDocument({});
        ++revision;
        dirty = true;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Load(IStorage* value) override {
        if (!value)
            return E_POINTER;
        IStream* stream = nullptr;
        HRESULT hr =
            value->OpenStream(streamName, nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &stream);
        if (FAILED(hr))
            return hr;
        STATSTG stat{};
        hr = stream->Stat(&stat, STATFLAG_NONAME);
        QByteArray bytes;
        if (SUCCEEDED(hr) && stat.cbSize.QuadPart <= maxDocumentBytes) {
            bytes.resize(static_cast<qsizetype>(stat.cbSize.QuadPart));
            ULONG count = 0;
            hr = stream->Read(bytes.data(), static_cast<ULONG>(bytes.size()), &count);
            if (SUCCEEDED(hr) && count != bytes.size())
                hr = STG_E_READFAULT;
        } else if (SUCCEEDED(hr))
            hr = STG_E_INVALIDHEADER;
        stream->Release();
        if (FAILED(hr))
            return hr;
        QDataStream input(bytes);
        input.setVersion(QDataStream::Qt_6_8);
        quint32 magic = 0, length = 0;
        qint32 x = 0, y = 0;
        input >> magic >> x >> y >> length;
        if (input.status() != QDataStream::Ok || magic != 0x46535a31 || x <= 0 || y <= 0 ||
            bytes.size() < 16 || length != bytes.size() - 16)
            return STG_E_INVALIDHEADER;
        const QString text = QString::fromUtf8(bytes.constData() + 16, length);
        OlePlot candidate;
        candidate.setDocument(text);
        if (!candidate.error().isEmpty())
            return STG_E_INVALIDHEADER;
        // (the size saved is the page's: the document's own is used)
        plot.setDocument(text);
        replace(storage, value);
        ++revision;
        dirty = false;
        notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Save(IStorage* value, BOOL) override {
        if (!value)
            return E_POINTER;
        QByteArray bytes;
        QDataStream output(&bytes, QIODevice::WriteOnly);
        output.setVersion(QDataStream::Qt_6_8);
        const SIZEL size = extent();
        output << quint32(0x46535a31) << qint32(size.cx) << qint32(size.cy)
               << plot.document().toUtf8();
        if (bytes.size() > maxDocumentBytes)
            return STG_E_MEDIUMFULL;
        IStream* stream = nullptr;
        HRESULT hr = value->CreateStream(
            streamName, STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stream);
        if (FAILED(hr))
            return hr;
        ULONG count = 0;
        hr = stream->Write(bytes.constData(), static_cast<ULONG>(bytes.size()), &count);
        stream->Release();
        if (SUCCEEDED(hr) && count != bytes.size())
            hr = STG_E_WRITEFAULT;
        if (SUCCEEDED(hr))
            hr = WriteClassStg(value, plotClassId);
        if (SUCCEEDED(hr))
            savedRevision = revision;
        return hr;
    }
    HRESULT STDMETHODCALLTYPE SaveCompleted(IStorage* value) override {
        if (value)
            replace(storage, value);
        dirty = revision != savedRevision;
        if (oleAdvice)
            oleAdvice->SendOnSave();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE HandsOffStorage() override {
        replace(storage, static_cast<IStorage*>(nullptr));
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Draw(DWORD aspect, LONG index, void*, DVTARGETDEVICE*, HDC, HDC dc,
                                   LPCRECTL bounds, LPCRECTL, BOOL(CALLBACK* proceed)(ULONG_PTR),
                                   ULONG_PTR arg) override {
        if (aspect != DVASPECT_CONTENT)
            return DV_E_DVASPECT;
        if (index != -1)
            return DV_E_LINDEX;
        if (!dc || !bounds)
            return E_POINTER;
        if (proceed && !proceed(arg))
            return E_ABORT;
        return draw(dc, *bounds);
    }
    HRESULT STDMETHODCALLTYPE GetColorSet(DWORD, LONG, void*, DVTARGETDEVICE*, HDC,
                                          LOGPALETTE** out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        return S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Freeze(DWORD, LONG, void*, DWORD*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Unfreeze(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetAdvise(DWORD aspects, DWORD flags, IAdviseSink* sink) override {
        if (!(aspects & DVASPECT_CONTENT))
            return DV_E_DVASPECT;
        replace(viewAdvice, sink);
        viewFlags = flags;
        if (sink && (flags & ADVF_PRIMEFIRST))
            notifyView();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetAdvise(DWORD* aspects, DWORD* flags, IAdviseSink** sink) override {
        if (aspects)
            *aspects = DVASPECT_CONTENT;
        if (flags)
            *flags = viewFlags;
        if (sink) {
            *sink = viewAdvice;
            if (*sink)
                (*sink)->AddRef();
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetExtent(DWORD aspect, LONG index, DVTARGETDEVICE*,
                                        LPSIZEL out) override {
        if (index != -1)
            return DV_E_LINDEX;
        return GetExtent(aspect, out);
    }

private:
    SIZEL extent() const {
        const QSize size = plot.pageExtent();
        return {size.width(), size.height()};
    }
    // (once: an edit after the container closed the object is kept only
    // in the editor)
    void warnClosed() {
        if (warned)
            return;
        warned = true;
        auto* box = new QMessageBox(
            QMessageBox::Warning, QCoreApplication::translate("FeuszOle", "Feusz Plot"),
            QCoreApplication::translate(
                "FeuszOle", "The document holding this plot was closed, so changes saved "
                            "now no longer reach it. Save the plot to a file in Feusz with "
                            "Save As to keep them."));
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->show();
    }
    void notifyView() {
        if (!viewAdvice)
            return;
        IAdviseSink* sink = viewAdvice;
        sink->AddRef();
        if (viewFlags & ADVF_ONLYONCE)
            replace(viewAdvice, static_cast<IAdviseSink*>(nullptr));
        sink->OnViewChange(DVASPECT_CONTENT, -1);
        sink->Release();
    }
    void notify() {
        notifyView();
        if (dataAdvice)
            dataAdvice->SendOnDataChange(this, 0, 0);
    }
    HRESULT draw(HDC dc, const RECTL& bounds) {
        HENHMETAFILE emf = presentation();
        if (!emf)
            return E_FAIL;
        const RECT area{bounds.left, bounds.top, bounds.right, bounds.bottom};
        const BOOL result = PlayEnhMetaFile(dc, emf, &area);
        DeleteEnhMetaFile(emf);
        return result ? S_OK : E_FAIL;
    }
    // The first page as the export writer's EMF, whose frame is the page
    // and so the object's size
    HENHMETAFILE presentation() const {
        const QByteArray bytes = plot.enhancedMetafile();
        if (bytes.size() < qsizetype(sizeof(ENHMETAHEADER)) ||
            bytes.size() > std::numeric_limits<UINT>::max())
            return nullptr;
        return SetEnhMetaFileBits(static_cast<UINT>(bytes.size()),
                                  reinterpret_cast<const BYTE*>(bytes.constData()));
    }
    ULONG refs = 1;
    OlePlot plot;
    QProcess* editor = nullptr;
    IOleClientSite* site = nullptr;
    IStorage* storage = nullptr;
    IOleAdviseHolder* oleAdvice = nullptr;
    IDataAdviseHolder* dataAdvice = nullptr;
    IAdviseSink* viewAdvice = nullptr;
    DWORD viewFlags = 0;
    bool dirty = true;
    bool closed = false; // closed by the container while being edited
    bool warned = false;
    quint64 revision = 0;
    quint64 savedRevision = 0;
};

class Factory final : public IClassFactory {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IClassFactory)
            return E_NOINTERFACE;
        *out = static_cast<IClassFactory*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --refs;
        if (!left)
            delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid, void** out) override {
        if (outer)
            return CLASS_E_NOAGGREGATION;
        return createPlotObject(iid, out);
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        if (lock)
            CoAddRefServerProcess();
        else if (!CoReleaseServerProcess())
            QCoreApplication::quit();
        return S_OK;
    }

private:
    ULONG refs = 1;
};
} // namespace

HRESULT createPlotObject(REFIID iid, void** out) {
    if (!out)
        return E_POINTER;
    auto* object = new PlotObject;
    const HRESULT hr = object->QueryInterface(iid, out);
    object->Release();
    return hr;
}
HRESULT registerPlotFactory(DWORD* cookie) {
    runningServer = true;
    auto* factory = new Factory;
    const HRESULT hr = CoRegisterClassObject(plotClassId, factory, CLSCTX_LOCAL_SERVER,
                                             REGCLS_MULTIPLEUSE, cookie);
    factory->Release();
    return hr;
}
void setEditor(const QString& program, const QStringList& arguments) {
    editorProgram = program;
    editorArguments = arguments;
}
void registerNativeServer(QSettings& settings, const QString& executable) {
    const QString key = QString::fromLatin1(classKey);
    settings.remove(key);
    for (const char* legacy : legacyKeys)
        settings.remove(QString::fromLatin1(legacy));
    settings.setValue(key + "/.", "Feusz Plot");
    settings.setValue(key + "/LocalServer32/.",
                      '"' + QDir::toNativeSeparators(executable) + "\" -Embedding");
    settings.setValue(key + "/Insertable/.", "");
    settings.setValue(key + "/InprocHandler32/.", "ole32.dll");
    settings.setValue(key + "/ProgID/.", "Feusz.Plot.1");
    settings.setValue(key + "/AuxUserType/2/.", "Feusz Plot");
    settings.setValue(key + "/Verb/0/.", "Edit,0,2");
    settings.setValue(QString::fromLatin1(progId) + "/.", "Feusz Plot");
    settings.setValue(QString::fromLatin1(progId) + "/CLSID/.",
                      "{070e864c-12a9-4515-838f-455fc402f887}");
    settings.setValue(QString::fromLatin1(progId) + "/Insertable/.", "");
    settings.sync();
}
void unregisterNativeServer(QSettings& settings) {
    settings.remove(QString::fromLatin1(classKey));
    for (const char* legacy : legacyKeys)
        settings.remove(QString::fromLatin1(legacy));
    settings.remove(QString::fromLatin1(progId));
    settings.sync();
}
} // namespace feusz::ole
