// SPDX-License-Identifier: GPL-3.0-or-later
// What plotters tell axes: which axes they use and the range of their
// data (Veusz plotter getAxesNames, affectsAxisRange, getRange).
#pragma once

#include <QString>
#include <QStringList>

#include <array>
#include <optional>
#include <vector>

namespace feusz {
class Document;
class Widget;
} // namespace feusz

namespace feusz::render {

// Veusz isplotter (from the spec)
bool isPlotter(const Widget& w);
bool isAxisWidget(const Widget& w);

// Veusz Plotter.lookupAxis(): the axis named `name` among the children
// of the plotter's ancestors, nearest first
const Widget* lookupAxis(const Widget& plotter, const QString& name);

// names of the axes a plotter uses (xAxis, yAxis)
QStringList plotterAxes(const Widget& plotter);

// (axis name, dependency name) pairs whose range the plotter affects
std::vector<std::pair<QString, QString>> affectedAxes(const Widget& plotter);

// Veusz getRange(): widens `range` with the plotter's data for `dep`.
// Returns false if Feusz cannot compute it for this plotter type yet.
bool plotterRange(const Document& doc, const Widget& plotter, const QString& dep, bool logAxis,
                  std::array<double, 2>& range);

// Veusz page.defaultrange: no data yet
constexpr std::array<double, 2> kDefaultRange{1e99, -1e99};

} // namespace feusz::render
