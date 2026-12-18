#include "isomanager.h"

#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryFile>
#include <QThread>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace {

struct MountEntry {
    QString mountPoint;
    QString fsType;
    QString source;
    QString mountOptions;
    QString superOptions;
};

struct ProcResult {
    bool started = false;
    bool finished = false;
    int exitCode = -1;
    QString stderrText;
    QString error;
};

QString unescapeMountField(const QString &field)
{
    QString out;
    out.reserve(field.size());
    for (int i = 0; i < field.size(); ++i) {
        const QChar ch = field.at(i);
        if (ch == QLatin1Char('\\') && i + 3 < field.size()) {
            auto oct = [](QChar x) -> int {
                const ushort u = x.unicode();
                if (u >= '0' && u <= '7')
                    return int(u - '0');
                return -1;
            };
            const int a = oct(field.at(i + 1));
            const int b = oct(field.at(i + 2));
            const int c = oct(field.at(i + 3));
            if (a >= 0 && b >= 0 && c >= 0) {
                out.append(QChar(a * 64 + b * 8 + c));
                i += 3;
                continue;
            }
        }
        out.append(ch);
    }
    return out;
}

QVector<MountEntry> readMountInfo()
{
    QVector<MountEntry> result;
    QFile f(QStringLiteral("/proc/self/mountinfo"));
    if (!f.open(QIODevice::ReadOnly))
        return result;
    const QByteArray data = f.readAll();
    const QList<QByteArray> lines = data.split('\n');
    for (const QByteArray &rawLine : lines) {
        if (rawLine.isEmpty())
            continue;
        const QString line = QString::fromUtf8(rawLine);
        const QStringList fields = line.split(QLatin1Char(' '));
        if (fields.size() < 10)
            continue;
        int sep = -1;
        for (int i = 6; i < fields.size(); ++i) {
            if (fields.at(i) == QLatin1String("-")) {
                sep = i;
                break;
            }
        }
        if (sep < 0 || sep + 3 >= fields.size())
            continue;
        MountEntry e;
        e.mountPoint = unescapeMountField(fields.at(4));
        e.mountOptions = fields.at(5);
        e.fsType = fields.at(sep + 1);
        e.source = unescapeMountField(fields.at(sep + 2));
        e.superOptions = fields.at(sep + 3);
        result.append(e);
    }
    return result;
}

bool isFuseIsoEntry(const MountEntry &e)
{
    // Montajes propios de ISOs: fuseiso (ISO9660) o archivos-udffuse (UDF).
    return e.fsType.contains(QLatin1String("fuseiso"), Qt::CaseInsensitive)
        || e.source == QLatin1String("fuseiso")
        || e.fsType.contains(QLatin1String("archivos-udf"), Qt::CaseInsensitive)
        || e.source.contains(QLatin1String("archivos-udf"), Qt::CaseInsensitive);
}

struct ImageSignatures {
    bool iso9660 = false;
    bool udf = false;
};

ImageSignatures detectImageSignatures(const QString &path)
{
    ImageSignatures sig;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return sig;
    if (!f.seek(0x8000))
        return sig;
    const QByteArray area = f.read(16 * 2048);
    if (area.size() >= 6 && area.mid(1, 5) == QByteArrayLiteral("CD001"))
        sig.iso9660 = true;
    for (int off = 0; off + 6 <= area.size() && off < 16 * 2048; off += 2048) {
        const QByteArray id = area.mid(off + 1, 5);
        if (id == QByteArrayLiteral("BEA01") || id == QByteArrayLiteral("NSR02") || id == QByteArrayLiteral("NSR03")) {
            sig.udf = true;
            break;
        }
    }
    return sig;
}

QString findUdfFuseHelper()
{
    const QString beside = QCoreApplication::applicationDirPath() + QStringLiteral("/archivos-udffuse");
    if (QFileInfo(beside).isExecutable())
        return beside;
    return QStandardPaths::findExecutable(QStringLiteral("archivos-udffuse"));
}

