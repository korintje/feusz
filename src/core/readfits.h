// SPDX-License-Identifier: GPL-3.0-or-later
// FITS files (Veusz dataimport/defn_fits.py, which reads them with
// astropy): images and table columns as datasets. Feusz reads the files
// itself (FITS standard 4.0: primary and IMAGE HDUs, BINTABLE and ASCII
// TABLE extensions).
#pragma once

#include "core/importplugins.h"

#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

#include <vector>

namespace feusz {

// The parameters of Veusz ImportFileFITS(), as given (Python values).
struct FitsImportParams {
    QStringList items; // "/", "/hduname" or "/hduname/column"
    QVariantMap namemap, slices, twodranges, wcsmodes;
    QStringList twodAsOned;
};

// Veusz OperationDataImportFITS.doImport() for `filename` (found already):
// the datasets by name (before prefix, suffix and renames). Throws
// feusz::Error if the file cannot be read or an item is not in it.
ImportedDatasets importFits(const QString& filename, const FitsImportParams& params);

// Veusz getFITSHduNames(): the names of the HDUs of a FITS file, as items
// use them. Throws feusz::Error if the file cannot be read.
QStringList fitsHduNames(const QString& filename);

// astropy HDUList[hdu]: the index of the HDU given by number or by name
// (EXTNAME, or PRIMARY, ignoring case); -1 if there is none
qsizetype fitsHduIndex(const QString& filename, const QVariant& hdu);

} // namespace feusz
