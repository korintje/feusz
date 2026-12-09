// SPDX-License-Identifier: GPL-3.0-or-later
#include "tabletext.h"

namespace feusz::app {

TableCells tableFromText(const QString& text, QChar decimalPoint) {
    QString t = text;
    t.replace(QStringLiteral("\r\n"), QStringLiteral("\n"))
        .replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QStringList lines = t.split(QLatin1Char('\n'));
    if (!lines.isEmpty() && lines.last().isEmpty())
        lines.removeLast();
    TableCells rows;
    if (t.contains(QLatin1Char('\t'))) {
        for (const QString& line : lines)
            rows << line.split(QLatin1Char('\t'));
        return rows;
    }
    bool csv = decimalPoint != QLatin1Char(',') && !lines.isEmpty();
    const qsizetype commas = lines.isEmpty() ? 0 : lines.first().count(QLatin1Char(','));
    for (const QString& line : lines)
        csv = csv && commas > 0 && line.count(QLatin1Char(',')) == commas;
    for (const QString& line : lines) {
        QStringList cells = csv ? line.split(QLatin1Char(',')) : QStringList{line};
        for (QString& c : cells)
            c = c.trimmed();
        rows << cells;
    }
    return rows;
}

QString tableToText(const TableCells& rows) {
    QString out;
    for (const QStringList& row : rows)
        out += row.join(QLatin1Char('\t')) + QLatin1Char('\n');
    return out;
}

QString tableToHtml(const TableCells& rows) {
    QString out = QStringLiteral("<table>");
    for (const QStringList& row : rows) {
        out += QStringLiteral("<tr>");
        for (const QString& cell : row)
            out += QStringLiteral("<td>") + cell.toHtmlEscaped() + QStringLiteral("</td>");
        out += QStringLiteral("</tr>");
    }
    return out + QStringLiteral("</table>");
}

} // namespace feusz::app
