// SPDX-License-Identifier: GPL-3.0-or-later
#include "ole/oleplot.h"

#include "core/vszreader.h"
#include "core/vszwriter.h"
#include "render/emfwriter.h"
#include "render/painter.h"
#include "render/renderer.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPainter>
#include <QProcess>
#include <QSaveFile>
#include <qt_windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace feusz::ole {

QString newPlotText() {
    Document doc;
    loadCommandScript(doc, QStringLiteral("Add('page', name='page1')\n"
                                          "To('page1')\n"
                                          "Add('graph', name='graph1')\n"));
    return documentSaveText(doc);
}

OlePlot::OlePlot(QWidget* parent) : QWidget(parent), m_doc(std::make_unique<Document>()) {
    setDocument({});
    // (the Feusz window saves with QSaveFile: the file is replaced, so its
    // folder is watched too)
    // (once they are quiet: a save is several changes, a temporary file
    // written and renamed for each file)
    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(200);
    connect(&m_reloadTimer, &QTimer::timeout, this, &OlePlot::reloadEdited);
    const auto changed = [this] { m_reloadTimer.start(); };
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, changed);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, changed);
}

OlePlot::~OlePlot() = default;

void OlePlot::setDocument(const QString& text, const QByteArray& presentation) {
    m_text = text.isEmpty() ? newPlotText() : text;
    m_presentation =
        !text.isEmpty() && isPresentableMetafile(presentation) ? presentation : QByteArray();
    const LoadResult r = loadCommandScript(*m_doc, m_text);
    m_error = r.ok ? QString() : r.error;
    update();
}

QSize OlePlot::sizeHint() const {
    const std::vector<const Widget*> pages = render::pages(*m_doc);
    if (pages.empty())
        return {400, 300};
    const QSizeF size = render::renderPage(*m_doc, *pages.front()).list.pageSize();
    return (size * logicalDpiX() / 72.0).toSize();
}

void OlePlot::paintPlot(QPainter& painter, const QRectF& area) const {
    painter.fillRect(area, Qt::white);
    const std::vector<const Widget*> pages = render::pages(*m_doc);
    if (!m_error.isEmpty() || pages.empty()) {
        painter.drawText(area, Qt::AlignCenter | Qt::TextWordWrap,
                         m_error.isEmpty() ? tr("Empty Feusz plot") : m_error);
        return;
    }
    const render::DisplayList list = render::renderPage(*m_doc, *pages.front()).list;
    const QSizeF size = list.pageSize();
    if (size.isEmpty())
        return;
    const double scale = std::min(area.width() / size.width(), area.height() / size.height());
    painter.save();
    painter.translate(area.center() - QPointF(size.width(), size.height()) * scale / 2);
    painter.scale(scale, scale);
    render::replay(list, painter);
    painter.restore();
}

void trace(const QString& text) {
    static const QString file =
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("feusz_ole.log"));
    static const bool enabled = QFile::exists(file);
    if (!enabled)
        return;
    QFile log(file);
    if (log.open(QIODevice::Append | QIODevice::Text))
        log.write((QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + QLatin1Char(' ') +
                   text + QLatin1Char('\n'))
                      .toUtf8());
}

std::optional<QByteArray> readFileSharing(const QString& file, qint64 maximum,
                                          const std::function<void()>& whileOpen) {
    const std::wstring name = QDir::toNativeSeparators(file).toStdWString();
    const HANDLE handle = CreateFileW(name.c_str(), GENERIC_READ,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return std::nullopt;
    if (whileOpen)
        whileOpen();
    QByteArray bytes;
    char buffer[65536];
    DWORD count = 0;
    bool ok = true;
    while (bytes.size() <= maximum) {
        if (!ReadFile(handle, buffer, sizeof buffer, &count, nullptr)) {
            ok = false;
            break;
        }
        if (!count)
            break;
        bytes.append(buffer, count);
    }
    CloseHandle(handle);
    if (!ok)
        return std::nullopt;
    return bytes.left(maximum + 1);
}

bool isPresentableMetafile(const QByteArray& bytes) {
    // (EMR_HEADER: type 1, its size, the frames, " EMF" at 40, the file's
    // size at 48)
    if (bytes.size() < 88 || bytes.size() > 64 * 1024 * 1024)
        return false;
    const auto u32 = [&](int at) {
        quint32 v = 0;
        std::memcpy(&v, bytes.constData() + at, sizeof v);
        return v;
    };
    return u32(0) == 1 && u32(40) == 0x464D4520 && u32(48) == quint32(bytes.size());
}

QByteArray OlePlot::enhancedMetafile() const {
    if (!m_presentation.isEmpty())
        return m_presentation;
    const std::vector<const Widget*> pages = render::pages(*m_doc);
    if (!m_error.isEmpty() || pages.empty())
        return {};
    return render::writeEmf(render::renderPage(*m_doc, *pages.front()).list);
}

QSize OlePlot::pageExtent() const {
    if (!m_presentation.isEmpty()) {
        // (the presentation's frame: rclFrame, inclusive, at 24)
        qint32 frame[4];
        std::memcpy(frame, m_presentation.constData() + 24, sizeof frame);
        return {std::max(1, frame[2] - frame[0] + 1), std::max(1, frame[3] - frame[1] + 1)};
    }
    const std::vector<const Widget*> pages = render::pages(*m_doc);
    if (!m_error.isEmpty() || pages.empty())
        return {10000, 7500};
    const QSizeF size = render::pageSize(*m_doc, *pages.front());
    // (as writeEmf's frame)
    return {std::max(1, int(std::lround(size.width() * 2540 / 72))),
            std::max(1, int(std::lround(size.height() * 2540 / 72)))};
}

void OlePlot::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    paintPlot(painter, rect());
}

