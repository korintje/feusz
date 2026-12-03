// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/readfits.h"

#include "core/error.h"
#include "core/linkedfile.h"
#include "core/pyrepr.h"
#include "core/vszreader.h"

#include <QFile>
#include <QHash>
#include <QLocale>
#include <QRegularExpression>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <numeric>
#include <optional>

namespace feusz {

namespace {

constexpr qsizetype kBlock = 2880;
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// --------------------------------------------------------------------------
// Reading the file

struct Card {
    QString keyword;
    QVariant value; // QString, bool, qlonglong, double or None
};

struct Hdu {
    std::vector<Card> cards;
    bool primary = false;
    QString xtension; // for extensions: IMAGE, BINTABLE, TABLE, ...
    std::vector<qsizetype> naxis;
    qsizetype dataStart = 0, dataSize = 0;

    std::optional<QVariant> get(const QString& key) const {
        for (const Card& c : cards)
            if (c.keyword == key)
                return c.value;
        return std::nullopt;
    }
    double number(const QString& key, double def) const {
        const auto v = get(key);
        bool ok = false;
        const double d = v ? v->toDouble(&ok) : 0;
        return ok ? d : def;
    }
    qsizetype integer(const QString& key, qsizetype def) const {
        const auto v = get(key);
        if (!v || v->metaType().id() != QMetaType::LongLong)
            return def;
        return qsizetype(v->toLongLong());
    }
    bool isImage() const { return primary || xtension == QLatin1String("IMAGE"); }
    bool isTable() const {
        return xtension == QLatin1String("BINTABLE") || xtension == QLatin1String("TABLE");
    }
    // astropy HDU.name
    QString name() const {
        if (const auto n = get(QStringLiteral("EXTNAME")); n && n->isValid())
            return n->toString().trimmed();
        return primary ? QStringLiteral("PRIMARY") : QString();
    }
};

// the value of a header card (FITS standard 4.0 section 4.2)
QVariant cardValue(const QString& field) {
    const QString f = field.trimmed();
    if (f.startsWith(QLatin1Char('\''))) {
        QString s;
        for (qsizetype i = 1; i < f.size(); ++i) {
            if (f[i] == QLatin1Char('\'')) {
                if (i + 1 < f.size() && f[i + 1] == QLatin1Char('\'')) {
                    s += QLatin1Char('\'');
                    ++i;
                    continue;
                }
                break;
            }
            s += f[i];
        }
        // trailing spaces are not significant
        while (s.endsWith(QLatin1Char(' ')))
            s.chop(1);
        return s;
    }
    QString v = f.section(QLatin1Char('/'), 0, 0).trimmed();
    if (v == QLatin1String("T"))
        return true;
    if (v == QLatin1String("F"))
        return false;
    bool ok = false;
    const qlonglong i = v.toLongLong(&ok);
    if (ok)
        return i;
    v.replace(QLatin1Char('D'), QLatin1Char('E')).replace(QLatin1Char('d'), QLatin1Char('e'));
    const double d = QLocale::c().toDouble(v, &ok);
    if (ok)
        return d;
    return {};
}

std::vector<Hdu> readHdus(const QByteArray& file) {
    std::vector<Hdu> out;
    qsizetype pos = 0;
    while (pos + kBlock <= file.size()) {
        Hdu h;
        h.primary = out.empty();
        bool end = false;
        while (!end) {
            if (pos + kBlock > file.size())
                throw Error(QStringLiteral("Not a FITS file: a header has no END"));
            for (qsizetype c = 0; c < 36 && !end; ++c) {
                const QString card = QString::fromLatin1(file.mid(pos + c * 80, 80));
                const QString key = card.left(8).trimmed();
                if (key == QLatin1String("END")) {
                    end = true;
                } else if (!key.isEmpty() && card.mid(8, 2) == QLatin1String("= ")) {
                    h.cards.push_back({key, cardValue(card.mid(10))});
                } else if (!key.isEmpty()) {
                    // commentary keywords (COMMENT, HISTORY, ...)
                    h.cards.push_back({key, card.mid(8).trimmed()});
                }
            }
            pos += kBlock;
        }
        if (out.empty() && h.get(QStringLiteral("SIMPLE")) != std::optional<QVariant>(true))
            throw Error(QStringLiteral("Not a FITS file"));
        if (!h.primary)
            h.xtension = h.get(QStringLiteral("XTENSION")).value_or(QVariant()).toString();
        const qsizetype n = h.integer(QStringLiteral("NAXIS"), 0);
        for (qsizetype i = 1; i <= n; ++i)
            h.naxis.push_back(h.integer(QStringLiteral("NAXIS%1").arg(i), 0));
        const qsizetype bitpix = std::abs(h.integer(QStringLiteral("BITPIX"), 8));
        qsizetype elements = n > 0 ? 1 : 0;
        for (qsizetype a : h.naxis)
            elements *= a;
        const qsizetype pcount = h.primary ? 0 : h.integer(QStringLiteral("PCOUNT"), 0);
        const qsizetype gcount = h.primary ? 1 : h.integer(QStringLiteral("GCOUNT"), 1);
        h.dataStart = pos;
        h.dataSize = bitpix / 8 * gcount * (pcount + elements);
        if (h.dataStart + h.dataSize > file.size())
            throw Error(QStringLiteral("The FITS file is shorter than its data"));
        pos += (h.dataSize + kBlock - 1) / kBlock * kBlock;
        out.push_back(std::move(h));
    }
    if (out.empty())
        throw Error(QStringLiteral("Not a FITS file"));
    return out;
}

// Veusz getFITSHduNames()
QStringList hduNames(const std::vector<Hdu>& hdus) {
    QStringList names;
    for (size_t i = 0; i < hdus.size(); ++i) {
        QString name = hdus[i].name();
        if (name.isEmpty()) {
            name = QStringLiteral("hdu%1").arg(i);
            while (names.contains(name))
                name += QLatin1Char('~');
        } else {
            name = name.toLower();
            if (const auto ver = hdus[i].get(QStringLiteral("EXTVER")))
                name += QString::number(ver->toLongLong());
            if (names.contains(name)) {
                int k = 2;
                while (names.contains(name + QString::number(k)))
                    ++k;
                name += QString::number(k);
            }
        }
        names << name;
    }
    return names;
}

QByteArray readFile(const QString& filename) {
    QFile f(filename);
    if (!f.open(QIODevice::ReadOnly))
        throw Error(QStringLiteral("Cannot open '%1': %2").arg(filename, f.errorString()));
    return f.readAll();
}

// --------------------------------------------------------------------------
// Arrays

// a numeric or text array, in C order (as numpy gives it)
struct Array {
    std::vector<qsizetype> shape;
    Column values;
    std::optional<QStringList> texts;
    size_t ndim() const { return shape.size(); }
};

// a big-endian number of FITS type `code` (BITPIX or TFORM letter)
double bigEndianValue(const char* p, char code) {
    switch (code) {
    case 'B': return quint8(*p);
    case 'L': return *p == 'T' ? 1 : 0;
    case 'I': return qFromBigEndian<qint16>(p);
    case 'J': return qFromBigEndian<qint32>(p);
    case 'K': return double(qFromBigEndian<qint64>(p));
    case 'E': {
        const quint32 u = qFromBigEndian<quint32>(p);
        float f;
        std::memcpy(&f, &u, 4);
        return f;
    }
    case 'D': {
        const quint64 u = qFromBigEndian<quint64>(p);
        double d;
        std::memcpy(&d, &u, 8);
        return d;
    }
    default: return kNaN;
    }
}

// astropy ImageHDU.data: the image with BSCALE and BZERO applied, axes
// reversed; nullopt if there is none
std::optional<Array> imageData(const QByteArray& file, const Hdu& h) {
    if (h.naxis.empty())
        return std::nullopt;
    const qsizetype bitpix = h.integer(QStringLiteral("BITPIX"), 8);
    const char code = bitpix == 8 ? 'B' : bitpix == 16 ? 'I' : bitpix == 32 ? 'J'
                    : bitpix == 64 ? 'K' : bitpix == -32 ? 'E' : bitpix == -64 ? 'D' : 0;
    if (!code)
        throw Error(QStringLiteral("Invalid BITPIX %1").arg(bitpix));
    Array a;
    a.shape.assign(h.naxis.rbegin(), h.naxis.rend());
    const qsizetype n = std::accumulate(a.shape.begin(), a.shape.end(), qsizetype(1),
                                        std::multiplies<qsizetype>());
    const double scale = h.number(QStringLiteral("BSCALE"), 1);
    const double zero = h.number(QStringLiteral("BZERO"), 0);
    const qsizetype size = std::abs(bitpix) / 8;
    a.values.resize(size_t(n));
    for (qsizetype i = 0; i < n; ++i)
        a.values[size_t(i)] =
            bigEndianValue(file.constData() + h.dataStart + i * size, code) * scale + zero;
    return a;
}

struct TableColumn {
    QString name; // as in the file
    Array data;
    bool valid = true; // a type Veusz can import
};

// astropy table columns (FITS standard 4.0 section 7.2 and 7.3)
std::vector<TableColumn> tableColumns(const QByteArray& file, const Hdu& h) {
    std::vector<TableColumn> out;
    if (h.naxis.size() != 2)
        return out;
    const qsizetype rowBytes = h.naxis[0], rows = h.naxis[1];
    const qsizetype fields = h.integer(QStringLiteral("TFIELDS"), 0);
    const bool ascii = h.xtension == QLatin1String("TABLE");
    const char* base = file.constData() + h.dataStart;
    qsizetype offset = 0; // binary tables: of the column in a row
    static const QRegularExpression binForm(QStringLiteral("^\\s*(\\d*)([A-Za-z])"));
    static const QRegularExpression asciiForm(QStringLiteral("^\\s*([AIFED])(\\d+)"));
    for (qsizetype f = 1; f <= fields; ++f) {
        TableColumn col;
        col.name = h.get(QStringLiteral("TTYPE%1").arg(f)).value_or(QVariant()).toString();
        const QString form =
            h.get(QStringLiteral("TFORM%1").arg(f)).value_or(QVariant()).toString();
        const double scale = h.number(QStringLiteral("TSCAL%1").arg(f), 1);
        const double zero = h.number(QStringLiteral("TZERO%1").arg(f), 0);
        if (ascii) {
            const auto m = asciiForm.match(form);
            const qsizetype start = h.integer(QStringLiteral("TBCOL%1").arg(f), 1) - 1;
            if (!m.hasMatch() || start < 0) {
                col.valid = false;
                out.push_back(std::move(col));
                continue;
            }
            const QChar code = m.captured(1)[0];
            const qsizetype width = m.captured(2).toLongLong();
            col.data.shape = {rows};
            QStringList texts;
            for (qsizetype r = 0; r < rows; ++r) {
                if (start + width > rowBytes)
                    break;
                const QString cell =
                    QString::fromLatin1(base + r * rowBytes + start, width).trimmed();
                if (code == QLatin1Char('A')) {
                    texts << cell;
                } else {
                    QString c = cell;
                    c.replace(QLatin1Char('D'), QLatin1Char('E'));
                    bool ok = false;
                    const double v = QLocale::c().toDouble(c, &ok);
                    col.data.values.push_back(ok ? v * scale + zero : kNaN);
                }
            }
            if (code == QLatin1Char('A'))
                col.data.texts = texts;
            out.push_back(std::move(col));
            continue;
        }
        const auto m = binForm.match(form);
        if (!m.hasMatch()) {
            col.valid = false;
            out.push_back(std::move(col));
            continue;
        }
        const qsizetype repeat = m.captured(1).isEmpty() ? 1 : m.captured(1).toLongLong();
        const char code = char(m.captured(2).toUpper()[0].toLatin1());
        static const QHash<char, qsizetype> sizes{{'L', 1}, {'B', 1}, {'I', 2}, {'J', 4},
                                                   {'K', 8}, {'A', 1}, {'E', 4}, {'D', 8},
                                                   {'C', 8}, {'M', 16}, {'P', 8}, {'Q', 16}};
        const qsizetype bytes = code == 'X' ? (repeat + 7) / 8 : sizes.value(code, 0) * repeat;
        const qsizetype at = offset;
        offset += bytes;
        if (code == 'A') {
            QStringList texts;
            for (qsizetype r = 0; r < rows; ++r) {
                QByteArray b(base + r * rowBytes + at, repeat);
                if (const qsizetype z = b.indexOf('\0'); z >= 0)
                    b.truncate(z);
                QString s = QString::fromLatin1(b);
                while (s.endsWith(QLatin1Char(' ')))
                    s.chop(1);
                texts << s;
            }
            col.data.shape = {rows};
            col.data.texts = texts;
        } else if (code == 'X') {
            col.data.shape = repeat == 1 ? std::vector<qsizetype>{rows}
                                         : std::vector<qsizetype>{rows, repeat};
            for (qsizetype r = 0; r < rows; ++r)
                for (qsizetype k = 0; k < repeat; ++k) {
                    const uchar byte = uchar(base[r * rowBytes + at + k / 8]);
                    col.data.values.push_back((byte >> (7 - k % 8)) & 1);
                }
        } else if (QByteArrayLiteral("LBIJKED").contains(code)) {
            const qsizetype size = sizes.value(code);
            col.data.shape = repeat == 1 ? std::vector<qsizetype>{rows}
                                         : std::vector<qsizetype>{rows, repeat};
            for (qsizetype r = 0; r < rows; ++r)
                for (qsizetype k = 0; k < repeat; ++k) {
                    const double v = bigEndianValue(base + r * rowBytes + at + k * size, code);
                    col.data.values.push_back(code == 'L' ? v : v * scale + zero);
                }
        } else {
            col.valid = false; // complex numbers, variable-length arrays
        }
        if (offset > rowBytes)
            throw Error(QStringLiteral("The columns of a FITS table do not fit its rows"));
        out.push_back(std::move(col));
    }
    return out;
}

// --------------------------------------------------------------------------
// Slices (Veusz applySlices(): numpy indexing with ints and slices)

struct SliceError {};

// Python slice.indices(): the indices selected in 0..n-1
std::vector<qsizetype> sliceIndices(const QVariantList& s, qsizetype n) {
    auto opt = [&](int i) -> std::optional<qsizetype> {
        if (i >= s.size() || !s[i].isValid())
            return std::nullopt;
        return qsizetype(s[i].toLongLong());
    };
    const qsizetype step = opt(2).value_or(1);
    if (step == 0)
        throw SliceError{};
    const qsizetype lower = step > 0 ? 0 : -1, upper = step > 0 ? n : n - 1;
    auto bound = [&](std::optional<qsizetype> v, qsizetype def) {
        if (!v)
            return def;
        return *v < 0 ? std::max(*v + n, lower) : std::min(*v, upper);
    };
    const qsizetype start = bound(opt(0), step > 0 ? lower : upper);
    const qsizetype stop = bound(opt(1), step > 0 ? upper : lower);
    std::vector<qsizetype> out;
    for (qsizetype i = start; step > 0 ? i < stop : i > stop; i += step)
        out.push_back(i);
    return out;
}

Array applySlices(const Array& a, const QVariant& slices) {
    QVariantList parts;
    if (!pySequence(slices, &parts))
        return a;
    try {
        if (size_t(parts.size()) > a.ndim())
            throw SliceError{}; // too many indices
        std::vector<std::vector<qsizetype>> index(a.ndim());
        std::vector<qsizetype> shape;
        for (size_t d = 0; d < a.ndim(); ++d) {
            QVariantList s;
            if (qsizetype(d) >= parts.size()) {
                index[d].resize(size_t(a.shape[d]));
                std::iota(index[d].begin(), index[d].end(), qsizetype(0));
                shape.push_back(a.shape[d]);
            } else if (pySequence(parts[qsizetype(d)], &s)) {
                index[d] = sliceIndices(s, a.shape[d]);
                shape.push_back(qsizetype(index[d].size()));
            } else {
                qsizetype i = qsizetype(parts[qsizetype(d)].toLongLong());
                if (i < 0)
                    i += a.shape[d];
                if (i < 0 || i >= a.shape[d])
                    throw SliceError{};
                index[d] = {i}; // the dimension goes
            }
        }
        Array out;
        out.shape = shape;
        if (a.texts)
            out.texts = QStringList();
        std::vector<qsizetype> strides(a.ndim(), 1);
        for (size_t d = a.ndim(); d-- > 1;)
            strides[d - 1] = strides[d] * a.shape[d];
        std::function<void(size_t, qsizetype)> gather = [&](size_t d, qsizetype flat) {
            if (d == a.ndim()) {
                if (a.texts)
                    *out.texts << (*a.texts)[flat];
                else
                    out.values.push_back(a.values[size_t(flat)]);
                return;
            }
            for (qsizetype i : index[d])
                gather(d + 1, flat + i * strides[d]);
        };
        gather(0, 0);
        return out;
    } catch (const SliceError&) {
        Array empty;
        empty.shape = {0};
        return empty;
    }
}

// Veusz convertTextToSlice(): "start:stop:step,..." as slices; None for
// none, -1 for an invalid one
std::optional<QVariant> textToSlice(const QString& text, size_t ndim) {
    if (text.trimmed().isEmpty())
        return QVariant();
    const QStringList parts = text.split(QLatin1Char(','));
    if (size_t(parts.size()) != ndim)
        return std::nullopt;
    QVariantList out;
    bool allEmpty = true;
    for (const QString& part : parts) {
        const QStringList bits = part.trimmed().split(QLatin1Char(':'));
        if (bits.size() == 1) {
            bool ok = false;
            const qlonglong i = bits[0].trimmed().toLongLong(&ok);
            if (!ok)
                return std::nullopt;
            out << i;
            allEmpty = false;
        } else if (bits.size() > 3) {
            return std::nullopt;
        } else {
            QVariantList s;
            for (const QString& b : bits) {
                if (b.trimmed().isEmpty()) {
                    s << QVariant();
                    continue;
                }
                bool ok = false;
                const qlonglong i = b.trimmed().toLongLong(&ok);
                if (!ok)
                    return std::nullopt;
                s << i;
                allEmpty = false;
            }
            if (s.size() == 2)
                s << QVariant();
            out << QVariant::fromValue(PyTuple{s});
        }
    }
    if (allEmpty)
        return QVariant();
    return QVariant::fromValue(PyTuple{out});
}

// Python ast.literal_eval(), or the text itself
QVariant literalOrText(const QString& text) {
    try {
        const auto st = parseCommandScript(QStringLiteral("f(%1)\n").arg(text));
        if (st.size() == 1 && st[0].isLiteralCall && st[0].args.size() == 1 &&
            st[0].args[0].keyword.isEmpty())
            return st[0].args[0].value;
    } catch (const Error&) {
    }
    return text;
}

// --------------------------------------------------------------------------
// Veusz OperationDataImportFITS

using Options = QVariantMap;

struct DataRead {
    QString origname;
    Array data;
    Options options;
};

class FitsImport {
public:
    FitsImport(const QByteArray& file, const FitsImportParams& params)
        : m_file(file), m_params(params), m_hdus(readHdus(file)), m_names(hduNames(m_hdus)) {}

