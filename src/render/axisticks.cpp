// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/axisticks.h"

#include <QMap>

#include <algorithm>
#include <cmath>

namespace feusz::render {

namespace {

// major intervals and the minor intervals allowed with each
const QMap<double, std::vector<double>>& linearMinors() {
    static const QMap<double, std::vector<double>> m = {
        {1.0, {0.1, 0.2, 0.5}},
        {2.0, {0.2, 0.5, 1.0}},
        {2.5, {0.5}},
        {5.0, {0.5, 1.0, 2.5}},
    };
    return m;
}

const std::vector<double> kLogIntervals = {1, 3, 6, 9, 12, 15, 19};
constexpr double kMaxExtendFactor = 0.15;

std::vector<double> tickValues(double minval, double maxval, double delta) {
    const long long start = (long long)std::ceil(minval / delta);
    const long long stop = (long long)std::floor(maxval / delta);
    std::vector<double> out;
    for (long long i = start; i <= stop && out.size() < 100000; ++i)
        out.push_back(double(i) * delta);
    return out;
}

int tickNums(double minval, double maxval, double delta) {
    const long long start = (long long)std::ceil(minval / delta);
    const long long stop = (long long)std::floor(maxval / delta);
    return int(std::clamp(stop - start + 1, -1000000LL, 1000000LL));
}

double fracPart(double x) {
    double ip;
    return std::modf(x, &ip);
}

std::vector<double> logMinorTicks(double minval, double maxval) {
    const int alpha = int(std::floor(std::log10(minval)));
    const int beta = int(std::floor(std::log10(maxval)));
    std::vector<double> ticks;
    for (int i = alpha; i <= beta; ++i) {
        const double power = std::pow(10.0, i);
        for (int j = 2; j < 10; ++j) {
            const double v = power * j;
            if ((std::abs(v - minval) / v < 1e-6 || v > minval) &&
                (std::abs(v - maxval) / v < 1e-6 || v < maxval))
                ticks.push_back(v);
        }
    }
    return ticks;
}

} // namespace

AxisTicks::Selection AxisTicks::calcNoTicks(double interval, int logdelta) const {
    double lo = minval, hi = maxval;
    const double delta = interval * std::pow(10.0, logdelta);
    const double maxextend = (hi - lo) * kMaxExtendFactor;
    if (extendmin && std::abs(fracPart(lo / delta)) > 1e-8) {
        const double d = lo - std::floor(lo / delta) * delta;
        if (d <= maxextend)
            lo -= d;
    }
    if (extendmax && std::abs(fracPart(hi / delta)) > 1e-8) {
        const double d = (std::floor(hi / delta) + 1.0) * delta - hi;
        if (d <= maxextend)
            hi += d;
    }
    return {tickNums(lo, hi, delta), interval, logdelta, lo, hi};
}

std::vector<double> AxisTicks::linearMinorTicks(double lo, double hi, double interval, int logstep,
                                                const std::vector<double>& allowed) const {
    Q_UNUSED(interval);
    double best = -1;
    int bestNum = -1;
    int bestDelta = 1000000;
    const double mult = std::pow(10.0, logstep);
    for (double minint : allowed) {
        const int num = tickNums(lo, hi, minint * mult);
        const int d = std::abs(numminorticks - num);
        // prefermore is always true in Veusz
        if (d < bestDelta || (d == bestDelta && num > bestNum)) {
            best = minint;
            bestDelta = d;
            bestNum = num;
        }
    }
    return tickValues(lo, hi, best * mult);
}

void AxisTicks::compute() {
    minval = std::clamp(minval, -1e100, 1e100);
    maxval = std::clamp(maxval, -1e100, 1e100);
    std::vector<double> intervals;
    if (logaxis) {
        intervals = kLogIntervals;
        minval = std::log10(minval);
        maxval = std::log10(maxval);
    } else {
        const QList<double> keys = linearMinors().keys();
        intervals.assign(keys.begin(), keys.end());
    }
    if (std::abs(minval - maxval) < 1e-99) {
        maxval = minval + 1.0;
        if (maxval == minval) {
            minval = 0;
            maxval = 1;
        }
    }

    // Veusz _getBestTickSelection()
    std::vector<Selection> selection;
    const double range = maxval - minval;
    int logstep = int(std::log10(range)) + 1; // int() truncates
    int largest = 0;
    for (int guard = 0; guard < 1000; ++guard) {
        for (double interval : intervals) {
            const Selection s = calcNoTicks(interval, logstep);
            selection.push_back(s);
            largest = std::max(largest, s.no);
        }
        if (largest > numticks * 2)
            break;
        --logstep;
        if (logstep < 0 && logaxis)
            break;
    }

    // Veusz _selectBestTickFromSelection() (prefermore)
    int minabsdelta = 1 << 30, mindelta = 1 << 30;
    Selection best = selection.front();
    for (const Selection& s : selection) {
        const int delta = s.no - numticks;
        const int absdelta = std::abs(delta);
        if (absdelta < minabsdelta) {
            minabsdelta = absdelta;
            mindelta = delta;
            best = s;
        }
        if (absdelta == minabsdelta && delta > mindelta) {
            minabsdelta = absdelta;
            mindelta = delta;
            best = s;
        }
    }

    double lo = best.minval, hi = best.maxval;
    const double tickdelta = best.interval * std::pow(10.0, best.logstep);
    tickvals = tickValues(lo, hi, tickdelta);

    if (!logaxis) {
        minorticks = linearMinorTicks(lo, hi, best.interval, best.logstep,
                                      linearMinors().value(best.interval));
    } else {
        if (best.interval == 1.0) {
            minorticks = logMinorTicks(std::pow(10.0, lo), std::pow(10.0, hi));
            if (tickvals.size() < 2) {
                const int low10 = int(std::floor(lo));
                for (double i : {2.0, 5.0, 20.0, 50.0}) {
                    const double n = low10 + std::log10(i);
                    if (n >= lo && n <= hi)
                        tickvals.push_back(n);
                }
            }
        } else {
            minorticks = linearMinorTicks(lo, hi, best.interval, best.logstep, kLogIntervals);
            for (double& v : minorticks)
                v = std::pow(10.0, v);
        }
        lo = std::pow(10.0, lo);
        hi = std::pow(10.0, hi);
        for (double& v : tickvals)
            v = std::pow(10.0, v);
    }
    minval = lo;
    maxval = hi;
    autoformat = QStringLiteral("%Vg");
}

} // namespace feusz::render
