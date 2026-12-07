// SPDX-License-Identifier: GPL-3.0-or-later
// Fitting functions to data: the fit widget's Fit action (Veusz
// widgets/fit.py actionFit()) with Veusz' Levenberg-Marquardt fitter
// (utils/fitlm.py).
#pragma once

#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

namespace feusz {
class Document;
}

namespace feusz::render {

// The model's values for parameters `params` at `x`
using FitFunction = std::function<std::vector<double>(const std::vector<double>& params,
                                                      const std::vector<double>& x)>;

struct FitLMResult {
    std::vector<double> params;
    double chi2 = 0;
    int dof = 0;
    bool converged = false; // (else the maximum number of iterations)
    // (Feusz) the parameters' covariance (n * n, row order) at the
    // result: the inverse of Veusz' alpha matrix; empty if singular
    std::vector<double> covariance;
};

// Veusz utils.fitLM(): minimise chi2 = sum(((func - y) / errors)^2) by the
// Marquardt method of Bevington & Robinson, from `params`. Each accepted
// step is logged as Veusz prints it.
FitLMResult fitLM(const FitFunction& func, std::vector<double> params, const std::vector<double>& x,
                  const std::vector<double>& y, const std::vector<double>& errors, QStringList& log,
                  double stopdeltalambda = 1e-5, double deltaderiv = 1e-5, int maxiters = 20,
                  double lambda = 1e-4);

// What a fit found, beyond the settings Veusz writes (plan §8.4: not
// saved in the document)
struct FitReport {
    QStringList names; // the parameters, sorted
    std::vector<double> values, errors;
    std::vector<double> covariance; // n * n, row order
    double chi2 = 0;
    int dof = 0;
    bool converged = false;
    int points = 0; // the data points fitted
};

// Veusz Fit.actionFit(): fit the fit widget at `path` to its data and set
// its values, chi2, dof, redchi2 and outExpr (and its output label's
// text) in one undoable operation. Throws feusz::Error if it cannot fit.
FitReport fitWidget(Document& doc, const QString& path, QStringList& log);

// Registers the renderer's widget actions (the fit's "fit") with the
// command interface
void registerWidgetActions();

} // namespace feusz::render
