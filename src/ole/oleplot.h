// SPDX-License-Identifier: GPL-3.0-or-later
// A Feusz plot embedded in another program's document by OLE (plan §7.5
// stage 3; a technical prototype, Windows only): the plot's document as
// text, its first page drawn to fit, and editing in Feusz.
//
// The text comes from the containing file (a Word or PowerPoint document
// anyone may have made), so it is read as a command script only: calls
// with literal arguments, never Python (plan §6).
#pragma once

#include "core/document.h"

#include <QFileSystemWatcher>
#include <QTemporaryDir>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>

namespace feusz::ole {

class OlePlot : public QWidget {
    Q_OBJECT

public:
    explicit OlePlot(QWidget* parent = nullptr);
    ~OlePlot() override;

    // the document as Feusz saves it; empty: a new plot (a page and a
    // graph)
    QString document() const { return m_text; }
    // (with `presentation`, the first page as drawn by the Feusz that saved
    // the document, if it is an EMF: see presentation())
    void setDocument(const QString& text, const QByteArray& presentation = {});
    // why the document could not be read, or empty
    QString error() const { return m_error; }

    // Writes the document to a file of its own and opens it in Feusz
    // (`program`, with editorArguments()); saving it there changes this
    // plot. Returns the file.
    QString edit(const QString& program);
    // the file being edited, or empty
    QString editedFile() const { return m_editing; }
    // What Feusz is started with to edit the plot: the file, and the EMF
    // it writes the first page to before each save of it
    // (--ole-presentation).
    QStringList editorArguments() const;
    // Takes the edited file's text and presentation, as when Feusz saved
    // them.
    void reloadEdited();

    // Draws the first page, scaled to fit `area` and centred.
    void paintPlot(QPainter& painter, const QRectF& area) const;
    QSize sizeHint() const override;
    // The first page as EMF: the presentation if there is one, else drawn
    // here (as Feusz exports it, but with no expressions evaluated: this
    // program evaluates none)
    QByteArray enhancedMetafile() const;
    // The first page as drawn by the Feusz that last saved the document,
    // with its expressions evaluated as there (as the plan's option A,
    // 2026-12-08), or empty
    QByteArray presentation() const { return m_presentation; }
    // The first page's size in 1/100 mm (OLE's HIMETRIC): the EMF's frame,
    // and the object's size in its container (10 cm by 7.5 cm when the
    // plot has no page or cannot be read)
    QSize pageExtent() const;

signals:
    void documentEdited();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    // Hooks for hosts observing an edit made through the temporary file.
    virtual bool mayChangeDocument() { return true; }
    virtual void documentChanged() {}

private:
    QString m_text;
    QByteArray m_presentation;
    QString m_error;
    std::unique_ptr<Document> m_doc;
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_editing;
    QFileSystemWatcher m_watcher;
    QTimer m_reloadTimer; // (a quiet moment after the edit's files change)
};

// the text of a new plot: a page with a graph
QString newPlotText();

// A record of what containers ask and of the edits read, for finding out
// how they behave: kept only if a file feusz_ole.log is beside this
// program (create it to start)
void trace(const QString& text);

// The first `maximum` + 1 bytes of `file` (nothing if it cannot be read),
// read letting others remove it meanwhile (as Feusz removes a
// presentation it could not write; replacing it still waits until it is
// closed, and Feusz tries again). `whileOpen` is called while it is open
// (for tests).
std::optional<QByteArray> readFileSharing(const QString& file, qint64 maximum,
                                          const std::function<void()>& whileOpen = {});

// Whether `bytes` are an EMF that can be presented: its header (a
// header record with the EMF signature, its size the data's) and at most
// 64 MiB
bool isPresentableMetafile(const QByteArray& bytes);

} // namespace feusz::ole