bool hasOption(const QString &opts, const QString &opt)
{
    const QStringList parts = opts.split(QLatin1Char(','));
    for (const QString &p : parts) {
        if (p == opt)
            return true;
    }
    return false;
}

bool entryIsReadOnly(const MountEntry &e)
{
    return hasOption(e.mountOptions, QStringLiteral("ro")) || hasOption(e.superOptions, QStringLiteral("ro"));
}

bool findFuseIsoMount(const QVector<MountEntry> &entries, const QString &mountPoint, MountEntry *out = nullptr)
{
    for (const MountEntry &e : entries) {
        if (e.mountPoint == mountPoint && isFuseIsoEntry(e)) {
            if (out)
                *out = e;
            return true;
        }
    }
    return false;
}

bool anyMountAt(const QVector<MountEntry> &entries, const QString &mountPoint)
{
    for (const MountEntry &e : entries) {
        if (e.mountPoint == mountPoint)
            return true;
    }
    return false;
}

QString normalizeIsoPath(const QString &path)
{
    if (path.isEmpty())
        return QString();
    const QFileInfo fi(path);
    const QString abs = fi.absoluteFilePath();
    if (fi.exists()) {
        const QString canon = fi.canonicalFilePath();
        if (!canon.isEmpty())
            return QDir::cleanPath(canon);
    }
    return QDir::cleanPath(abs);
}

bool lstatPath(const QString &path, struct stat *st)
{
    const QByteArray enc = QFile::encodeName(path);
    return ::lstat(enc.constData(), st) == 0;
}

bool safeOwnedDir(const QString &path)
{
    struct stat st {};
    if (!lstatPath(path, &st))
        return false;
    if (!S_ISDIR(st.st_mode))
        return false;
    if (st.st_uid != ::geteuid())
        return false;
    return true;
}

bool ensureOwnedDir0700(const QString &path)
{
    struct stat st {};
    if (lstatPath(path, &st)) {
        if (!S_ISDIR(st.st_mode) || st.st_uid != ::geteuid())
            return false;
        if ((st.st_mode & 0777) != 0700) {
            const QByteArray enc = QFile::encodeName(path);
            ::chmod(enc.constData(), 0700);
        }
        return true;
    }
    if (errno != ENOENT)
        return false;

    const QString parent = QFileInfo(path).absolutePath();
    const QByteArray enc = QFile::encodeName(path);
    if (!parent.isEmpty() && parent != path && QDir(parent).exists()) {
        if (::mkdir(enc.constData(), 0700) != 0) {
            if (errno != EEXIST)
                return false;
        }
    } else if (!QDir().mkpath(path)) {
        // Si falló, puede haber sido una carrera con otra instancia: revalidamos abajo.
        if (!lstatPath(path, &st))
            return false;
    }
    if (!lstatPath(path, &st) || !S_ISDIR(st.st_mode) || st.st_uid != ::geteuid())
        return false;
    ::chmod(enc.constData(), 0700);
    return true;
}

QStringList candidateBaseDirs()
{
    QStringList out;
    const QString xdg = QString::fromLocal8Bit(qgetenv("XDG_RUNTIME_DIR"));
    if (!xdg.isEmpty() && QDir::isAbsolutePath(xdg))
        out.append(QDir::cleanPath(QDir(xdg).filePath(QStringLiteral("archivos-isos"))));
    const QString cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    const QString cacheRoot = cache.isEmpty() ? QDir(QDir::homePath()).filePath(QStringLiteral(".cache")) : cache;
    out.append(QDir::cleanPath(QDir(cacheRoot).filePath(QStringLiteral("archivos/iso-mounts"))));
    out.append(QStringLiteral("/tmp/archivos-isos-%1").arg(::geteuid()));
    QStringList uniq;
    for (const QString &p : out) {
        if (!uniq.contains(p))
            uniq.append(p);
    }
    return uniq;
}

bool dirIsEmpty(const QString &path)
{
    QDir d(path);
    const QStringList entries = d.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    return entries.isEmpty();
}

