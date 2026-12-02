// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/setting.h"

#include "core/document.h"
#include "core/error.h"
#include "core/pyrepr.h"
#include "core/widget.h"

#include <QRegularExpression>

#include <cmath>

namespace feusz {

// --------------------------------------------------------------------------
// SettingNode

Widget* SettingNode::widget() const { return m_owner; }

QString SettingNode::relativePath() const {
    QStringList parts{name()};
    for (const SettingsGroup* g = m_parent; g && g->parentGroup(); g = g->parentGroup())
        parts.prepend(g->name());
    return parts.join(QLatin1Char('/'));
}

QString SettingNode::path() const {
    const QString wpath = m_owner ? m_owner->path() : QStringLiteral("/");
    return wpath == QLatin1String("/") ? wpath + relativePath()
                                       : wpath + QLatin1Char('/') + relativePath();
}

// --------------------------------------------------------------------------
// Value validation (Veusz Setting.normalize)

namespace {

// Veusz distre_expr / dispre_expr (setting.py), PCRE extended syntax.
const char* const kDistanceExpr = R"(^
 [ ]*
 (\.?[0-9]+|[0-9]+\.[0-9]*)
 [ ]*
 (cm|pt|mm|inch|in|"|%||
  (?P<slash>/) )
 (?(slash)[ ]*
  (\.?[0-9]+|[0-9]+\.[0-9]*))
 [ ]*
$)";

const char* const kDisplacementExpr = R"(^
 [ ]*
 ([+-]?(?:\.?[0-9]+|[0-9]+\.[0-9]*))
 [ ]*
 (cm|pt|mm|inch|in|"|%||
  (?P<slash>/) )
 (?(slash)[ ]*
  (\.?[0-9]+|[0-9]+\.[0-9]*))
 [ ]*
$)";

const QRegularExpression& distanceRe() {
    static const QRegularExpression re(QString::fromLatin1(kDistanceExpr),
                                       QRegularExpression::ExtendedPatternSyntaxOption);
    return re;
}

const QRegularExpression& displacementRe() {
    static const QRegularExpression re(QString::fromLatin1(kDisplacementExpr),
                                       QRegularExpression::ExtendedPatternSyntaxOption);
    return re;
}

bool isPyInt(const QVariant& v) {
    switch (v.metaType().id()) {
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
    case QMetaType::Long:
    case QMetaType::ULong:
        return true;
    default:
        return false;
    }
}

bool isPyBool(const QVariant& v) { return v.metaType().id() == QMetaType::Bool; }

bool isPyFloat(const QVariant& v) {
    return v.metaType().id() == QMetaType::Double || v.metaType().id() == QMetaType::Float;
}

bool isPyStr(const QVariant& v) { return v.metaType().id() == QMetaType::QString; }

[[noreturn]] void invalid(const SettingSpec& spec, const QVariant& v, const QString& why = {}) {
    QString msg = QStringLiteral("Invalid value %1 for setting '%2' (%3)")
                      .arg(pyRepr(v), spec.name, spec.cls);
    if (!why.isEmpty())
        msg += QStringLiteral(": ") + why;
    throw Error(msg);
}

double finiteFloat(const SettingSpec& spec, const QVariant& v) {
    // Python: bool is an int, so it is accepted where numbers are
    if (!(isPyInt(v) || isPyFloat(v) || isPyBool(v)))
        invalid(spec, v);
    const double f = v.toDouble();
    if (!std::isfinite(f))
        invalid(spec, v, QStringLiteral("Finite values only allowed"));
    const double lo = spec.minval.isValid() ? spec.minval.toDouble() : -1e200;
    const double hi = spec.maxval.isValid() ? spec.maxval.toDouble() : 1e200;
    if (f < lo || f > hi)
        invalid(spec, v, QStringLiteral("Out of range allowed"));
    return f;
}

QVariant stringTuple(const SettingSpec& spec, const QVariant& v) {
    if (isPyStr(v))
        return QVariant::fromValue(PyTuple{{v}});
    QVariantList items;
    if (!pySequence(v, &items))
        invalid(spec, v);
    for (const QVariant& i : items)
        if (!isPyStr(i))
            invalid(spec, v);
    return QVariant::fromValue(PyTuple{items});
}

bool isChoiceClass(const QString& cls) {
    static const QStringList choiceClasses = {
        QStringLiteral("Choice"),        QStringLiteral("LineStyle"),
        QStringLiteral("FillStyle"),     QStringLiteral("Marker"),
        QStringLiteral("Arrow"),         QStringLiteral("ErrorStyle"),
        QStringLiteral("AlignHorz"),     QStringLiteral("AlignVert"),
        QStringLiteral("AlignHorzWManual"), QStringLiteral("AlignVertWManual"),
        QStringLiteral("ChoiceSwitch"),  QStringLiteral("FillStyleExtended"),
        QStringLiteral("RotateInterval")};
    return choiceClasses.contains(cls);
}

