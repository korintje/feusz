// SPDX-License-Identifier: GPL-3.0-or-later
#include "deltainput.h"

#include "core/error.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QStringList>

#include <cmath>
#include <optional>

namespace feusz::app {

namespace {

// (its messages' translations)
struct Text {
    Q_DECLARE_TR_FUNCTIONS(DeltaInput)
};

// numbers written without float noise (0.1 + 0.2 is "0.3")
QString number(double v) {
    if (v == 0.0)
        v = 0.0; // (not "-0")
    return QString::number(v, 'g', 10);
}

struct Change {
    QChar op; // + - * /
    QString amount;
    double factor = 0; // for * and /
};

Change parseChange(const QString& delta) {
    Change c;
    QString d = delta.trimmed();
    if (d.isEmpty())
        throw Error(Text::tr("No change given"));
    c.op = QLatin1Char('+');
    if (QStringLiteral("+-*/").contains(d.front())) {
        c.op = d.front();
        d = d.mid(1).trimmed();
    }
    c.amount = d;
    if (c.op == QLatin1Char('*') || c.op == QLatin1Char('/')) {
        bool ok = false;
        c.factor = d.toDouble(&ok);
        if (!ok || !std::isfinite(c.factor))
            throw Error(Text::tr("'%1' is not a number to scale by").arg(d));
        if (c.op == QLatin1Char('/')) {
            if (c.factor == 0)
                throw Error(Text::tr("Cannot divide by zero"));
            c.factor = 1.0 / c.factor;
        }
    }
    return c;
}

double changeNumber(double v, const Change& c) {
    if (c.op == QLatin1Char('*') || c.op == QLatin1Char('/'))
        return v * c.factor;
    bool ok = false;
    const double x = c.amount.toDouble(&ok);
    if (!ok || !std::isfinite(x))
        throw Error(Text::tr("'%1' is not a number").arg(c.amount));
    return c.op == QLatin1Char('-') ? v - x : v + x;
}

// A distance (Veusz setting.Distance): a number and its unit
struct Distance {
    double value = 0;
    QString unit;       // "cm", "mm", "pt", "in", "%", "/" or "" (plain)
    double denominator; // for "a/b"
    bool relative() const {
        return unit == QLatin1String("%") || unit == QLatin1String("/") ||
               (unit.isEmpty() && value <= 1.0);
    }
    // in points, or as a fraction if relative
    double amount() const {
        if (unit == QLatin1String("cm"))
            return value * 720.0 / 25.4;
        if (unit == QLatin1String("mm"))
            return value * 72.0 / 25.4;
        if (unit == QLatin1String("in"))
            return value * 72.0;
        if (unit == QLatin1String("%"))
            return value / 100.0;
        if (unit == QLatin1String("/"))
            return denominator == 0 ? 0.0 : value / denominator;
        return value; // pt, or a plain number (a fraction, or points above 1)
    }
};

std::optional<Distance> parseDistance(const QString& text) {
    static const QRegularExpression re(
        QStringLiteral(R"(^ *([+-]?(?:\.?[0-9]+|[0-9]+\.[0-9]*)) *)"
                       R"((cm|pt|mm|inch|in|"|%|/ *(\.?[0-9]+|[0-9]+\.[0-9]*)|) *$)"));
    const QRegularExpressionMatch m = re.match(text);
    if (!m.hasMatch())
        return std::nullopt;
    Distance d;
    d.value = m.captured(1).toDouble();
    d.unit = m.captured(2);
    d.denominator = 1;
    if (d.unit.startsWith(QLatin1Char('/'))) {
        d.unit = QStringLiteral("/");
        d.denominator = m.captured(3).toDouble();
    } else if (d.unit == QLatin1String("inch") || d.unit == QLatin1String("\"")) {
        d.unit = QStringLiteral("in");
    }
    return d;
}

QString changeDistance(const QString& cls, const QString& value, const Change& c) {
    const auto d = parseDistance(value);
    if (!d)
        throw Error(Text::tr("'%1' is not a distance").arg(value));
    const bool relative = d->relative();
    double result; // in the value's unit
    QString unit = d->unit;
    if (c.op == QLatin1Char('*') || c.op == QLatin1Char('/')) {
        result = d->value * c.factor;
    } else {
        const auto by = parseDistance(c.amount);
        if (!by || by->value < 0)
            throw Error(Text::tr("'%1' is not a distance").arg(c.amount));
        if (by->relative() != relative)
            throw Error(relative
                            ? Text::tr("Give a relative change (such as 5%) to a relative distance")
                            : Text::tr("Give a physical change (such as 2mm) to a physical "
                                       "distance"));
        const double sum = d->amount() + (c.op == QLatin1Char('-') ? -1 : 1) * by->amount();
        // back into the value's unit
        if (unit == QLatin1String("cm"))
            result = sum * 25.4 / 720.0;
        else if (unit == QLatin1String("mm"))
            result = sum * 25.4 / 72.0;
        else if (unit == QLatin1String("in"))
            result = sum / 72.0;
        else if (unit == QLatin1String("%") || unit == QLatin1String("/")) {
            result = sum * 100.0;
            unit = QStringLiteral("%");
        } else
            result = sum; // pt, or plain
    }
    if (unit == QLatin1String("/")) {
        // (scaling a/b scales a)
        return number(result) + QLatin1Char('/') + number(d->denominator);
    }
    if (unit.isEmpty()) {
        // a plain number is a fraction up to 1 and points above: keep its
        // meaning
        if (!relative)
            unit = QStringLiteral("pt");
        else if (result > 1.0 || result < 0) {
            result *= 100.0;
            unit = QStringLiteral("%");
        }
    }
    if (result < 0 && cls != QLatin1String("DisplacementPt"))
        throw Error(Text::tr("A distance cannot be negative"));
    return number(result) + unit;
}

} // namespace

bool canApplyDelta(const QString& cls) {
    static const QStringList classes{QStringLiteral("Int"),
                                     QStringLiteral("Float"),
                                     QStringLiteral("FloatOrAuto"),
                                     QStringLiteral("AxisBound"),
                                     QStringLiteral("RotateInterval"),
                                     QStringLiteral("FloatChoice"),
                                     QStringLiteral("Distance"),
                                     QStringLiteral("DistancePt"),
                                     QStringLiteral("DistancePhysical"),
                                     QStringLiteral("DistanceOrAuto"),
                                     QStringLiteral("DisplacementPt"),
                                     QStringLiteral("DatasetExtended"),
                                     QStringLiteral("FloatList")};
    return classes.contains(cls);
}

QString applyDelta(const QString& cls, const QString& value, const QString& delta) {
    if (!canApplyDelta(cls))
        throw Error(Text::tr("This setting cannot be changed by an amount"));
    const Change c = parseChange(delta);
    const QString v = value.trimmed();
    if (v.compare(QLatin1String("Auto"), Qt::CaseInsensitive) == 0)
        throw Error(Text::tr("The value is Auto: there is no number to change"));

    if (cls.startsWith(QLatin1String("Distance")) || cls == QLatin1String("DisplacementPt"))
        return changeDistance(cls, v, c);

    if (cls == QLatin1String("DatasetExtended") || cls == QLatin1String("FloatList")) {
        // each number of the list
        const QStringList parts = v.split(QLatin1Char(','), Qt::SkipEmptyParts);
        if (parts.isEmpty())
            throw Error(Text::tr("There are no numbers to change"));
        QStringList out;
        for (const QString& p : parts) {
            bool ok = false;
            const double x = p.trimmed().toDouble(&ok);
            if (!ok)
                throw Error(Text::tr("'%1' is not a list of numbers").arg(v));
            out << number(changeNumber(x, c));
        }
        return out.join(QStringLiteral(", "));
    }

    bool ok = false;
    const double x = v.toDouble(&ok);
    if (!ok)
        throw Error(Text::tr("'%1' is not a number").arg(v));
    const double r = changeNumber(x, c);
    if (cls == QLatin1String("Int"))
        return QString::number(std::llround(r));
    return number(r);
}

} // namespace feusz::app