    ImportedDatasets run() {
        for (const QString& item : m_params.items) {
            QStringList parts;
            for (const QString& p : item.split(QLatin1Char('/')))
                if (!p.trimmed().isEmpty())
                    parts << p.trimmed();
            if (parts.isEmpty()) {
                for (size_t i = 0; i < m_hdus.size(); ++i)
                    walkHdu(m_hdus[i], QLatin1Char('/') + m_names[qsizetype(i)]);
                continue;
            }
            const qsizetype idx = m_names.indexOf(parts[0]);
            if (idx < 0)
                throw Error(QStringLiteral("Cannot find HDU '%1' in FITS file").arg(parts[0]));
            const Hdu& hdu = m_hdus[size_t(idx)];
            if (parts.size() == 1)
                walkHdu(hdu, QLatin1Char('/') + parts[0]);
            else if (parts.size() == 2)
                readTableColumn(hdu, QStringLiteral("/%1/%2").arg(parts[0], parts[1]));
            else
                throw Error(QStringLiteral("Too many parts in FITS dataset name"));
        }
        collectErrorBarDatasets();
        ImportedDatasets out;
        for (const auto& [name, dr] : m_read) {
            if (dr.data.texts)
                out[name] = std::make_shared<DatasetText>(*dr.data.texts);
            else if (auto ds = numericDataToDataset(name, dr))
                out[name] = std::move(ds);
        }
        return out;
    }

private:
    // Veusz hduVeuszAttrs(): VEUSZ header keywords "[COLUMN:] KEY=VALUE"
    std::pair<Options, std::map<QString, Options>> veuszAttrs(const Hdu& hdu) const {
        static const QRegularExpression re(
            QStringLiteral("^(?:([a-zA-Z0-9_]+)[ ]*:)?[ ]*([a-zA-Z0-9_]+)[ ]*=[ ]*(.*)$"));
        Options attrs;
        std::map<QString, Options> colattrs;
        for (const Card& c : hdu.cards) {
            if (c.keyword.toLower() != QLatin1String("veusz") ||
                c.value.metaType().id() != QMetaType::QString)
                continue;
            const auto m = re.match(c.value.toString());
            if (!m.hasMatch())
                continue;
            const QString col = m.captured(1).toLower(), key = m.captured(2).toLower();
            const QVariant val = literalOrText(m.captured(3).trimmed());
            if (!col.isEmpty())
                colattrs[col][key] = val;
            else
                attrs[key] = val;
        }
        return {attrs, colattrs};
    }

