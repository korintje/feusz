// SPDX-License-Identifier: GPL-3.0-or-later
// Python's headers come first: they use "slots", a Qt keyword, as a name.
#include <nanobind/nanobind.h>

#include "python/runtime.h"

#include "core/document.h"
#include "core/error.h"
#include "core/pyrepr.h"

#include <QStringList>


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

NB_MODULE(_feusz, m) {
    m.def("call", &callCommand);
}

// Veusz document/loader.py executeScript() and evaluate.py update(): the
// environment a document runs in.
const char* const kDriver = R"PY(
import builtins, os, sys, traceback
import _feusz

# Veusz utils.MarkerCodes
_MARKER_CODES = (
    'none', 'circle', 'diamond', 'square', 'cross', 'plus', 'star', 'barhorz', 'barvert',
    'pentagon', 'hexagon', 'octogon', 'tievert', 'tiehorz', 'triangle', 'triangledown',
    'triangleleft', 'triangleright', 'dot', 'circledot', 'bullseye', 'circlehole',
    'squarehole', 'diamondhole', 'pentagonhole', 'squarerounded', 'squashbox',
    'ellipsehorz', 'ellipsevert', 'lozengehorz', 'lozengevert', 'plusnarrow',
    'crossnarrow', 'circleplus', 'circlecross', 'squareplus', 'squarecross', 'star3',
    'star4', 'star6', 'star8', 'starinvert', 'circlepairhorz', 'circlepairvert',
    'asterisk', 'lineplus', 'linecross', 'plushair', 'crosshair', 'asteriskhair',
    'linevert', 'linehorz', 'linevertgap', 'linehorzgap', 'arrowleft', 'arrowright',
    'arrowup', 'arrowdown', 'arrowleftaway', 'arrowrightaway', 'arrowupaway',
    'arrowdownaway', 'limitupper', 'limitlower', 'limitleft', 'limitright',
    'limitupperaway', 'limitloweraway', 'limitleftaway', 'limitrightaway',
    'limitupperaway2', 'limitloweraway2', 'limitleftaway2', 'limitrightaway2',
    'arrowupperleftaway', 'arrowupperrightaway', 'arrowlowerrightaway',
    'arrowlowerleftaway', 'lineup', 'linedown', 'lineleft', 'lineright',
)

def _command(name):
    def command(*args, **kwargs):
        return _feusz.call(name, args, kwargs, sys._getframe(1).f_lineno)
    command.__name__ = command.__qualname__ = name
    return command

def run(text, filename, commands):
    env = {}
    try:
        import numpy
    except ImportError:
        pass
    else:
        for name, val in numpy.__dict__.items():
            if ((callable(val) or type(val) == float) and
                    name not in builtins.__dict__ and
                    name[:1] != '_' and name[-1:] != '_'):
                env[name] = val
    env['os_path_join'] = os.path.join
    env['os_path_dirname'] = os.path.dirname
    env['veusz_markercodes'] = _MARKER_CODES
    env['ENVIRON'] = dict(os.environ)
    for name in commands:
        env[name] = _command(name)
    env['__file__'] = filename
    try:
        exec(compile(text, filename, 'exec'), env)
    except SyntaxError as e:
        return ('%s: %s' % (type(e).__name__, e.msg), e.lineno or 0, '')
    except BaseException as e:
        line = 0
        for frame in traceback.extract_tb(e.__traceback__):
            if frame.filename == filename:
                line = frame.lineno or 0
        msg = ''.join(traceback.format_exception_only(type(e), e)).strip()
        return (msg, line, ''.join(traceback.format_exception(e)))
    return None

def diagnostics():
    lines = ['Python %s' % sys.version, 'executable: %s' % sys.executable,
             'prefix: %s' % sys.prefix, 'path:']
    lines += ['  %s' % p for p in sys.path]
    try:
        import numpy
        lines.append('numpy %s (%s)' % (numpy.__version__, os.path.dirname(numpy.__file__)))
    except Exception as e:
        lines.append('numpy cannot be imported: %s' % e)
    return '\n'.join(lines)
)PY";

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
        PyObject* r = PyRun_String(kDriver, Py_file_input, globals, globals);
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

} // namespace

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
        return r;
    }
    if (!failure.is_none()) {
        const nb::tuple t = nb::borrow<nb::tuple>(failure);
        r.errorLine = nb::cast<int>(t[1]);
        r.error = QStringLiteral("Line %1: %2").arg(r.errorLine).arg(toQString(t[0]));
        r.details = toQString(t[2]);
        runner.abort();
        return r;
    }
    runner.finish(r);
    return r;
}

} // namespace feusz::python