void removeEmptyDir(const QString &path)
{
    struct stat st {};
    if (!lstatPath(path, &st))
        return;
    if (!S_ISDIR(st.st_mode) || st.st_uid != ::geteuid())
        return;
    const QByteArray enc = QFile::encodeName(path);
    ::rmdir(enc.constData()); // rmdir nunca borra recursivo: solo si quedó vacío
}

int openAndLock(const QString &lockPath, bool blocking)
{
    const QByteArray enc = QFile::encodeName(lockPath);
    const int fd = ::open(enc.constData(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
        return -1;
    const int flags = LOCK_EX | (blocking ? 0 : LOCK_NB);
    if (::flock(fd, flags) != 0) {
        ::close(fd);
        return -1;
    }
    struct stat st {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != ::geteuid()) {
        ::close(fd);
        return -1;
    }
    return fd;
}

QString makeSlug(const QString &name)
{
    QString out;
    out.reserve(32);
    for (const QChar ch : name) {
        if (out.size() >= 32)
            break;
        if (ch.isLetterOrNumber() || ch == QLatin1Char('_')) {
            out.append(ch);
        } else if (!out.endsWith(QLatin1Char('-'))) {
            out.append(QLatin1Char('-'));
        }
    }
    while (out.startsWith(QLatin1Char('-')))
        out.remove(0, 1);
    while (out.endsWith(QLatin1Char('-')))
        out.chop(1);
    if (out.isEmpty())
        out = QStringLiteral("iso");
    return out;
}

bool prepareMountPoint(const QString &mp)
{
    struct stat st {};
    if (lstatPath(mp, &st)) {
        if (!S_ISDIR(st.st_mode) || st.st_uid != ::geteuid())
            return false;
        if (anyMountAt(readMountInfo(), mp))
            return false;
        if (!dirIsEmpty(mp))
            return false;
        const QByteArray enc = QFile::encodeName(mp);
        if ((st.st_mode & 0777) != 0700)
            ::chmod(enc.constData(), 0700);
        return true;
    }
    if (errno != ENOENT)
        return false;
    const QByteArray enc = QFile::encodeName(mp);
    if (::mkdir(enc.constData(), 0700) != 0)
        return false;
    if (!lstatPath(mp, &st) || !S_ISDIR(st.st_mode) || st.st_uid != ::geteuid())
        return false;
    return true;
}

QString readFileText(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromLocal8Bit(f.readAll());
}

ProcResult runProcess(const QString &program, const QStringList &args, int timeoutMs)
{
    ProcResult r;
    if (program.isEmpty()) {
        r.error = QStringLiteral("programa vacío");
        return r;
    }
    QTemporaryFile errFile(QDir::tempPath() + QStringLiteral("/archivos-iso-err-XXXXXX"));
    errFile.setAutoRemove(true);
    if (!errFile.open()) {
        r.error = QStringLiteral("no se pudo crear un archivo temporal para stderr");
        return r;
    }
    const QString errPath = errFile.fileName();
    errFile.close();

    QProcess proc;
    proc.setProgram(program);
    proc.setArguments(args);
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    proc.setStandardOutputFile(QProcess::nullDevice());
    proc.setStandardErrorFile(errPath);
    proc.start();
    if (!proc.waitForStarted(5000)) {
        r.error = QStringLiteral("no se pudo iniciar %1").arg(QFileInfo(program).fileName());
        return r;
    }
    r.started = true;
    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(1000);
        r.error = QStringLiteral("%1 no terminó a tiempo (%2 ms)").arg(QFileInfo(program).fileName()).arg(timeoutMs);
        r.stderrText = readFileText(errPath).trimmed();
        return r;
    }
    r.finished = true;
    r.exitCode = proc.exitCode();
    r.stderrText = readFileText(errPath).trimmed();
    return r;
}

QString findFusermount()
{
    const QString f = QStandardPaths::findExecutable(QStringLiteral("fusermount"));
    if (!f.isEmpty())
        return f;
    return QStandardPaths::findExecutable(QStringLiteral("fusermount3"));
}

bool waitMountGone(const QString &mountPoint, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    for (;;) {
        if (!anyMountAt(readMountInfo(), mountPoint))
            return true;
        if (timer.elapsed() >= timeoutMs)
            return false;
        QThread::msleep(25);
    }
}

bool runFusermount(const QString &mountPoint, bool lazy, QString *error)
{
    const QString exe = findFusermount();
    if (exe.isEmpty()) {
        if (error)
            *error = QStringLiteral("no se encontró fusermount ni fusermount3");
        return false;
    }
    const QStringList args = lazy ? QStringList{QStringLiteral("-uz"), mountPoint}
                                  : QStringList{QStringLiteral("-u"), mountPoint};
    const ProcResult pr = runProcess(exe, args, 8000);
    const QString name = QFileInfo(exe).fileName();
    if (!pr.started) {
        if (error)
            *error = QStringLiteral("no se pudo iniciar %1: %2").arg(name, pr.error);
        return false;
    }
    if (!pr.finished) {
        if (error)
            *error = QStringLiteral("%1 no terminó a tiempo").arg(name);
        return false;
    }
    if (pr.exitCode != 0) {
        if (error) {
            const QString detail = pr.stderrText.simplified();
            *error = detail.isEmpty() ? QStringLiteral("%1 terminó con código %2").arg(name).arg(pr.exitCode) : detail;
        }
        return false;
    }
    return true;
}

// Desmonta un punto de montaje con fusermount -u; si está ocupado y falla,
// reintenta con desmontaje lazy (-uz), seguro para un montaje de solo lectura,
// y verifica siempre que desaparezca de /proc/self/mountinfo.
bool unmountMountPoint(const QString &mountPoint, QString *error)
{
    QString firstErr;
    const bool firstOk = runFusermount(mountPoint, false, &firstErr);
    if (firstOk) {
        if (waitMountGone(mountPoint, 1500))
            return true;
    } else if (!anyMountAt(readMountInfo(), mountPoint)) {
        return true;
    }

    QString lazyErr;
    const bool lazyOk = runFusermount(mountPoint, true, &lazyErr);
    if (lazyOk && waitMountGone(mountPoint, 2500))
        return true;

    if (error) {
        if (!lazyErr.isEmpty())
            *error = lazyErr;
        else if (!firstErr.isEmpty())
            *error = firstErr;
        else
            *error = QStringLiteral("el punto de montaje sigue apareciendo en /proc/self/mountinfo");
    }
    return false;
}

QString failDetail(const QString &stderrText)
{
    QString detail = stderrText.trimmed();
    detail.replace(QLatin1Char('\n'), QStringLiteral(" · "));
    return detail;
}

} // namespace