bool isStrClass(const QString& cls) {
    static const QStringList strClasses = {
        QStringLiteral("Str"),        QStringLiteral("Notes"),
        QStringLiteral("Filename"),   QStringLiteral("ImageFilename"),
        QStringLiteral("SVGFilename"), QStringLiteral("FontFamily"),
        QStringLiteral("FontStyle"),  QStringLiteral("Colormap"),
        QStringLiteral("Axis"),       QStringLiteral("WidgetChoice"),
        QStringLiteral("WidgetPath"), QStringLiteral("Dataset"),
        QStringLiteral("DatasetOrStr")};
    return strClasses.contains(cls);
}

} // namespace

QVariant Setting::normalize(const QVariant& v) const {
    const SettingSpec& sp = *m_spec;
    const QString& cls = sp.cls;

    if (cls == QLatin1String("Bool") || cls == QLatin1String("BoolSwitch")) {
        if (isPyBool(v) || isPyInt(v))
            return v.toBool();
        invalid(sp, v);
    }
    if (cls == QLatin1String("Int")) {
        if (!(isPyInt(v) || isPyBool(v)))
            invalid(sp, v);
        const qlonglong i = v.toLongLong();
        const qlonglong lo = sp.minval.isValid() ? sp.minval.toLongLong() : -1000000;
        const qlonglong hi = sp.maxval.isValid() ? sp.maxval.toLongLong() : 1000000;
        if (i < lo || i > hi)
            invalid(sp, v, QStringLiteral("Out of range allowed"));
        return i;
    }
    if (cls == QLatin1String("Float") || cls == QLatin1String("FloatSlider"))
        return finiteFloat(sp, v);
    if (cls == QLatin1String("FloatOrAuto") || cls == QLatin1String("AxisBound")) {
        if (isPyStr(v) && v.toString().trimmed().toLower() == QLatin1String("auto"))
            return QStringLiteral("Auto");
        return finiteFloat(sp, v);
    }
    if (cls == QLatin1String("Distance") || cls == QLatin1String("DistancePt") ||
        cls == QLatin1String("DistancePhysical")) {
        if (isPyStr(v) && distanceRe().match(v.toString()).hasMatch())
            return v.toString();
        invalid(sp, v);
    }
    if (cls == QLatin1String("DistanceOrAuto")) {
        if (isPyStr(v) && (v.toString() == QLatin1String("Auto") ||
                           distanceRe().match(v.toString()).hasMatch()))
            return v.toString();
        invalid(sp, v);
    }
    if (cls == QLatin1String("Displacement") || cls == QLatin1String("DisplacementPt")) {
        if (isPyStr(v) && displacementRe().match(v.toString()).hasMatch())
            return v.toString();
        invalid(sp, v);
    }
    if (isChoiceClass(cls)) {
        if (sp.choices.contains(v))
            return v;
        invalid(sp, v, QStringLiteral("not one of the allowed choices"));
    }
    if (isStrClass(cls)) {
        if (isPyStr(v))
            return v;
        invalid(sp, v);
    }
    if (cls == QLatin1String("Datasets") || cls == QLatin1String("Strings"))
        return stringTuple(sp, v);
    if (cls == QLatin1String("FloatList")) {
        QVariantList items;
        if (!pySequence(v, &items))
            invalid(sp, v);
        QVariantList out;
        for (const QVariant& i : items) {
            if (!(isPyInt(i) || isPyFloat(i)))
                invalid(sp, v);
            out << i.toDouble();
        }
        return out;
    }
    if (cls == QLatin1String("FloatDict")) {
        if (v.metaType().id() != QMetaType::QVariantMap)
            invalid(sp, v);
        const QVariantMap m = v.toMap();
        for (const QVariant& i : m)
            if (!(isPyInt(i) || isPyFloat(i)))
                invalid(sp, v);
        return m;
    }
    if (cls == QLatin1String("DatasetExtended")) {
        if (isPyStr(v))
            return v;
        QVariantList items;
        if (!pySequence(v, &items))
            invalid(sp, v);
        for (const QVariant& i : items)
            if (!(isPyInt(i) || isPyFloat(i)))
                invalid(sp, v);
        return v;
    }
    // ChoiceOrMore, Color, FloatChoice and remaining classes accept any
    // value in Veusz (validated at drawing time).
    return v;
}

// --------------------------------------------------------------------------
// UI text conversion

