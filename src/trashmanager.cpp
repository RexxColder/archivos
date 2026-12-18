#include "trashmanager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>
#include <QStorageInfo>
#include <QUrl>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr qint64 kMaxInfoBytes = 256 * 1024;
constexpr int kSizeBudget = 1000;
constexpr int kSizeDepth = 8;
constexpr int kMaxNameBytes = 245; // 255 (NAME_MAX) - strlen(".trashinfo")

QString joinPath(const QString &a, const QString &b)
{
    if (a.isEmpty())
        return b;
    if (a.endsWith(QLatin1Char('/')))
        return a + b;
    return a + QLatin1Char('/') + b;
}

QString normalizePath(QString p)
{
    if (p.startsWith(QLatin1String("file://")))
        p = QUrl(p).toLocalFile();
    if (p.isEmpty())
        return p;
    p = QDir::cleanPath(p);
    if (p.size() > 1 && p.endsWith(QLatin1Char('/')))
        p.chop(1);
    return p;
}

QString absoluteInputPath(const QString &input)
{
    QString p = input;
    if (p.startsWith(QLatin1String("file://")))
        p = QUrl(p).toLocalFile();
    if (p.isEmpty())
        return {};
    if (!p.startsWith(QLatin1Char('/')))
        p = QDir::current().absoluteFilePath(p);
    return normalizePath(p);
}

// Resuelve symlinks en los directorios padre (no en el último componente: si
// el archivo es un symlink, se mueve el symlink). Necesario porque ~/Descargas
// puede ser un symlink a otro volumen (p. ej. ~/Descargas -> /mnt/Datos/Descargas): sin
// canonicalizar, QStorageInfo/el matching de volúmenes veían "/" o el FS del
// symlink y no el volumen real del archivo.
QString canonicalizeParentPath(const QString &abs)
{
    if (abs.isEmpty() || abs == QLatin1String("/"))
        return abs;
    const QFileInfo fi(abs);
    const QString name = fi.fileName();
    const QString parent = fi.absolutePath();
    if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String("..") || parent.isEmpty())
        return abs;
    const QString canonParent = QFileInfo(parent).canonicalFilePath();
    if (canonParent.isEmpty())
        return abs;
    return normalizePath(QDir(canonParent).filePath(name));
}

bool lstatPath(const QString &path, struct stat *st)
{
    return ::lstat(QFile::encodeName(path).constData(), st) == 0;
}

bool pathExistsL(const QString &path)
{
    struct stat st;
    return lstatPath(path, &st);
}

bool isRealDir(const QString &path, struct stat *out = nullptr)
{
    struct stat st;
    if (!lstatPath(path, &st) || !S_ISDIR(st.st_mode))
        return false;
    if (out)
        *out = st;
    return true;
}

bool isSameOrUnder(const QString &path, const QString &root)
{
    if (root.isEmpty() || path.isEmpty())
        return false;
    if (root == QLatin1String("/"))
        return path.startsWith(QLatin1Char('/'));
    if (path == root)
        return true;
    return path.startsWith(root + QLatin1Char('/'));
}

bool isStrictlyUnder(const QString &path, const QString &root)
{
    return path != root && isSameOrUnder(path, root);
}

bool isPseudoOrNonLocalFs(const QString &fsIn)
{
    const QString fs = fsIn.trimmed().toLower();
    if (fs.isEmpty())
        return false;
    static const QSet<QString> excluded = {
        QStringLiteral("proc"), QStringLiteral("sysfs"), QStringLiteral("devtmpfs"),
        QStringLiteral("devpts"), QStringLiteral("tmpfs"), QStringLiteral("cgroup"),
        QStringLiteral("cgroup2"), QStringLiteral("pstore"), QStringLiteral("securityfs"),
        QStringLiteral("debugfs"), QStringLiteral("tracefs"), QStringLiteral("configfs"),
        QStringLiteral("fusectl"), QStringLiteral("mqueue"), QStringLiteral("hugetlbfs"),
        QStringLiteral("binfmt_misc"), QStringLiteral("autofs"), QStringLiteral("rpc_pipefs"),
        QStringLiteral("nsfs"), QStringLiteral("efivarfs"), QStringLiteral("bpf"),
        QStringLiteral("selinuxfs"), QStringLiteral("ramfs"), QStringLiteral("overlay"),
        QStringLiteral("squashfs"), QStringLiteral("squashfuse"), QStringLiteral("squashfuse_ll"),
        QStringLiteral("nfs"), QStringLiteral("nfs4"), QStringLiteral("cifs"),
        QStringLiteral("smb3"), QStringLiteral("smbfs"), QStringLiteral("9p"),
        QStringLiteral("afs"), QStringLiteral("ceph"), QStringLiteral("glusterfs"),
        QStringLiteral("davfs"), QStringLiteral("davfs2"), QStringLiteral("sshfs"),
        QStringLiteral("fuse.portal"), QStringLiteral("fuse.gvfsd-fuse"),
        QStringLiteral("fuse.sshfs"), QStringLiteral("fuse.rclone"),
        QStringLiteral("fuse.davfs"), QStringLiteral("fuse.davfs2"),
        QStringLiteral("fuse.snapfuse"), QStringLiteral("fuse.encfs"),
    };
    if (excluded.contains(fs))
        return true;
    // "fuseblk" (NTFS-3g/exFAT) es local y permitido; otros fuse.* suelen ser virtuales/red.
    return fs.startsWith(QLatin1String("fuse."));
}

QString errnoText(int err)
{
    return QString::fromLocal8Bit(std::strerror(err));
}

// En NTFS/fuseblk, FAT/exFAT y similares los bits de permiso POSIX son
// sintéticos (los deriva la opción de montaje, p. ej. 0775) y no se pueden
// endurecer con chmod. En esos sistemas no exigimos que el directorio de
// papelera existente carezca de bits de grupo/otros; sí el dueño y el acceso.
bool fsEmulatesPosixModes(const QString &path)
{
    const QStorageInfo si(path);
    const QString fs = si.fileSystemType().trimmed().toLower();
    if (fs.isEmpty())
        return false;
    static const QSet<QString> nonPosix = {
        QStringLiteral("fuseblk"), QStringLiteral("vfat"), QStringLiteral("fat"),
        QStringLiteral("fat32"), QStringLiteral("exfat"), QStringLiteral("ntfs"),
        QStringLiteral("ntfs3"), QStringLiteral("msdos"), QStringLiteral("umsdos"),
        QStringLiteral("fuse.ntfs"), QStringLiteral("fuse.ntfs-3g"),
        QStringLiteral("fuse.exfat"), QStringLiteral("fuse.vfat"),
        QStringLiteral("cifs"), QStringLiteral("smb3"), QStringLiteral("smbfs"),
    };
    return nonPosix.contains(fs);
}

