// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/dates.h"

#include <QDate>
#include <QRegularExpression>

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

namespace feusz {

namespace {

// Veusz date_re
const QRegularExpression& dateRe() {
    static const QRegularExpression re(QStringLiteral(
        R"(^([0-9]{4}-[0-9]{1,2}-[0-9]{1,2})?[ ,A-Za-z]?([0-9]{1,2}:[0-9]{1,2}:[0-9]{1,2}(\.[0-9]+)?)?$)"));
    return re;
}

const QDate& offsetDate() {
    static const QDate d(2009, 1, 1);
    return d;
}

constexpr std::int64_t kUsPerDay = 86400LL * 1000000LL;

// A naive Python datetime, validated as datetime.datetime() does.
struct DateTime {
    QDate date;
    int hour = 0, minute = 0, second = 0, microsecond = 0;

    static std::optional<DateTime> make(int y, int mo, int d, int h, int mi, int s, int us) {
        if (y < 1 || y > 9999 || !QDate::isValid(y, mo, d) || h < 0 || h > 23 || mi < 0 ||
            mi > 59 || s < 0 || s > 59 || us < 0 || us > 999999)
            return std::nullopt;
        return DateTime{QDate(y, mo, d), h, mi, s, us};
    }

    // (dt - offsetdate) as days*86400 + seconds + microseconds*1e-6
    double toVeusz() const {
        const std::int64_t days = offsetDate().daysTo(date);
        const std::int64_t secs = hour * 3600 + minute * 60 + second;
        return double(days * 86400 + secs) + double(microsecond) * 1e-6;
    }
};

std::optional<DateTime> isoStringToDate(const QString& text) {
    const QRegularExpressionMatch m = dateRe().match(text);
    if (!m.hasMatch())
        return std::nullopt;
    const QString dategrp = m.captured(1), timegrp = m.captured(2);
    if (dategrp.isEmpty() && timegrp.isEmpty())
        return std::nullopt;
    int y = 2009, mo = 1, d = 1, h = 0, mi = 0, s = 0, us = 0;
    if (!dategrp.isEmpty()) {
        const QStringList p = dategrp.split(QLatin1Char('-'));
        y = p[0].toInt();
        mo = p[1].toInt();
        d = p[2].toInt();
    }
    if (!timegrp.isEmpty()) {
        const QStringList p = timegrp.split(QLatin1Char(':'));
        h = p[0].toInt();
        mi = p[1].toInt();
        double sec = 0;
        const double frac = std::modf(p[2].toDouble(), &sec);
        s = int(sec);
        us = int(frac * 1e6); // int() truncates
    }
    return DateTime::make(y, mo, d, h, mi, s, us);
}

// Python time.strptime() in the C locale for %x (%m/%d/%y) and %X
// (%H:%M:%S), as used by Veusz' fallback formats.
std::optional<DateTime> strptimeC(const QString& text) {
    static const QString x = QStringLiteral(R"((1[0-2]|0[1-9]|[1-9])/(3[01]|[12]\d|0[1-9]|[1-9]| [1-9])/(\d\d))");
    static const QString X = QStringLiteral(R"((2[0-3]|[0-1]\d|\d):([0-5]\d|\d):(6[0-1]|[0-5]\d|\d))");
    struct Fmt {
        QRegularExpression re;
        int date, time; // capture group offsets, -1 if absent
    };
    static const Fmt fmts[] = {
        {QRegularExpression(QStringLiteral("^%1\\s+%2$").arg(X, x)), 4, 1},
        {QRegularExpression(QStringLiteral("^%1\\s+%2$").arg(x, X)), 1, 4},
        {QRegularExpression(QStringLiteral("^%1$").arg(x)), 1, -1},
        {QRegularExpression(QStringLiteral("^%1$").arg(X)), -1, 1},
    };
    for (const Fmt& f : fmts) {
        const QRegularExpressionMatch m = f.re.match(text);
        if (!m.hasMatch())
            continue;
        int y = 1900, mo = 1, d = 1, h = 0, mi = 0, s = 0;
        if (f.date >= 0) {
            mo = m.captured(f.date).toInt();
            d = m.captured(f.date + 1).trimmed().toInt();
            const int yy = m.captured(f.date + 2).toInt();
            y = yy <= 68 ? 2000 + yy : 1900 + yy;
        }
        if (f.time >= 0) {
            h = m.captured(f.time).toInt();
            mi = m.captured(f.time + 1).toInt();
            s = m.captured(f.time + 2).toInt();
        }
        if (auto dt = DateTime::make(y, mo, d, h, mi, s, 0))
            return dt;
    }
    return std::nullopt;
}

// Python round(): halves to even
std::int64_t roundHalfEven(double v) {
    const double r = std::nearbyint(v); // default rounding mode is to-nearest-even
    return std::int64_t(r);
}

} // namespace

bool isDateTime(const QString& text) {
    const QRegularExpressionMatch m = dateRe().match(text);
    return m.hasMatch() && (m.capturedLength(1) > 0 || m.capturedLength(2) > 0);
}

double dateStringToDate(const QString& text) {
    std::optional<DateTime> dt = isoStringToDate(text);
    if (!dt)
        dt = strptimeC(text);
    return dt ? dt->toVeusz() : std::numeric_limits<double>::quiet_NaN();
}

QString dateFloatToString(double f) {
    if (std::isnan(f))
        return QStringLiteral("nan");
    if (std::isinf(f))
        return f > 0 ? QStringLiteral("inf") : QStringLiteral("-inf");

    // floatToDateTime(): days = int(f/86400); frac, sec = modf(rest)
    const double daysF = std::trunc(f / 24 / 60 / 60);
    const QString overflow = QStringLiteral("8000-01-01T00:00:00");
    if (std::fabs(daysF) > 999999999)
        return overflow;
    const std::int64_t days = std::int64_t(daysF);
    double sec = 0;
    const double frac = std::modf(f - double(days) * 24 * 60 * 60, &sec);
    // timedelta(days, sec, frac*1e6): total microseconds, normalised
    std::int64_t total = days * kUsPerDay + std::int64_t(sec) * 1000000 + roundHalfEven(frac * 1e6);
    std::int64_t dayPart = total / kUsPerDay;
    std::int64_t usPart = total % kUsPerDay;
    if (usPart < 0) {
        usPart += kUsPerDay;
        --dayPart;
    }
    const QDate date = offsetDate().addDays(dayPart);
    if (!date.isValid() || date.year() < 1 || date.year() > 9999)
        return overflow;

    const int us = int(usPart % 1000000);
    const std::int64_t secs = usPart / 1000000;
    QString out = QStringLiteral("%1-%2-%3T%4:%5:%6")
                      .arg(date.year(), 4, 10, QLatin1Char('0'))
                      .arg(date.month(), 2, 10, QLatin1Char('0'))
                      .arg(date.day(), 2, 10, QLatin1Char('0'))
                      .arg(int(secs / 3600), 2, 10, QLatin1Char('0'))
                      .arg(int(secs / 60 % 60), 2, 10, QLatin1Char('0'))
                      .arg(int(secs % 60), 2, 10, QLatin1Char('0'));
    if (us)
        out += QStringLiteral(".%1").arg(us, 6, 10, QLatin1Char('0'));
    return out;
}

} // namespace feusz
