// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Reading data in Veusz' "standard" text format with a descriptor
// (veusz/dataimport/simpleread.py), used by ImportString and ImportFile.
//
// A descriptor such as "x y,+- z(text) a[1:3]" names the columns: data
// columns with optional error columns (+-, +, -), data types (numeric,
// text, date), skipped columns (,) and repeated columns ([1:3]).

#include "core/dataset.h"

#include <QHash>
#include <QString>

#include <map>
#include <memory>

namespace feusz {

struct SimpleReadOptions {
    bool useBlocks = false;  // blank lines / "no" separate numbered blocks
    bool ignoreText = false; // skip lines starting with text
    QString prefix, suffix;  // added to dataset names
};

struct SimpleReadResult {
    // datasets by final name (sorted, as Veusz reports them)
    std::map<QString, std::shared_ptr<const Dataset>> datasets;
    // number of values that could not be converted, by descriptor name
    QHash<QString, int> invalidConversions;
};

// Read `text` according to `descriptor` (empty: one numeric dataset per
// column, named col1, col2, ...). Never throws for bad data: values that
// cannot be converted become NaN and are counted.
SimpleReadResult simpleRead(const QString& descriptor, const QString& text,
                            const SimpleReadOptions& options = {});

// Python float() applied to a string; nullopt if Python would raise.
std::optional<double> pyFloatFromString(const QString& text);

} // namespace feusz