// Crea o verifica un directorio real (no symlink), propio del usuario y sin
// permisos de escritura para grupo/otros (cuando el sistema de archivos tiene
// permisos POSIX reales). Si no existe lo crea con 0700.
bool ensureOwnedDir(const QString &path, uid_t owner, QString *error)
{
    const QByteArray enc = QFile::encodeName(path);
    struct stat st;
    if (::lstat(enc.constData(), &st) == 0) {
        if (!S_ISDIR(st.st_mode)) {
            *error = QStringLiteral("«%1» existe pero no es un directorio válido").arg(path);
            return false;
        }
        if (owner != uid_t(-1) && st.st_uid != owner) {
            *error = QStringLiteral("«%1» pertenece a otro usuario").arg(path);
            return false;
        }
        if ((st.st_mode & 0022) != 0 && !fsEmulatesPosixModes(path)) {
            *error = QStringLiteral("«%1» es escribible por grupo/otros (permisos inseguros)").arg(path);
            return false;
        }
        if (::access(enc.constData(), W_OK | X_OK) != 0) {
            *error = QStringLiteral("Sin permisos de escritura en «%1»: %2").arg(path, errnoText(errno));
            return false;
        }
        return true;
    }
    if (errno != ENOENT) {
        *error = QStringLiteral("No se pudo consultar «%1»: %2").arg(path, errnoText(errno));
        return false;
    }
    if (::mkdir(enc.constData(), 0700) != 0) {
        if (errno == EEXIST)
            return ensureOwnedDir(path, owner, error);
        *error = QStringLiteral("No se pudo crear «%1»: %2").arg(path, errnoText(errno));
        return false;
    }
    if (::lstat(enc.constData(), &st) != 0 || !S_ISDIR(st.st_mode)
        || (owner != uid_t(-1) && st.st_uid != owner)) {
        *error = QStringLiteral("El directorio creado «%1» no pasó la verificación").arg(path);
        return false;
    }
    return true;
}

bool ensureTrashSubdirs(const QString &trashDir, const uid_t uid, QString *error)
{
    if (!ensureOwnedDir(joinPath(trashDir, QStringLiteral("files")), uid, error))
        return false;
    if (!ensureOwnedDir(joinPath(trashDir, QStringLiteral("info")), uid, error))
        return false;
    return true;
}

QString truncateUtf8(const QString &s, int maxBytes)
{
    if (s.toUtf8().size() <= maxBytes)
        return s;
    QString out = s;
    while (!out.isEmpty() && out.toUtf8().size() > maxBytes)
        out.chop(1);
    if (out.isEmpty())
        out = QStringLiteral("archivo");
    return out;
}

void splitStemExt(const QString &fileName, QString *stem, QString *ext)
{
    const int dot = fileName.lastIndexOf(QLatin1Char('.'));
    if (dot > 0) {
        *stem = fileName.left(dot);
        *ext = fileName.mid(dot);
    } else {
        *stem = fileName;
        ext->clear();
    }
}

QString chooseUniqueTrashName(const QString &trashDir, const QString &originalName)
{
    QString base = originalName;
    if (base.isEmpty() || base == QLatin1String(".") || base == QLatin1String(".."))
        base = QStringLiteral("archivo");
    base = truncateUtf8(base, kMaxNameBytes);

    const QString filesDir = joinPath(trashDir, QStringLiteral("files"));
    const QString infoDir = joinPath(trashDir, QStringLiteral("info"));
    auto used = [&](const QString &n) {
        return pathExistsL(joinPath(filesDir, n))
            || pathExistsL(joinPath(infoDir, n + QStringLiteral(".trashinfo")));
    };
    if (!used(base))
        return base;

    QString stem, ext;
    splitStemExt(base, &stem, &ext);
    for (int i = 1; i < 1000000; ++i) {
        const QString suffix = QStringLiteral(" (%1)").arg(i);
        const QString candidate = truncateUtf8(stem + suffix + ext, kMaxNameBytes);
        if (!used(candidate))
            return candidate;
    }
    return truncateUtf8(base + QStringLiteral(".1"), kMaxNameBytes);
}

QString uniqueRestorePath(const QString &dest)
{
    if (!pathExistsL(dest))
        return dest;
    const QFileInfo fi(dest);
    const QString dir = fi.absolutePath();
    const QString fileName = fi.fileName();
    QString stem, ext;
    splitStemExt(fileName, &stem, &ext);
    for (int i = 1; i < 1000000; ++i) {
        const QString candidate = joinPath(dir, QStringLiteral("%1 (%2)%3").arg(stem).arg(i).arg(ext));
        if (!pathExistsL(candidate))
            return candidate;
    }
    return dest;
}

void accumDirSize(const QString &path, int depth, int &budget, qulonglong &total)
{
    if (depth > kSizeDepth || budget <= 0)
        return;
    DIR *dir = ::opendir(QFile::encodeName(path).constData());
    if (!dir)
        return;
    while (budget > 0) {
        struct dirent *de = ::readdir(dir);
        if (!de)
            break;
        if (std::strcmp(de->d_name, ".") == 0 || std::strcmp(de->d_name, "..") == 0)
            continue;
        const QString child = joinPath(path, QString::fromLocal8Bit(de->d_name));
        struct stat st;
        if (!lstatPath(child, &st))
            continue;
        --budget;
        if (S_ISDIR(st.st_mode))
            accumDirSize(child, depth + 1, budget, total);
        else
            total += qulonglong(st.st_size);
    }
    ::closedir(dir);
}

qulonglong approximateSize(const QString &path, const struct stat &st)
{
    if (!S_ISDIR(st.st_mode))
        return qulonglong(st.st_size);
    qulonglong total = 0;
    int budget = kSizeBudget;
    accumDirSize(path, 0, budget, total);
    return total;
}