IsoManager::IsoManager(QObject *parent)
    : QObject(parent)
{
    cleanupOrphans();
}

IsoManager::~IsoManager()
{
    QSignalBlocker blocker(this);
    unmountAll();
    // Si algo no se pudo desmontar, soltamos los locks para que el próximo
    // arranque pueda limpiar el montaje huérfano.
    for (int i = m_mounts.size() - 1; i >= 0; --i) {
        const Record &rec = m_mounts.at(i);
        if (!rec.lockPath.isEmpty())
            QFile::remove(rec.lockPath);
        if (rec.lockFd >= 0)
            ::close(rec.lockFd);
    }
    m_mounts.clear();
}

QString IsoManager::mountBaseDir()
{
    const QStringList candidates = candidateBaseDirs();
    for (const QString &c : candidates) {
        if (safeOwnedDir(c))
            return c;
    }
    return candidates.isEmpty() ? QString() : candidates.first();
}

bool IsoManager::isIsoPath(const QString &path)
{
    if (path.isEmpty())
        return false;
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile())
        return false;
    if (fi.suffix().compare(QLatin1String("iso"), Qt::CaseInsensitive) == 0)
        return true;
    // Firma ISO9660 ("CD001") o UDF (BEA01/NSR02/NSR03 en el área de reconocimiento de volúmenes).
    const ImageSignatures sig = detectImageSignatures(path);
    return sig.iso9660 || sig.udf;
}