    // Veusz getImageWCS()
    void imageWCS(const Hdu& hdu, const QString& dsname, Options& attr) const {
        if (hdu.naxis.size() != 2)
            return;
        QString mode = QStringLiteral("linear_wcs");
        if (m_params.wcsmodes.contains(dsname))
            mode = m_params.wcsmodes.value(dsname).toString();
        if (attr.contains(QStringLiteral("wcsmode")))
            mode = attr.value(QStringLiteral("wcsmode")).toString();
        std::array<std::optional<double>, 6> wcs;
        const char* const keys[] = {"CRVAL1", "CRPIX1", "CDELT1", "CRVAL2", "CRPIX2", "CDELT2"};
        bool missing = false;
        for (size_t i = 0; i < 6; ++i) {
            const auto v = hdu.get(QString::fromLatin1(keys[i]));
            bool ok = false;
            const double d = v ? v->toDouble(&ok) : 0;
            if (v && ok)
                wcs[i] = d;
            else
                missing = true;
        }
        const double nx = double(hdu.naxis[0]), ny = double(hdu.naxis[1]);
        std::optional<std::pair<double, double>> rx, ry;
        if (mode == QLatin1String("pixel") || (missing && mode.contains(QLatin1String("wcs")))) {
        } else if (mode == QLatin1String("fraction")) {
            rx = ry = std::pair(0.0, 1.0);
        } else if (mode == QLatin1String("pixel_wcs")) {
            rx = std::pair(nx - *wcs[1], 0 - *wcs[1]);
            ry = std::pair(0 - *wcs[4], ny - *wcs[4]);
        } else if (mode == QLatin1String("linear_wcs")) {
            rx = std::pair((0.5 - *wcs[1]) * *wcs[2] + *wcs[0],
                           (nx + 0.5 - *wcs[1]) * *wcs[2] + *wcs[0]);
            ry = std::pair((0.5 - *wcs[4]) * *wcs[5] + *wcs[3],
                           (ny + 0.5 - *wcs[4]) * *wcs[5] + *wcs[3]);
        } else {
            throw Error(QStringLiteral("Invalid WCS mode"));
        }
        if (rx && !attr.contains(QStringLiteral("xrange")))
            attr[QStringLiteral("xrange")] = QVariantList{rx->first, rx->second};
        if (ry && !attr.contains(QStringLiteral("yrange")))
            attr[QStringLiteral("yrange")] = QVariantList{ry->first, ry->second};
    }

