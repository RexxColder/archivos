#include "iconprovider.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QImage>
#include <QImageReader>
#include <QLinearGradient>
#include <QMimeDatabase>
#include <QMimeType>
#include <QPainter>
#include <QPainterPath>
#include <QStandardPaths>
#include <QSvgRenderer>
#include <QUrl>

#include <QTimer>

#include <KConfigGroup>
#include <KFileItem>
#include <KIO/PreviewJob>
#include <KJob>
#include <KDesktopFile>
#include <KIconLoader>
#include <KIconTheme>

#include <sys/stat.h>

#include "folderview.h"
#include "theme.h"

namespace {

constexpr qint64 kMaxThumbBytes = 32LL * 1024 * 1024; // no decodificar imágenes > 32 MB
constexpr int kMaxThumbSide = 20000;                  // dimensión máxima (px) para miniaturas
constexpr qint64 kMaxThumbPixels = 100LL * 1000 * 1000; // 100 MP
constexpr int kThumbCacheLimit = 512;

QString stripAccentsLower(const QString &s)
{
    const QString d = s.normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(d.size());
    for (const QChar ch : d) {
        if (ch.category() != QChar::Mark_NonSpacing)
            out.append(ch.toLower());
    }
    return out;
}

QString localPathFor(const FileItemData &item)
{
    QString p = item.path;
    if (p.startsWith(QLatin1String("file://")))
        p = QUrl(p).toLocalFile();
    if (p.isEmpty() || !p.startsWith(QLatin1Char('/')))
        return QString();
    return p;
}

QString cleanAbs(const QString &p)
{
    if (p.isEmpty())
        return p;
    QString c = QDir::cleanPath(p);
    while (c.size() > 1 && c.endsWith(QLatin1Char('/')))
        c.chop(1);
    return c;
}

bool sameDir(const QString &a, const QString &b)
{
    if (a.isEmpty() || b.isEmpty())
        return false;
    const QString ca = cleanAbs(a);
    const QString cb = cleanAbs(b);
    if (ca == cb)
        return true;
    const QFileInfo fa(ca);
    const QFileInfo fb(cb);
    if (fa.exists() && fb.exists()) {
        const QString ra = fa.canonicalFilePath();
        const QString rb = fb.canonicalFilePath();
        return !ra.isEmpty() && ra == rb;
    }
    return false;
}

QStringList iconThemeDirs()
{
    QStringList dirs;
    for (const QString &p : QIcon::themeSearchPaths()) {
        if (!p.isEmpty() && !p.startsWith(QLatin1String(":/")))
            dirs << p;
    }
    const QStringList generic = QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation);
    for (const QString &d : generic) {
        if (!d.isEmpty())
            dirs << d + QStringLiteral("/icons");
    }
    const QString home = QDir::homePath();
    dirs << home + QStringLiteral("/.icons") << home + QStringLiteral("/.local/share/icons");
    dirs << QStringLiteral("/usr/share/icons") << QStringLiteral("/usr/local/share/icons");
    dirs.removeDuplicates();
    return dirs;
}

bool themeDirExists(const QString &theme)
{
    if (theme.isEmpty())
        return false;
    const QStringList dirs = iconThemeDirs();
    for (const QString &d : dirs) {
        if (QFileInfo::exists(d + QLatin1Char('/') + theme + QStringLiteral("/index.theme")))
            return true;
    }
    return false;
}

const QMimeDatabase &mimeDb()
{
    static const QMimeDatabase db;
    return db;
}

QMimeType mimeForItem(const FileItemData &item, const QString &fileName, const QString &declaredMime)
{
    const QMimeDatabase &db = mimeDb();
    QMimeType mt;
    if (!declaredMime.isEmpty())
        mt = db.mimeTypeForName(declaredMime);

    const QString lp = localPathFor(item);
    const bool generic = !mt.isValid() || mt.name() == QLatin1String("application/octet-stream");
    if (generic && !fileName.isEmpty()) {
        const QFileInfo fi(lp);
        const QString probe = (!lp.isEmpty() && fi.exists()) ? lp : fileName;
        const QMimeType byFile = db.mimeTypeForFile(probe, QMimeDatabase::MatchDefault);
        if (byFile.isValid() && (byFile.name() != QLatin1String("application/octet-stream") || !mt.isValid()))
            mt = byFile;
    }
    if (!mt.isValid() && !fileName.isEmpty())
        mt = db.mimeTypeForFile(fileName, QMimeDatabase::MatchExtension);
    return mt;
}

bool isArchiveMime(const QString &mime, const QString &fileName)
{
    const QString m = mime.toLower();
    const QString n = fileName.toLower();
    if (m.contains(QLatin1String("zip")) || m.contains(QLatin1String("compressed"))
        || m.contains(QLatin1String("7z")) || m.contains(QLatin1String("tar"))
        || m.contains(QLatin1String("zstd")) || m.contains(QLatin1String("rar"))
        || m.contains(QLatin1String("gzip")) || m.contains(QLatin1String("bzip"))
        || m.contains(QLatin1String("x-xz")) || m.contains(QLatin1String("x-iso"))
        || m.contains(QLatin1String("x-cd-image")) || m.contains(QLatin1String("archive")))
        return true;
    static const char *exts[] = {".zip", ".7z", ".rar", ".tar", ".gz", ".tgz", ".bz2", ".xz",
                                 ".zst", ".iso", ".cab", ".ar", ".deb", ".rpm"};
    for (const char *e : exts) {
        if (n.endsWith(QLatin1String(e)))
            return true;
    }
    return false;
}

bool isCodeMimeOrName(const QString &mime, const QString &fileName)
{
    const QString m = mime.toLower();
    const QString n = fileName.toLower();
    if (m.startsWith(QLatin1String("text/x-")) || m.contains(QLatin1String("json"))
        || m.contains(QLatin1String("xml")) || m.contains(QLatin1String("javascript"))
        || m.contains(QLatin1String("shellscript")) || m.contains(QLatin1String("x-python"))
        || m.contains(QLatin1String("x-script")) || m.contains(QLatin1String("yaml"))
        || m.contains(QLatin1String("toml")))
        return true;
    static const char *exts[] = {".py", ".pyw", ".sh", ".bash", ".zsh", ".fish", ".js", ".mjs", ".cjs",
                                 ".ts", ".tsx", ".jsx", ".c", ".h", ".cpp", ".hpp", ".cc", ".rs", ".go",
                                 ".java", ".kt", ".rb", ".pl", ".lua", ".php", ".cs", ".swift", ".json",
                                 ".xml", ".yaml", ".yml", ".toml", ".ini", ".cfg", ".html", ".css", ".scss"};
    for (const char *e : exts) {
        if (n.endsWith(QLatin1String(e)))
            return true;
    }
    return false;
}

struct LineChoice {
    QString icon;
    QColor color;
};

LineChoice chooseLineFallback(const QString &mime, const QString &fileName)
{
    const theme::Palette &c = theme::pal();
    if (mime.startsWith(QLatin1String("image/")))
        return {QStringLiteral("i-image"), c.fileImage};
    if (mime.startsWith(QLatin1String("video/")))
        return {QStringLiteral("i-play"), c.fileVideo};
    if (mime.startsWith(QLatin1String("audio/")))
        return {QStringLiteral("i-music"), c.fileMusic};
    if (isArchiveMime(mime, fileName))
        return {QStringLiteral("i-archive"), c.fileArchive};
    if (mime.contains(QLatin1String("spreadsheet")) || mime.contains(QLatin1String("excel"))
        || fileName.endsWith(QLatin1String(".xlsx"), Qt::CaseInsensitive))
        return {QStringLiteral("i-sheet"), c.fileSheet};
    if (isCodeMimeOrName(mime, fileName))
        return {QStringLiteral("i-code"), c.fileCode};
    if (mime.startsWith(QLatin1String("text/")) || mime.contains(QLatin1String("document"))
        || mime.contains(QLatin1String("pdf")) || mime.contains(QLatin1String("msword"))
        || mime.contains(QLatin1String("rtf")) || fileName.endsWith(QLatin1String(".docx"), Qt::CaseInsensitive)
        || fileName.endsWith(QLatin1String(".odt"), Qt::CaseInsensitive)
        || fileName.endsWith(QLatin1String(".txt"), Qt::CaseInsensitive)
        || fileName.endsWith(QLatin1String(".md"), Qt::CaseInsensitive))
        return {QStringLiteral("i-doc"), c.fileDoc};
    return {QStringLiteral("i-file"), c.fileDoc};
}


// ---------------------------------------------------------------------------
// Lector mínimo de recursos PE (ejecutables Windows) para extraer el ícono
// ---------------------------------------------------------------------------
struct PeSection {
    quint32 va = 0;
    quint32 vsize = 0;
    quint32 rawSize = 0;
    quint32 rawPtr = 0;
};

struct PeIconCandidate {
    int width = 0;
    int height = 0;
    int bitCount = 0;
    quint32 bytes = 0;
    quint16 id = 0;
    int score = 0;
};

struct PeReader {
    QFile file;
    QVector<PeSection> sections;
    quint64 resBaseOff = 0;
    quint32 resSize = 0;
    bool resOk = false;

    static quint16 r16(const uchar *p) { return quint16(p[0]) | (quint16(p[1]) << 8); }
    static quint32 r32(const uchar *p)
    {
        return quint32(p[0]) | (quint32(p[1]) << 8) | (quint32(p[2]) << 16) | (quint32(p[3]) << 24);
    }
    static qint32 rs32(const uchar *p) { return qint32(r32(p)); }

    bool readAt(quint64 off, void *buf, qint64 len)
    {
        if (off > quint64(file.size()) || quint64(len) > quint64(file.size()) - off)
            return false;
        if (!file.seek(qint64(off)))
            return false;
        return file.read(static_cast<char *>(buf), len) == len;
    }

    bool rvaToOffset(quint32 rva, quint64 *off) const
    {
        for (const PeSection &s : sections) {
            const quint32 span = qMax(s.vsize, s.rawSize);
            if (rva >= s.va && rva < s.va + span) {
                const quint32 delta = rva - s.va;
                if (delta >= s.rawSize)
                    return false;
                *off = quint64(s.rawPtr) + delta;
                return true;
            }
        }
        return false;
    }

