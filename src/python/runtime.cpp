// SPDX-License-Identifier: GPL-3.0-or-later
// Python's headers come first: they use "slots", a Qt keyword, as a name.
#include <nanobind/nanobind.h>

#include "python/runtime.h"

#include "core/dataset.h"
#include "core/document.h"
#include "core/expression.h"
#include "core/error.h"
#include "core/pyrepr.h"

#include <QFile>
#include <QStringList>

#include <algorithm>
#include <cstring>


namespace nb = nanobind;

namespace feusz::python {

namespace {

// The runner of the document being loaded; commands called from Python
// go to it.
ScriptRunner* g_runner = nullptr;

QString toQString(nb::handle h) {
    Py_ssize_t size = 0;
    const char* s = PyUnicode_AsUTF8AndSize(h.ptr(), &size);
    if (!s)
        throw nb::python_error();
    return QString::fromUtf8(s, qsizetype(size));
}

nb::str toPyStr(const QString& s) {
    const QByteArray u = s.toUtf8();
    return nb::str(u.constData(), size_t(u.size()));
}

// Python values passed to document commands, as the script parser
// produces them for literals. numpy arrays and scalars become lists and
// numbers (tolist()).
QVariant toVariant(nb::handle h, int depth = 0) {
    if (depth > 100)
        throw nb::value_error("value is nested too deeply");
    PyObject* o = h.ptr();
    if (o == Py_None)
        return {};
    if (PyBool_Check(o))
        return o == Py_True;
    if (PyLong_Check(o)) {
        int overflow = 0;
        const long long v = PyLong_AsLongLongAndOverflow(o, &overflow);
        if (overflow) {
            const double d = PyLong_AsDouble(o);
            if (d == -1.0 && PyErr_Occurred())
                throw nb::python_error();
            return d;
        }
        return qlonglong(v);
    }
    if (PyFloat_Check(o))
        return PyFloat_AsDouble(o);
    if (PyUnicode_Check(o))
        return toQString(h);
    if (PyTuple_Check(o)) {
        PyTuple t;
        for (nb::handle item : nb::borrow<nb::tuple>(h))
            t.items << toVariant(item, depth + 1);
        return QVariant::fromValue(t);
    }
    if (PyList_Check(o)) {
        QVariantList l;
        for (nb::handle item : nb::borrow<nb::list>(h))
            l << toVariant(item, depth + 1);
        return l;
    }
    if (PyDict_Check(o)) {
        QVariantMap m;
        for (auto [k, v] : nb::borrow<nb::dict>(h)) {
            if (!PyUnicode_Check(k.ptr()))
                throw nb::type_error("dictionary keys must be strings");
            m.insert(toQString(k), toVariant(v, depth + 1));
        }
        return m;
    }
    if (nb::hasattr(h, "tolist"))
        return toVariant(h.attr("tolist")(), depth + 1);
    if (PySequence_Check(o)) {
        nb::object l = nb::steal(PySequence_List(o));
        if (!l.is_valid())
            throw nb::python_error();
        return toVariant(l, depth + 1);
    }
    const QString type = toQString(nb::handle(Py_TYPE(o)).attr("__name__"));
    throw nb::type_error(
        QStringLiteral("a value of type '%1' cannot be passed to a document command")
            .arg(type)
            .toUtf8()
            .constData());
}

nb::object fromVariant(const QVariant& v) {
    if (!v.isValid())
        return nb::none();
    switch (v.metaType().id()) {
    case QMetaType::Bool:
        return nb::bool_(v.toBool());
    case QMetaType::Int:
    case QMetaType::LongLong:
        return nb::int_(v.toLongLong());
    case QMetaType::Double:
        return nb::float_(v.toDouble());
    case QMetaType::QString:
        return toPyStr(v.toString());
    case QMetaType::QStringList: {
        nb::list l;
        for (const QString& s : v.toStringList())
            l.append(toPyStr(s));
        return std::move(l);
    }
    case QMetaType::QVariantList: {
        nb::list l;
        for (const QVariant& x : v.toList())
            l.append(fromVariant(x));
        return std::move(l);
    }
    case QMetaType::QVariantMap: {
        nb::dict d;
        const QVariantMap m = v.toMap();
        for (auto it = m.constBegin(); it != m.constEnd(); ++it)
            d[toPyStr(it.key())] = fromVariant(it.value());
        return std::move(d);
    }
    default:
        break;
    }
    if (v.metaType() == QMetaType::fromType<PyTuple>()) {
        nb::list l;
        for (const QVariant& x : v.value<PyTuple>().items)
            l.append(fromVariant(x));
        return nb::steal(PySequence_Tuple(l.ptr()));
    }
    return toPyStr(v.toString());
}

// _feusz.call(name, args, kwargs, line): a document command
nb::object callCommand(nb::str name, nb::tuple args, nb::dict kwargs, int line) {
    if (!g_runner)
        throw nb::value_error("document commands can only be used while a document is loaded");
    ScriptStatement st;
    st.isLiteralCall = true;
    st.function = toQString(name);
    st.line = line;
    QStringList source;
    for (nb::handle h : args) {
        ScriptArg a;
        a.value = toVariant(h);
        source << pyRepr(a.value);
        st.args.push_back(std::move(a));
    }
    for (auto [k, v] : kwargs) {
        ScriptArg a;
        a.keyword = toQString(k);
        a.value = toVariant(v);
        source << a.keyword + QLatin1Char('=') + pyRepr(a.value);
        st.args.push_back(std::move(a));
    }
    // the source of a command Feusz keeps without applying it
    st.source = st.function + QLatin1Char('(') + source.join(QStringLiteral(", ")) +
                QLatin1Char(')');
    // feusz::Error is a std::runtime_error: Python sees a RuntimeError
    return fromVariant(g_runner->run(st));
}

// The document whose expressions are being evaluated.
const Document* g_evalDoc = nullptr;

// (bytes, shape): a copy of `values` that the driver turns into a numpy
// array (plan §5.4: Python never sees the document's own memory, so it
// cannot change it behind the undo history)
nb::object numpyArray(const Column& values, const std::vector<size_t>& shape) {
    nb::bytes data(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(double));
    nb::list dims;
    for (size_t d : shape)
        dims.append(nb::int_(d));
    nb::list out;
    out.append(data);
    out.append(nb::steal(PySequence_Tuple(dims.ptr())));
    return nb::steal(PySequence_Tuple(out.ptr()));
}

[[noreturn]] void raiseValueError(const QString& msg) {
    throw nb::value_error(msg.toUtf8().constData());
}

// _feusz.dataset(name, part): Veusz _evaluateDataset(), the values of a
// dataset used in an expression
nb::object datasetValues(nb::str pyname, nb::str pypart) {
    if (!g_evalDoc)
        raiseValueError(QStringLiteral("no expression is being evaluated"));
    const QString name = toQString(pyname), part = toQString(pypart);
    const std::shared_ptr<const Dataset> ds = g_evalDoc->evaluated(name);
    if (!ds)
        raiseValueError(QStringLiteral("Dataset '%1' is not defined").arg(name));
    auto missing = [&]() -> nb::object {
        raiseValueError(QStringLiteral("Dataset '%1' does not have part '%2'").arg(name, part));
    };
    if (part != QLatin1String("data")) {
        if (const auto* d1 = dynamic_cast<const Dataset1D*>(ds.get())) {
            const std::optional<Column>& c = part == QLatin1String("serr")   ? d1->serr()
                                             : part == QLatin1String("nerr") ? d1->nerr()
                                             : part == QLatin1String("perr") ? d1->perr()
                                                                              : std::nullopt;
            if (!c)
                return missing();
            return numpyArray(*c, {c->size()});
        }
        return missing();
    }
    if (const auto* d1 = dynamic_cast<const Dataset1D*>(ds.get()))
        return numpyArray(d1->data(), {d1->data().size()});
    if (const auto* dd = dynamic_cast<const DatasetDateTime*>(ds.get()))
        return numpyArray(dd->data(), {dd->data().size()});
    if (const auto* dt = dynamic_cast<const DatasetText*>(ds.get())) {
        nb::list l;
        for (const QString& s : dt->data())
            l.append(toPyStr(s));
        return std::move(l);
    }
    if (const auto* d2 = dynamic_cast<const Dataset2D*>(ds.get())) {
        Column flat;
        for (const Column& row : d2->rows())
            flat.insert(flat.end(), row.begin(), row.end());
        return numpyArray(flat, {size_t(d2->rowCount()), size_t(d2->columnCount())});
    }
    if (const auto* nd = dynamic_cast<const DatasetND*>(ds.get())) {
        std::vector<size_t> shape(nd->shape().begin(), nd->shape().end());
        return numpyArray(nd->data(), shape);
    }
    return missing();
}

NB_MODULE(_feusz, m) {
    m.def("call", &callCommand);
    m.def("dataset", &datasetValues);
}

struct State {
    bool tried = false;
    bool ok = false;
    QString error;
    PyObject* driver = nullptr; // the driver's globals (never released)
};

State& state() {
    static State s;
    return s;
}

QString statusError(const PyStatus& status) {
    return QString::fromUtf8(status.err_msg ? status.err_msg : "unknown error");
}

void start(State& s) {
    if (Py_IsInitialized()) {
        s.error = QStringLiteral("Feusz cannot embed Python inside another Python process");
        return;
    }
    if (PyImport_AppendInittab("_feusz", PyInit__feusz) == -1) {
        s.error = QStringLiteral("cannot register the _feusz module");
        return;
    }
    PyConfig config;
    // isolated: PYTHONPATH etc. and the user's site directory do not
    // affect Feusz' interpreter
    PyConfig_InitIsolatedConfig(&config);
    QString home = qEnvironmentVariable("FEUSZ_PYTHONHOME");
#ifdef FEUSZ_PYTHON_HOME
    if (home.isEmpty())
        home = QStringLiteral(FEUSZ_PYTHON_HOME);
#endif
    PyStatus status = PyStatus_Ok();
    if (!home.isEmpty()) {
        const std::wstring w = home.toStdWString();
        status = PyConfig_SetString(&config, &config.home, w.c_str());
    }
    if (!PyStatus_Exception(status))
        status = Py_InitializeFromConfig(&config);
    PyConfig_Clear(&config);
    if (PyStatus_Exception(status)) {
        s.error = statusError(status);
        return;
    }
    {
        PyObject* globals = PyDict_New();
        PyDict_SetItemString(globals, "__builtins__", PyEval_GetBuiltins());
        // the driver is compiled in as a Qt resource (driver.py)
        QFile f(QStringLiteral(":/feusz/python/driver.py"));
        const QByteArray code = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        PyObject* r = code.isEmpty()
                          ? nullptr
                          : PyRun_String(code.constData(), Py_file_input, globals, globals);
        if (code.isEmpty())
            PyErr_SetString(PyExc_RuntimeError, "the Python driver is missing");
        if (!r) {
            nb::python_error e;
            s.error = QString::fromUtf8(e.what());
            Py_DECREF(globals);
        } else {
            Py_DECREF(r);
            s.driver = globals;
            s.ok = true;
        }
    }
    // other threads (and later calls) take the GIL when they need it
    PyEval_SaveThread();
}

nb::object driverFunction(const char* name) {
    return nb::borrow(PyDict_GetItemString(state().driver, name));
}

nb::list customList(const Document& doc, Document::CustomKind kind) {
    nb::list l;
    for (const auto& [name, value] : doc.customs(kind)) {
        nb::list item;
        item.append(toPyStr(name));
        item.append(fromVariant(value));
        l.append(item);
    }
    return l;
}

// Evaluates dataset expressions with the embedded Python.
class PythonEvaluator final : public ExpressionEvaluator {
public:
    Result1D evaluate1D(const Document& doc, const QString& expr, const QString& part,
                        const QVariant& parametric, QStringList& log) override {
        QString error;
        if (!initialize(&error))
            throw Error(QStringLiteral("Python is not available: %1").arg(error));
        nb::gil_scoped_acquire gil;
        const Document* previous = g_evalDoc;
        g_evalDoc = &doc;
        struct Restore {
            const Document* d;
            ~Restore() { g_evalDoc = d; }
        } restore{previous};

        nb::list names;
        for (const auto& kv : doc.datasets())
            names.append(toPyStr(kv.first));
        nb::tuple r;
        try {
            r = nb::borrow<nb::tuple>(driverFunction("evaluate1d")(
                toPyStr(expr), toPyStr(part), names, customList(doc, Document::CustomKind::Import),
                customList(doc, Document::CustomKind::Definition), doc.isTrusted(),
                fromVariant(parametric)));
        } catch (const nb::python_error& e) {
            throw Error(QString::fromUtf8(e.what()));
        }
        for (nb::handle h : nb::borrow<nb::list>(r[0]))
            if (!log.contains(toQString(h)))
                log << toQString(h);
        if (!r[3].is_none())
            throw Error(toQString(r[3]));
        Result1D out;
        out.scalar = nb::cast<bool>(r[1]);
        const nb::bytes b = nb::borrow<nb::bytes>(r[2]);
        out.values.resize(b.size() / sizeof(double));
        if (!out.values.empty())
            std::memcpy(out.values.data(), b.c_str(), out.values.size() * sizeof(double));
        return out;
    }