    DataRead* find(const QString& name) {
        for (auto& [n, dr] : m_read)
            if (n == name)
                return &dr;
        return nullptr;
    }

    // Veusz convertDataset()
    void convertDataset(Array data, const Options& options, const QString& dsname) {
        QString name;
        if (m_params.namemap.contains(dsname))
            name = m_params.namemap.value(dsname).toString();
        else if (options.contains(QStringLiteral("name")))
            name = options.value(QStringLiteral("name")).toString();
        else
            name = dsname.section(QLatin1Char('/'), -1).trimmed();
        if (find(name))
            name = dsname.trimmed();

        std::optional<QVariant> slice;
        if (options.contains(QStringLiteral("slice"))) {
            const auto s = textToSlice(options.value(QStringLiteral("slice")).toString(),
                                       data.ndim());
            if (s)
                slice = *s;
        }
        if (m_params.slices.contains(dsname))
            slice = m_params.slices.value(dsname);
        if (slice && slice->isValid())
            data = applySlices(data, *slice);

        // Veusz convertDatasetToObject()
        if (data.texts ? data.ndim() != 1 : data.ndim() == 0)
            return; // (ConvertError)
        if (DataRead* existing = find(name))
            *existing = DataRead{dsname, std::move(data), options};
        else
            m_read.emplace_back(name, DataRead{dsname, std::move(data), options});
    }