    struct DirEntry {
        quint32 id = 0;
        bool named = false;
        bool isDir = false;
        quint32 offset = 0; // relativo a resBaseOff
    };

    QVector<DirEntry> readDir(quint32 relOff, bool *ok) const
    {
        QVector<DirEntry> out;
        *ok = false;
        uchar hdr[16];
        if (!const_cast<PeReader *>(this)->readAt(resBaseOff + relOff, hdr, 16))
            return out;
        const int named = r16(hdr + 12);
        const int ids = r16(hdr + 14);
        const int total = qBound(0, named + ids, 4096);
        for (int i = 0; i < total; ++i) {
            uchar e[8];
            if (!const_cast<PeReader *>(this)->readAt(resBaseOff + relOff + 16 + quint64(i) * 8, e, 8))
                break;
            const quint32 nameOrId = r32(e);
            const quint32 dataOrSub = r32(e + 4);
            DirEntry de;
            de.named = (nameOrId & 0x80000000U) != 0;
            de.id = de.named ? 0 : nameOrId;
            de.isDir = (dataOrSub & 0x80000000U) != 0;
            de.offset = dataOrSub & 0x7fffffffU;
            out.append(de);
        }
        *ok = true;
        return out;
    }

    bool findIconData(quint32 typeId, quint32 iconId, QByteArray *data) const
    {
        if (!resOk)
            return false;
        bool ok = false;
        const QVector<DirEntry> types = readDir(0, &ok);
        if (!ok)
            return false;
        for (const DirEntry &t : types) {
            if (t.named || t.id != typeId || !t.isDir)
                continue;
            const QVector<DirEntry> names = readDir(t.offset, &ok);
            if (!ok)
                continue;
            for (const DirEntry &n : names) {
                if (n.named || n.id != iconId || !n.isDir)
                    continue;
                const QVector<DirEntry> langs = readDir(n.offset, &ok);
                if (!ok)
                    continue;
                for (const DirEntry &l : langs) {
                    if (l.isDir)
                        continue;
                    uchar de[16];
                    if (!const_cast<PeReader *>(this)->readAt(resBaseOff + l.offset, de, 16))
                        continue;
                    const quint32 dataRva = r32(de);
                    const quint32 dataSize = r32(de + 4);
                    if (dataSize == 0 || dataSize > 32U * 1024U * 1024U)
                        continue;
                    quint64 off = 0;
                    if (!rvaToOffset(dataRva, &off))
                        continue;
                    data->resize(int(dataSize));
                    if (!const_cast<PeReader *>(this)->readAt(off, data->data(), dataSize))
                        continue;
                    return true;
                }
            }
        }
        return false;
    }

    bool open(const QString &path)
    {
        file.setFileName(path);
        if (!file.open(QIODevice::ReadOnly))
            return false;
        uchar dos[64];
        if (!readAt(0, dos, 64) || dos[0] != 'M' || dos[1] != 'Z')
            return false;
        const quint32 peOff = r32(dos + 0x3c);
        uchar coff[24];
        if (!readAt(peOff, coff, 24) || coff[0] != 'P' || coff[1] != 'E' || coff[2] != 0 || coff[3] != 0)
            return false;
        const quint16 numSections = r16(coff + 6);
        const quint16 optSize = r16(coff + 20);
        if (numSections == 0 || numSections > 512 || optSize < 96 || optSize > 4096)
            return false;
        QByteArray opt = file.read(optSize);
        if (opt.size() != optSize)
            return false;
        const uchar *o = reinterpret_cast<const uchar *>(opt.constData());
        const quint16 magic = r16(o);
        const int dataDirOff = (magic == 0x20b) ? 112 : 96;
        if (optSize < dataDirOff + 16)
            return false;
        const quint32 resRva = r32(o + dataDirOff + 2 * 8);
        resSize = r32(o + dataDirOff + 2 * 8 + 4);
        if (resRva == 0 || resSize == 0)
            return false;
        for (int i = 0; i < numSections; ++i) {
            uchar sh[40];
            if (!readAt(quint64(peOff) + 24 + optSize + quint64(i) * 40, sh, 40))
                return false;
            PeSection s;
            s.vsize = r32(sh + 8);
            s.va = r32(sh + 12);
            s.rawSize = r32(sh + 16);
            s.rawPtr = r32(sh + 20);
            sections.append(s);
        }
        resOk = rvaToOffset(resRva, &resBaseOff);
        return resOk;
    }
};

QImage decodePeIconData(const QByteArray &data)
{
    if (data.size() < 8)
        return QImage();
    if (static_cast<uchar>(data.at(0)) == 0x89 && data.mid(1, 3) == QByteArrayLiteral("PNG")) {
        QImage img;
        img.loadFromData(data, "PNG");
        return img;
    }
    if (data.size() < 40)
        return QImage();
    const uchar *d = reinterpret_cast<const uchar *>(data.constData());
    auto r16 = [](const uchar *p) { return quint16(p[0]) | (quint16(p[1]) << 8); };
    auto r32 = [](const uchar *p) {
        return quint32(p[0]) | (quint32(p[1]) << 8) | (quint32(p[2]) << 16) | (quint32(p[3]) << 24);
    };
    const quint32 biSize = r32(d);
    const qint32 w = qint32(r32(d + 4));
    const qint32 h2 = qint32(r32(d + 8));
    const quint16 bpp = r16(d + 12 + 2);
    const quint32 compression = r32(d + 16);
    const quint32 clrUsed = r32(d + 32);
    const int h = h2 / 2;
    if (biSize < 40 || biSize > quint32(data.size()) || w <= 0 || h <= 0 || w > 1024 || h > 1024)
        return QImage();
    if (compression != 0 && compression != 3)
        return QImage();
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32)
        return QImage();
    quint64 paletteBytes = 0;
    if (bpp <= 8) {
        const quint32 colors = clrUsed ? clrUsed : (1u << bpp);
        if (colors == 0 || colors > 256)
            return QImage();
        paletteBytes = quint64(colors) * 4;
    }
    quint64 pixelOff = quint64(biSize) + paletteBytes;
    if (compression == 3 && biSize == 40 && bpp == 32)
        pixelOff += 12; // máscaras R/G/B tras el header
    const quint64 stride = ((quint64(w) * bpp + 31) / 32) * 4;
    const quint64 maskStride = ((quint64(w) + 31) / 32) * 4;
    const quint64 pixelsSize = stride * quint64(h);
    const quint64 maskOff = pixelOff + pixelsSize;
    if (pixelOff + pixelsSize > quint64(data.size()))
        return QImage();
    const bool hasMask = maskOff + maskStride * quint64(h) <= quint64(data.size());

    QImage img(w, h, QImage::Format_ARGB32);
    bool anyAlpha = false;
    const bool useAlpha = (bpp == 32);
    if (useAlpha) {
        for (int y = 0; y < h && !anyAlpha; ++y) {
            const uchar *row = d + pixelOff + stride * quint64(h - 1 - y);
            for (int x = 0; x < w; ++x) {
                if (row[x * 4 + 3] != 0) {
                    anyAlpha = true;
                    break;
                }
            }
        }
    }
    const uchar *pal = d + biSize;
    for (int y = 0; y < h; ++y) {
        const uchar *row = d + pixelOff + stride * quint64(h - 1 - y);
        const uchar *mrow = hasMask ? d + maskOff + maskStride * quint64(h - 1 - y) : nullptr;
        QRgb *out = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            int r = 0, g = 0, b = 0, a = 255;
            if (bpp == 32) {
                const uchar *p = row + x * 4;
                b = p[0];
                g = p[1];
                r = p[2];
                a = p[3];
                if (!anyAlpha) {
                    const bool transparent = hasMask && ((mrow[x / 8] >> (7 - (x % 8))) & 1);
                    a = transparent ? 0 : 255;
                }
            } else if (bpp == 24) {
                const uchar *p = row + x * 3;
                b = p[0];
                g = p[1];
                r = p[2];
                const bool transparent = hasMask && ((mrow[x / 8] >> (7 - (x % 8))) & 1);
                a = transparent ? 0 : 255;
            } else {
                int idx = 0;
                if (bpp == 8) {
                    idx = row[x];
                } else if (bpp == 4) {
                    const uchar byte = row[x / 2];
                    idx = (x % 2 == 0) ? (byte >> 4) : (byte & 0x0f);
                } else {
                    idx = (row[x / 8] >> (7 - (x % 8))) & 1;
                }
                const quint32 colors = clrUsed ? clrUsed : (1u << bpp);
                if (quint32(idx) < colors) {
                    b = pal[idx * 4];
                    g = pal[idx * 4 + 1];
                    r = pal[idx * 4 + 2];
                }
                const bool transparent = hasMask && ((mrow[x / 8] >> (7 - (x % 8))) & 1);
                a = transparent ? 0 : 255;
            }
            out[x] = qRgba(r, g, b, a);
        }
    }
    return img;
}
} // namespace

IconProvider &IconProvider::instance()
{
    static IconProvider provider;
    return provider;
}

IconProvider::IconProvider()
{
    m_envTheme = qEnvironmentVariable("ARCHIVOS_ICON_THEME").trimmed().toLower();
    if (m_envTheme == QLatin1String("none") || m_envTheme == QLatin1String("off")
        || m_envTheme == QLatin1String("0") || m_envTheme == QLatin1String("disabled")) {
        m_envNone = true;
        m_envTheme.clear();
    }
    m_hasBreeze = themeDirExists(QStringLiteral("breeze"));
    m_hasBreezeDark = themeDirExists(QStringLiteral("breeze-dark"));

    // En algunos entornos Qt arranca con themeSearchPaths() vacío (sólo ":/icons"),
    // y QIcon::fromTheme no encuentra /usr/share/icons/breeze*. Asegurar las rutas
    // estándar de íconos antes de elegir el tema.
    QStringList searchPaths = QIcon::themeSearchPaths();
    const QStringList themeDirs = iconThemeDirs();
    for (const QString &d : themeDirs) {
        if (!searchPaths.contains(d))
            searchPaths << d;
    }
    if (!searchPaths.contains(QStringLiteral(":/icons")))
        searchPaths << QStringLiteral(":/icons");
    QIcon::setThemeSearchPaths(searchPaths);

    ensureTheme();
}

QString IconProvider::activeTheme()
{
    ensureTheme();
    return m_theme;
}