bool writeTrashInfo(const QString &infoPath, const QString &originalPath, const QDateTime &date, QString *error)
{
    QByteArray content;
    content += "[Trash Info]\n";
    content += "Path=" + QUrl::toPercentEncoding(originalPath, QByteArray("/")) + "\n";
    content += "DeletionDate=" + date.toString(QStringLiteral("yyyy-MM-ddThh:mm:ss")).toUtf8() + "\n";

    QSaveFile file(infoPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("no se pudo abrir «%1»: %2").arg(infoPath, file.errorString());
        return false;
    }
    if (file.write(content) != content.size()) {
        *error = QStringLiteral("no se pudo escribir «%1»: %2").arg(infoPath, file.errorString());
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        *error = QStringLiteral("no se pudo guardar «%1»: %2").arg(infoPath, file.errorString());
        return false;
    }
    return true;
}

struct ParsedInfo {
    QString originalPath;
    QDateTime deletionDate;
};

bool parseTrashInfo(const QString &infoPath, ParsedInfo *out, bool *dateFallback, QString *error)
{
    QFile file(infoPath);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("no se pudo leer: %1").arg(file.errorString());
        return false;
    }
    const QByteArray data = file.read(kMaxInfoBytes + 1);
    if (data.size() > kMaxInfoBytes) {
        *error = QStringLiteral("archivo .trashinfo demasiado grande");
        return false;
    }
    QString text = QString::fromUtf8(data);
    if (text.startsWith(QChar(0xFEFF)))
        text.remove(0, 1);

    const QStringList lines = text.split(QLatin1Char('\n'));
    bool header = false;
    QString pathVal, dateVal;
    for (QString line : lines) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        if (!header) {
            if (line.trimmed().isEmpty())
                continue;
            if (line.trimmed() == QLatin1String("[Trash Info]")) {
                header = true;
                continue;
            }
            *error = QStringLiteral("falta el encabezado [Trash Info]");
            return false;
        }
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty())
            continue;
        if (trimmed.startsWith(QLatin1Char('[')))
            break;
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString key = line.left(eq).trimmed();
        const QString val = line.mid(eq + 1).trimmed();
        if (key == QLatin1String("Path"))
            pathVal = val;
        else if (key == QLatin1String("DeletionDate"))
            dateVal = val;
    }
    if (!header) {
        *error = QStringLiteral("falta el encabezado [Trash Info]");
        return false;
    }
    if (pathVal.isEmpty()) {
        *error = QStringLiteral("falta la clave Path");
        return false;
    }
    const QString decoded = QUrl::fromPercentEncoding(pathVal.toUtf8());
    if (decoded.isEmpty() || !decoded.startsWith(QLatin1Char('/'))) {
        *error = QStringLiteral("Path inválido");
        return false;
    }
    QString clean = QDir::cleanPath(decoded);
    if (clean.size() > 1 && clean.endsWith(QLatin1Char('/')))
        clean.chop(1);
    out->originalPath = clean;

    QDateTime dt = QDateTime::fromString(dateVal, Qt::ISODate);
    if (!dt.isValid())
        dt = QDateTime::fromString(dateVal, QStringLiteral("yyyy-MM-ddThh:mm:ss"));
    if (!dt.isValid()) {
        if (dateFallback)
            *dateFallback = true;
        dt = QFileInfo(infoPath).lastModified();
    }
    out->deletionDate = dt;
    return true;
}

bool removePathRecursive(const QString &path, QString *error)
{
    const QByteArray enc = QFile::encodeName(path);
    struct stat st;
    if (::lstat(enc.constData(), &st) != 0) {
        if (errno == ENOENT)
            return true;
        *error = QStringLiteral("no se pudo consultar «%1»: %2").arg(path, errnoText(errno));
        return false;
    }
    if (!S_ISDIR(st.st_mode)) {
        if (::unlink(enc.constData()) != 0 && errno != ENOENT) {
            *error = QStringLiteral("no se pudo borrar «%1»: %2").arg(path, errnoText(errno));
            return false;
        }
        return true;
    }
    bool allOk = true;
    QString firstError;
    DIR *dir = ::opendir(enc.constData());
    if (!dir) {
        *error = QStringLiteral("no se pudo abrir «%1»: %2").arg(path, errnoText(errno));
        return false;
    }
    const QStringList names = [&]() {
        QStringList list;
        while (struct dirent *de = ::readdir(dir)) {
            if (std::strcmp(de->d_name, ".") == 0 || std::strcmp(de->d_name, "..") == 0)
                continue;
            list.append(QString::fromLocal8Bit(de->d_name));
        }
        return list;
    }();
    ::closedir(dir);
    for (const QString &name : names) {
        QString err;
        if (!removePathRecursive(joinPath(path, name), &err)) {
            if (allOk)
                firstError = err;
            allOk = false;
        }
    }
    if (::rmdir(enc.constData()) != 0 && errno != ENOENT) {
        if (allOk)
            firstError = QStringLiteral("no se pudo borrar el directorio «%1»: %2").arg(path, errnoText(errno));
        allOk = false;
    }
    if (!allOk)
        *error = firstError;
    return allOk;
}

// Si una papelera de volumen externo quedó completamente vacía (files/ e info/
// sin entradas), elimina files/, info/ y la propia carpeta de la papelera.
// Nunca borra nada que no esté vacío; para la papelera del home no se llama.
void cleanupEmptyExternalTrash(const QString &trashDir)
{
    if (trashDir.isEmpty())
        return;
    struct stat st;
    if (lstatPath(trashDir, &st) && !S_ISDIR(st.st_mode))
        return;
    auto entriesOf = [](const QString &dir) {
        return QDir(dir).entryList(QDir::AllEntries | QDir::Hidden | QDir::System
                                       | QDir::NoDotAndDotDot, QDir::Name);
    };
    const QString filesDir = joinPath(trashDir, QStringLiteral("files"));
    const QString infoDir = joinPath(trashDir, QStringLiteral("info"));
    if (!entriesOf(filesDir).isEmpty() || !entriesOf(infoDir).isEmpty())
        return;
    ::rmdir(QFile::encodeName(filesDir).constData());
    ::rmdir(QFile::encodeName(infoDir).constData());
    if (entriesOf(trashDir).isEmpty())
        ::rmdir(QFile::encodeName(trashDir).constData());
}