void IsoManager::reportError(QString *errorOut, const QString &message)
{
    if (errorOut)
        *errorOut = message;
    Q_EMIT error(message);
}

int IsoManager::findIsoIndex(const QString &normalizedIso) const
{
    for (int i = 0; i < m_mounts.size(); ++i) {
        if (m_mounts.at(i).info.isoPath == normalizedIso)
            return i;
    }
    return -1;
}

void IsoManager::releaseRecord(int index, bool removeMountDir)
{
    if (index < 0 || index >= m_mounts.size())
        return;
    const Record rec = m_mounts.at(index);
    if (removeMountDir)
        removeEmptyDir(rec.info.mountPoint);
    if (!rec.lockPath.isEmpty())
        QFile::remove(rec.lockPath);
    if (rec.lockFd >= 0)
        ::close(rec.lockFd);
    m_mounts.removeAt(index);
}

void IsoManager::cleanupStaleRecord(int index)
{
    if (index < 0 || index >= m_mounts.size())
        return;
    const Record rec = m_mounts.at(index);
    const QVector<MountEntry> entries = readMountInfo();
    if (findFuseIsoMount(entries, rec.info.mountPoint))
        return; // el montaje fuseiso sigue vivo
    const bool foreignMount = anyMountAt(entries, rec.info.mountPoint);
    if (!foreignMount)
        removeEmptyDir(rec.info.mountPoint);
    if (!rec.lockPath.isEmpty())
        QFile::remove(rec.lockPath);
    if (rec.lockFd >= 0)
        ::close(rec.lockFd);
    m_mounts.removeAt(index);
}

bool IsoManager::ensureBaseAndLocksDir(QString *locksDir)
{
    const QStringList candidates = candidateBaseDirs();
    for (const QString &base : candidates) {
        if (!ensureOwnedDir0700(base))
            continue;
        const QString ld = base + QStringLiteral("/.locks");
        if (!ensureOwnedDir0700(ld))
            continue;
        if (locksDir)
            *locksDir = ld;
        return true;
    }
    return false;
}

void IsoManager::cleanupOrphans()
{
    const QVector<MountEntry> entries = readMountInfo();
    for (const QString &base : candidateBaseDirs()) {
        if (!safeOwnedDir(base))
            continue;
        const QString locksDir = base + QStringLiteral("/.locks");
        if (!ensureOwnedDir0700(locksDir))
            continue;
        const QDir dir(base);
        const QStringList names = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
        for (const QString &name : names) {
            if (name.startsWith(QLatin1Char('.')))
                continue;
            const QString mp = dir.filePath(name);
            struct stat st {};
            if (!lstatPath(mp, &st))
                continue;
            if (!S_ISDIR(st.st_mode))
                continue; // symlinks y archivos se ignoran

            bool mountedAnything = false;
            bool mountedFuseIso = false;
            for (const MountEntry &e : entries) {
                if (e.mountPoint != mp)
                    continue;
                mountedAnything = true;
                if (isFuseIsoEntry(e))
                    mountedFuseIso = true;
                break;
            }
            if (mountedAnything && !mountedFuseIso)
                continue; // hay algo ajeno montado acá: no lo tocamos
            if (!mountedAnything && st.st_uid != ::geteuid())
                continue; // directorio sin montar de otro usuario: no lo tocamos

            const QString lockPath = locksDir + QLatin1Char('/') + name + QStringLiteral(".lock");
            struct stat lst {};
            const bool lockFileExisted = lstatPath(lockPath, &lst) && S_ISREG(lst.st_mode) && lst.st_uid == ::geteuid();
            // Un montaje fuseiso sólo se considera huérfano nuestro si existe el
            // archivo de lock que crea mountIso (evita tocar montajes ajenos).
            if (mountedFuseIso && !lockFileExisted)
                continue;

            // Si otra instancia viva tiene el lock, no es huérfano: no lo tocamos.
            const int fd = openAndLock(lockPath, false);
            if (fd < 0)
                continue;

            if (mountedFuseIso)
                unmountMountPoint(mp, nullptr);
            // Releer: pudo seguir montado si estaba ocupado (no lo forzamos más).
            const bool stillMounted = anyMountAt(readMountInfo(), mp);
            if (!stillMounted)
                removeEmptyDir(mp);
            if (!stillMounted) {
                QFile::remove(lockPath);
                ::close(fd);
            } else {
                // Soltamos el lock pero conservamos el archivo para reintentar.
                ::close(fd);
            }
        }
    }
}