bool IconProvider::themedIconsEnabled()
{
    ensureTheme();
    return m_theme != QLatin1String("none");
}

qreal IconProvider::normalizeDpr(qreal dpr)
{
    if (!(dpr > 0.0)) {
        if (qApp)
            dpr = qApp->devicePixelRatio();
        if (!(dpr > 0.0))
            dpr = 1.0;
    }
    dpr = qBound(1.0, dpr, 4.0);
    return qRound(dpr * 100.0) / 100.0;
}

int IconProvider::clampPx(int px)
{
    return qBound(8, px, 512);
}

QString IconProvider::dprKey(qreal dpr)
{
    return QString::number(qRound(dpr * 100.0));
}

QString IconProvider::styleVariant()
{
    return theme::isLight() ? QStringLiteral("light") : QStringLiteral("dark");
}

void IconProvider::ensureTheme()
{
    QString desired;
    if (m_envNone) {
        desired = QStringLiteral("none");
    } else if (!m_envTheme.isEmpty()) {
        if (m_envTheme == QLatin1String("breeze") || m_envTheme == QLatin1String("breeze-dark")) {
            desired = (m_envTheme == QLatin1String("breeze") ? m_hasBreeze : m_hasBreezeDark)
                          ? m_envTheme
                          : QStringLiteral("none");
        } else {
            desired = themeDirExists(m_envTheme) ? m_envTheme : QStringLiteral("none");
        }
    } else if (theme::isLight()) {
        if (m_hasBreeze)
            desired = QStringLiteral("breeze");
        else if (m_hasBreezeDark)
            desired = QStringLiteral("breeze-dark");
        else
            desired = QStringLiteral("none");
    } else {
        if (m_hasBreezeDark)
            desired = QStringLiteral("breeze-dark");
        else if (m_hasBreeze)
            desired = QStringLiteral("breeze");
        else
            desired = QStringLiteral("none");
    }

    if (desired != m_theme) {
        m_theme = desired;
        m_probeCache.clear();
        m_resolveCache.clear();
        if (m_theme != QLatin1String("none")) {
            QIcon::setThemeName(m_theme);
            if (m_hasBreeze)
                QIcon::setFallbackThemeName(QStringLiteral("breeze"));
        }
    }
}

bool IconProvider::probeTheme(const QString &name, IconSource *source)
{
    if (source)
        *source = IconSource::QtTheme;
    if (m_theme == QLatin1String("none") || name.isEmpty())
        return false;

    const QString key = m_theme + QLatin1Char('|') + name;
    const auto cached = m_probeCache.constFind(key);
    if (cached != m_probeCache.constEnd()) {
        if (cached.value() == 0)
            return false;
        if (source)
            *source = (cached.value() == 2) ? IconSource::KIconLoader : IconSource::QtTheme;
        return true;
    }

    int result = 0;
    // Preferimos resolver la ruta real en el tema (y sus heredados) para
    // renderizar el SVG vectorial con los colores correctos de Breeze.
    if (!themedIconPath(name, 44).isEmpty()) {
        result = 1;
    } else if (KIconLoader *loader = KIconLoader::global()) {
        // Breeze no trae íconos de aplicaciones (p. ej. firefox): KIconLoader
        // busca también en hicolor / tema del sistema.
        if (loader->hasIcon(name))
            result = 2;
    }

    if (m_probeCache.size() > 2048)
        m_probeCache.clear();
    m_probeCache.insert(key, result);
    if (result == 0)
        return false;
    if (source)
        *source = (result == 2) ? IconSource::KIconLoader : IconSource::QtTheme;
    return true;
}

bool IconProvider::isImageFile(const QString &fileName, const QString &mime)
{
    if (mime.startsWith(QLatin1String("image/"), Qt::CaseInsensitive))
        return true;
    const QString base = QFileInfo(fileName).fileName();
    const QString suffix = QFileInfo(base).suffix().toLower();
    if (suffix.isEmpty())
        return false;
    static const QSet<QString> exts = {
        QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("jpe"), QStringLiteral("jfif"),
        QStringLiteral("png"), QStringLiteral("webp"), QStringLiteral("bmp"), QStringLiteral("gif"),
        QStringLiteral("tif"), QStringLiteral("tiff"), QStringLiteral("svg"), QStringLiteral("svgz"),
        QStringLiteral("ico"), QStringLiteral("icns"), QStringLiteral("avif"), QStringLiteral("heic"),
        QStringLiteral("heif"), QStringLiteral("jxl"), QStringLiteral("ppm"), QStringLiteral("pgm"),
        QStringLiteral("pbm"), QStringLiteral("tga"), QStringLiteral("qoi"), QStringLiteral("dds"),
        QStringLiteral("exr"), QStringLiteral("hdr"), QStringLiteral("xpm"), QStringLiteral("xbm"),
        QStringLiteral("psd"), QStringLiteral("cr2"), QStringLiteral("cr3"), QStringLiteral("nef"),
        QStringLiteral("arw"), QStringLiteral("dng"), QStringLiteral("orf"), QStringLiteral("raf"),
        QStringLiteral("rw2"), QStringLiteral("pef"), QStringLiteral("sr2"), QStringLiteral("kra"),
        QStringLiteral("ora")
    };
    return exts.contains(suffix);
}

bool IconProvider::isThumbnailableImage(const QString &fileName, const QString &mime)
{
    return isImageFile(fileName, mime);
}

bool IconProvider::isImageItem(const FileItemData &item)
{
    if (item.isDir)
        return false;
    const QString fileName = !item.name.isEmpty() ? item.name : QFileInfo(localPathFor(item)).fileName();
    if (isImageFile(fileName, item.mime))
        return true;
    if (item.mime.isEmpty()) {
        const QMimeType mt = mimeForItem(item, fileName, item.mime);
        if (mt.isValid())
            return isImageFile(fileName, mt.name());
    }
    return false;
}

QString IconProvider::folderThemeIcon(const FileItemData &item) const
{
    const QString lp = localPathFor(item);
    const QString np = cleanAbs(lp);
    const QString home = cleanAbs(QDir::homePath());

    if (!np.isEmpty()) {
        if (sameDir(np, home))
            return QStringLiteral("user-home");

        struct DirDef {
            QStandardPaths::StandardLocation loc;
            const char *icon;
        };
        static const DirDef defs[] = {
            {QStandardPaths::DocumentsLocation, "folder-documents"},
            {QStandardPaths::DownloadLocation, "folder-download"},
            {QStandardPaths::PicturesLocation, "folder-pictures"},
            {QStandardPaths::MusicLocation, "folder-music"},
            {QStandardPaths::MoviesLocation, "folder-videos"},
            {QStandardPaths::DesktopLocation, "folder-desktop"},
            {QStandardPaths::TemplatesLocation, "folder-templates"},
            {QStandardPaths::PublicShareLocation, "folder-publicshare"},
        };
        for (const DirDef &d : defs) {
            const QString dir = cleanAbs(QStandardPaths::writableLocation(d.loc));
            if (!dir.isEmpty() && !sameDir(dir, home) && sameDir(np, dir))
                return QString::fromLatin1(d.icon);
        }
        const QString dataHome = cleanAbs(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation));
        if ((!dataHome.isEmpty() && sameDir(np, dataHome + QStringLiteral("/Trash")))
            || sameDir(np, home + QStringLiteral("/.local/share/Trash"))
            || sameDir(np, home + QStringLiteral("/.Trash")))
            return QStringLiteral("user-trash");
    }

    const QString base = !item.name.isEmpty() ? item.name : QFileInfo(lp).fileName();
    const QString n = stripAccentsLower(base.trimmed());

    if (n == QLatin1String(".git"))
        return QStringLiteral("folder-git");
    if (n == QLatin1String(".config"))
        return QStringLiteral("folder-config");
    if (n == QLatin1String(".ssh") || n == QLatin1String(".gnupg"))
        return QStringLiteral("folder-encrypted");

    // Nombres localizados / en inglés (útil para carpetas conocidas fuera de su ruta XDG).
    static const QHash<QString, QString> byName = {
        {QStringLiteral("inicio"), QStringLiteral("user-home")},
        {QStringLiteral("home"), QStringLiteral("user-home")},
        {QStringLiteral("documentos"), QStringLiteral("folder-documents")},
        {QStringLiteral("documents"), QStringLiteral("folder-documents")},
        {QStringLiteral("descargas"), QStringLiteral("folder-download")},
        {QStringLiteral("downloads"), QStringLiteral("folder-download")},
        {QStringLiteral("imagenes"), QStringLiteral("folder-pictures")},
        {QStringLiteral("pictures"), QStringLiteral("folder-pictures")},
        {QStringLiteral("fotos"), QStringLiteral("folder-pictures")},
        {QStringLiteral("musica"), QStringLiteral("folder-music")},
        {QStringLiteral("music"), QStringLiteral("folder-music")},
        {QStringLiteral("videos"), QStringLiteral("folder-videos")},
        {QStringLiteral("peliculas"), QStringLiteral("folder-videos")},
        {QStringLiteral("movies"), QStringLiteral("folder-videos")},
        {QStringLiteral("escritorio"), QStringLiteral("folder-desktop")},
        {QStringLiteral("desktop"), QStringLiteral("folder-desktop")},
        {QStringLiteral("plantillas"), QStringLiteral("folder-templates")},
        {QStringLiteral("templates"), QStringLiteral("folder-templates")},
        {QStringLiteral("publico"), QStringLiteral("folder-publicshare")},
        {QStringLiteral("public"), QStringLiteral("folder-publicshare")},
        {QStringLiteral("publicshare"), QStringLiteral("folder-publicshare")},
        {QStringLiteral("papelera"), QStringLiteral("user-trash")},
        {QStringLiteral("trash"), QStringLiteral("user-trash")},
    };
    const auto it = byName.constFind(n);
    if (it != byName.constEnd())
        return it.value();

    // Carpeta con el mismo nombre que el home del usuario (p. ej. en una copia/prueba).
    const QString homeBase = stripAccentsLower(QFileInfo(home).fileName());
    if (!homeBase.isEmpty() && n == homeBase)
        return QStringLiteral("user-home");

    return QStringLiteral("folder");
}