bool entriesEqual(const QVector<TrashEntry> &a, const QVector<TrashEntry> &b)
{
    if (a.size() != b.size())
        return false;
    for (int i = 0; i < a.size(); ++i) {
        const auto &x = a[i];
        const auto &y = b[i];
        if (x.id != y.id || x.name != y.name || x.originalPath != y.originalPath
            || x.deletionDate != y.deletionDate || x.trashFilePath != y.trashFilePath
            || x.trashDir != y.trashDir || x.volumeRoot != y.volumeRoot
            || x.volumeLabel != y.volumeLabel || x.fileName != y.fileName
            || x.isDir != y.isDir || x.fromExternal != y.fromExternal || x.size != y.size)
            return false;
    }
    return true;
}

} // namespace

TrashManager::TrashManager(QObject *parent)
    : QObject(parent)
{
    const QString env = qEnvironmentVariable("ARCHIVOS_TRASH_NO_AUTO_VOLUMES").trimmed().toLower();
    if (env == QLatin1String("1") || env == QLatin1String("true") || env == QLatin1String("yes"))
        m_autoDetect = false;
}

TrashManager::~TrashManager() = default;

void TrashManager::setExtraMountRoots(const QStringList &roots)
{
    QStringList clean;
    for (const QString &r : roots) {
        const QString n = normalizePath(r);
        if (n.isEmpty() || !n.startsWith(QLatin1Char('/')))
            continue;
        if (!clean.contains(n))
            clean.append(n);
    }
    m_extraRoots = clean;
}

void TrashManager::setAutoDetectVolumes(bool enabled)
{
    m_autoDetect = enabled;
}

QString TrashManager::homeTrashDir() const
{
    QString xdg = qEnvironmentVariable("XDG_DATA_HOME");
    if (xdg.isEmpty() || !xdg.startsWith(QLatin1Char('/')))
        xdg = joinPath(QDir::homePath(), QStringLiteral(".local/share"));
    xdg = normalizePath(xdg);
    return joinPath(xdg, QStringLiteral("Trash"));
}

QString TrashManager::labelForVolumeRoot(const QString &root) const
{
    QStorageInfo st(root);
    if (st.isValid() && normalizePath(st.rootPath()) == root) {
        const QString name = st.name().trimmed();
        if (!name.isEmpty())
            return name;
    }
    return root;
}

QStringList TrashManager::effectiveVolumeRoots() const
{
    QStringList roots;
    auto add = [&](QString r) {
        r = normalizePath(r);
        if (r.isEmpty() || !r.startsWith(QLatin1Char('/')))
            return;
        if (!roots.contains(r))
            roots.append(r);
    };

    for (const QString &r : m_extraRoots)
        add(r);

    if (m_autoDetect) {
        const QString home = normalizePath(QDir::homePath());
        QString homeMount;
        const QVector<QStorageInfo> volumes = QStorageInfo::mountedVolumes();
        for (const QStorageInfo &v : volumes) {
            if (!v.isValid() || !v.isReady())
                continue;
            const QString mp = normalizePath(v.rootPath());
            if (mp.isEmpty() || !mp.startsWith(QLatin1Char('/')))
                continue;
            if (isSameOrUnder(home, mp) && mp.size() > homeMount.size())
                homeMount = mp;
        }
        for (const QStorageInfo &v : volumes) {
            if (!v.isValid() || !v.isReady() || v.isReadOnly())
                continue;
            const QString mp = normalizePath(v.rootPath());
            if (mp.isEmpty() || !mp.startsWith(QLatin1Char('/')))
                continue;
            if (isPseudoOrNonLocalFs(v.fileSystemType()))
                continue;
            if (mp == homeMount || mp == normalizePath(v.device()))
                continue;
            // La raíz "/" nunca es una papelera de volumen externo: si el archivo
            // está en el mismo FS que el home se usa la papelera del home, y si no,
            // resolveTargetForPath cae a QStorageInfo y a la papelera de su montaje.
            // (Evita intentar crear /.Trash-$uid cuando /home es un montaje aparte.)
            if (mp == QLatin1String("/"))
                continue;
            if (mp == QLatin1String("/proc") || mp.startsWith(QLatin1String("/proc/"))
                || mp == QLatin1String("/sys") || mp.startsWith(QLatin1String("/sys/"))
                || mp == QLatin1String("/dev") || mp.startsWith(QLatin1String("/dev/")))
                continue;
            add(mp);
        }
    }
    return roots;
}

QStringList TrashManager::existingVolumeTrashDirs(const QString &volumeRoot) const
{
    QStringList dirs;
    const uid_t uid = ::getuid();
    const QString uidStr = QString::number(uid);
    const QString dotTrash = joinPath(volumeRoot, QStringLiteral(".Trash"));
    struct stat st;
    if (lstatPath(dotTrash, &st) && S_ISDIR(st.st_mode) && (st.st_mode & S_ISVTX)) {
        const QString udir = joinPath(dotTrash, uidStr);
        struct stat ust;
        if (lstatPath(udir, &ust) && S_ISDIR(ust.st_mode) && ust.st_uid == uid)
            dirs.append(udir);
    }
    const QString trad = joinPath(volumeRoot, QStringLiteral(".Trash-") + uidStr);
    struct stat tst;
    if (lstatPath(trad, &tst) && S_ISDIR(tst.st_mode) && tst.st_uid == uid)
        dirs.append(trad);
    return dirs;
}

bool TrashManager::ensureHomeTrashLayout(const QString &trashDir, QString *error) const
{
    const uid_t uid = ::getuid();
    const QString dataHome = QFileInfo(trashDir).absolutePath();
    if (!QDir().mkpath(dataHome)) {
        *error = QStringLiteral("No se pudo crear el directorio de datos «%1»").arg(dataHome);
        return false;
    }
    if (!ensureOwnedDir(trashDir, uid, error))
        return false;
    return ensureTrashSubdirs(trashDir, uid, error);
}

