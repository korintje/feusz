// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Veusz date/time values (veusz/utils/dates.py): floating point seconds
// since 2009-01-01T00:00:00, without time zones.

#include <QString>

namespace feusz {

// Veusz isDateTime(): does the text look like an ISO date and/or time?
bool isDateTime(const QString& text);

// Veusz dateStringToDate(): parse "YYYY-MM-DD[ T]hh:mm:ss[.frac]" (either
// part optional), falling back to the C-locale formats "%m/%d/%y" and
// "%H:%M:%S". Returns NaN if the text is not a date.
double dateStringToDate(const QString& text);

// Veusz dateFloatToString(): ISO 8601 text (Python datetime.isoformat),
// or "nan"/"inf"/"-inf" for non-finite values.
QString dateFloatToString(double value);

} // namespace feusz