QString IconProvider::desktopIconValue(const QString &path) const
{
    if (path.isEmpty() || !QFileInfo::exists(path) || !KDesktopFile::isDesktopFile(path))
        return QString();
    KDesktopFile df(path);
    const KConfigGroup g = df.desktopGroup();
    if (!g.exists())
        return QString();
    return g.readEntry("Icon", QString()).trimmed();
}

IconProvider::Resolved IconProvider::resolve(const FileItemData &item)
{
    ensureTheme();
    const QString key = m_theme + QLatin1Char('|') + (item.isDir ? QLatin1Char('d') : QLatin1Char('f'))
                        + QLatin1Char('|') + item.path + QLatin1Char('|') + item.name + QLatin1Char('|')
                        + item.mime + QLatin1Char('|') + item.iconName;
    const auto it = m_resolveCache.constFind(key);
    if (it != m_resolveCache.constEnd())
        return it.value();
    const Resolved r = computeResolved(item);
    if (m_resolveCache.size() > 4096)
        m_resolveCache.clear();
    m_resolveCache.insert(key, r);
    return r;
}

IconProvider::Resolved IconProvider::computeResolved(const FileItemData &item)
{
    const bool themed = themedIconsEnabled();
    const QString lp = localPathFor(item);
    QString fileName = item.name;
    if (fileName.isEmpty() && !lp.isEmpty())
        fileName = QFileInfo(lp).fileName();
    const QString suffix = QFileInfo(fileName).suffix().toLower();

    if (item.isDir) {
        const QString folderName = folderThemeIcon(item);
        IconSource src;
        if (themed && probeTheme(folderName, &src))
            return {ResolvedKind::Theme, src, folderName, {}, {}, {}};
        if (folderName != QLatin1String("folder") && themed && probeTheme(QStringLiteral("folder"), &src))
            return {ResolvedKind::Theme, src, QStringLiteral("folder"), {}, {}, {}};
        return {ResolvedKind::SolidFolder, IconSource::QtTheme, {}, {}, QStringLiteral("#solid-folder"), {}};
    }

    QString declaredMime = item.mime.trimmed();
    QMimeType mt = mimeForItem(item, fileName, declaredMime);
    QString mimeName = declaredMime;
    if (mimeName.isEmpty() && mt.isValid())
        mimeName = mt.name();

    auto lineFallback = [&]() -> Resolved {
        const LineChoice lc = chooseLineFallback(mimeName, fileName);
        return {ResolvedKind::LineFallback, IconSource::QtTheme, {}, {}, lc.icon, lc.color};
    };

    // --- .desktop: leer Icon= ---
    if (suffix == QLatin1String("desktop") || mimeName == QLatin1String("application/x-desktop")) {
        const QString iconVal = desktopIconValue(lp);
        if (!iconVal.isEmpty()) {
            if (QDir::isAbsolutePath(iconVal)) {
                if (QFileInfo::exists(iconVal))
                    return {ResolvedKind::IconFile, IconSource::QtTheme, {}, iconVal, {}, {}};
            } else if (themed) {
                IconSource src;
                if (probeTheme(iconVal, &src))
                    return {ResolvedKind::Theme, src, iconVal, {}, {}, {}};
            }
        }
        IconSource src;
        if (themed && probeTheme(QStringLiteral("application-x-desktop"), &src))
            return {ResolvedKind::Theme, src, QStringLiteral("application-x-desktop"), {}, {}, {}};
        return lineFallback();
    }

    // --- ejecutables / AppImage / scripts con permiso de ejecución ---
    QFileInfo fi(lp);
    const bool exists = !lp.isEmpty() && fi.exists() && fi.isFile();
    const bool exec = exists && fi.isExecutable();
    const bool mimeScript = mimeName.contains(QLatin1String("shellscript"))
                            || mimeName.contains(QLatin1String("x-python"))
                            || mimeName.contains(QLatin1String("x-script"))
                            || (mt.isValid() && mt.inherits(QStringLiteral("text/x-script")))
                            || suffix == QLatin1String("sh") || suffix == QLatin1String("bash")
                            || suffix == QLatin1String("zsh") || suffix == QLatin1String("py")
                            || suffix == QLatin1String("pl") || suffix == QLatin1String("rb");
    const bool mimeBinaryExec = mimeName == QLatin1String("application/x-executable")
                                || mimeName == QLatin1String("application/x-sharedlib")
                                || mimeName == QLatin1String("application/x-pie-executable")
                                || mimeName == QLatin1String("application/vnd.appimage")
                                || mimeName == QLatin1String("application/x-iso9660-appimage")
                                || suffix == QLatin1String("appimage");
    const bool plainExec = exec && (mimeName.isEmpty() || mimeName == QLatin1String("application/octet-stream")
                                    || suffix.isEmpty());
    if (exec && (mimeScript || mimeBinaryExec || plainExec)) {
        IconSource src;
        if (themed && probeTheme(QStringLiteral("application-x-executable"), &src))
            return {ResolvedKind::Theme, src, QStringLiteral("application-x-executable"), {}, {}, {}};
        return lineFallback();
    }

    // --- candidatos de ícono temático ---
    QStringList candidates;
    auto addCandidate = [&candidates](const QString &raw) {
        const QString c = raw.trimmed();
        if (c.isEmpty())
            return;
        candidates << c;
        const QString l = c.toLower();
        // Alias para íconos que Breeze 6.33 no trae con el nombre exacto del MIME.
        if (l.contains(QLatin1String("presentationml")))
            candidates << QStringLiteral("application-vnd.ms-powerpoint")
                       << QStringLiteral("application-vnd.oasis.opendocument.presentation");
        else if (l.contains(QLatin1String("wordprocessingml")))
            candidates << QStringLiteral("application-msword");
        else if (l.contains(QLatin1String("spreadsheetml")))
            candidates << QStringLiteral("application-vnd.ms-excel");
        if (l == QLatin1String("video-matroska"))
            candidates << QStringLiteral("video-x-matroska");
        if (l == QLatin1String("image-webp"))
            candidates << QStringLiteral("image-x-generic");
        if (l == QLatin1String("application-x-generic"))
            candidates << QStringLiteral("application-octet-stream");
        if (l == QLatin1String("text-x-shellscript"))
            candidates << QStringLiteral("application-x-shellscript");
        if (l == QLatin1String("application-x-msdownload"))
            candidates << QStringLiteral("application-x-ms-dos-executable");
    };

    addCandidate(item.iconName);
    if (mt.isValid()) {
        addCandidate(mt.iconName());
        addCandidate(mt.genericIconName());
    }
    // Si el MIME declarado era genérico pero la extensión dice otra cosa, probar por extensión.
    if ((declaredMime.isEmpty() || declaredMime == QLatin1String("application/octet-stream"))
        && !fileName.isEmpty()) {
        const QMimeType extMt = mimeDb().mimeTypeForFile(fileName, QMimeDatabase::MatchExtension);
        if (extMt.isValid() && extMt.name() != QLatin1String("application/octet-stream"))
            addCandidate(extMt.iconName());
    }

    for (const QString &cand : candidates) {
        IconSource src;
        if (themed && probeTheme(cand, &src))
            return {ResolvedKind::Theme, src, cand, {}, {}, {}};
    }
    return lineFallback();
}

QString IconProvider::themedIconPath(const QString &name, int physPx)
{
    if (m_theme == QLatin1String("none") || name.isEmpty())
        return QString();
    const QString key = m_theme + QLatin1Char('|') + name + QLatin1Char('|') + QString::number(physPx);
    const auto it = m_pathCache.constFind(key);
    if (it != m_pathCache.constEnd())
        return it.value();

    QString found;
    QSet<QString> visited;
    QStringList queue;
    queue << m_theme;
    while (!queue.isEmpty() && found.isEmpty()) {
        const QString themeName = queue.takeFirst();
        if (themeName.isEmpty() || visited.contains(themeName))
            continue;
        visited.insert(themeName);
        KIconTheme theme(themeName);
        if (theme.isValid()) {
            const QString p = theme.iconPathByName(name, physPx, KIconLoader::MatchBest);
            if (!p.isEmpty() && QFileInfo::exists(p)) {
                found = p;
                break;
            }
            for (const QString &parent : theme.inherits())
                queue << parent;
        }
    }

    if (m_pathCache.size() > 4096)
        m_pathCache.clear();
    m_pathCache.insert(key, found);
    return found;
}

QPixmap IconProvider::renderThemed(const QString &name, IconSource source, int px, qreal dpr)
{
    const QString key = QStringLiteral("t|%1|%2|%3|%4|%5")
                            .arg(int(source))
                            .arg(m_theme, name)
                            .arg(px)
                            .arg(dprKey(dpr));
    const auto it = m_themeCache.constFind(key);
    if (it != m_themeCache.constEnd())
        return it.value();

    const int phys = qMax(1, qRound(px * dpr));
    QPixmap pm;

    // Render propio del archivo del tema (SVG vectorial escalado exactamente al
    // tamaño físico pedido; PNG escalado con buen filtro). Evita que QIcon elija
    // variantes simbólicas de 16/22 px cuando se pide 36/44.
    const QString path = themedIconPath(name, phys);
    if (!path.isEmpty()) {
        if (path.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive)
            || path.endsWith(QLatin1String(".svgz"), Qt::CaseInsensitive)) {
            QSvgRenderer renderer(path);
            if (renderer.isValid()) {
                QImage img(phys, phys, QImage::Format_ARGB32_Premultiplied);
                img.fill(Qt::transparent);
                QPainter p(&img);
                p.setRenderHint(QPainter::Antialiasing, true);
                renderer.render(&p, QRectF(0, 0, phys, phys));
                p.end();
                pm = QPixmap::fromImage(img);
            }
        } else {
            const QPixmap raw(path);
            if (!raw.isNull()) {
                const QPixmap scaled = raw.scaled(phys, phys, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                if (scaled.width() == phys && scaled.height() == phys) {
                    pm = scaled;
                } else {
                    QPixmap canvas(phys, phys);
                    canvas.fill(Qt::transparent);
                    QPainter p(&canvas);
                    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
                    p.drawPixmap((phys - scaled.width()) / 2, (phys - scaled.height()) / 2, scaled);
                    p.end();
                    pm = canvas;
                }
            }
        }
    }

    if (pm.isNull() && source == IconSource::KIconLoader) {
        if (KIconLoader *loader = KIconLoader::global()) {
            pm = loader->loadIcon(name, KIconLoader::Desktop, phys,
                                  KIconLoader::DefaultState, QStringList(), nullptr, true);
        }
    }
    if (!pm.isNull())
        pm.setDevicePixelRatio(dpr);
    if (pm.isNull())
        return pm;
    if (m_themeCache.size() > 2048)
        m_themeCache.clear();
    m_themeCache.insert(key, pm);
    return pm;
}