bool TrashManager::ensureVolumeTrash(const QString &volumeRoot, QString *trashDir, QString *error) const
{
    const QString root = normalizePath(volumeRoot);
    if (root.isEmpty() || !root.startsWith(QLatin1Char('/'))) {
        *error = QStringLiteral("Raíz de volumen inválida");
        return false;
    }
    struct stat rst;
    if (!lstatPath(root, &rst) || !S_ISDIR(rst.st_mode)) {
        *error = QStringLiteral("El volumen «%1» no existe o no es un directorio").arg(root);
        return false;
    }
    QStorageInfo si(root);
    if (si.isValid() && si.isReadOnly()) {
        *error = QStringLiteral("El volumen «%1» es de solo lectura").arg(root);
        return false;
    }
    // Nota: no se filtra por tipo de fs acá porque las raíces extra de test
    // pueden vivir en /tmp (tmpfs); los volúmenes autodetectados ya se filtran.
    if (::access(QFile::encodeName(root).constData(), W_OK | X_OK) != 0) {
        *error = QStringLiteral("Sin permisos de escritura en la raíz del volumen «%1»: %2").arg(root, errnoText(errno));
        return false;
    }

    const uid_t uid = ::getuid();
    const QString uidStr = QString::number(uid);
    QStringList errors;

    // 1) $root/.Trash (si es un directorio real con sticky bit) -> $root/.Trash/$uid
    const QString dotTrash = joinPath(root, QStringLiteral(".Trash"));
    struct stat dt;
    if (lstatPath(dotTrash, &dt) && S_ISDIR(dt.st_mode) && (dt.st_mode & S_ISVTX)) {
        const QString udir = joinPath(dotTrash, uidStr);
        QString err;
        if (ensureOwnedDir(udir, uid, &err) && ensureTrashSubdirs(udir, uid, &err)) {
            *trashDir = udir;
            return true;
        }
        errors.append(err);
    }

    // 2) $root/.Trash-$uid
    const QString trad = joinPath(root, QStringLiteral(".Trash-") + uidStr);
    QString err;
    if (ensureOwnedDir(trad, uid, &err) && ensureTrashSubdirs(trad, uid, &err)) {
        *trashDir = trad;
        return true;
    }
    errors.append(err);
    *error = QStringLiteral("No se pudo preparar la papelera en el volumen «%1»: %2").arg(root, errors.join(QStringLiteral("; ")));
    return false;
}

bool TrashManager::resolveTargetForPath(const QString &absPath, Target *target, QString *error) const
{
    const QStringList roots = effectiveVolumeRoots();
    QString matchedRoot;
    for (const QString &r : roots) {
        if (absPath == r) {
            *error = QStringLiteral("No se puede mover a la papelera el punto de montaje «%1»").arg(r);
            return false;
        }
        if (isStrictlyUnder(absPath, r) && r.size() > matchedRoot.size())
            matchedRoot = r;
    }

    if (!matchedRoot.isEmpty()) {
        QString trashDir;
        if (!ensureVolumeTrash(matchedRoot, &trashDir, error))
            return false;
        target->trashDir = trashDir;
        target->volumeRoot = matchedRoot;
        target->volumeLabel = labelForVolumeRoot(matchedRoot);
        target->fromExternal = true;
        return true;
    }

    struct stat pst;
    if (!lstatPath(absPath, &pst)) {
        *error = QStringLiteral("No se pudo consultar «%1»: %2").arg(absPath, errnoText(errno));
        return false;
    }

    const QString homeDir = homeTrashDir();
    const QString dataHome = QFileInfo(homeDir).absolutePath();
    if (!QDir().mkpath(dataHome)) {
        *error = QStringLiteral("No se pudo crear el directorio de datos «%1»").arg(dataHome);
        return false;
    }
    struct stat hst;
    if (::stat(QFile::encodeName(dataHome).constData(), &hst) != 0) {
        *error = QStringLiteral("No se pudo consultar «%1»: %2").arg(dataHome, errnoText(errno));
        return false;
    }

    if (pst.st_dev == hst.st_dev) {
        if (!ensureHomeTrashLayout(homeDir, error))
            return false;
        target->trashDir = homeDir;
        target->volumeRoot.clear();
        target->volumeLabel = QStringLiteral("Sistema");
        target->fromExternal = false;
        return true;
    }

    // Otro sistema de archivos no listado como volumen disponible.
    QStorageInfo si(absPath);
    if (!si.isValid() || !si.isReady()) {
        *error = QStringLiteral("El archivo está en un volumen no disponible para papelera");
        return false;
    }
    const QString mp = normalizePath(si.rootPath());
    if (si.isReadOnly()) {
        *error = QStringLiteral("El volumen «%1» es de solo lectura; no se puede mover a la papelera").arg(mp);
        return false;
    }
    if (isPseudoOrNonLocalFs(si.fileSystemType())) {
        *error = QStringLiteral("El volumen «%1» (%2) no admite papelera").arg(mp, si.fileSystemType());
        return false;
    }
    if (!m_autoDetect) {
        *error = QStringLiteral("El archivo está en un volumen distinto al del sistema («%1») y la detección de volúmenes está desactivada").arg(mp);
        return false;
    }
    QString trashDir;
    if (!ensureVolumeTrash(mp, &trashDir, error))
        return false;
    target->trashDir = trashDir;
    target->volumeRoot = mp;
    target->volumeLabel = labelForVolumeRoot(mp);
    target->fromExternal = true;
    return true;
}

