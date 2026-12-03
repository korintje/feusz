// SPDX-License-Identifier: GPL-3.0-or-later
// An axis while a page is drawn (Veusz widgets/axis.py Axis): its plotted
// range and ticks, the mapping from values to page coordinates, and the
// drawing of the axis line, ticks, grid lines and labels.
#pragma once

#include "render/displaylist.h"

#include <QRectF>
#include <QString>

#include <array>
#include <optional>
#include <vector>

namespace feusz {
class Widget;
}

namespace feusz::render {

class Context;

class Axis {
public:
    Axis(const Context& ctx, const Widget& widget);

    const Widget& widget() const { return m_w; }
    bool hidden() const;
    bool horizontal() const { return m_horizontal; }
    bool log() const { return m_log; }
    // (a colour bar's scale sets it: Veusz setSilent())
    void setLog(bool log) { m_log = log; }
    // What Feusz cannot draw yet (empty if it can): date and label
    // axes, matched axes
    QString unsupported() const;

    // Veusz Axis.usesAutoRange(), setAutoRange()
    bool usesAutoRange() const { return m_minAuto || m_maxAuto; }
    void setAutoRange(std::optional<std::array<double, 2>> range);

    // Veusz computePlottedRange() (with the ticks); done once
    void computePlottedRange();
    std::array<double, 2> plottedRange() { computePlottedRange(); return m_range; }

    // Veusz updateAxisLocation()
    void updateLocation(const QRectF& bounds, std::optional<double> otherPosition = {});
    // Veusz _graphToPlotter(): a value to a page coordinate
    double toPlotter(double v) const;
    // Veusz dataToPlotterCoords() (after updateLocation()): data values,
    // multiplied by the axis' datascale, to page coordinates
    std::vector<double> dataToPlotter(const std::vector<double>& values) const;
    // Veusz plotterToDataCoords(): page coordinates to data values
    std::vector<double> plotterToData(const std::vector<double>& coords) const;
    double parr1() const { return m_parr1; }
    double parr2() const { return m_parr2; }

    void drawGrid(DisplayList& out, const QRectF& bounds, bool onTop);
    void draw(DisplayList& out, const QRectF& bounds, const std::optional<QRectF>& outer);
    // ticks on the opposite side, if this is the only axis in its
    // direction (Veusz drawAutoMirror)
    void drawAutoMirror(DisplayList& out, const QRectF& bounds, const std::vector<Axis*>& all);

    // Veusz generateLabelLabels(): in "labels" mode, the tick labels are
    // the plotters' labels (at positions in data coordinates)
    bool labelMode() const { return m_labelMode; }
    void setLabels(std::vector<std::pair<double, QString>> labels) { m_labels = std::move(labels); }

private:
    void computeTicks();
    void drawLine(DisplayList& out);
    void drawTicks(DisplayList& out, const QString& group, const std::vector<double>& coords,
                   bool major);
    void lines(DisplayList& out, const std::vector<double>& a1, const std::vector<double>& b1,
               const std::vector<double>& a2, const std::vector<double>& b2,
               const Stroke& stroke);
    bool suppressText(const QRectF& parent, const std::optional<QRectF>& outer) const;

    const Context& m_ctx;
    const Widget& m_w;
    bool m_horizontal = true;
    bool m_log = false;
    bool m_minAuto = true, m_maxAuto = true;
    double m_min = 0, m_max = 1;
    std::array<double, 2> m_autorange{0, 1};
    std::array<double, 2> m_range{0, 1};
    bool m_computed = false;
    std::vector<double> m_major, m_minor;
    QString m_autoformat = QStringLiteral("%Vg");
    bool m_labelMode = false;
    bool m_dateMode = false;
    bool m_dateTicksOk = true; // (false: Feusz cannot draw it)
    std::vector<std::pair<double, QString>> m_labels;

    // location
    double m_parr1 = 0, m_parr2 = 0, m_perp = 0, m_perp1 = 0, m_perp2 = 0;
    bool m_reflected = false;
    double m_deltaAxis = 0;
};

} // namespace feusz::render
