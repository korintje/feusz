// SPDX-License-Identifier: GPL-3.0-or-later
// Python's headers come first: they use "slots", a Qt keyword, as a name.
#include <nanobind/nanobind.h>

#include "python/runtime.h"

#include "core/dataset.h"
#include "core/document.h"
#include "core/expression.h"
#include "core/error.h"
#include "core/pyrepr.h"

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

# ---------------------------------------------------------------------------
# Dataset expressions: Veusz datasets/expression.py and document/evaluate.py,
# with an allow-list check for documents the user has not trusted (plan §6)

import ast, importlib, re

_split_re = re.compile(r'(`.*?`|[\.+\-*/\(\)\[\],<>=!|%^~& ])')
_quote_re = re.compile(r'^`.*`$')
_PARTS = ('data', 'serr', 'perr', 'nerr')
_identifier_re = re.compile(r'^[A-Za-z_][A-Za-z0-9_]*$')
_identifier_split_re = re.compile(r'[A-Za-z_][A-Za-z0-9_]*')
_module_re = re.compile(r'^[A-Za-z_\.]+$')
_function_re = re.compile(r"""
^([A-Za-z_][A-Za-z0-9_]*)[ ]*  # identifier
\((                            # begin args
(?: [ ]* ,? [ ]* [A-Za-z_][A-Za-z0-9_]* )*     # named args
(?: [ ]* ,? [ ]* \*[A-Za-z_][A-Za-z0-9_]* )?   # *args
(?: [ ]* ,? [ ]* \*\*[A-Za-z_][A-Za-z0-9_]* )? # **kwargs
)\)$                           # endargs""", re.VERBOSE)

def _substitute(names, expression, thispart):
    """Veusz substituteDatasets(): dataset names become _DS_(name, part)."""
    bits = _split_re.split(expression)
    for i, bit in enumerate(bits):
        part = thispart
        if _quote_re.match(bit):
            bit = bit[1:-1]
            bits[i] = '_DS_(%s, %s)' % (repr(bit), repr(part))
        else:
            bitbits = bit.split('_')
            if len(bitbits) > 1:
                if bitbits[-1] in _PARTS:
                    part = bitbits.pop(-1)
                bit = '_'.join(bitbits)
            if bit in names:
                bits[i] = '_DS_(%s, %s)' % (repr(bit), repr(part))
    return ''.join(bits)

class UnsafeExpression(Exception):
    pass

# What an untrusted document may use: Python builtins and numpy functions
# that only compute (no files, no callbacks, no object access), numpy's
# ufuncs and float constants, and these modules for AddCustom('import').
_SAFE_BUILTINS = (
    'abs', 'all', 'any', 'bool', 'complex', 'divmod', 'enumerate', 'float',
    'int', 'len', 'list', 'max', 'min', 'range', 'reversed', 'round',
    'slice', 'sorted', 'str', 'sum', 'tuple', 'zip')
_SAFE_NUMPY = frozenset("""
    all allclose amax amin angle any append arange argmax argmin argsort
    argwhere around array array_equal asarray atleast_1d atleast_2d average
    bincount bool_ broadcast_to clip column_stack complex128 concatenate
    convolve copy corrcoef correlate count_nonzero cov cross cumprod cumsum
    diag diagonal diff digitize dot ediff1d empty_like expand_dims eye
    flatnonzero flip fliplr flipud float32 float64 full full_like geomspace
    gradient histogram histogram2d histogram_bin_edges hstack identity imag
    in1d inner int32 int64 interp isclose isin isscalar kron linspace
    logspace max mean median meshgrid min moveaxis nan_to_num nanargmax
    nanargmin nancumprod nancumsum nanmax nanmean nanmedian nanmin
    nanpercentile nanprod nanquantile nanstd nansum nanvar ndim nonzero
    ones ones_like outer percentile piecewise polyfit polyval prod ptp
    quantile ravel real repeat reshape resize roll rot90 round searchsorted
    select shape size sort squeeze stack std swapaxes take tile trace
    transpose trapezoid trapz tri tril triu trim_zeros union1d unique
    unwrap var vstack where zeros zeros_like
    """.split()) - {'piecewise'}