namespace {

QStringList splitList(const QString& text) {
    static const QRegularExpression sep(QStringLiteral("[\\t\\n, ]+"));
    return text.trimmed().split(sep, Qt::SkipEmptyParts);
}

double parseFloat(const SettingSpec& sp, const QString& text) {
    bool ok = false;
    const double f = text.trimmed().toDouble(&ok);
    if (!ok)
        throw Error(QStringLiteral("'%1' is not a number (setting '%2')").arg(text, sp.name));
    return f;
}

QString joinFloats(const QVariantList& items) {
    QStringList parts;
    for (const QVariant& i : items)
        parts << uiFloatToString(i.toDouble());
    return parts.join(QStringLiteral(", "));
}

} // namespace

QString Setting::toUIText() const {
    const QVariant v = value();
    const QString& cls = m_spec->cls;
    if (v.metaType().id() == QMetaType::Bool)
        return v.toBool() ? QStringLiteral("True") : QStringLiteral("False");
    if (v.metaType().id() == QMetaType::Double)
        return uiFloatToString(v.toDouble());
    if (v.metaType().id() == QMetaType::QString)
        return v.toString();
    QVariantList items;
    if (pySequence(v, &items)) {
        if (cls == QLatin1String("FloatList") || cls == QLatin1String("DatasetExtended"))
            return joinFloats(items);
        QStringList parts;
        for (const QVariant& i : items)
            parts << i.toString();
        return parts.join(QStringLiteral(", "));
    }
    if (!v.isValid())
        return {};
    if (v.metaType().id() == QMetaType::QVariantMap)
        return pyRepr(v);
    return v.toString();
}

QVariant Setting::fromUIText(const QString& text) const {
    const SettingSpec& sp = *m_spec;
    const QString& cls = sp.cls;
    if (cls == QLatin1String("Bool") || cls == QLatin1String("BoolSwitch")) {
        const QString t = text.trimmed().toLower();
        if (t == QLatin1String("true") || t == QLatin1String("1") || t == QLatin1String("t") ||
            t == QLatin1String("y") || t == QLatin1String("yes"))
            return true;
        if (t == QLatin1String("false") || t == QLatin1String("0") || t == QLatin1String("f") ||
            t == QLatin1String("n") || t == QLatin1String("no"))
            return false;
        throw Error(QStringLiteral("'%1' is not a boolean (setting '%2')").arg(text, sp.name));
    }
    if (cls == QLatin1String("Int")) {
        bool ok = false;
        const qlonglong i = text.trimmed().toLongLong(&ok);
        if (!ok)
            throw Error(QStringLiteral("'%1' is not an integer (setting '%2')").arg(text, sp.name));
        return normalize(i);
    }
    if (cls == QLatin1String("Float") || cls == QLatin1String("FloatSlider"))
        return normalize(parseFloat(sp, text));
    if (cls == QLatin1String("FloatOrAuto") || cls == QLatin1String("AxisBound")) {
        if (text.trimmed().toLower() == QLatin1String("auto"))
            return QStringLiteral("Auto");
        return normalize(parseFloat(sp, text));
    }
    if (cls == QLatin1String("FloatList")) {
        QVariantList out;
        for (const QString& p : splitList(text))
            out << parseFloat(sp, p);
        return normalize(out);
    }
    if (cls == QLatin1String("Datasets") || cls == QLatin1String("Strings")) {
        QVariantList out;
        for (const QString& p : text.split(QLatin1Char(','), Qt::SkipEmptyParts))
            out << p.trimmed();
        return normalize(QVariant::fromValue(PyTuple{out}));
    }
    if (cls == QLatin1String("DatasetExtended")) {
        // a list of numbers, otherwise a dataset name or expression
        const QStringList parts = splitList(text);
        QVariantList nums;
        bool allNumbers = !parts.isEmpty();
        for (const QString& p : parts) {
            bool ok = false;
            const double f = p.toDouble(&ok);
            if (!ok) {
                allNumbers = false;
                break;
            }
            nums << f;
        }
        if (allNumbers && parts.size() > 1)
            return normalize(QVariant::fromValue(PyTuple{nums}));
        return normalize(text.trimmed());
    }
    if (cls == QLatin1String("FloatDict"))
        throw Error(QStringLiteral("Setting '%1' cannot be edited as text yet").arg(sp.name));
    return normalize(text);
}

// --------------------------------------------------------------------------
// Setting

Setting::Setting(const SettingSpec* spec, SettingsGroup* parent, Widget* owner)
    : SettingNode(parent, owner), m_spec(spec) {}

void Setting::setValue(const QVariant& v) {
    SettingState s;
    s.value = normalize(v);
    m_state = std::move(s);
}

