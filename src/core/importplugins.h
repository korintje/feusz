// SPDX-License-Identifier: GPL-3.0-or-later
// Veusz' bundled import plugins (veusz/plugins/importplugin.py), read
// natively: QDP, Numpy NPY and NPZ, binary and Gnuplot 2D files.
#pragma once

#include "core/dataset.h"

#include <QString>
#include <QVariantMap>

#include <map>
#include <memory>

namespace feusz {

// Whether Feusz reads files like Veusz' import plugin `name` (its
// ImportPlugin.name, as ImportFilePlugin() gives it).
bool hasImportPlugin(const QString& name);

// Veusz ImportPlugin.doImport() of plugin `name` for `filename` (found
// already), with the plugin's `fields` (missing ones take their defaults).
// Returns the datasets by name. Throws feusz::Error if the file cannot be
// read or is not valid.
using ImportedDatasets = std::map<QString, std::shared_ptr<const Dataset>>;
ImportedDatasets importWithPlugin(const QString& name, const QString& filename,
                                  const QString& encoding, const QVariantMap& fields);

} // namespace feusz