QString IsoManager::mountIso(const QString &isoPath, QString *error)
{
    if (error)
        error->clear();
    if (isoPath.trimmed().isEmpty()) {
        const QString msg = QStringLiteral("La ruta del ISO está vacía");
        reportError(error, msg);
        return QString();
    }
    const QFileInfo fiIn(isoPath);
    if (!fiIn.exists()) {
        const QString msg = QStringLiteral("El archivo no existe: %1").arg(isoPath);
        reportError(error, msg);
        return QString();
    }
    if (!fiIn.isFile()) {
        const QString msg = QStringLiteral("No es un archivo regular: %1").arg(isoPath);
        reportError(error, msg);
        return QString();
    }
    if (!isIsoPath(isoPath)) {
        const QString msg = QStringLiteral("El archivo no parece una imagen ISO (.iso o firma ISO9660): %1").arg(isoPath);
        reportError(error, msg);
        return QString();
    }

    const QString canon = normalizeIsoPath(isoPath);
    const QFileInfo canonFi(canon);

    int existingIdx = findIsoIndex(canon);
    if (existingIdx >= 0) {
        const Record &rec = m_mounts.at(existingIdx);
        if (findFuseIsoMount(readMountInfo(), rec.info.mountPoint))
            return rec.info.mountPoint; // ya montado: mismo punto, sin señales
        cleanupStaleRecord(existingIdx); // registro viejo de un montaje externo desmontado
    }

    // Las imágenes UDF puras (p. ej. ISOs creadas con UltraISO sin área ISO9660)
    // no las puede montar fuseiso; usamos nuestro servidor FUSE archivos-udffuse.
    const ImageSignatures imgSig = detectImageSignatures(canon);
    const bool useUdfFuse = imgSig.udf && !imgSig.iso9660;
    QString engineExe;
    QString engineLabel;
    if (useUdfFuse) {
        engineExe = findUdfFuseHelper();
        engineLabel = QStringLiteral("archivos-udffuse");
        if (engineExe.isEmpty()) {
            const QString msg = QStringLiteral("No se encontró el programa archivos-udffuse para montar imágenes UDF");
            reportError(error, msg);
            return QString();
        }
    } else {
        engineExe = QStandardPaths::findExecutable(QStringLiteral("fuseiso"));
        engineLabel = QStringLiteral("fuseiso");
        if (engineExe.isEmpty()) {
            const QString msg = QStringLiteral("No se encontró el programa fuseiso (instalá el paquete fuseiso)");
            reportError(error, msg);
            return QString();
        }
    }

    QString locksDir;
    if (!ensureBaseAndLocksDir(&locksDir)) {
        const QString msg = QStringLiteral("No se pudo crear un directorio base seguro para los puntos de montaje");
        reportError(error, msg);
        return QString();
    }
    const QString base = QFileInfo(locksDir).absolutePath();

    const QString displayName = (canonFi.suffix().compare(QLatin1String("iso"), Qt::CaseInsensitive) == 0
                                 && !canonFi.completeBaseName().isEmpty())
        ? canonFi.completeBaseName()
        : canonFi.fileName();
    const QString slug = makeSlug(displayName);
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(canon.toUtf8(), QCryptographicHash::Sha1).toHex().left(10));

    for (int attempt = 1; attempt <= 50; ++attempt) {
        const QString dirName = attempt == 1
            ? QStringLiteral("%1-%2").arg(slug, hash)
            : QStringLiteral("%1-%2-%3").arg(slug, hash).arg(attempt);
        const QString lockPath = locksDir + QLatin1Char('/') + dirName + QStringLiteral(".lock");
        struct stat lockSt {};
        const bool lockExisted = lstatPath(lockPath, &lockSt) && S_ISREG(lockSt.st_mode);
        const int lockFd = openAndLock(lockPath, false);
        if (lockFd < 0)
            continue; // otra instancia viva usa este punto: probamos el siguiente

        const QString mountPoint = base + QLatin1Char('/') + dirName;
        if (!prepareMountPoint(mountPoint)) {
            // Si el lock ya existía (p. ej. montaje huérfano en ese punto), no lo
            // borramos: cleanupOrphans lo necesita para identificar el huérfano.
            if (!lockExisted)
                QFile::remove(lockPath);
            ::close(lockFd);
            continue;
        }

        // fuseiso: -n (no tocar ~/.mtab.fuseiso) y -o ro (solo lectura).
        // archivos-udffuse: (imagen, mountPoint); el helper agrega ro/subtype/fsname.
        QStringList args;
        if (useUdfFuse)
            args = {canon, mountPoint};
        else
            args = {QStringLiteral("-n"), canon, mountPoint, QStringLiteral("-o"), QStringLiteral("ro")};
        const ProcResult pr = runProcess(engineExe, args, 10000);
        auto abortMount = [&](const QString &msg) -> QString {
            removeEmptyDir(mountPoint);
            QFile::remove(lockPath);
            ::close(lockFd);
            reportError(error, msg);
            return QString();
        };

        if (!pr.started)
            return abortMount(QStringLiteral("No se pudo iniciar %1: %2").arg(engineLabel, pr.error));
        if (!pr.finished)
            return abortMount(QStringLiteral("%1 no terminó a tiempo: %2").arg(engineLabel, pr.error));
        if (pr.exitCode != 0) {
            const QString detail = failDetail(pr.stderrText);
            return abortMount(detail.isEmpty()
                                  ? QStringLiteral("%1 falló (código %2)").arg(engineLabel).arg(pr.exitCode)
                                  : QStringLiteral("%1 falló (código %2): %3").arg(engineLabel).arg(pr.exitCode).arg(detail));
        }

        // Verificar que el montaje exista y sea fuseiso (con margen chico por si
        // el daemon tarda en registrarse en mountinfo).
        MountEntry entry;
        bool mounted = false;
        QElapsedTimer timer;
        timer.start();
        for (;;) {
            const QVector<MountEntry> entries = readMountInfo();
            if (findFuseIsoMount(entries, mountPoint, &entry)) {
                mounted = true;
                break;
            }
            if (anyMountAt(entries, mountPoint))
                break; // montado algo que no es fuseiso: no lo aceptamos
            if (timer.elapsed() >= 1500)
                break;
            QThread::msleep(25);
        }
        if (!mounted) {
            removeEmptyDir(mountPoint);
            QFile::remove(lockPath);
            ::close(lockFd);
            const QString msg = QStringLiteral("%1 terminó pero el punto de montaje no aparece como montaje FUSE (%1) en /proc/self/mountinfo: %2")
                                    .arg(engineLabel, engineLabel, mountPoint);
            reportError(error, msg);
            // Por si quedó algo montado a medias, intentamos limpiarlo sin bloquear.
            if (anyMountAt(readMountInfo(), mountPoint))
                unmountMountPoint(mountPoint, nullptr);
            return QString();
        }
        if (!entryIsReadOnly(entry)) {
            QString ignored;
            unmountMountPoint(mountPoint, &ignored);
            removeEmptyDir(mountPoint);
            QFile::remove(lockPath);
            ::close(lockFd);
            const QString msg = QStringLiteral("%1 montó la imagen sin la opción ro; montaje cancelado por seguridad").arg(engineLabel);
            reportError(error, msg);
            return QString();
        }
        if (!QFileInfo(mountPoint).isDir() || !QFileInfo(mountPoint).isReadable()) {
            QString ignored;
            unmountMountPoint(mountPoint, &ignored);
            removeEmptyDir(mountPoint);
            QFile::remove(lockPath);
            ::close(lockFd);
            const QString msg = QStringLiteral("El punto de montaje no quedó legible tras montar: %1").arg(mountPoint);
            reportError(error, msg);
            return QString();
        }

        Record rec;
        rec.info.isoPath = canon;
        rec.info.mountPoint = mountPoint;
        rec.info.name = displayName;
        rec.info.readOnly = true;
        rec.info.sizeBytes = qulonglong(canonFi.size());
        rec.lockPath = lockPath;
        rec.lockFd = lockFd; // se mantiene abierto mientras el montaje viva
        rec.dirName = dirName;
        m_mounts.append(rec);
        Q_EMIT isoMounted(rec.info.isoPath, rec.info.mountPoint);
        Q_EMIT mountsChanged();
        return mountPoint;
    }

    const QString msg = QStringLiteral("No se encontró un punto de montaje libre para %1").arg(displayName);
    reportError(error, msg);
    return QString();
}

