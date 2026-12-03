// SPDX-License-Identifier: GPL-3.0-or-later
// HDF5 files (Veusz dataimport/defn_hdf5.py, which reads them with h5py):
// datasets and the columns of compound datasets as Veusz datasets. Feusz
// reads them with the HDF5 C library, when it is built with it
// (FEUSZ_WITH_HDF5).
#pragma once

#include "core/arrayimport.h"
#include "core/importplugins.h"

#include <QString>
#include <QStringList>

namespace feusz {

// The parameters of Veusz ImportFileHDF5() (Python values, as given).
struct Hdf5ImportParams {
    QStringList items; // groups, datasets or "dataset/column"
    ArrayImportParams array; // with dateTimes set
};

// Was Feusz built with the HDF5 library?
bool hdf5Supported();

// Veusz OperationDataImportHDF5.doImport() for `filename` (found already):
// the datasets by name (before prefix, suffix and renames). Throws
// feusz::Error if the file cannot be read, an item is not in it, or Feusz
// was built without HDF5.
ImportedDatasets importHdf5(const QString& filename, const Hdf5ImportParams& params);

} // namespace feusz