void OlePlot::mouseDoubleClickEvent(QMouseEvent* event) {
    edit(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("feusz.exe")));
    event->accept();
}

QString OlePlot::edit(const QString& program) {
    if (!m_dir) {
        m_dir = std::make_unique<QTemporaryDir>();
        if (!m_dir->isValid())
            return {};
    }
    m_editing = m_dir->filePath(QStringLiteral("plot.fsz"));
    // The files are the plot as it is, its presentation too: what is read
    // back from them (when they change, and when the editor ends, saved or
    // not) is the plot until Feusz saves it again
    const QString emf = m_dir->filePath(QStringLiteral("plot.emf"));
    if (m_presentation.isEmpty())
        QFile::remove(emf);
    else if (QSaveFile e(emf);
             !e.open(QIODevice::WriteOnly) || e.write(m_presentation) < 0 || !e.commit())
        return {};
    QSaveFile f(m_editing);
    if (!f.open(QIODevice::WriteOnly))
        return {};
    f.write(m_text.toUtf8());
    if (!f.commit())
        return {};
    m_watcher.removePaths(m_watcher.files() + m_watcher.directories());
    m_watcher.addPath(m_editing);
    m_watcher.addPath(m_dir->path());
    if (!program.isEmpty())
        QProcess::startDetached(program, editorArguments());
    return m_editing;
}

QStringList OlePlot::editorArguments() const {
    if (m_editing.isEmpty())
        return {};
    return {QStringLiteral("--ole-presentation"), m_dir->filePath(QStringLiteral("plot.emf")),
            m_editing};
}

void OlePlot::reloadEdited() {
    const auto state = [](const QString& file) {
        const QFileInfo fi(file);
        return fi.exists() ? QStringLiteral("%1 bytes, %2")
                                 .arg(fi.size())
                                 .arg(fi.lastModified().toString(QStringLiteral("HH:mm:ss.zzz")))
                           : QStringLiteral("none");
    };
    if (m_dir)
        trace(QStringLiteral("reload: document %1; presentation %2; watching %3")
                  .arg(state(m_editing), state(m_dir->filePath(QStringLiteral("plot.emf"))),
                       (m_watcher.files() + m_watcher.directories()).join(QLatin1String(", "))));
    if (m_editing.isEmpty())
        return;
    // (a replaced file is watched no more: watch it again)
    if (!m_watcher.files().contains(m_editing) && QFile::exists(m_editing))
        m_watcher.addPath(m_editing);
    const std::optional<QByteArray> document = readFileSharing(m_editing, 64 * 1024 * 1024);
    if (!document || document->size() > 64 * 1024 * 1024)
        return;
    const QString text = QString::fromUtf8(*document);
    // (Feusz writes the presentation first; one it could not write is gone)
    QByteArray presentation =
        readFileSharing(m_dir->filePath(QStringLiteral("plot.emf")), 64 * 1024 * 1024)
            .value_or(QByteArray());
    if (!isPresentableMetafile(presentation))
        presentation.clear();
    if (text.isEmpty() || (text == m_text && presentation == m_presentation) ||
        !mayChangeDocument()) {
        trace(QStringLiteral("reload: unchanged"));
        return;
    }
    setDocument(text, presentation);
    documentChanged();
    emit documentEdited();
}

} // namespace feusz::ole
