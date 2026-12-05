// SPDX-License-Identifier: GPL-3.0-or-later
// Changing a number setting by an amount (owner decision D13: the "Δ"
// field beside a number in the property editor). Feusz-only; Veusz has
// no such field.
//
// The change is "+x" or "x" (added), "-x" (taken away), "*x" or "/x"
// (scaled). It acts on the text the setting shows:
// - numbers (Int rounded to a whole number);
// - lists of numbers, such as shapes' positions and sizes, each changed;
// - distances: added or taken away in any unit of the same kind as the
//   value (physical: cm, mm, pt, in; or relative: %, fractions), the
//   result in the value's unit; scaling keeps the unit.
// The stored value is changed arithmetically: on a log axis "+1" adds 1
// to the axis value, and a rotation is changed about the shape's own
// centre (its angle setting).
#pragma once

#include <QString>

namespace feusz::app {

// Whether settings of class `cls` (Veusz setting class name) take a change
bool canApplyDelta(const QString& cls);

// The text of `value` (a setting of class `cls`) changed by `delta`.
// Throws feusz::Error saying why it cannot be changed.
QString applyDelta(const QString& cls, const QString& value, const QString& delta);

} // namespace feusz::app