void TrashManager::scanTrashRoot(const TrashRoot &root, ScanResult &out) const
{
    const QString &trashDir = root.trashDir;
    struct stat dst;
    if (!lstatPath(trashDir, &dst)) {
        if (errno == ENOENT)
            return; // papelera todavía no creada
        out.issues.append(QStringLiteral("No se pudo consultar la papelera «%1»: %2").arg(trashDir, errnoText(errno)));
        return;
    }
    if (!S_ISDIR(dst.st_mode)) {
        out.issues.append(QStringLiteral("La papelera «%1» no es un directorio válido; se omite").arg(trashDir));
        return;
    }

    const QString filesDir = joinPath(trashDir, QStringLiteral("files"));
    const QString infoDir = joinPath(trashDir, QStringLiteral("info"));

    QSet<QString> payloads;
    struct stat fst;
    const bool hasFilesDir = lstatPath(filesDir, &fst) && S_ISDIR(fst.st_mode);
    if (hasFilesDir) {
        const QDir fd(filesDir);
        const QStringList names = fd.entryList(QDir::AllEntries | QDir::Hidden | QDir::System
                                                   | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &n : names)
            payloads.insert(n);
    } else if (pathExistsL(filesDir)) {
        out.issues.append(QStringLiteral("«%1» no es un directorio válido; se omite su contenido").arg(filesDir));
    }

    QSet<QString> infoBases;
    struct stat ist;
    const bool hasInfoDir = lstatPath(infoDir, &ist) && S_ISDIR(ist.st_mode);
    if (hasInfoDir) {
        const QDir id(infoDir);
        const QStringList names = id.entryList(QDir::AllEntries | QDir::Hidden | QDir::System
                                                   | QDir::NoDotAndDotDot, QDir::Name);
        const QString suffix = QStringLiteral(".trashinfo");
        for (const QString &entryName : names) {
            if (!entryName.endsWith(suffix))
                continue;
            const QString base = entryName.left(entryName.size() - suffix.size());
            if (base.isEmpty())
                continue;
            infoBases.insert(base);
            const QString infoPath = joinPath(infoDir, entryName);
            struct stat is;
            if (!lstatPath(infoPath, &is) || !S_ISREG(is.st_mode)) {
                out.issues.append(QStringLiteral("Entrada .trashinfo inválida o enlazada simbólicamente: «%1»").arg(infoPath));
                continue;
            }
            ParsedInfo parsed;
            bool dateFallback = false;
            QString err;
            if (!parseTrashInfo(infoPath, &parsed, &dateFallback, &err)) {
                out.issues.append(QStringLiteral("No se pudo leer «%1»: %2").arg(infoPath, err));
                continue;
            }
            if (!payloads.contains(base)) {
                out.issues.append(QStringLiteral("Entrada huérfana: «%1» no tiene archivo en files/; no se borra automáticamente").arg(infoPath));
                continue;
            }
            if (dateFallback) {
                out.issues.append(QStringLiteral("DeletionDate faltante o inválida en «%1»; se usa la fecha del .trashinfo").arg(infoPath));
            }
            const QString payloadPath = joinPath(filesDir, base);
            struct stat pst;
            if (!lstatPath(payloadPath, &pst)) {
                out.issues.append(QStringLiteral("No se pudo consultar el archivo en papelera «%1»: %2").arg(payloadPath, errnoText(errno)));
                continue;
            }
            TrashEntry e;
            e.trashDir = trashDir;
            e.fileName = base;
            e.id = joinPath(trashDir, base);
            e.trashFilePath = payloadPath;
            e.originalPath = parsed.originalPath;
            const QString baseName = QFileInfo(parsed.originalPath).fileName();
            e.name = baseName.isEmpty() ? base : baseName;
            e.deletionDate = parsed.deletionDate;
            e.volumeRoot = root.volumeRoot;
            e.volumeLabel = root.volumeLabel;
            e.fromExternal = root.fromExternal;
            e.isDir = S_ISDIR(pst.st_mode);
            e.size = approximateSize(payloadPath, pst);
            out.entries.append(e);
        }
    } else if (pathExistsL(infoDir)) {
        out.issues.append(QStringLiteral("«%1» no es un directorio válido; se omite su contenido").arg(infoDir));
    }

    for (const QString &payload : payloads) {
        if (!infoBases.contains(payload)) {
            out.issues.append(QStringLiteral("Archivo huérfano en la papelera: «%1» no tiene .trashinfo; no se borra automáticamente")
                                  .arg(joinPath(filesDir, payload)));
        }
    }
}

TrashManager::ScanResult TrashManager::scanAll() const
{
    ScanResult result;

    QVector<TrashRoot> roots;
    const QString homeDir = homeTrashDir();
    roots.append({homeDir, QString(), QStringLiteral("Sistema"), false});

    const QStringList volRoots = effectiveVolumeRoots();
    for (const QString &volRoot : volRoots) {
        // No duplicar la papelera del home si alguna raíz extra la contiene directamente.
        const QStringList dirs = existingVolumeTrashDirs(volRoot);
        const QString label = labelForVolumeRoot(volRoot);
        for (const QString &td : dirs) {
            if (td == homeDir)
                continue;
            roots.append({td, volRoot, label, true});
        }
    }

    QSet<QString> seenDirs;
    for (const TrashRoot &root : roots) {
        if (seenDirs.contains(root.trashDir))
            continue;
        seenDirs.insert(root.trashDir);
        scanTrashRoot(root, result);
    }

    std::sort(result.entries.begin(), result.entries.end(), [](const TrashEntry &a, const TrashEntry &b) {
        if (a.fromExternal != b.fromExternal)
            return !a.fromExternal;
        if (a.volumeRoot != b.volumeRoot)
            return a.volumeRoot < b.volumeRoot;
        if (a.deletionDate != b.deletionDate) {
            if (!a.deletionDate.isValid())
                return false;
            if (!b.deletionDate.isValid())
                return true;
            return a.deletionDate > b.deletionDate;
        }
        const int cmp = a.name.localeAwareCompare(b.name);
        if (cmp != 0)
            return cmp < 0;
        return a.id < b.id;
    });
    result.issues.removeDuplicates();
    return result;
}

void TrashManager::updateFromScan(const ScanResult &res, bool emitEntriesChanged)
{
    const bool entriesChanged = !entriesEqual(m_cache, res.entries);
    const bool issuesChanged = m_issues != res.issues;
    m_cache = res.entries;
    m_issues = res.issues;
    if (emitEntriesChanged && entriesChanged)
        Q_EMIT trashChanged();
    if (issuesChanged)
        Q_EMIT issuesDetected(m_issues);
}

QVector<TrashEntry> TrashManager::listEntries()
{
    ScanResult res = scanAll();
    updateFromScan(res, false);
    return m_cache;
}

void TrashManager::sync()
{
    ScanResult res = scanAll();
    const bool issuesChanged = m_issues != res.issues;
    m_cache = res.entries;
    m_issues = res.issues;
    Q_EMIT trashChanged();
    if (issuesChanged)
        Q_EMIT issuesDetected(m_issues);
}

QString TrashManager::joinErrors(const QStringList &errors) const
{
    if (errors.isEmpty())
        return {};
    constexpr int kMaxShown = 4;
    QStringList shown = errors.mid(0, kMaxShown);
    QString text = shown.join(QLatin1Char('\n'));
    if (errors.size() > kMaxShown)
        text += QStringLiteral("\n… y %1 error(es) más").arg(errors.size() - kMaxShown);
    return text;
}

bool TrashManager::moveToTrash(const QStringList &paths, QString *error)
{
    QStringList errors;
    const bool ok = moveToTrash(paths, &errors);
    if (error)
        *error = joinErrors(errors);
    return ok;
}

bool TrashManager::moveToTrash(const QStringList &paths, QStringList *errors)
{
    return moveToTrash(paths, errors, {});
}

