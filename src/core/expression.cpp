// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/expression.h"

#include "core/document.h"
#include "core/error.h"
#include "core/pyrepr.h"

#include <cmath>
#include <limits>

namespace feusz {

namespace {
ExpressionEvaluator* g_evaluator = nullptr;
}

void setExpressionEvaluator(ExpressionEvaluator* evaluator) { g_evaluator = evaluator; }
ExpressionEvaluator* expressionEvaluator() { return g_evaluator; }

DatasetExpression::DatasetExpression(Parts parts, QVariant parametric)
    : m_parts(std::move(parts)), m_parametric(std::move(parametric)) {}

// Veusz DatasetExpression.saveDataRelationToText()
QString DatasetExpression::saveText(const QString& name) const {
    QStringList args{pyReprString(name), pyReprString(m_parts.data)};
    if (!m_parts.serr.isEmpty())
        args << QStringLiteral("symerr=") + pyReprString(m_parts.serr);
    if (!m_parts.nerr.isEmpty())
        args << QStringLiteral("negerr=") + pyReprString(m_parts.nerr);
    if (!m_parts.perr.isEmpty())
        args << QStringLiteral("poserr=") + pyReprString(m_parts.perr);
    if (m_parametric.isValid())
        args << QStringLiteral("parametric=") + pyRepr(m_parametric);
    args << QStringLiteral("linked=True");
    return QStringLiteral("SetDataExpression(%1)\n").arg(args.join(QStringLiteral(", ")));
}

// Veusz DatasetExpression.updateEvaluation() and _evaluatePart()
std::shared_ptr<const Dataset> DatasetExpression::compute(const Document& doc,
                                                          QStringList& log) const {
    // Veusz Dataset1DBase.columns order
    const QString* exprs[4] = {&m_parts.data, &m_parts.serr, &m_parts.nerr, &m_parts.perr};
    static const char* const names[4] = {"data", "serr", "nerr", "perr"};
    std::optional<Column> parts[4];
    ExpressionEvaluator* evaluator = expressionEvaluator();
    constexpr double nan = std::numeric_limits<double>::quiet_NaN();

    for (int i = 0; i < 4; ++i) {
        if (exprs[i]->trimmed().isEmpty())
            continue;
        if (!evaluator) {
            log << QStringLiteral("Expression '%1' not evaluated: this build of Feusz has no "
                                  "Python")
                       .arg(*exprs[i]);
            break;
        }
        try {
            ExpressionEvaluator::Result1D r = evaluator->evaluate1D(
                doc, *exprs[i], QString::fromLatin1(names[i]), m_parametric, log);
            if (i == 0) {
                parts[0] = std::move(r.values);
            } else {
                // errors get the shape of the data: a single value is
                // repeated, missing values are NaN, extra ones dropped
                const size_t n = parts[0]->size();
                Column v(n, nan);
                if (r.scalar && !r.values.empty())
                    v.assign(n, r.values.front());
                else
                    for (size_t k = 0; k < n && k < r.values.size(); ++k)
                        v[k] = r.values[k];
                parts[i] = std::move(v);
            }
        } catch (const Error& e) {
            log << QStringLiteral("Error evaluating expression: %1\nError: %2")
                       .arg(*exprs[i], e.message());
            break; // Veusz stops at the first failing part
        }
    }
    return Dataset1D::raw(parts[0].value_or(Column{}), parts[1], parts[2], parts[3]);
}

} // namespace feusz
