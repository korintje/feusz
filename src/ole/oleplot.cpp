// SPDX-License-Identifier: GPL-3.0-or-later
#include "ole/oleplot.h"

#include "core/vszreader.h"
#include "core/vszwriter.h"
#include "render/emfwriter.h"
#include "render/painter.h"
#include "render/renderer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMouseEvent>
#include <QPainter>
#include <QProcess>
#include <QSaveFile>

#include <algorithm>
#include <cmath>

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
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &OlePlot::reloadEdited);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &OlePlot::reloadEdited);
}

OlePlot::~OlePlot() = default;

void OlePlot::setDocument(const QString& text) {
    m_text = text.isEmpty() ? newPlotText() : text;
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

QByteArray OlePlot::enhancedMetafile() const {
    const std::vector<const Widget*> pages = render::pages(*m_doc);
    if (!m_error.isEmpty() || pages.empty())
        return {};
    return render::writeEmf(render::renderPage(*m_doc, *pages.front()).list);
}

QSize OlePlot::pageExtent() const {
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
        QProcess::startDetached(program, {m_editing});
    return m_editing;
}

void OlePlot::reloadEdited() {
    if (m_editing.isEmpty())
        return;
    // (a replaced file is watched no more: watch it again)
    if (!m_watcher.files().contains(m_editing) && QFile::exists(m_editing))
        m_watcher.addPath(m_editing);
    QString text;
    {
        // (closed before anyone is told: the editor's next save replaces it)
        QFile f(m_editing);
        if (!f.open(QIODevice::ReadOnly))
            return;
        text = QString::fromUtf8(f.readAll());
    }
    if (text.isEmpty() || text == m_text || !mayChangeDocument())
        return;
    setDocument(text);
    documentChanged();
    emit documentEdited();
}

} // namespace feusz::ole