    void readTableColumn(const Hdu& hdu, const QString& dsname) {
        const QString colname = dsname.section(QLatin1Char('/'), -1).trimmed().toLower();
        auto [attr, colattr] = veuszAttrs(hdu);
        if (auto it = colattr.find(colname); it != colattr.end())
            attr.insert(it->second);
        for (TableColumn& c : tableColumns(m_file, hdu))
            if (c.name.toLower() == colname) {
                if (c.valid)
                    convertDataset(std::move(c.data), attr, dsname);
                return;
            }
        throw Error(QStringLiteral("Key '%1' does not exist in FITS table").arg(colname));
    }

    void walkHdu(const Hdu& hdu, const QString& dsname) {
        if (hdu.isImage()) {
            auto data = imageData(m_file, hdu);
            if (!data)
                return;
            Options attr = veuszAttrs(hdu).first;
            imageWCS(hdu, dsname, attr);
            convertDataset(std::move(*data), attr, dsname);
        } else if (hdu.isTable()) {
            for (const TableColumn& c : tableColumns(m_file, hdu))
                readTableColumn(hdu, QStringLiteral("%1/%2").arg(dsname, c.name.toLower()));
        }
    }

    // Veusz collectErrorBarDatasets()
    void collectErrorBarDatasets() {
        const auto names = m_read;
        for (const auto& [name, dr] : names) {
            if (dr.data.texts || dr.data.ndim() != 1)
                continue;
            for (const char* err : {"+", "-", "+-"}) {
                const QString suffix = QStringLiteral(" (%1)").arg(QLatin1String(err));
                if (!name.endsWith(suffix))
                    continue;
                const QString ref = name.chopped(suffix.size()).trimmed();
                if (find(ref)) {
                    m_errors[ref][QLatin1String(err)] = dr.data.values;
                    std::erase_if(m_read, [&](const auto& e) { return e.first == name; });
                    break;
                }
            }
        }
    }