bool TrashManager::moveToTrash(const QStringList &paths, QStringList *errors,
                               const std::function<void(int done, int total, const QString &current)> &progress)
{
    QStringList localErrors;
    if (paths.isEmpty()) {
        localErrors.append(QStringLiteral("No hay rutas para mover a la papelera"));
        if (errors)
            *errors = localErrors;
        Q_EMIT operationFinished(false, localErrors.first());
        return false;
    }

    int moved = 0;
    const int totalPaths = int(paths.size());
    int processedPaths = 0;
    for (const QString &raw : paths) {
        if (progress)
            progress(processedPaths, totalPaths, QFileInfo(raw).fileName());
        const QString abs = absoluteInputPath(raw);
        if (abs.isEmpty() || abs == QLatin1String("/")) {
            localErrors.append(QStringLiteral("Ruta inválida para papelera: «%1»").arg(raw));
            continue;
        }
        struct stat pst;
        if (!lstatPath(abs, &pst)) {
            localErrors.append(QStringLiteral("No existe «%1»: %2").arg(abs, errnoText(errno)));
            continue;
        }

        const QString realPath = canonicalizeParentPath(abs);
        Target target;
        QString err;
        if (!resolveTargetForPath(realPath, &target, &err)) {
            localErrors.append(QStringLiteral("No se pudo mover «%1» a la papelera: %2").arg(abs, err));
            continue;
        }

        const QString fileName = chooseUniqueTrashName(target.trashDir, QFileInfo(abs).fileName());
        const QString filesDir = joinPath(target.trashDir, QStringLiteral("files"));
        const QString infoDir = joinPath(target.trashDir, QStringLiteral("info"));
        const QString trashFilePath = joinPath(filesDir, fileName);
        const QString infoPath = joinPath(infoDir, fileName + QStringLiteral(".trashinfo"));

        const QByteArray srcEnc = QFile::encodeName(realPath);
        const QByteArray dstEnc = QFile::encodeName(trashFilePath);
        if (::rename(srcEnc.constData(), dstEnc.constData()) != 0) {
            const int errNo = errno;
            QString msg = QStringLiteral("No se pudo mover «%1» a la papelera: %2").arg(abs, errnoText(errNo));
            if (errNo == EXDEV)
                msg += QStringLiteral(" (está en otro sistema de archivos)");
            localErrors.append(msg);
            continue;
        }

        const QDateTime now = QDateTime::currentDateTime();
        QString infoErr;
        if (!writeTrashInfo(infoPath, abs, now, &infoErr)) {
            // Rollback: devolver el archivo a su lugar.
            QString msg = QStringLiteral("No se pudo escribir el .trashinfo de «%1»: %2").arg(abs, infoErr);
            if (::rename(dstEnc.constData(), srcEnc.constData()) != 0) {
                msg += QStringLiteral("; además falló la reversión: %1").arg(errnoText(errno));
            }
            localErrors.append(msg);
            continue;
        }
        ++moved;
        ++processedPaths;
    }

    if (progress)
        progress(totalPaths, totalPaths, QStringLiteral("Actualizando papelera…"));
    if (moved > 0) {
        ScanResult res = scanAll();
        updateFromScan(res, true);
    }

    const bool ok = localErrors.isEmpty() && moved == paths.size();
    QString message;
    if (moved > 0)
        message = moved == 1 ? QStringLiteral("Se movió 1 elemento a la papelera.")
                             : QStringLiteral("Se movieron %1 elementos a la papelera.").arg(moved);
    if (!localErrors.isEmpty()) {
        if (!message.isEmpty())
            message += QLatin1Char(' ');
        message += localErrors.size() == 1 ? localErrors.first()
                                           : QStringLiteral("%1 errores; el primero: %2").arg(localErrors.size()).arg(localErrors.first());
    }
    if (message.isEmpty())
        message = QStringLiteral("No se movió ningún elemento.");
    if (errors)
        *errors = localErrors;
    Q_EMIT operationFinished(ok, message);
    return ok;
}

bool TrashManager::restore(const QList<TrashEntry> &entries, QString *error)
{
    QStringList errors;
    const bool ok = restore(entries, &errors);
    if (error)
        *error = joinErrors(errors);
    return ok;
}

bool TrashManager::restore(const QList<TrashEntry> &entries, QStringList *errors)
{
    QStringList localErrors;
    int restored = 0;
    bool anyChange = false;
    QSet<QString> touchedExternalRoots;

    if (entries.isEmpty()) {
        if (errors)
            *errors = localErrors;
        Q_EMIT operationFinished(true, QStringLiteral("No hay elementos para restaurar."));
        return true;
    }

    for (const TrashEntry &entry : entries) {
        const QString trashDir = normalizePath(entry.trashDir);
        const QString filesDir = joinPath(trashDir, QStringLiteral("files"));
        const QString infoDir = joinPath(trashDir, QStringLiteral("info"));
        const QString src = normalizePath(entry.trashFilePath);
        const QString srcBase = QFileInfo(src).fileName();

        if (trashDir.isEmpty() || srcBase.isEmpty() || !isStrictlyUnder(src, filesDir)) {
            localErrors.append(QStringLiteral("Entrada de papelera inválida: «%1»").arg(entry.trashFilePath));
            continue;
        }
        struct stat sst;
        if (!lstatPath(src, &sst)) {
            localErrors.append(QStringLiteral("Ya no existe en la papelera: «%1»").arg(src));
            continue;
        }
        const QString dest = normalizePath(entry.originalPath);
        if (dest.isEmpty() || !dest.startsWith(QLatin1Char('/')) || dest == QLatin1String("/")) {
            localErrors.append(QStringLiteral("Ruta original inválida para «%1»").arg(entry.name));
            continue;
        }
        const QString parent = QFileInfo(dest).absolutePath();
        if (!QDir().mkpath(parent)) {
            localErrors.append(QStringLiteral("No se pudo crear el directorio padre «%1»").arg(parent));
            continue;
        }
        const QString finalDest = uniqueRestorePath(dest);

        const QByteArray srcEnc = QFile::encodeName(src);
        const QByteArray dstEnc = QFile::encodeName(finalDest);
        if (::rename(srcEnc.constData(), dstEnc.constData()) != 0) {
            const int errNo = errno;
            QString msg = QStringLiteral("No se pudo restaurar «%1» en «%2»: %3").arg(entry.name, finalDest, errnoText(errNo));
            if (errNo == EXDEV)
                msg += QStringLiteral(" (está en otro sistema de archivos)");
            localErrors.append(msg);
            continue;
        }

        const QString infoPath = joinPath(infoDir, srcBase + QStringLiteral(".trashinfo"));
        struct stat ist;
        if (lstatPath(infoPath, &ist)) {
            if (::unlink(QFile::encodeName(infoPath).constData()) != 0 && errno != ENOENT) {
                localErrors.append(QStringLiteral("Se restauró «%1» pero no se pudo borrar «%2»: %3")
                                       .arg(finalDest, infoPath, errnoText(errno)));
            }
        }
        anyChange = true;
        ++restored;
        if (!entry.volumeRoot.isEmpty())
            touchedExternalRoots.insert(entry.trashDir);
    }

    // Limpiar papeleras externas que hayan quedado vacías.
    for (const QString &td : touchedExternalRoots)
        cleanupEmptyExternalTrash(td);

    if (anyChange) {
        ScanResult res = scanAll();
        updateFromScan(res, true);
    }

    const bool ok = localErrors.isEmpty();
    QString message;
    if (restored > 0)
        message = restored == 1 ? QStringLiteral("Se restauró 1 elemento.")
                                : QStringLiteral("Se restauraron %1 elementos.").arg(restored);
    if (!localErrors.isEmpty()) {
        if (!message.isEmpty())
            message += QLatin1Char(' ');
        message += localErrors.size() == 1 ? localErrors.first()
                                           : QStringLiteral("%1 errores; el primero: %2").arg(localErrors.size()).arg(localErrors.first());
    }
    if (message.isEmpty())
        message = QStringLiteral("No se restauró ningún elemento.");
    if (errors)
        *errors = localErrors;
    Q_EMIT operationFinished(ok, message);
    return ok;
}