QPixmap IconProvider::renderIconFile(const QString &path, int px, qreal dpr)
{
    const QString key = QStringLiteral("f|%1|%2|%3").arg(path).arg(px).arg(dprKey(dpr));
    const auto it = m_themeCache.constFind(key);
    if (it != m_themeCache.constEnd())
        return it.value();
    QPixmap pm;
    if (!path.isEmpty() && QFileInfo::exists(path)) {
        const int phys = qMax(1, qRound(px * dpr));
        QPixmap src(path);
        if (src.isNull()) {
            const QIcon icon(path);
            if (!icon.isNull())
                src = icon.pixmap(QSize(phys, phys));
        }
        if (!src.isNull()) {
            const QPixmap scaled = src.scaled(phys, phys, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            if (scaled.width() == phys && scaled.height() == phys) {
                pm = scaled;
            } else {
                QPixmap canvas(phys, phys);
                canvas.fill(Qt::transparent);
                QPainter p(&canvas);
                p.setRenderHint(QPainter::SmoothPixmapTransform, true);
                p.drawPixmap((phys - scaled.width()) / 2, (phys - scaled.height()) / 2, scaled);
                p.end();
                pm = canvas;
            }
            pm.setDevicePixelRatio(dpr);
        }
    }
    if (pm.isNull())
        return pm;
    if (m_themeCache.size() > 2048)
        m_themeCache.clear();
    m_themeCache.insert(key, pm);
    return pm;
}

QPixmap IconProvider::linePixmap(const QString &lineIcon, const QColor &color, int px, qreal dpr)
{
    const QColor col = color.isValid() ? color : theme::pal().fileDoc;
    const int phys = qMax(1, qRound(px * dpr));
    const QString key = QStringLiteral("l|%1|%2|%3|%4|%5")
                            .arg(lineIcon)
                            .arg(col.rgba())
                            .arg(px)
                            .arg(phys)
                            .arg(dprKey(dpr));
    const auto it = m_lineCache.constFind(key);
    if (it != m_lineCache.constEnd())
        return it.value();

    // theme::iconPixmap renderiza a 2x; le pedimos el tamaño físico deseado.
    const int half = qMax(8, qRound(phys / 2.0));
    QPixmap pm = theme::iconPixmap(lineIcon, col, half);
    if (pm.isNull())
        return pm;
    pm.setDevicePixelRatio(pm.width() / qreal(px));
    if (m_lineCache.size() > 256)
        m_lineCache.clear();
    m_lineCache.insert(key, pm);
    return pm;
}

QPixmap IconProvider::solidFolderPixmap(int px, qreal dpr)
{
    const int phys = qMax(1, qRound(px * dpr));
    const QString key = QStringLiteral("%1|%2|%3|%4").arg(phys).arg(px).arg(dprKey(dpr), styleVariant());
    const auto it = m_folderCache.constFind(key);
    if (it != m_folderCache.constEnd())
        return it.value();

    QImage img(phys, phys, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        const qreal s = phys / 64.0;
        p.scale(s, s);

        // Sombra inferior suave
        QLinearGradient shadow(0, 50, 0, 62);
        shadow.setColorAt(0.0, QColor(0, 0, 0, 46));
        shadow.setColorAt(1.0, QColor(0, 0, 0, 0));
        p.setPen(Qt::NoPen);
        p.setBrush(shadow);
        p.drawRoundedRect(QRectF(7, 52, 50, 9), 4.5, 4.5);

        // Solapa trasera con pestaña
        QPainterPath back;
        back.moveTo(5.0, 12.0);
        back.quadTo(5.0, 8.0, 9.0, 8.0);
        back.lineTo(26.5, 8.0);
        back.quadTo(29.0, 8.0, 31.0, 10.5);
        back.lineTo(33.5, 14.0);
        back.lineTo(56.0, 14.0);
        back.quadTo(59.0, 14.0, 59.0, 17.0);
        back.lineTo(59.0, 56.0);
        back.quadTo(59.0, 59.0, 56.0, 59.0);
        back.lineTo(8.0, 59.0);
        back.quadTo(5.0, 59.0, 5.0, 56.0);
        back.closeSubpath();
        QLinearGradient backGrad(0, 8, 0, 59);
        backGrad.setColorAt(0.0, QColor("#2f8fce"));
        backGrad.setColorAt(1.0, QColor("#1f6ea8"));
        p.setBrush(backGrad);
        p.setPen(QPen(QColor(18, 87, 138, 170), 0.8));
        p.drawPath(back);

        // Cuerpo frontal sólido con relieve
        const QRectF bodyRect(4.0, 17.5, 56.0, 40.5);
        QPainterPath body;
        body.addRoundedRect(bodyRect, 3.5, 3.5);
        QLinearGradient bodyGrad(0, 17.5, 0, 58.0);
        bodyGrad.setColorAt(0.0, QColor("#66ccf7"));
        bodyGrad.setColorAt(0.35, QColor("#48b5ee"));
        bodyGrad.setColorAt(0.75, QColor("#339fdf"));
        bodyGrad.setColorAt(1.0, QColor("#2b90d5"));
        p.setBrush(bodyGrad);
        p.setPen(QPen(QColor(22, 102, 160, 190), 0.9));
        p.drawPath(body);

        // Brillo superior
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 62));
        p.drawRoundedRect(QRectF(7.0, 19.5, 50.0, 4.0), 2.0, 2.0);

        // Reflejo lateral izquierdo
        QLinearGradient sheen(4.0, 0.0, 24.0, 0.0);
        sheen.setColorAt(0.0, QColor(255, 255, 255, 42));
        sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.setBrush(sheen);
        p.drawRoundedRect(QRectF(5.5, 22.5, 18.0, 32.5), 2.5, 2.5);

        // Sombra interior inferior
        QLinearGradient bottomShade(0, 50, 0, 58);
        bottomShade.setColorAt(0.0, QColor(15, 78, 128, 0));
        bottomShade.setColorAt(1.0, QColor(15, 78, 128, 70));
        p.setBrush(bottomShade);
        p.drawRoundedRect(QRectF(5.5, 50.0, 53.0, 7.5), 3.0, 3.0);
    }
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(dpr);
    if (m_folderCache.size() > 64)
        m_folderCache.clear();
    m_folderCache.insert(key, pm);
    return pm;
}

namespace {

bool skipPreviewEntry(const QString &name)
{
    if (name.isEmpty() || name.startsWith(QLatin1Char('.')))
        return true;
    const QString l = name.toLower();
    return l == QLatin1String("thumbs.db") || l == QLatin1String("desktop.ini")
           || l == QLatin1String("$recycle.bin") || l == QLatin1String("system volume information");
}

} // namespace

const QVector<IconProvider::PreviewChild> &IconProvider::previewChildrenFor(const QString &dirPath, qint64 dirMtime)
{
    auto it = m_previewChildrenCache.find(dirPath);
    if (it != m_previewChildrenCache.end() && it->dirMtime == dirMtime)
        return it->children;

    QVector<PreviewChild> images;
    QVector<PreviewChild> files;
    QVector<PreviewChild> fallbackFiles;
    QVector<PreviewChild> dirs;
    QSet<QString> seenExt;
    int scanned = 0;
    QDirIterator iter(dirPath, QDir::AllEntries | QDir::NoDotAndDotDot, QDirIterator::NoIteratorFlags);
    while (iter.hasNext()) {
        iter.next();
        if (++scanned > 3000)
            break;
        const QString name = iter.fileName();
        if (skipPreviewEntry(name))
            continue;
        const QFileInfo fi = iter.fileInfo();
        if (fi.isDir()) {
            if (dirs.size() < 3) {
                PreviewChild c;
                c.path = fi.absoluteFilePath();
                c.name = name;
                c.isDir = true;
                dirs.append(c);
            }
            continue;
        }
        if (!fi.isFile())
            continue;
        if (IconProvider::isThumbnailableImage(name)) {
            if (images.size() < 3) {
                PreviewChild c;
                c.path = fi.absoluteFilePath();
                c.name = name;
                c.isImage = true;
                images.append(c);
            }
            if (images.size() >= 3)
                break;
            continue;
        }
        const QString ext = fi.suffix().toLower();
        if (!seenExt.contains(ext) && files.size() < 3) {
            seenExt.insert(ext);
            PreviewChild c;
            c.path = fi.absoluteFilePath();
            c.name = name;
            files.append(c);
        } else if (fallbackFiles.size() < 3) {
            PreviewChild c;
            c.path = fi.absoluteFilePath();
            c.name = name;
            fallbackFiles.append(c);
        }
        if (images.isEmpty() && files.size() >= 3 && dirs.size() >= 3)
            break;
    }

    QVector<PreviewChild> out;
    auto addUnique = [&out](const QVector<PreviewChild> &src, int maxAdd) {
        int added = 0;
        for (const PreviewChild &c : src) {
            if (out.size() >= 3 || added >= maxAdd)
                break;
            bool dup = false;
            for (const PreviewChild &e : out) {
                if (e.path == c.path) {
                    dup = true;
                    break;
                }
            }
            if (dup)
                continue;
            out.append(c);
            ++added;
        }
    };
    addUnique(images, 3);
    addUnique(files, 3);
    if (out.size() < 3)
        addUnique(fallbackFiles, 3 - out.size());
    if (out.size() < 3)
        addUnique(dirs, 3 - out.size());

    if (m_previewChildrenCache.size() > 1024 && !m_previewChildrenCache.contains(dirPath))
        m_previewChildrenCache.clear();
    auto inserted = m_previewChildrenCache.insert(dirPath, PreviewChildrenEntry{dirMtime, out});
    return inserted.value().children;
}