_SAFE_MODULES = frozenset(('numpy', 'numpy.fft', 'numpy.linalg', 'math', 'cmath'))
_MAX_LENGTH = 10000
_MAX_EXPONENT = 1000

_ALLOWED_NODES = (
    ast.Expression, ast.BinOp, ast.UnaryOp, ast.BoolOp, ast.Compare, ast.IfExp,
    ast.Call, ast.Name, ast.Constant, ast.Subscript, ast.Slice, ast.Tuple,
    ast.List, ast.keyword, ast.operator, ast.unaryop, ast.cmpop, ast.boolop,
    ast.expr_context)

def _big_number(node):
    if isinstance(node, ast.UnaryOp):
        node = node.operand
    return (isinstance(node, ast.Constant) and
            isinstance(node.value, (int, float, complex)) and
            not isinstance(node.value, bool) and abs(node.value) > _MAX_EXPONENT)

def _validate(tree, names):
    """Raise UnsafeExpression unless the expression only computes with
    allowed names: no attribute access, lambdas, comprehensions, ..."""
    for node in ast.walk(tree):
        if not isinstance(node, _ALLOWED_NODES):
            raise UnsafeExpression('%s is not allowed' % type(node).__name__)
        if isinstance(node, ast.Name):
            if node.id not in names:
                raise UnsafeExpression("name '%s' is not allowed" % node.id)
        elif isinstance(node, ast.Call):
            if not isinstance(node.func, ast.Name):
                raise UnsafeExpression('only functions given by name can be called')
            if node.func.id == '_DS_' and not (
                    len(node.args) == 2 and not node.keywords and
                    all(isinstance(a, ast.Constant) and isinstance(a.value, str)
                        for a in node.args)):
                raise UnsafeExpression('invalid dataset reference')
        elif isinstance(node, ast.keyword):
            if node.arg is None:
                raise UnsafeExpression('** arguments are not allowed')
        elif isinstance(node, ast.BinOp):
            # 9**9**9 or 1 << 10**9 would run (almost) for ever
            if isinstance(node.op, ast.Pow):
                r = node.right
                if (isinstance(r, ast.BinOp) and isinstance(r.op, ast.Pow)) or _big_number(r):
                    raise UnsafeExpression('exponent is too large')
            elif isinstance(node.op, (ast.LShift, ast.RShift)) and not (
                    isinstance(node.right, ast.Constant) and not _big_number(node.right)):
                raise UnsafeExpression('shifts must be by a small constant')

def _allowed_names(ctx):
    names = {n for n in ctx if n[:1] != '_'}
    b = ctx.get('__builtins__')
    if isinstance(b, dict):  # untrusted: the allowed builtins
        names.update(b)
    return names

def _dataset(name, part):
    """_DS_(name, part): the values of a dataset, as a new numpy array."""
    import numpy as N
    v = _feusz.dataset(name, part)
    if isinstance(v, tuple):
        return N.frombuffer(v[0], dtype=N.float64).reshape(v[1]).copy()
    return v

_compiled = {}

def _compile(expr, trusted, names, what='<expression>'):
    key = (expr, trusted, frozenset(names) if not trusted else None)
    code = _compiled.get(key)
    if code is None:
        if trusted:
            code = compile(expr, what, 'eval')
        else:
            if len(expr) > _MAX_LENGTH:
                raise UnsafeExpression('expression is too long')
            tree = ast.parse(expr, mode='eval')
            _validate(tree, names)
            code = compile(tree, what, 'eval')
        if len(_compiled) > 1000:
            _compiled.clear()
        _compiled[key] = code
    return code

def _base_context(trusted):
    """Veusz Evaluate.update(), restricted for untrusted documents."""
    try:
        import numpy
    except ImportError:
        numpy = None
    ctx = {}
    if not trusted:
        ctx['__builtins__'] = {n: getattr(builtins, n) for n in _SAFE_BUILTINS}
    if numpy is not None:
        for name, val in numpy.__dict__.items():
            if ((callable(val) or type(val) == float) and
                    name not in builtins.__dict__ and
                    name[:1] != '_' and name[-1:] != '_'):
                if (trusted or isinstance(val, numpy.ufunc) or type(val) == float or
                        name in _SAFE_NUMPY):
                    ctx[name] = val
    if trusted:
        ctx['os_path_join'] = os.path.join
        ctx['os_path_dirname'] = os.path.dirname
        ctx['ENVIRON'] = dict(os.environ)
    ctx['veusz_markercodes'] = _MARKER_CODES
    return ctx

