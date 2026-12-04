// SPDX-License-Identifier: GPL-3.0-or-later
// Icons for the values of style settings, as Veusz setting/controls.py
// draws them for its drop-down lists (LineStyle, Marker, Arrow, FillStyle,
// FillStyleExtended).
#pragma once

#include <QIcon>
#include <QSize>
#include <QString>

namespace feusz {
class Document;
}

namespace feusz::app {

// The icon for `value` of a setting of Veusz class `cls`; null if the
// class has none (or the value is unknown).
QIcon settingIcon(const Document& doc, const QString& cls, const QString& value);

// The size of those icons (Veusz LineStyle.size: wide for lines)
QSize settingIconSize(const QString& cls);

} // namespace feusz::app
