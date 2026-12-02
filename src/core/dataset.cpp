// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/dataset.h"

#include "core/dates.h"
#include "core/error.h"
#include "core/pyrepr.h"

#include <QRegularExpression>

#include <cmath>
#include <cstdio>

namespace feusz {

QString pyFormatE(double v) {
    if (std::isnan(v))
        return QStringLiteral("nan");
    if (std::isinf(v))
        return v > 0 ? QStringLiteral("inf") : QStringLiteral("-inf");
    char buf[64];
    std::snprintf(buf, sizeof buf, "%e", v);
    return QString::fromLatin1(buf);
}

QString datasetNameToDescriptorName(const QString& name) {
    static const QRegularExpression plain(QStringLiteral("^[0-9A-Za-z_]+$"));
    return plain.match(name).hasMatch() ? name : QStringLiteral("`%1`").arg(name);
}

namespace {

void checkLength(const Column& data, const std::optional<Column>& err) {
    if (err && err->size() != data.size())
        throw Error(QStringLiteral("Lengths of error data do not match data"));
}

std::optional<Column> absColumn(std::optional<Column> c, bool negative) {
    if (c)
        for (double& v : *c)
            v = negative ? -std::fabs(v) : std::fabs(v);
    return c;
}

} // namespace

// --------------------------------------------------------------------------
// Dataset1D

Dataset1D::Dataset1D(Column data, std::optional<Column> serr, std::optional<Column> nerr,
                     std::optional<Column> perr)
    : Dataset1D(Raw{}, std::move(data), absColumn(std::move(serr), false),
                absColumn(std::move(nerr), true), absColumn(std::move(perr), false)) {}

Dataset1D::Dataset1D(Raw, Column data, std::optional<Column> serr, std::optional<Column> nerr,
                     std::optional<Column> perr)
    : m_data(std::move(data)), m_serr(std::move(serr)), m_nerr(std::move(nerr)),
      m_perr(std::move(perr)) {
    for (const auto* e : {&m_serr, &m_nerr, &m_perr})
        checkLength(m_data, *e);
}

// Veusz Dataset.saveDataDumpToText()
QString Dataset1D::saveText(const QString& name) const {
    QString descriptor = datasetNameToDescriptorName(name) + QStringLiteral("(numeric)");
    if (m_serr)
        descriptor += QStringLiteral(",+-");
    if (m_perr)
        descriptor += QStringLiteral(",+");
    if (m_nerr)
        descriptor += QStringLiteral(",-");

    // datasetAsText(fmt='%e', join=' '): columns data, serr, perr, nerr
    std::vector<const Column*> cols{&m_data};
    for (const auto* e : {&m_serr, &m_perr, &m_nerr})
        if (*e)
            cols.push_back(&**e);
    QString text = QStringLiteral("ImportString(%1,'''\n").arg(pyReprString(descriptor));
    for (size_t row = 0; row < m_data.size(); ++row) {
        for (size_t c = 0; c < cols.size(); ++c) {
            if (c)
                text += QLatin1Char(' ');
            text += pyFormatE((*cols[c])[row]);
        }
        text += QLatin1Char('\n');
    }
    text += QStringLiteral("''')\n");
    return text;
}

// --------------------------------------------------------------------------
// DatasetRange

std::optional<Column> DatasetRange::evaluate(int numsteps, const QVariant& range) {
    if (!range.isValid())
        return std::nullopt;
    QVariantList mm;
    if (!pySequence(range, &mm) || mm.size() != 2)
        throw Error(QStringLiteral("Range must be a (start, stop) pair"));
    bool ok1 = false, ok2 = false;
    const double minval = mm[0].toDouble(&ok1);
    const double maxval = mm[1].toDouble(&ok2);
    if (!ok1 || !ok2 || mm[0].metaType().id() == QMetaType::QString ||
        mm[1].metaType().id() == QMetaType::QString)
        throw Error(QStringLiteral("Range values must be numbers"));
    if (numsteps < 1)
        throw Error(QStringLiteral("Number of steps must be at least 1"));
    Column vals(static_cast<size_t>(numsteps));
    if (numsteps == 1) {
        vals[0] = minval;
    } else {
        // N.arange(numsteps)*delta + minval
        const double delta = (maxval - minval) / double(numsteps - 1);
        for (int i = 0; i < numsteps; ++i)
            vals[size_t(i)] = double(i) * delta + minval;
    }
    return vals;
}

DatasetRange::DatasetRange(int numsteps, Ranges ranges)
    : Dataset1D(Raw{}, *evaluate(numsteps, ranges.data), evaluate(numsteps, ranges.serr),
                evaluate(numsteps, ranges.nerr), evaluate(numsteps, ranges.perr)),
      m_numsteps(numsteps), m_ranges(std::move(ranges)) {}

// Veusz DatasetRange.saveDataRelationToText()
QString DatasetRange::saveText(const QString& name) const {
    QStringList parts{pyReprString(name), QString::number(m_numsteps), pyRepr(m_ranges.data)};
    if (m_ranges.serr.isValid())
        parts << QStringLiteral("symerr=") + pyRepr(m_ranges.serr);
    if (m_ranges.perr.isValid())
        parts << QStringLiteral("poserr=") + pyRepr(m_ranges.perr);
    if (m_ranges.nerr.isValid())
        parts << QStringLiteral("negerr=") + pyRepr(m_ranges.nerr);
    parts << QStringLiteral("linked=True");
    return QStringLiteral("SetDataRange(%1)\n").arg(parts.join(QStringLiteral(", ")));
}

// --------------------------------------------------------------------------
// DatasetText

// Veusz DatasetText.saveDataDumpToText()
QString DatasetText::saveText(const QString& name) const {
    QString text = QStringLiteral("SetDataText(%1, [\n").arg(pyReprString(name));
    for (const QString& line : m_data)
        text += QStringLiteral("    %1,\n").arg(pyReprString(line));
    text += QStringLiteral("])\n");
    return text;
}

// --------------------------------------------------------------------------
// DatasetDateTime

// Veusz DatasetDateTime.saveDataDumpToText()
QString DatasetDateTime::saveText(const QString& name) const {
    const QString descriptor = datasetNameToDescriptorName(name) + QStringLiteral("(date)");
    QString text = QStringLiteral("ImportString(%1,'''\n").arg(pyReprString(descriptor));
    for (double v : m_data)
        text += dateFloatToString(v) + QLatin1Char('\n');
    text += QStringLiteral("''')\n");
    return text;
}

} // namespace feusz
