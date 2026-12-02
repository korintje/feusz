// SPDX-License-Identifier: GPL-3.0-or-later
// The embedded CPython runtime (plan §5.4): starting the interpreter and
// running documents that are Python programs.
#pragma once

#include "core/vszreader.h"

#include <QString>

namespace feusz {
class Document;
}

namespace feusz::python {

// Start the interpreter (once per process). Returns false, with the
// reason in `error`, if Python cannot be started.
bool initialize(QString* error = nullptr);

// Use the embedded Python to evaluate dataset expressions (call once at
// start-up; Python itself starts when an expression is first evaluated).
void installExpressionEvaluator();

// Version, location, module search path and numpy status, for the
// diagnostics shown to users.
QString diagnostics();

// Run a document that is a Python program, as Veusz does: the script is
// executed with numpy's functions and the document commands in scope.
// Only for documents the user trusts: the script can do anything.
LoadResult runCommandScript(Document& doc, const QString& text, const QString& filename,
                            const QString& directory);

// The runner for LoadOptions::runPython.
inline LoadOptions loadOptions() {
    LoadOptions o;
    o.runPython = &runCommandScript;
    return o;
}

} // namespace feusz::python
