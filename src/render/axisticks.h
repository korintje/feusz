// SPDX-License-Identifier: GPL-3.0-or-later
// Where axis ticks go (Veusz widgets/axisticks.py AxisTicks): a number of
// major and minor ticks close to the numbers asked for, at "nice"
// intervals, optionally extending the range to the next tick.
#pragma once

#include <QString>

#include <vector>

namespace feusz::render {

struct AxisTicks {
    // inputs
    double minval = 0, maxval = 1;
    int numticks = 6, numminorticks = 20;
    bool logaxis = false;
    bool extendmin = false, extendmax = false;

    // results of compute()
    std::vector<double> tickvals, minorticks;
    QString autoformat;

    void compute();

private:
    struct Selection {
        int no;
        double interval;
        int logstep;
        double minval, maxval;
    };
    Selection calcNoTicks(double interval, int logdelta) const;
    std::vector<double> linearMinorTicks(double minval, double maxval, double interval,
                                         int logstep, const std::vector<double>& allowed) const;
};

} // namespace feusz::render