QPixmap IconProvider::folderPreviewPixmap(const FileItemData &item, int px, qreal dpr)
{
    const QString lp = localPathFor(item);
    if (lp.isEmpty())
        return QPixmap();
    const QFileInfo di(lp);
    if (!di.isDir())
        return QPixmap();
    const qint64 dirMtime = di.lastModified().toMSecsSinceEpoch();
    const int phys = qMax(1, qRound(px * dpr));
    const QString fastKey = QStringLiteral("%1|%2|%3|%4|%5|%6")
                                .arg(lp, m_theme)
                                .arg(px)
                                .arg(phys)
                                .arg(dprKey(dpr), styleVariant());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    auto fit = m_previewFolderCache.find(fastKey);
    if (fit != m_previewFolderCache.end() && !fit->pm.isNull() && fit->dirMtime == dirMtime) {
        if (now - fit->checkedAt < 2500)
            return fit->pm;
        const QVector<PreviewChild> &kids = previewChildrenFor(lp, dirMtime);
        QString sig;
        for (const PreviewChild &k : kids) {
            const QFileInfo ki(k.path);
            sig += k.path + QLatin1Char('|') + QString::number(ki.lastModified().toMSecsSinceEpoch())
                   + QLatin1Char('|') + QString::number(ki.size()) + QLatin1Char(';');
        }
        if (sig == fit->childSig) {
            fit->checkedAt = now;
            return fit->pm;
        }
    }

    const QVector<PreviewChild> kids = previewChildrenFor(lp, dirMtime);
    if (kids.isEmpty()) {
        m_previewFolderCache.remove(fastKey);
        return QPixmap();
    }
    QString sig;
    for (const PreviewChild &k : kids) {
        const QFileInfo ki(k.path);
        sig += k.path + QLatin1Char('|') + QString::number(ki.lastModified().toMSecsSinceEpoch())
               + QLatin1Char('|') + QString::number(ki.size()) + QLatin1Char(';');
    }
    if (fit != m_previewFolderCache.end() && !fit->pm.isNull() && fit->dirMtime == dirMtime && fit->childSig == sig) {
        fit->checkedAt = now;
        return fit->pm;
    }

    QImage img(phys, phys, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const qreal s = phys / 64.0;
        p.scale(s, s);
        paintPreviewFolder(p, kids, px, dpr);
    }
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(dpr);
    if (m_previewFolderCache.size() > 1024)
        m_previewFolderCache.clear();
    m_previewFolderCache.insert(fastKey, PreviewFolderEntry{pm, dirMtime, sig, now});
    return pm;
}

void IconProvider::paintPreviewFolder(QPainter &p, const QVector<PreviewChild> &children, int px, qreal dpr)
{
    Q_UNUSED(px);
    const int n = qBound(0, int(children.size()), 3);

    // Sombra inferior suave (misma que la carpeta sólida).
    QLinearGradient shadow(0, 50, 0, 62);
    shadow.setColorAt(0.0, QColor(0, 0, 0, 46));
    shadow.setColorAt(1.0, QColor(0, 0, 0, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(shadow);
    p.drawRoundedRect(QRectF(7, 52, 50, 9), 4.5, 4.5);

    // Solapa trasera con pestaña.
    QPainterPath back;
    back.moveTo(5.0, 12.0);
    back.quadTo(5.0, 8.0, 9.0, 8.0);
    back.lineTo(26.5, 8.0);
    back.quadTo(29.0, 8.0, 31.0, 10.5);
    back.lineTo(33.5, 14.0);
    back.lineTo(56.0, 14.0);
    back.quadTo(59.0, 14.0, 59.0, 17.0);
    back.lineTo(59.0, 56.0);
    back.quadTo(59.0, 59.0, 56.0, 59.0);
    back.lineTo(8.0, 59.0);
    back.quadTo(5.0, 59.0, 5.0, 56.0);
    back.closeSubpath();
    QLinearGradient backGrad(0, 8, 0, 59);
    backGrad.setColorAt(0.0, QColor("#3a9bd8"));
    backGrad.setColorAt(1.0, QColor("#1f6ea8"));
    p.setBrush(backGrad);
    p.setPen(QPen(QColor(18, 87, 138, 170), 0.8));
    p.drawPath(back);

    QVector<QRectF> cardRects;
    if (n == 1)
        cardRects = {QRectF(18.0, 3.5, 28.0, 28.0)};
    else if (n == 2)
        cardRects = {QRectF(8.5, 6.5, 23.0, 26.0), QRectF(32.5, 5.0, 23.0, 26.0)};
    else
        cardRects = {QRectF(6.0, 8.5, 19.5, 26.0), QRectF(22.25, 5.5, 19.5, 26.0), QRectF(38.5, 8.5, 19.5, 26.0)};

    // Previews: fotos reales, íconos Breeze de archivos o mini-carpetas, de atrás hacia adelante.
    for (int i = 0; i < n; ++i) {
        const PreviewChild &child = children.at(i);
        const QRectF slot = cardRects.at(i);
        if (child.isDir) {
            const int miniPx = qMax(16, qRound(slot.width() * 1.15));
            const QPixmap mini = solidFolderPixmap(miniPx, dpr);
            const qreal side = slot.width() * 1.12;
            const QRectF tr(slot.center().x() - side / 2.0, slot.top() - 1.0, side, side);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 54));
            p.drawRoundedRect(QRectF(tr.left() + side * 0.14 + 1.0, tr.top() + side * 0.2 + 1.3, side * 0.72, side * 0.72), 2.0, 2.0);
            paintPixmap(p, mini, tr);
            continue;
        }
        if (child.isImage) {
            const int thumbPx = qMax(8, qRound(slot.width()));
            const QPixmap thumb = thumbnailFor(child.path, thumbPx, dpr);
            if (!thumb.isNull()) {
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(0, 0, 0, 70));
                p.drawRoundedRect(QRectF(slot.left() + 1.0, slot.top() + 1.6, slot.width(), slot.width()), 2.8, 2.8);
                paintPixmap(p, thumb, QRectF(slot.left(), slot.top(), slot.width(), slot.width()));
                continue;
            }
        }
        FileItemData ci;
        ci.name = child.name;
        ci.path = child.path;
        ci.isDir = false;
        ci.mime = mimeForItem(ci, child.name, QString()).name();
        const qreal iconSide = (n == 1) ? 40.0 : (n == 2 ? 34.0 : 28.0);
        const qreal topOff = (n == 1) ? -4.0 : (n == 2 ? -4.5 : -3.5);
        const QRectF ir(slot.center().x() - iconSide / 2.0, slot.top() + topOff, iconSide, iconSide);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 48));
        p.drawRoundedRect(QRectF(ir.center().x() - iconSide * 0.25 + 0.9, ir.top() + iconSide * 0.2 + 1.2, iconSide * 0.5, iconSide * 0.56), 1.6, 1.6);
        const QPixmap iconPm = fileIcon(ci, qRound(iconSide), dpr);
        paintPixmap(p, iconPm, ir);
    }

    // Frente de la carpeta: tapa la parte inferior de las miniaturas.
    const QRectF frontRect(4.0, 31.0, 56.0, 28.0);
    QPainterPath front;
    front.addRoundedRect(frontRect, 4.0, 4.0);
    QLinearGradient frontGrad(0, 31.0, 0, 59.0);
    frontGrad.setColorAt(0.0, QColor("#66ccf7"));
    frontGrad.setColorAt(0.35, QColor("#48b5ee"));
    frontGrad.setColorAt(0.75, QColor("#339fdf"));
    frontGrad.setColorAt(1.0, QColor("#2b90d5"));
    p.setBrush(frontGrad);
    p.setPen(QPen(QColor(22, 102, 160, 200), 1.0));
    p.drawPath(front);

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 72));
    p.drawRoundedRect(QRectF(7.0, 33.0, 50.0, 3.2), 1.6, 1.6);
    QLinearGradient sheen(4.0, 0.0, 22.0, 0.0);
    sheen.setColorAt(0.0, QColor(255, 255, 255, 42));
    sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.setBrush(sheen);
    p.drawRoundedRect(QRectF(5.5, 35.8, 16.0, 20.5), 2.5, 2.5);
    QLinearGradient bottomShade(0, 51, 0, 59);
    bottomShade.setColorAt(0.0, QColor(15, 78, 128, 0));
    bottomShade.setColorAt(1.0, QColor(15, 78, 128, 70));
    p.setBrush(bottomShade);
    p.drawRoundedRect(QRectF(5.5, 51.0, 53.0, 7.5), 3.0, 3.0);
}

