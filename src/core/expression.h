// SPDX-License-Identifier: GPL-3.0-or-later
// Datasets computed from other datasets (Veusz derived datasets), and the
// interface to the expression evaluator (embedded Python, src/python).
#pragma once

#include "core/dataset.h"

#include <QString>
#include <QStringList>
#include <QVariant>

#include <memory>
#include <optional>

namespace feusz {

class Document;

// A dataset whose values are computed from the document, e.g. from an
// expression. Document::evaluated() gives its values, recomputed after
// every change of the document (Veusz evaluates them on access).
class DerivedDataset : public Dataset {
public:
    // Unknown until computed: use Document::evaluated().
    qsizetype size() const override { return 0; }
    // The values, as a concrete dataset. Problems are added to `log`; on
    // failure the result is empty (Veusz shows an empty dataset).
    virtual std::shared_ptr<const Dataset> compute(const Document& doc,
                                                   QStringList& log) const = 0;
};

// Evaluates dataset expressions. Feusz' core has no Python: src/python
// installs one with setExpressionEvaluator().
class ExpressionEvaluator {
public:
    virtual ~ExpressionEvaluator() = default;

    struct Result1D {
        Column values;
        bool scalar = false; // the expression gave a single number
    };
    // Veusz DatasetExpression._evaluatePart(): evaluate `expr` with the
    // names of datasets replaced by their part `part` (data, serr, nerr or
    // perr; "x_serr" selects a part explicitly). `parametric` is
    // (min, max, steps) for the variable t. Messages (e.g. definitions
    // that failed) are added to `log`. Throws feusz::Error.
    virtual Result1D evaluate1D(const Document& doc, const QString& expr, const QString& part,
                                const QVariant& parametric, QStringList& log) = 0;
};

void setExpressionEvaluator(ExpressionEvaluator* evaluator);
ExpressionEvaluator* expressionEvaluator();

// A 1D dataset given by expressions (Veusz DatasetExpression,
// SetDataExpression(..., linked=True)).
class DatasetExpression final : public DerivedDataset {
public:
    struct Parts {
        QString data;
        QString serr, nerr, perr; // empty for none
    };
    // `parametric` is None or the (min, max, steps) tuple as given.
    DatasetExpression(Parts parts, QVariant parametric = {});

    QString veuszClass() const override { return QStringLiteral("DatasetExpression"); }
    int dimensions() const override { return 1; }
    QString dataType() const override { return QStringLiteral("numeric"); }
    QString saveText(const QString& name) const override;
    std::shared_ptr<const Dataset> compute(const Document& doc, QStringList& log) const override;

    const Parts& parts() const { return m_parts; }
    const QVariant& parametric() const { return m_parametric; }

private:
    Parts m_parts;
    QVariant m_parametric;
};

} // namespace feusz