void Setting::setReference(const QString& path) {
    if (path.isEmpty())
        throw Error(QStringLiteral("Empty reference for setting '%1'").arg(name()));
    SettingState s;
    s.reference = path;
    m_state = std::move(s);
}

void Setting::resetToDefault() { m_state = {}; }

QString Setting::stylesheetPath() const {
    if (m_spec->hidden || !widget())
        return {};
    return QStringLiteral("/StyleSheet/%1/%2").arg(widget()->typeName(), relativePath());
}

QVariant Setting::value() const { return resolve(0); }

namespace {

// Resolve a Veusz Reference relative to the group containing `from`
// (veusz/setting/reference.py): absolute paths start at the root widget,
// ".." moves up through groups and widgets.
const Setting* resolveReference(const Setting* from, const QString& ref) {
    const Widget* w = from->widget();
    if (!w)
        return nullptr;
    const Document* doc = w->document();
    if (ref.startsWith(QLatin1Char('/')))
        return doc->findSetting(ref);
    // relative: walk from the setting's parent group
    const SettingsGroup* group = from->parentGroup();
    const Widget* widget = nullptr;
    QStringList parts = ref.split(QLatin1Char('/'));
    const QString last = parts.takeLast();
    for (const QString& p : parts) {
        if (p.isEmpty() || p == QLatin1String("."))
            continue;
        if (p == QLatin1String("..")) {
            if (group && group->parentGroup()) {
                group = group->parentGroup();
            } else if (group) {
                widget = group->widget()->parent();
                group = nullptr;
            } else if (widget) {
                widget = widget->parent();
            }
            if (!group && !widget)
                return nullptr;
            continue;
        }
        if (group) {
            group = group->group(p);
        } else if (widget) {
            if (SettingsGroup* g = widget->settings().group(p)) {
                group = g;
                widget = nullptr;
            } else {
                widget = widget->child(p);
            }
        }
        if (!group && !widget)
            return nullptr;
    }
    if (group)
        return group->setting(last);
    if (widget)
        return widget->settings().setting(last);
    return nullptr;
}

constexpr int kMaxReferenceDepth = 32;

} // namespace

QVariant Setting::resolve(int depth) const {
    if (depth > kMaxReferenceDepth)
        throw Error(QStringLiteral("Reference loop at setting %1").arg(path()));

    if (m_state.value)
        return *m_state.value;
    if (m_state.reference) {
        const Setting* target = resolveReference(this, *m_state.reference);
        if (!target)
            throw Error(QStringLiteral("Cannot resolve reference '%1' of setting %2")
                            .arg(*m_state.reference, path()));
        return target->resolve(depth + 1);
    }
    // Default: linked to the stylesheet entry for this widget type, if any.
    const QString sspath = stylesheetPath();
    if (!sspath.isEmpty() && widget() && widget()->document()) {
        const Setting* ss = widget()->document()->findSetting(sspath);
        if (ss && ss != this)
            return ss->resolve(depth + 1);
    }
    if (!m_spec->defaultRef.isEmpty()) {
        const Setting* target = resolveReference(this, m_spec->defaultRef);
        if (target && target != this)
            return target->resolve(depth + 1);
    }
    return m_spec->defaultValue;
}

// --------------------------------------------------------------------------
// SettingsGroup

SettingsGroup::SettingsGroup(const SpecNode* spec, SettingsGroup* parent, Widget* owner)
    : SettingNode(parent, owner), m_spec(spec) {
    m_children.reserve(spec->children.size());
    for (const SpecNode& c : spec->children) {
        if (c.isGroup)
            m_children.push_back(std::make_unique<SettingsGroup>(&c, this, owner));
        else
            m_children.push_back(std::make_unique<Setting>(&c.setting, this, owner));
    }
}

SettingNode* SettingsGroup::child(const QString& name) const {
    for (const auto& c : m_children)
        if (c->name() == name)
            return c.get();
    return nullptr;
}

Setting* SettingsGroup::setting(const QString& name) const {
    SettingNode* n = child(name);
    return (n && !n->isGroup()) ? static_cast<Setting*>(n) : nullptr;
}

SettingsGroup* SettingsGroup::group(const QString& name) const {
    SettingNode* n = child(name);
    return (n && n->isGroup()) ? static_cast<SettingsGroup*>(n) : nullptr;
}

Setting* SettingsGroup::findSetting(const QString& relpath) const {
    const QStringList parts = relpath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return nullptr;
    const SettingsGroup* g = this;
    for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
        g = g->group(parts[i]);
        if (!g)
            return nullptr;
    }
    return g->setting(parts.back());
}

} // namespace feusz