bool TrashManager::emptyTrash(const QList<TrashEntry> &entries, QString *error)
{
    QStringList errors;
    const bool ok = emptyTrash(entries, &errors);
    if (error)
        *error = joinErrors(errors);
    return ok;
}

bool TrashManager::deleteEntriesInternal(const QList<TrashEntry> &entries, QStringList *errors, int *deletedCount) const
{
    int deleted = 0;
    for (const TrashEntry &entry : entries) {
        const QString trashDir = normalizePath(entry.trashDir);
        const QString filesDir = joinPath(trashDir, QStringLiteral("files"));
        const QString infoDir = joinPath(trashDir, QStringLiteral("info"));
        const QString src = normalizePath(entry.trashFilePath);
        const QString srcBase = QFileInfo(src).fileName();
        if (trashDir.isEmpty() || srcBase.isEmpty() || !isStrictlyUnder(src, filesDir)) {
            errors->append(QStringLiteral("Entrada de papelera inválida: «%1»").arg(entry.trashFilePath));
            continue;
        }
        bool removedSomething = false;
        struct stat sst;
        if (lstatPath(src, &sst)) {
            QString err;
            if (!removePathRecursive(src, &err)) {
                errors->append(QStringLiteral("No se pudo eliminar «%1»: %2").arg(entry.name, err));
                continue;
            }
            removedSomething = true;
        }
        const QString infoPath = joinPath(infoDir, srcBase + QStringLiteral(".trashinfo"));
        struct stat ist;
        if (lstatPath(infoPath, &ist)) {
            if (::unlink(QFile::encodeName(infoPath).constData()) != 0 && errno != ENOENT) {
                errors->append(QStringLiteral("No se pudo borrar «%1»: %2").arg(infoPath, errnoText(errno)));
                continue;
            }
            removedSomething = true;
        }
        if (removedSomething)
            ++deleted;
    }
    if (deletedCount)
        *deletedCount = deleted;
    return errors->isEmpty();
}

bool TrashManager::emptyTrash(const QList<TrashEntry> &entries, QStringList *errors)
{
    QStringList localErrors;
    if (entries.isEmpty()) {
        if (errors)
            *errors = localErrors;
        Q_EMIT operationFinished(true, QStringLiteral("No hay elementos para eliminar."));
        return true;
    }
    int deleted = 0;
    deleteEntriesInternal(entries, &localErrors, &deleted);

    // Limpiar carpetas de papeleras externas vacías.
    QSet<QString> touched;
    for (const TrashEntry &e : entries) {
        if (!e.volumeRoot.isEmpty())
            touched.insert(normalizePath(e.trashDir));
    }
    for (const QString &td : touched)
        cleanupEmptyExternalTrash(td);

    if (deleted > 0) {
        ScanResult res = scanAll();
        updateFromScan(res, true);
    }

    const bool ok = localErrors.isEmpty();
    QString message;
    if (deleted > 0)
        message = deleted == 1 ? QStringLiteral("Se eliminó 1 elemento definitivamente.")
                               : QStringLiteral("Se eliminaron %1 elementos definitivamente.").arg(deleted);
    if (!localErrors.isEmpty()) {
        if (!message.isEmpty())
            message += QLatin1Char(' ');
        message += localErrors.size() == 1 ? localErrors.first()
                                           : QStringLiteral("%1 errores; el primero: %2").arg(localErrors.size()).arg(localErrors.first());
    }
    if (message.isEmpty())
        message = QStringLiteral("No se eliminó ningún elemento.");
    if (errors)
        *errors = localErrors;
    Q_EMIT operationFinished(ok, message);
    return ok;
}

bool TrashManager::emptyAll(QString *error)
{
    QStringList errors;
    const bool ok = emptyAll(&errors);
    if (error)
        *error = joinErrors(errors);
    return ok;
}

bool TrashManager::emptyAll(QStringList *errors)
{
    ScanResult res = scanAll();
    if (res.issues != m_issues) {
        m_issues = res.issues;
        Q_EMIT issuesDetected(m_issues);
    }
    if (res.entries.isEmpty()) {
        const bool hadCache = !m_cache.isEmpty();
        m_cache.clear();
        if (hadCache)
            Q_EMIT trashChanged();
        if (errors)
            errors->clear();
        Q_EMIT operationFinished(true, QStringLiteral("La papelera ya está vacía."));
        return true;
    }
    QList<TrashEntry> list;
    for (const TrashEntry &e : res.entries)
        list.append(e);
    return emptyTrash(list, errors);
}