QPixmap IconProvider::makeThumbnail(const QString &path, int px, qreal dpr)
{
    QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile())
        return QPixmap();
    const qint64 sizeBytes = fi.size();
    if (sizeBytes <= 0 || sizeBytes > kMaxThumbBytes)
        return QPixmap();

    const QString absPath = fi.absoluteFilePath();
    const int phys = qMax(1, qRound(px * dpr));

    QImageReader reader(absPath);
    reader.setAutoTransform(true);
    const QSize orig = reader.size();
    if (!orig.isValid() || orig.width() <= 0 || orig.height() <= 0)
        return QPixmap();
    if (orig.width() > kMaxThumbSide || orig.height() > kMaxThumbSide)
        return QPixmap();
    if (qint64(orig.width()) * qint64(orig.height()) > kMaxThumbPixels)
        return QPixmap();

    // Recorte cuadrado centrado (cover) + escala directa al tamaño físico pedido.
    const int side = qMin(orig.width(), orig.height());
    const QRect crop((orig.width() - side) / 2, (orig.height() - side) / 2, side, side);
    reader.setClipRect(crop);
    reader.setScaledSize(QSize(phys, phys));
    QImage img = reader.read();

    if (img.isNull()) {
        // Algunos formatos no toleran clipRect + scaledSize: lectura acotada y recorte manual.
        QImageReader fallbackReader(absPath);
        fallbackReader.setAutoTransform(true);
        img = fallbackReader.read();
        if (img.isNull())
            return QPixmap();
        const int w = img.width();
        const int h = img.height();
        if (w <= 0 || h <= 0)
            return QPixmap();
        const int s = qMin(w, h);
        img = img.copy((w - s) / 2, (h - s) / 2, s, s);
        img = img.scaled(phys, phys, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    } else if (img.width() != phys || img.height() != phys) {
        if (img.width() != img.height()) {
            const int s = qMin(img.width(), img.height());
            img = img.copy((img.width() - s) / 2, (img.height() - s) / 2, s, s);
        }
        img = img.scaled(phys, phys, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }
    if (img.isNull())
        return QPixmap();

    QPixmap pm(phys, phys);
    pm.fill(Qt::transparent);
    {
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const qreal radius = qMax<qreal>(3.0, phys * 0.17);
        const QRectF frame(0.5, 0.5, phys - 1.0, phys - 1.0);
        QPainterPath clip;
        clip.addRoundedRect(frame, radius, radius);
        p.setClipPath(clip);
        const QColor backdrop = theme::isLight() ? QColor(0xf1, 0xed, 0xe4) : QColor(0x26, 0x26, 0x2b);
        p.fillRect(QRectF(0.0, 0.0, phys, phys), backdrop);
        p.drawImage(QRectF(0.0, 0.0, phys, phys), img);
        p.setClipping(false);
        const QColor border = theme::isLight() ? QColor(0, 0, 0, 38) : QColor(255, 255, 255, 46);
        QPen pen(border);
        pen.setWidthF(qMax<qreal>(1.0, phys / 44.0));
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(frame, radius, radius);
    }
    pm.setDevicePixelRatio(dpr);
    return pm;
}

QPixmap IconProvider::thumbnailFor(const QString &path, int px, qreal dpr)
{
    ensureTheme();
    px = clampPx(px);
    dpr = normalizeDpr(dpr);
    if (path.isEmpty())
        return QPixmap();

    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile())
        return QPixmap();

    const QString baseKey = QStringLiteral("%1|%2|%3")
                                .arg(fi.absoluteFilePath())
                                .arg(fi.lastModified().toMSecsSinceEpoch())
                                .arg(fi.size());
    if (m_thumbFailed.contains(baseKey))
        return QPixmap();

    const QString key = QStringLiteral("%1|%2|%3|%4").arg(baseKey).arg(px).arg(dprKey(dpr), styleVariant());
    const auto it = m_thumbCache.constFind(key);
    if (it != m_thumbCache.constEnd())
        return it.value();

    QPixmap pm = makeThumbnail(fi.absoluteFilePath(), px, dpr);
    if (pm.isNull()) {
        if (m_thumbFailed.size() > 4096)
            m_thumbFailed.clear();
        m_thumbFailed.insert(baseKey);
        return QPixmap();
    }
    if (m_thumbCache.size() >= kThumbCacheLimit) {
        const int drop = 128;
        for (int i = 0; i < drop && !m_thumbOrder.isEmpty(); ++i)
            m_thumbCache.remove(m_thumbOrder.takeFirst());
    }
    m_thumbCache.insert(key, pm);
    m_thumbOrder.append(key);
    return pm;
}

void IconProvider::setPreviewCallback(std::function<void()> callback)
{
    m_previewCallback = std::move(callback);
}

void IconProvider::removeAsyncPending(const QString &path)
{
    const QString prefix = path + QLatin1Char('\n');
    for (auto it = m_asyncPending.begin(); it != m_asyncPending.end();) {
        if (it->startsWith(prefix))
            it = m_asyncPending.erase(it);
        else
            ++it;
    }
}

void IconProvider::storeAsyncPreview(const QString &path, const QImage &image, bool failed)
{
    removeAsyncPending(path);
    const QFileInfo fi(path);
    if (!fi.exists())
        return;
    AsyncPreviewEntry e;
    e.image = image;
    e.mtime = fi.lastModified().toMSecsSinceEpoch();
    e.size = fi.size();
    e.failed = failed;
    if (m_asyncPreviews.size() > 4096 && !m_asyncPreviews.contains(path))
        m_asyncPreviews.clear();
    m_asyncPreviews.insert(path, e);
    if (m_previewCallback)
        m_previewCallback();
}

void IconProvider::requestPreviews(const QVector<FileItemData> &items)
{
    KFileItemList jobItems;
    QVector<QString> jobPaths;
    for (const FileItemData &item : items) {
        const QString path = localPathFor(item);
        if (path.isEmpty())
            continue;
        const QString name = item.name.isEmpty() ? QFileInfo(path).fileName() : item.name;
        const QString suffix = QFileInfo(name).suffix().toLower();
        if (!item.isDir && suffix != QLatin1String("exe"))
            continue;
        const QFileInfo fi(path);
        if (!fi.exists())
            continue;
        if (!item.isDir && !fi.isFile())
            continue;
        const qint64 mt = fi.lastModified().toMSecsSinceEpoch();
        const qint64 sz = fi.size();
        const auto known = m_asyncPreviews.constFind(path);
        if (known != m_asyncPreviews.constEnd() && known->mtime == mt && known->size == sz)
            continue;
        const QString pendKey = path + QLatin1Char('\n') + QString::number(mt) + QLatin1Char('|') + QString::number(sz);
        if (m_asyncPending.contains(pendKey))
            continue;
        m_asyncPending.insert(pendKey);
        const mode_t mode = item.isDir ? (S_IFDIR | 0755) : (S_IFREG | 0644);
        KFileItem kfi(QUrl::fromLocalFile(path), QString(), mode);
        jobItems << kfi;
        jobPaths << path;
    }
    if (jobItems.isEmpty())
        return;
    QStringList plugins;
    plugins << QStringLiteral("directorythumbnail") << QStringLiteral("imagethumbnail")
            << QStringLiteral("ffmpegthumbs") << QStringLiteral("windowsexethumbnail");
    auto *job = new KIO::PreviewJob(jobItems, QSize(128, 128), &plugins);
    job->setScaleType(KIO::PreviewJob::Scaled);
    QObject::connect(job, &KIO::PreviewJob::generated, job, [this](const KFileItem &kfi, const QImage &image) {
        const QString path = kfi.url().toLocalFile();
        if (path.isEmpty() || image.isNull())
            return;
        storeAsyncPreview(path, image, false);
    });
    QObject::connect(job, &KIO::PreviewJob::failed, job, [this](const KFileItem &kfi) {
        const QString path = kfi.url().toLocalFile();
        if (path.isEmpty())
            return;
        storeAsyncPreview(path, QImage(), true);
    });
    QObject::connect(job, &KJob::finished, job, [this, job, jobPaths]() {
        // Items sin generated/failed (p.ej. sin plugin aplicable): marcarlos como fallidos
        // para no volver a pedirlos en cada repintado.
        for (const QString &path : jobPaths) {
            const QFileInfo fi(path);
            if (!fi.exists())
                continue;
            const qint64 mt = fi.lastModified().toMSecsSinceEpoch();
            const qint64 sz = fi.size();
            const auto known = m_asyncPreviews.constFind(path);
            const bool resolved = known != m_asyncPreviews.constEnd() && known->mtime == mt && known->size == sz;
            if (!resolved) {
                AsyncPreviewEntry e;
                e.mtime = mt;
                e.size = sz;
                e.failed = true;
                if (m_asyncPreviews.size() > 4096)
                    m_asyncPreviews.clear();
                m_asyncPreviews.insert(path, e);
                removeAsyncPending(path);
            }
        }
        job->deleteLater();
        if (m_previewCallback)
            m_previewCallback();
    });
    job->start();
}

QPixmap IconProvider::asyncPreviewPixmap(const FileItemData &item, int px, qreal dpr)
{
    const QString path = localPathFor(item);
    if (path.isEmpty())
        return QPixmap();
    const auto it = m_asyncPreviews.constFind(path);
    if (it == m_asyncPreviews.constEnd() || it->failed || it->image.isNull())
        return QPixmap();
    const QFileInfo fi(path);
    if (!fi.exists())
        return QPixmap();
    const qint64 mt = fi.lastModified().toMSecsSinceEpoch();
    if (mt != it->mtime || fi.size() != it->size)
        return QPixmap();
    const int phys = qMax(1, qRound(px * dpr));
    const QString key = path + QLatin1Char('|') + QString::number(mt) + QLatin1Char('|') + QString::number(it->size)
                        + QLatin1Char('|') + QString::number(px) + QLatin1Char('|') + QString::number(phys)
                        + QLatin1Char('|') + dprKey(dpr);
    const auto cached = m_asyncPixCache.constFind(key);
    if (cached != m_asyncPixCache.constEnd())
        return cached.value();

    const QImage scaled = it->image.scaled(phys, phys, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPixmap pm(phys, phys);
    pm.fill(Qt::transparent);
    {
        QPainter p(&pm);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage((phys - scaled.width()) / 2, (phys - scaled.height()) / 2, scaled);
    }
    pm.setDevicePixelRatio(dpr);
    if (m_asyncPixCache.size() > 1024)
        m_asyncPixCache.clear();
    m_asyncPixCache.insert(key, pm);
    return pm;
}

QImage IconProvider::extractPeIcon(const QString &path)
{
    QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile())
        return QImage();
    const qint64 mt = fi.lastModified().toMSecsSinceEpoch();
    const qint64 sz = fi.size();
    const QString cacheKey = path + QLatin1Char('|') + QString::number(mt) + QLatin1Char('|') + QString::number(sz);
    const auto cached = m_peIconCache.constFind(cacheKey);
    if (cached != m_peIconCache.constEnd())
        return cached.value();

    QImage result;
    PeReader pe;
    if (pe.open(path)) {
        QVector<PeIconCandidate> cands;
        bool ok = false;
        const QVector<PeReader::DirEntry> types = pe.readDir(0, &ok);
        for (const PeReader::DirEntry &t : types) {
            if (!ok)
                break;
            if (t.named || t.id != 14 || !t.isDir)
                continue;
            const QVector<PeReader::DirEntry> groups = pe.readDir(t.offset, &ok);
            for (const PeReader::DirEntry &g : groups) {
                if (!g.isDir)
                    continue;
                // Las entradas de grupo suelen tener nombre (p. ej. "MAINICON").
                const QVector<PeReader::DirEntry> langs = pe.readDir(g.offset, &ok);
                for (const PeReader::DirEntry &l : langs) {
                    if (l.isDir)
                        continue;
                    uchar de[16];
                    if (!pe.readAt(pe.resBaseOff + l.offset, de, 16))
                        continue;
                    const quint32 dataRva = PeReader::r32(de);
                    const quint32 dataSize = PeReader::r32(de + 4);
                    if (dataSize < 6 || dataSize > 256 * 1024)
                        continue;
                    quint64 off = 0;
                    if (!pe.rvaToOffset(dataRva, &off))
                        continue;
                    QByteArray grp;
                    grp.resize(int(dataSize));
                    if (!pe.readAt(off, grp.data(), dataSize))
                        continue;
                    const uchar *gd = reinterpret_cast<const uchar *>(grp.constData());
                    const int count = PeReader::r16(gd + 4);
                    for (int i = 0; i < count && 6 + (i + 1) * 14 <= grp.size(); ++i) {
                        const uchar *e = gd + 6 + i * 14;
                        PeIconCandidate c;
                        c.width = e[0] ? e[0] : 256;
                        c.height = e[1] ? e[1] : 256;
                        c.bitCount = PeReader::r16(e + 6);
                        c.bytes = PeReader::r32(e + 8);
                        c.id = PeReader::r16(e + 12);
                        c.score = c.width * c.height * qMax(1, c.bitCount);
                        if (c.bytes > 0)
                            cands.append(c);
                    }
                }
            }
        }
        std::sort(cands.begin(), cands.end(), [](const PeIconCandidate &a, const PeIconCandidate &b) {
            return a.score > b.score;
        });
        for (const PeIconCandidate &c : cands) {
            QByteArray iconData;
            if (!pe.findIconData(3, c.id, &iconData))
                continue;
            const QImage img = decodePeIconData(iconData);
            if (!img.isNull()) {
                result = img;
                break;
            }
        }
    }
    if (m_peIconCache.size() > 512 && !m_peIconCache.contains(cacheKey))
        m_peIconCache.clear();
    m_peIconCache.insert(cacheKey, result);
    return result;
}