bool IsoManager::unmountIso(const QString &isoPath, QString *error)
{
    if (error)
        error->clear();
    const QString canon = normalizeIsoPath(isoPath);
    const int idx = findIsoIndex(canon);
    if (idx < 0) {
        const QString msg = QStringLiteral("El ISO no está montado: %1").arg(isoPath);
        reportError(error, msg);
        return false;
    }
    const QString isoStored = m_mounts.at(idx).info.isoPath;
    const QString mountPoint = m_mounts.at(idx).info.mountPoint;

    const QVector<MountEntry> entries = readMountInfo();
    bool mountedHere = false;
    bool fuseIsoHere = false;
    for (const MountEntry &e : entries) {
        if (e.mountPoint != mountPoint)
            continue;
        mountedHere = true;
        fuseIsoHere = isFuseIsoEntry(e);
        break;
    }
    if (mountedHere) {
        if (!fuseIsoHere) {
            const QString msg = QStringLiteral("No se pudo desmontar %1: hay un montaje ajeno en %2").arg(isoStored, mountPoint);
            reportError(error, msg);
            return false;
        }
        QString ferr;
        if (!unmountMountPoint(mountPoint, &ferr)) {
            const QString msg = QStringLiteral("No se pudo desmontar %1: %2")
                                    .arg(QFileInfo(isoStored).fileName(),
                                         ferr.isEmpty() ? QStringLiteral("error desconocido") : ferr);
            reportError(error, msg);
            return false;
        }
    }

    releaseRecord(idx, true);
    Q_EMIT isoUnmounted(isoStored);
    Q_EMIT mountsChanged();
    return true;
}

