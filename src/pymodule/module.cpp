// SPDX-License-Identifier: GPL-3.0-or-later
// feusz._core, the extension module of `import feusz` (plan D4 ②, §11
// PyPI; a Phase B prototype): documents built with Veusz' commands, saved,
// loaded, and drawn without a screen.
#include "python/module.h"

#include "python/runtime.h"
#include "render/colormap.h"
#include "render/export.h"
#include "render/renderer.h"
#include "render/svgwriter.h"

#include <QBuffer>
#include <QColor>
#include <QGuiApplication>

#include <nanobind/stl/string.h>

namespace nb = nanobind;
using namespace nb::literals;

namespace feusz {

namespace {

// Qt's GUI part, for fonts and drawing: made once, unless the program
// already has it (plan §11: without a screen where there is none)
void ensureGui() {
    if (QCoreApplication* app = QCoreApplication::instance()) {
        if (!qobject_cast<QGuiApplication*>(app))
            throw std::runtime_error("Feusz needs a QGuiApplication, but this program made a "
                                     "QCoreApplication");
        return;
    }
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") && qEnvironmentVariableIsEmpty("DISPLAY") &&
        qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    static int argc = 1;
    static char name[] = "feusz";
    static char* argv[] = {name, nullptr};
    new QGuiApplication(argc, argv); // (for the life of the process)
    python::setColorFunctions(
        {[](const QString& text) -> std::optional<std::array<int, 7>> {
             const QColor c = QColor::fromString(text);
             if (!c.isValid())
                 return std::nullopt;
             return std::array<int, 7>{c.red(),    c.green(),         c.blue(), c.alpha(),
                                       c.hsvHue(), c.hsvSaturation(), c.value()};
         },
         [](int h, int s, int v) { return QColor::fromHsv(h, s, v).name(); }});
}

const Widget& pageOf(const Document& doc, int index) {
    const std::vector<const Widget*> all = render::pages(doc);
    if (index < 0 || size_t(index) >= all.size())
        throw std::out_of_range("there is no page " + std::to_string(index));
    return *all[size_t(index)];
}

render::DisplayList drawn(const Document& doc, int page) {
    ensureGui();
    nb::gil_scoped_release release; // (expressions take it when they need it)
    return render::renderPage(doc, pageOf(doc, page)).list;
}

} // namespace

} // namespace feusz

NB_MODULE(_core, m) {
    using namespace feusz;
    QString error;
    if (!python::initializeInProcess(&error))
        throw nb::import_error(error.toUtf8().constData());
    python::installExpressionEvaluator();
    render::installColormapProvider();
    m.def("_add_library_path", [](const std::string& path) {
        QCoreApplication::addLibraryPath(QString::fromStdString(path));
    });
    python::bindDocument(m)
        .def("page_count", [](python::ScriptedDocument& d) { return render::pages(d.doc).size(); })
        .def(
            "export",
            [](python::ScriptedDocument& d, const std::string& filename, int page, double dpi,
               bool antialias, const std::string& background) {
                const render::DisplayList list = drawn(d.doc, page);
                render::ExportOptions o;
                o.dpi = dpi;
                o.antialias = antialias;
                o.background = QColor::fromString(QString::fromStdString(background));
                const QString err = render::exportList(list, QString::fromStdString(filename), o);
                if (!err.isEmpty())
                    throw std::runtime_error(err.toStdString());
            },
            "filename"_a, "page"_a = 0, "dpi"_a = 100.0, "antialias"_a = true,
            "background"_a = "#ffffff00")
        .def(
            "svg",
            [](python::ScriptedDocument& d, int page) {
                const QByteArray svg = render::writeSvg(drawn(d.doc, page));
                return nb::str(svg.constData(), size_t(svg.size()));
            },
            "page"_a = 0)
        .def(
            "png",
            [](python::ScriptedDocument& d, int page, double dpi) {
                const QImage image = render::renderImage(drawn(d.doc, page), dpi, Qt::white, true);
                QByteArray png;
                QBuffer buffer(&png);
                buffer.open(QIODevice::WriteOnly);
                image.save(&buffer, "PNG");
                return nb::bytes(png.constData(), size_t(png.size()));
            },
            "page"_a = 0, "dpi"_a = 100.0);
}
