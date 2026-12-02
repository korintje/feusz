// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Loading Veusz/Feusz command scripts (.vsz / .fsz) without executing
// Python (plan v3 §6, command layer).
//
// Veusz executes document files as Python. Almost all saved documents
// are, however, a flat sequence of calls with literal arguments:
//
//     Add('graph', name='graph1', autoadd=False)
//     Set('leftMargin', u'1.5cm')
//
// The reader parses that subset of Python (calls whose arguments are
// literals: str, int, float, bool, None, tuples, lists, dicts) and runs
// the commands against the document model. A file that needs anything
// else (variables, loops, imports, expressions) is rejected as needing
// trusted Python execution, which arrives with the embedded runtime.

#include <QString>
#include <QStringList>
#include <QVariant>

#include <stdexcept>
#include <vector>

namespace feusz {

class Document;

// One positional or keyword argument of a parsed call.
struct ScriptArg {
    QString keyword; // empty for positional arguments
    QVariant value;
};

// A top-level statement of a command script.
struct ScriptStatement {
    int line = 0;           // 1-based line of the first token
    QString source;         // exact source text, without trailing newline
    bool isLiteralCall = false;
    QString function;       // valid if isLiteralCall
    std::vector<ScriptArg> args;
    QString problem;        // why the statement is not a literal call
};

// Parse a script into statements. Throws ScriptSyntaxError for text that
// cannot be tokenised (unterminated strings, unbalanced brackets).
std::vector<ScriptStatement> parseCommandScript(const QString& text);

class ScriptSyntaxError : public std::runtime_error {
public:
    ScriptSyntaxError(const QString& msg, int line)
        : std::runtime_error(msg.toStdString()), m_message(msg), m_line(line) {}
    QString message() const { return m_message; }
    int line() const { return m_line; }

private:
    QString m_message;
    int m_line;
};

struct LoadResult {
    bool ok = false;
    QString error;            // set if !ok
    int errorLine = 0;        // line of the failing statement, if known
    bool needsTrustedPython = false; // the file is a real Python program
    QStringList warnings;     // e.g. commands preserved but not applied
    int preservedCount = 0;   // statements kept verbatim (data commands)
};

// Replace the contents of `doc` with the commands of a script. On
// failure the document is left empty. The undo history is cleared and
// the document is marked unmodified. Files to import are looked up in
// `directory` (the document's directory) first.
LoadResult loadCommandScript(Document& doc, const QString& text, const QString& directory = {});

// Read a file (UTF-8) and load it with loadCommandScript().
LoadResult loadDocumentFile(Document& doc, const QString& filename);

} // namespace feusz