def _add_import(ctx, module, val, trusted, log):
    """Veusz Evaluate._updateImport()"""
    if not _module_re.match(module):
        log.append("Invalid module name '%s'" % module)
        return
    symbols = _identifier_split_re.findall(val)
    if not trusted and (module not in _SAFE_MODULES or not symbols):
        log.append("Did not import '%s' from module '%s': the document is not "
                   "trusted" % (', '.join(symbols), module))
        return
    try:
        if not symbols:
            exec('import %s' % module, ctx)
        elif trusted:
            exec('from %s import %s' % (module, ', '.join(symbols)), ctx)
        else:
            mod = importlib.import_module(module)
            for s in symbols:
                val = getattr(mod, s)
                if s[:1] == '_' or not callable(val) and type(val) != float or (
                        module == 'numpy' and s not in _SAFE_NUMPY and
                        not isinstance(val, type(mod.sin))):
                    log.append("Did not import '%s' from module '%s': not allowed "
                               "in an untrusted document" % (s, module))
                else:
                    ctx[s] = val
    except Exception:
        if symbols:
            log.append("Failed to import '%s' from module '%s'" % (
                ', '.join(symbols), module))
        else:
            log.append("Failed to import module '%s'" % module)

def _add_definition(ctx, name, val, trusted, log):
    """Veusz Evaluate._updateDefinition()"""
    if _identifier_re.match(name):
        target, defn, args = name, val, []
    else:
        m = _function_re.match(name)
        if not m:
            log.append("Invalid function or constant specification '%s'" % name)
            return
        target, argtext = m.group(1), m.group(2)
        defn = 'lambda %s: %s' % (argtext, val)
        args = _identifier_split_re.findall(argtext)
    try:
        if trusted:
            code = compile(defn, '<definition>', 'eval')
        else:
            if args or defn != val:
                # the lambda is ours: check its body
                _compile(val, False, _allowed_names(ctx) | set(args))
            else:
                _compile(val, False, _allowed_names(ctx))
            code = compile(defn, '<definition>', 'eval')
        ctx[target] = eval(code, ctx)
    except UnsafeExpression as e:
        log.append("Unsafe definition '%s': %s" % (target, e))
    except Exception as e:
        log.append("Error evaluating '%s': '%s'" % (target, e))

_contexts = {}

def _context(trusted, imports, definitions):
    key = (trusted, imports, definitions)
    entry = _contexts.get(key)
    if entry is None:
        if len(_contexts) > 32:
            _contexts.clear()
        log = []
        ctx = _base_context(trusted)
        for module, val in imports:
            _add_import(ctx, module, val, trusted, log)
        for name, val in definitions:
            _add_definition(ctx, name, val, trusted, log)
        entry = _contexts[key] = (ctx, log)
    return entry

def evaluate1d(expr, part, names, imports, definitions, trusted, parametric):
    """Veusz DatasetExpression._evaluatePart(). Returns (log, scalar,
    values as float64 bytes, error or None)."""
    import numpy as N
    ctx, log = _context(bool(trusted), tuple(map(tuple, imports)),
                        tuple(map(tuple, definitions)))
    log = list(log)
    try:
        newexpr = _substitute(frozenset(names), expr, part)
        allowed = _allowed_names(ctx) | {'_DS_'}
        if parametric is not None:
            allowed.add('t')
        code = _compile(newexpr, trusted, allowed)
        env = dict(ctx)
        env['_DS_'] = _dataset
        if parametric is not None:
            p = parametric
            if p[2] >= 2:
                deltat = (p[1]-p[0]) / (p[2]-1)
                env['t'] = N.arange(p[2])*deltat + p[0]
            else:
                env['t'] = N.array([p[0]])
        out = N.array(eval(code, env), N.float64)
        if out.ndim > 1:
            raise RuntimeError('Number of dimensions is not 1')
        return (log, out.ndim == 0, N.ascontiguousarray(out.ravel()).tobytes(), None)
    except UnsafeExpression as e:
        return (log, False, b'', 'unsafe expression: %s' % e)
    except Exception as e:
        return (log, False, b'', str(e))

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