bool IsoManager::unmountAll()
{
    bool allOk = true;
    const QVector<QString> paths = [this]() {
        QVector<QString> out;
        out.reserve(m_mounts.size());
        for (const Record &rec : m_mounts)
            out.append(rec.info.isoPath);
        return out;
    }();
    for (const QString &iso : paths) {
        QString err;
        if (!unmountIso(iso, &err))
            allOk = false;
    }
    return allOk;
}

bool IsoManager::isMounted(const QString &isoPath) const
{
    const QString canon = normalizeIsoPath(isoPath);
    const int idx = findIsoIndex(canon);
    if (idx < 0)
        return false;
    return findFuseIsoMount(readMountInfo(), m_mounts.at(idx).info.mountPoint);
}

QString IsoManager::mountPointFor(const QString &isoPath) const
{
    const QString canon = normalizeIsoPath(isoPath);
    const int idx = findIsoIndex(canon);
    if (idx < 0)
        return QString();
    const QString mp = m_mounts.at(idx).info.mountPoint;
    if (!findFuseIsoMount(readMountInfo(), mp))
        return QString();
    return mp;
}

QVector<IsoMount> IsoManager::mounts() const
{
    QVector<IsoMount> out;
    const QVector<MountEntry> entries = readMountInfo();
    for (const Record &rec : m_mounts) {
        if (findFuseIsoMount(entries, rec.info.mountPoint))
            out.append(rec.info);
    }
    return out;
}