    Grid evaluate2D(const Document& doc, const QString& kind, const QVariantList& args,
                    QStringList& log) override {
        QString error;
        if (!initialize(&error))
            throw Error(QStringLiteral("Python is not available: %1").arg(error));
        nb::gil_scoped_acquire gil;
        const Document* previous = g_evalDoc;
        g_evalDoc = &doc;
        struct Restore {
            const Document* d;
            ~Restore() { g_evalDoc = d; }
        } restore{previous};

        nb::list names;
        for (const auto& kv : doc.datasets())
            names.append(toPyStr(kv.first));
        nb::tuple r;
        try {
            r = nb::borrow<nb::tuple>(driverFunction("evaluate2d")(
                toPyStr(kind), fromVariant(args), names,
                customList(doc, Document::CustomKind::Import),
                customList(doc, Document::CustomKind::Definition), doc.isTrusted()));
        } catch (const nb::python_error& e) {
            throw Error(QString::fromUtf8(e.what()));
        }
        for (nb::handle h : nb::borrow<nb::list>(r[0]))
            if (!log.contains(toQString(h)))
                log << toQString(h);
        if (!r[5].is_none())
            throw Error(toQString(r[5]));
        Grid g;
        const nb::tuple data = nb::borrow<nb::tuple>(r[1]);
        const nb::bytes b = nb::borrow<nb::bytes>(data[0]);
        const auto rows = nb::cast<size_t>(data[1]);
        const auto cols = nb::cast<size_t>(data[2]);
        const auto* v = reinterpret_cast<const double*>(b.c_str());
        for (size_t i = 0; i < rows; ++i)
            g.rows.emplace_back(v + i * cols, v + (i + 1) * cols);
        auto range = [](nb::handle h) -> std::optional<Dataset2D::Range> {
            if (h.is_none())
                return std::nullopt;
            const nb::tuple t = nb::borrow<nb::tuple>(h);
            return Dataset2D::Range{nb::cast<double>(t[0]), nb::cast<double>(t[1])};
        };
        g.xrange = range(r[2]);
        g.yrange = range(r[3]);
        for (nb::handle h : nb::borrow<nb::list>(r[4]))
            g.substituted << toQString(h);
        return g;
    }
};

} // namespace

void installExpressionEvaluator() {
    static PythonEvaluator evaluator;
    setExpressionEvaluator(&evaluator);
}

bool initialize(QString* error) {
    State& s = state();
    if (!s.tried) {
        s.tried = true;
        start(s);
    }
    if (!s.ok && error)
        *error = s.error;
    return s.ok;
}

QString diagnostics() {
    QString error;
    if (!initialize(&error))
        return QStringLiteral("Python is not available: %1").arg(error);
    nb::gil_scoped_acquire gil;
    try {
        return toQString(driverFunction("diagnostics")());
    } catch (const nb::python_error& e) {
        return QString::fromUtf8(e.what());
    }
}

LoadResult runCommandScript(Document& doc, const QString& text, const QString& filename,
                            const QString& directory) {
    LoadResult r;
    r.needsTrustedPython = true;
    QString error;
    if (!initialize(&error)) {
        r.error = QStringLiteral("Python is not available: %1").arg(error);
        return r;
    }
    nb::gil_scoped_acquire gil;
    ScriptRunner runner(doc, directory, true);
    // the user agreed to run the document: its expressions are trusted too
    doc.setTrusted(true);
    g_runner = &runner;
    struct Reset {
        ~Reset() { g_runner = nullptr; }
    } reset;

    nb::object failure;
    try {
        nb::list commands;
        for (const QString& c : ScriptRunner::knownCommands())
            commands.append(toPyStr(c));
        failure = driverFunction("run")(toPyStr(text), toPyStr(filename), commands);
    } catch (const nb::python_error& e) {
        r.error = QString::fromUtf8(e.what());
        runner.abort();
        doc.setTrusted(false);
        return r;
    }
    if (!failure.is_none()) {
        const nb::tuple t = nb::borrow<nb::tuple>(failure);
        r.errorLine = nb::cast<int>(t[1]);
        r.error = QStringLiteral("Line %1: %2").arg(r.errorLine).arg(toQString(t[0]));
        r.details = toQString(t[2]);
        runner.abort();
        doc.setTrusted(false);
        return r;
    }
    runner.finish(r);
    return r;
}

} // namespace feusz::python
