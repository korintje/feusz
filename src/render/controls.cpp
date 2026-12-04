// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/controls.h"

#include <QString>

#include <cmath>
#include <string>

namespace feusz::render {

namespace {

// Veusz utils.nextfloat(): the mantissa raised by 2**-52
double nextfloat(double v) {
    int e = 0;
    const double m = std::frexp(v, &e);
    for (double d = std::ldexp(1.0, -52);; d *= 2) {
        const double out = std::ldexp(m + d, e);
        if (out != v)
            return out;
    }
}

} // namespace

double round2delt(double a, double b) {
    if (!std::isfinite(a) || !std::isfinite(b))
        return a;
    // round up to next value to avoid 0.999999...
    double f1 = nextfloat(std::abs(a));
    double f2 = nextfloat(std::abs(b));
    const int maxlog = int(std::max(std::log10(f1), std::log10(f2)) + 1);
    std::string out1 = maxlog < 0 ? "0." + std::string(size_t(-1 - maxlog), '0') : std::string();
    for (int i = maxlog; i > -200; --i) {
        const double p = std::pow(10.0, i);
        const int d1 = int(f1 / p), d2 = int(f2 / p);
        f1 -= d1 * p;
        f2 -= d2 * p;
        out1 += char('0' + d1);
        if (d1 != d2 && p < std::abs(a)) { // at least 1 significant figure
            if (i > 0)
                out1 += std::string(size_t(i), '0'); // the missing zeros
            break;
        }
        if (i == 0)
            out1 += '.';
    }
    // (not std::stod: Qt sets the C locale from the environment)
    const double out = QString::fromStdString(out1).toDouble();
    return a > 0 ? out : -out;
}

double AxisInverse::operator()(double p) const {
    const double f = p1 != p0 ? (p - p0) / (p1 - p0) : 0.0;
    if (log)
        return std::exp(std::log(v0) + f * (std::log(v1) - std::log(v0)));
    return v0 + f * (v1 - v0);
}

QPointF LabelBox::position(QPointF point) const {
    if (axes)
        return {x(point.x()), y(point.y())};
    return {(point.x() - posn.left()) / posn.width(),
            (point.y() - posn.bottom()) / (posn.top() - posn.bottom())};
}

} // namespace feusz::render
