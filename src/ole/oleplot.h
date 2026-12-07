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
#include <QSettings>
#include <QTemporaryDir>
#include <QWidget>

#include <memory>

namespace feusz::ole {

class OlePlot : public QWidget {
    Q_OBJECT

public:
    explicit OlePlot(QWidget* parent = nullptr);
    ~OlePlot() override;

    // the document as Feusz saves it; empty: a new plot (a page and a
    // graph)
    QString document() const { return m_text; }
    void setDocument(const QString& text);
    // why the document could not be read, or empty
    QString error() const { return m_error; }

    // Writes the document to a file of its own and opens it in Feusz
    // (`program`); saving it there changes this plot. Returns the file.
    QString edit(const QString& program);
    // the file being edited, or empty
    QString editedFile() const { return m_editing; }
    // Takes the edited file's text, as when Feusz saved it.
    void reloadEdited();

    // Draws the first page, scaled to fit `area` and centred.
    void paintPlot(QPainter& painter, const QRectF& area) const;
    QSize sizeHint() const override;

signals:
    void documentEdited();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    // Asked before an edit changes the document; the ActiveX object asks
    // its container (QAxBindable::requestPropertyChange).
    virtual bool mayChangeDocument() { return true; }
    virtual void documentChanged() {}

private:
    QString m_text;
    QString m_error;
    std::unique_ptr<Document> m_doc;
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_editing;
    QFileSystemWatcher m_watcher;
};

// the text of a new plot: a page with a graph
QString newPlotText();

// After ActiveQt registers the class `clsid` ("{...}") in `settings` (the
// registry's Classes): its name "Feusz Plot", and not marked as an ActiveX
// control, since Insert > Object in Word and PowerPoint (OleUIInsertObject
// without IOF_SHOWINSERTCONTROL) does not list controls; and with OLE's default
// handler (InprocHandler32), which embedding needs
void adjustRegistration(QSettings& settings, const QString& clsid);

} // namespace feusz::ole