QPixmap IconProvider::peIconPixmap(const FileItemData &item, int px, qreal dpr)
{
    const QString path = localPathFor(item);
    if (path.isEmpty())
        return QPixmap();
    QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile())
        return QPixmap();
    const QString suffix = fi.suffix().toLower();
    if (suffix != QLatin1String("exe"))
        return QPixmap();
    const qint64 mt = fi.lastModified().toMSecsSinceEpoch();
    const qint64 sz = fi.size();
    const int phys = qMax(1, qRound(px * dpr));
    const QString pkey = path + QLatin1Char('|') + QString::number(mt) + QLatin1Char('|') + QString::number(sz)
                         + QLatin1Char('|') + QString::number(px) + QLatin1Char('|') + QString::number(phys)
                         + QLatin1Char('|') + dprKey(dpr);
    const auto cachedPix = m_pePixCache.constFind(pkey);
    if (cachedPix != m_pePixCache.constEnd())
        return cachedPix.value();
    const QImage img = extractPeIcon(path);
    if (img.isNull())
        return QPixmap();
    const QImage scaled = img.scaled(phys, phys, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPixmap pm(phys, phys);
    pm.fill(Qt::transparent);
    {
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage((phys - scaled.width()) / 2, (phys - scaled.height()) / 2, scaled);
    }
    pm.setDevicePixelRatio(dpr);
    if (m_pePixCache.size() > 1024)
        m_pePixCache.clear();
    m_pePixCache.insert(pkey, pm);
    return pm;
}

QPixmap IconProvider::fileIcon(const FileItemData &item, int px, qreal dpr)
{
    ensureTheme();
    px = clampPx(px);
    dpr = normalizeDpr(dpr);

    // Imágenes: miniaturas reales siempre que se pueda decodificar el archivo.
    if (!item.isDir && isImageItem(item)) {
        const QString lp = localPathFor(item);
        if (!lp.isEmpty()) {
            const QPixmap thumb = thumbnailFor(lp, px, dpr);
            if (!thumb.isNull())
                return thumb;
        }
    }

    // Carpetas: preview Dolphin/KIO (directorythumbnail) si ya está listo; si no,
    // preview compuesto propio con miniaturas reales y, si no hay, ícono Breeze.
    if (item.isDir) {
        const QPixmap kioPreview = asyncPreviewPixmap(item, px, dpr);
        if (!kioPreview.isNull())
            return kioPreview;
        const QPixmap preview = folderPreviewPixmap(item, px, dpr);
        if (!preview.isNull())
            return preview;
    }

    // Ejecutables Windows: ícono real extraído del PE por windowsexethumbnail (KIO)
    // o, como respaldo (p. ej. archivos dentro de ISOs/FUSE), por nuestro lector PE.
    if (!item.isDir) {
        const QPixmap kioPreview = asyncPreviewPixmap(item, px, dpr);
        if (!kioPreview.isNull())
            return kioPreview;
        const QPixmap pePreview = peIconPixmap(item, px, dpr);
        if (!pePreview.isNull())
            return pePreview;
    }

    const Resolved r = resolve(item);
    switch (r.kind) {
    case ResolvedKind::Theme: {
        const QPixmap pm = renderThemed(r.themeName, r.source, px, dpr);
        if (!pm.isNull())
            return pm;
        if (item.isDir)
            return solidFolderPixmap(px, dpr);
        const QString fileName = item.name.isEmpty() ? QFileInfo(localPathFor(item)).fileName() : item.name;
        const QString mimeName = item.mime.isEmpty() ? mimeForItem(item, fileName, item.mime).name() : item.mime;
        const LineChoice lc = chooseLineFallback(mimeName, fileName);
        return linePixmap(lc.icon, lc.color, px, dpr);
    }
    case ResolvedKind::IconFile: {
        const QPixmap pm = renderIconFile(r.iconFile, px, dpr);
        if (!pm.isNull())
            return pm;
        IconSource src;
        if (probeTheme(QStringLiteral("application-x-desktop"), &src)) {
            const QPixmap desktopPm = renderThemed(QStringLiteral("application-x-desktop"), src, px, dpr);
            if (!desktopPm.isNull())
                return desktopPm;
        }
        const QString fileName = item.name.isEmpty() ? QFileInfo(localPathFor(item)).fileName() : item.name;
        const LineChoice lc = chooseLineFallback(item.mime, fileName);
        return linePixmap(lc.icon, lc.color, px, dpr);
    }
    case ResolvedKind::SolidFolder:
        return solidFolderPixmap(px, dpr);
    case ResolvedKind::LineFallback:
        return linePixmap(r.lineIcon, r.lineColor, px, dpr);
    case ResolvedKind::None:
        break;
    }
    return linePixmap(QStringLiteral("i-file"), theme::pal().fileDoc, px, dpr);
}

QPixmap IconProvider::iconByName(const QString &themeName, int px, qreal dpr)
{
    ensureTheme();
    px = clampPx(px);
    dpr = normalizeDpr(dpr);
    if (themeName.startsWith(QLatin1String("i-")))
        return linePixmap(themeName, theme::pal().fileDoc, px, dpr);
    IconSource src;
    if (probeTheme(themeName, &src)) {
        const QPixmap pm = renderThemed(themeName, src, px, dpr);
        if (!pm.isNull())
            return pm;
    }
    return linePixmap(QStringLiteral("i-file"), theme::pal().fileDoc, px, dpr);
}

void IconProvider::drawFileIcon(QPainter &p, const FileItemData &item, const QRectF &rect, qreal dpr)
{
    if (rect.width() <= 0 || rect.height() <= 0)
        return;
    const int px = qMax(8, qRound(qMax(rect.width(), rect.height())));
    const QPixmap pm = fileIcon(item, px, dpr > 0.0 ? dpr : 0.0);
    paintPixmap(p, pm, rect);
}

void IconProvider::drawThemedIcon(QPainter &p, const QString &themeName, const QRectF &rect, qreal dpr,
                                  const QString &fallbackLineIcon, const QColor &fallbackColor, int minRenderPx)
{
    if (rect.width() <= 0 || rect.height() <= 0)
        return;
    ensureTheme();
    const int rectPx = qMax(8, qRound(qMax(rect.width(), rect.height())));
    const int px = qMax(rectPx, minRenderPx);
    const qreal d = normalizeDpr(dpr);
    IconSource src;
    if (probeTheme(themeName, &src)) {
        const QPixmap pm = renderThemed(themeName, src, px, d);
        if (!pm.isNull()) {
            paintPixmap(p, pm, rect);
            return;
        }
    }
    const QString line = fallbackLineIcon.isEmpty() ? QStringLiteral("i-file") : fallbackLineIcon;
    const QColor col = fallbackColor.isValid() ? fallbackColor : theme::pal().dim;
    paintPixmap(p, linePixmap(line, col, px, d), rect);
}

void IconProvider::paintPixmap(QPainter &p, const QPixmap &pm, const QRectF &rect)
{
    if (pm.isNull() || rect.width() <= 0 || rect.height() <= 0)
        return;
    const qreal ar = qreal(pm.width()) / qreal(pm.height());
    QRectF target = rect;
    if (ar > 1.0) {
        const qreal h = rect.width() / ar;
        target = QRectF(rect.left(), rect.center().y() - h / 2.0, rect.width(), h);
    } else if (ar < 1.0) {
        const qreal w = rect.height() * ar;
        target = QRectF(rect.center().x() - w / 2.0, rect.top(), w, rect.height());
    }
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawPixmap(target, pm, QRectF(0.0, 0.0, pm.width(), pm.height()));
    p.restore();
}

QString IconProvider::resolveIconName(const FileItemData &item)
{
    ensureTheme();
    const Resolved r = resolve(item);
    switch (r.kind) {
    case ResolvedKind::Theme:
        return r.themeName;
    case ResolvedKind::IconFile:
        return QStringLiteral("file:%1").arg(r.iconFile);
    case ResolvedKind::SolidFolder:
        return QStringLiteral("#solid-folder");
    case ResolvedKind::LineFallback:
        return r.lineIcon;
    case ResolvedKind::None:
        break;
    }
    return QString();
}

void IconProvider::clearCache()
{
    m_themeCache.clear();
    m_lineCache.clear();
    m_folderCache.clear();
    m_thumbCache.clear();
    m_thumbOrder.clear();
    m_thumbFailed.clear();
    m_previewChildrenCache.clear();
    m_previewFolderCache.clear();
    m_asyncPreviews.clear();
    m_asyncPending.clear();
    m_asyncPixCache.clear();
    m_peIconCache.clear();
    m_pePixCache.clear();
    m_resolveCache.clear();
    m_probeCache.clear();
    m_pathCache.clear();
}