    static std::optional<Dataset2D::Range> range(const QVariant& v) {
        QVariantList items;
        if (!pySequence(v, &items) || items.size() != 2)
            return std::nullopt;
        return Dataset2D::Range(items[0].toDouble(), items[1].toDouble());
    }
    static std::optional<Column> column(const QVariant& v) {
        QVariantList items;
        if (!pySequence(v, &items))
            return std::nullopt;
        Column c;
        for (const QVariant& i : items)
            c.push_back(i.toDouble());
        return c;
    }

    // Veusz numericDataToDataset()
    std::shared_ptr<const Dataset> numericDataToDataset(const QString& name,
                                                        const DataRead& dr) {
        const Array& a = dr.data;
        if (a.ndim() == 1) {
            const auto errs = m_errors[name];
            auto part = [&](const char* k) -> std::optional<Column> {
                auto it = errs.find(QLatin1String(k));
                if (it == errs.end())
                    return std::nullopt;
                return it->second;
            };
            Column data = a.values;
            std::optional<Column> serr = part("+-"), nerr = part("-"), perr = part("+");
            size_t minlen = data.size();
            for (const auto* e : {&serr, &nerr, &perr})
                if (*e)
                    minlen = std::min(minlen, (*e)->size());
            data.resize(minlen);
            for (auto* e : {&serr, &nerr, &perr})
                if (*e)
                    (*e)->resize(minlen);
            return std::make_shared<Dataset1D>(std::move(data), serr, nerr, perr);
        }
        if (a.ndim() == 2) {
            const qsizetype rows = a.shape[0], cols = a.shape[1];
            const bool asOned = m_params.twodAsOned.contains(dr.origname) ||
                                pyTruth(dr.options.value(QStringLiteral("twod_as_oned")));
            auto col = [&](qsizetype c) {
                Column out(static_cast<size_t>(rows));
                for (qsizetype r = 0; r < rows; ++r)
                    out[size_t(r)] = a.values[size_t(r * cols + c)];
                return out;
            };
            if (asOned && cols == 2)
                return std::make_shared<Dataset1D>(col(0), col(1));
            if (asOned && cols == 3)
                return std::make_shared<Dataset1D>(col(0), std::nullopt, col(2), col(1));
            std::optional<Dataset2D::Range> xr, yr;
            auto fourRange = [&](const QVariant& v) {
                QVariantList r;
                if (!pySequence(v, &r) || r.size() != 4)
                    return;
                xr = Dataset2D::Range(r[0].toDouble(), r[2].toDouble());
                yr = Dataset2D::Range(r[1].toDouble(), r[3].toDouble());
            };
            const Options& o = dr.options;
            if (o.contains(QStringLiteral("range")))
                fourRange(o.value(QStringLiteral("range")));
            if (o.contains(QStringLiteral("xrange")))
                xr = range(o.value(QStringLiteral("xrange")));
            if (o.contains(QStringLiteral("yrange")))
                yr = range(o.value(QStringLiteral("yrange")));
            if (m_params.twodranges.contains(dr.origname))
                fourRange(m_params.twodranges.value(dr.origname));
            std::vector<Column> out;
            for (qsizetype r = 0; r < rows; ++r)
                out.emplace_back(a.values.begin() + r * cols, a.values.begin() + (r + 1) * cols);
            return std::make_shared<Dataset2D>(
                std::move(out), xr, yr, column(o.value(QStringLiteral("xedge"))),
                column(o.value(QStringLiteral("yedge"))), column(o.value(QStringLiteral("xcent"))),
                column(o.value(QStringLiteral("ycent"))));
        }
        return std::make_shared<DatasetND>(a.shape, a.values);
    }

    const QByteArray& m_file;
    const FitsImportParams& m_params;
    std::vector<Hdu> m_hdus;
    QStringList m_names;
    std::vector<std::pair<QString, DataRead>> m_read; // in the order read
    std::map<QString, std::map<QString, Column>> m_errors;
};

} // namespace

ImportedDatasets importFits(const QString& filename, const FitsImportParams& params) {
    const QByteArray file = readFile(filename);
    return FitsImport(file, params).run();
}

QStringList fitsHduNames(const QString& filename) {
    return hduNames(readHdus(readFile(filename)));
}

qsizetype fitsHduIndex(const QString& filename, const QVariant& hdu) {
    const std::vector<Hdu> hdus = readHdus(readFile(filename));
    const qsizetype n = qsizetype(hdus.size());
    if (hdu.metaType().id() == QMetaType::LongLong) {
        qsizetype i = qsizetype(hdu.toLongLong());
        if (i < 0)
            i += n;
        return i >= 0 && i < n ? i : -1;
    }
    for (qsizetype i = 0; i < n; ++i)
        if (hdus[size_t(i)].name().compare(hdu.toString().trimmed(), Qt::CaseInsensitive) == 0)
            return i;
    return -1;
}

} // namespace feusz
