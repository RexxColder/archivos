#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>

#include <cstring>
#include <unistd.h>

#include "isomanager.h"
#include "miniiso.h"

namespace {

int g_pass = 0;
int g_fail = 0;

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

void check(bool cond, const QString &label)
{
    if (cond) {
        ++g_pass;
        out() << "  [OK]   " << label << "\n";
    } else {
        ++g_fail;
        out() << "  [FAIL] " << label << "\n";
    }
    out().flush();
}

void section(const QString &title)
{
    out() << "\n== " << title << " ==\n";
    out().flush();
}

int finishTest()
{
    out() << "\nRESUMEN: " << g_pass << " OK, " << g_fail << " fallos\n";
    out().flush();
    return g_fail == 0 ? 0 : 1;
}

// --- Lectura directa de /proc/self/mountinfo para verificar desde el test ---

struct MiEntry {
    QString mountPoint;
    QString fsType;
    QString source;
    QString mountOptions;
    QString superOptions;
};

QString miDecode(QString s)
{
    s.replace(QLatin1String("\\040"), QStringLiteral(" "));
    s.replace(QLatin1String("\\011"), QStringLiteral("\t"));
    s.replace(QLatin1String("\\012"), QStringLiteral("\n"));
    s.replace(QLatin1String("\\134"), QStringLiteral("\\"));
    return s;
}

QVector<MiEntry> readMi()
{
    QVector<MiEntry> result;
    QFile f(QStringLiteral("/proc/self/mountinfo"));
    if (!f.open(QIODevice::ReadOnly))
        return result;
    const QList<QByteArray> lines = f.readAll().split('\n');
    for (const QByteArray &raw : lines) {
        if (raw.isEmpty())
            continue;
        const QStringList fields = QString::fromUtf8(raw).split(QLatin1Char(' '));
        if (fields.size() < 10)
            continue;
        const int sep = int(fields.indexOf(QStringLiteral("-")));
        if (sep < 0 || sep + 3 >= fields.size())
            continue;
        MiEntry e;
        e.mountPoint = miDecode(fields.at(4));
        e.mountOptions = fields.at(5);
        e.fsType = fields.at(sep + 1);
        e.source = miDecode(fields.at(sep + 2));
        e.superOptions = fields.at(sep + 3);
        result.append(e);
    }
    return result;
}

bool hasOpt(const QString &opts, const QString &opt)
{
    return opts.split(QLatin1Char(',')).contains(opt);
}

bool hasFuseIsoMount(const QString &mountPoint, bool *roOut = nullptr, MiEntry *entryOut = nullptr)
{
    const QVector<MiEntry> entries = readMi();
    for (const MiEntry &e : entries) {
        if (e.mountPoint != mountPoint)
            continue;
        const bool fuseIso = e.fsType.contains(QLatin1String("fuseiso"), Qt::CaseInsensitive)
            || e.source == QLatin1String("fuseiso");
        if (entryOut)
            *entryOut = e;
        if (fuseIso) {
            if (roOut)
                *roOut = hasOpt(e.mountOptions, QStringLiteral("ro")) || hasOpt(e.superOptions, QStringLiteral("ro"));
            return true;
        }
    }
    return false;
}

bool anyMountAt(const QString &mountPoint)
{
    const QVector<MiEntry> entries = readMi();
    for (const MiEntry &e : entries) {
        if (e.mountPoint == mountPoint)
            return true;
    }
    return false;
}

QStringList nonDotDirs(const QString &path)
{
    QStringList out;
    if (!QFileInfo(path).isDir())
        return out;
    const QStringList entries = QDir(path).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    for (const QString &e : entries) {
        if (!e.startsWith(QLatin1Char('.')))
            out.append(e);
    }
    return out;
}

QStringList listRoot(const QString &path)
{
    return QDir(path).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
}

bool containsName(const QStringList &names, const QString &name)
{
    return names.contains(name);
}

struct SignalCounts {
    int mounted = 0;
    int unmounted = 0;
    int changed = 0;
    int errors = 0;
    QString lastMountedIso;
    QString lastMountedPoint;
    QString lastUnmountedIso;
    QString lastError;
};

void connectCounts(IsoManager &mgr, SignalCounts &c)
{
    QObject::connect(&mgr, &IsoManager::isoMounted, &mgr, [&c](const QString &iso, const QString &mp) {
        ++c.mounted;
        c.lastMountedIso = iso;
        c.lastMountedPoint = mp;
    });
    QObject::connect(&mgr, &IsoManager::isoUnmounted, &mgr, [&c](const QString &iso) {
        ++c.unmounted;
        c.lastUnmountedIso = iso;
    });
    QObject::connect(&mgr, &IsoManager::mountsChanged, &mgr, [&c]() { ++c.changed; });
    QObject::connect(&mgr, &IsoManager::error, &mgr, [&c](const QString &msg) {
        ++c.errors;
        c.lastError = msg;
    });
}

bool testWritesFail(const QString &mountPoint, const QString &tag)
{
    bool allFailed = true;

    QFile newFile(mountPoint + QStringLiteral("/archivos-iso-test-escritura.tmp"));
    const bool createOpened = newFile.open(QIODevice::WriteOnly | QIODevice::NewOnly);
    const QString createErr = createOpened ? QString() : newFile.errorString();
    if (createOpened) {
        newFile.write("x");
        newFile.close();
        QFile::remove(mountPoint + QStringLiteral("/archivos-iso-test-escritura.tmp"));
    }
    check(!createOpened, QStringLiteral("%1: crear archivo falla (%2)").arg(tag, createErr));
    allFailed = allFailed && !createOpened;

    const bool mkdirOk = QDir(mountPoint).mkdir(QStringLiteral("archivos-iso-test-dir"));
    if (mkdirOk)
        QDir(mountPoint).rmdir(QStringLiteral("archivos-iso-test-dir"));
    check(!mkdirOk, QStringLiteral("%1: mkdir falla").arg(tag));
    allFailed = allFailed && !mkdirOk;

    QFile existing(mountPoint + QStringLiteral("/hola.txt"));
    const bool existingOpened = existing.open(QIODevice::WriteOnly | QIODevice::Append);
    if (existingOpened)
        existing.close();
    check(!existingOpened, QStringLiteral("%1: abrir hola.txt para escritura falla").arg(tag));
    allFailed = allFailed && !existingOpened;

    return allFailed;
}

int runAll()
{
    section(QStringLiteral("Detección / preparación"));
    QTemporaryDir temp;
    check(temp.isValid(), QStringLiteral("directorio temporal propio: %1").arg(temp.path()));
    if (!temp.isValid())
        return finishTest();

    // Dos ISO9660 sintéticas: la segunda con espacios, apóstrofo y corchetes en el nombre.
    const QString iso1 = temp.filePath(QStringLiteral("iso-1.iso"));
    const QString iso2 = temp.filePath(QStringLiteral("Mi ISO 'Demo' [1].iso"));
    check(miniiso::writeMiniIso(iso1), QStringLiteral("ISO de prueba 1 generada: %1").arg(iso1));
    check(miniiso::writeMiniIso(iso2), QStringLiteral("ISO de prueba 2 generada: %1").arg(iso2));
    const QFileInfo fi1(iso1);
    const QFileInfo fi2(iso2);
    if (!fi1.isFile() || !fi2.isFile()) {
        out() << "  No se pudieron generar los ISOs de prueba; abortando.\n";
        return finishTest();
    }
    const QString canon1 = fi1.canonicalFilePath();
    const QString canon2 = fi2.canonicalFilePath();

    {
        QFile f(temp.filePath(QStringLiteral("nota.txt")));
        check(f.open(QIODevice::WriteOnly) && f.write("no soy un iso\n") > 0, QStringLiteral("nota.txt creado"));
    }
    {
        QFile f(temp.filePath(QStringLiteral("falso.iso")));
        check(f.open(QIODevice::WriteOnly) && f.write("no soy un iso\n") > 0, QStringLiteral("falso.iso creado"));
    }
    {
        QFile f(temp.filePath(QStringLiteral("corrupto.iso")));
        const QByteArray zeros(64 * 1024, '\0');
        check(f.open(QIODevice::WriteOnly) && f.write(zeros) == zeros.size(), QStringLiteral("corrupto.iso (64 KiB ceros) creado"));
    }
    check(QDir(temp.path()).mkdir(QStringLiteral("carpeta.iso")), QStringLiteral("carpeta con nombre .iso creada"));
    const bool linkOk = QFile::link(iso1, temp.filePath(QStringLiteral("sin_extension")));
    check(linkOk, QStringLiteral("symlink sin extensión al ISO de prueba creado"));

    check(IsoManager::isIsoPath(iso1), QStringLiteral("isIsoPath(ISO de prueba) == true"));
    check(IsoManager::isIsoPath(temp.filePath(QStringLiteral("falso.iso"))), QStringLiteral("isIsoPath(falso.iso) == true por extensión"));
    check(!IsoManager::isIsoPath(temp.filePath(QStringLiteral("nota.txt"))), QStringLiteral("isIsoPath(nota.txt) == false"));
    check(!IsoManager::isIsoPath(temp.path()), QStringLiteral("isIsoPath(directorio) == false"));
    check(!IsoManager::isIsoPath(temp.filePath(QStringLiteral("no-existe.iso"))), QStringLiteral("isIsoPath(inexistente) == false"));
    if (linkOk)
        check(IsoManager::isIsoPath(temp.filePath(QStringLiteral("sin_extension"))),
              QStringLiteral("isIsoPath(sin_extension) == true por firma CD001 en 0x8001"));
    out() << "  Base de montaje: " << IsoManager::mountBaseDir() << "\n";
    out().flush();

    IsoManager mgr;
    SignalCounts sig;
    connectCounts(mgr, sig);
    check(mgr.mounts().isEmpty(), QStringLiteral("IsoManager arranca sin montajes"));

    section(QStringLiteral("Errores de montaje"));
    {
        QString err;
        const QString mp = mgr.mountIso(QString(), &err);
        check(mp.isEmpty() && !err.isEmpty(), QStringLiteral("ruta vacía -> error: %1").arg(err));
    }
    {
        QString err;
        const int before = sig.errors;
        const QString mp = mgr.mountIso(temp.filePath(QStringLiteral("no-existe.iso")), &err);
        check(mp.isEmpty() && !err.isEmpty() && sig.errors == before + 1,
              QStringLiteral("inexistente -> error + señal error: %1").arg(err));
    }
    {
        QString err;
        const QString mp = mgr.mountIso(temp.filePath(QStringLiteral("carpeta.iso")), &err);
        check(mp.isEmpty() && err.contains(QStringLiteral("regular")),
              QStringLiteral("directorio .iso -> error: %1").arg(err));
    }
    {
        QString err;
        const QString mp = mgr.mountIso(temp.filePath(QStringLiteral("nota.txt")), &err);
        check(mp.isEmpty() && !err.isEmpty(), QStringLiteral("no-ISO -> error: %1").arg(err));
    }
    {
        QString err;
        const QString mp = mgr.mountIso(temp.filePath(QStringLiteral("falso.iso")), &err);
        check(mp.isEmpty() && err.contains(QStringLiteral("fuseiso"), Qt::CaseInsensitive),
              QStringLiteral(".iso falso -> error de fuseiso con stderr: %1").arg(err));
    }
    {
        QString err;
        const QString mp = mgr.mountIso(temp.filePath(QStringLiteral("corrupto.iso")), &err);
        check(mp.isEmpty() && err.contains(QStringLiteral("fuseiso"), Qt::CaseInsensitive),
              QStringLiteral(".iso corrupto (64 KiB ceros) -> error de fuseiso: %1").arg(err));
    }
    check(mgr.mounts().isEmpty(), QStringLiteral("tras errores no quedan montajes registrados"));
    check(nonDotDirs(IsoManager::mountBaseDir()).isEmpty(),
          QStringLiteral("tras errores no quedan directorios de montaje en la base"));
    out().flush();

    section(QStringLiteral("Montaje ISO 1 (ISO9660 de prueba)"));
    QString err;
    QElapsedTimer timer;
    timer.start();
    const QString mp1 = mgr.mountIso(iso1, &err);
    const qint64 ms1 = timer.elapsed();
    check(!mp1.isEmpty(), QStringLiteral("mountIso devolvió punto de montaje: %1%2")
                              .arg(mp1, mp1.isEmpty() ? QStringLiteral(" · error: ") + err : QString()));
    if (mp1.isEmpty())
        return finishTest();
    out() << "  Tiempo de montaje ISO 1: " << ms1 << " ms\n";
    out() << "  mountPoint: " << mp1 << "\n";
    out().flush();

    check(err.isEmpty(), QStringLiteral("sin error"));
    check(mgr.isMounted(iso1), QStringLiteral("isMounted(ISO 1) == true"));
    check(mgr.mountPointFor(iso1) == mp1, QStringLiteral("mountPointFor(ISO 1) coincide"));
    check(mp1.startsWith(IsoManager::mountBaseDir() + QLatin1Char('/')),
          QStringLiteral("mountPoint está dentro de la base propia"));
    check(QFileInfo(mp1).isDir() && QFileInfo(mp1).isReadable(), QStringLiteral("mountPoint es directorio legible"));

    bool ro1 = false;
    MiEntry mi1;
    const bool miOk1 = hasFuseIsoMount(mp1, &ro1, &mi1);
    check(miOk1, QStringLiteral("mountinfo tiene %1 como %2 (source %3)").arg(mp1, mi1.fsType, mi1.source));
    check(ro1, QStringLiteral("mountinfo incluye opción ro (mountOptions=%1, superOptions=%2)")
                   .arg(mi1.mountOptions, mi1.superOptions));

    const QVector<IsoMount> list1 = mgr.mounts();
    check(list1.size() == 1, QStringLiteral("mounts() tiene 1 entrada"));
    if (!list1.isEmpty()) {
        const IsoMount &im = list1.first();
        check(im.isoPath == canon1, QStringLiteral("IsoMount.isoPath == ruta canónica"));
        check(im.mountPoint == mp1, QStringLiteral("IsoMount.mountPoint correcto"));
        check(im.name == fi1.completeBaseName(), QStringLiteral("IsoMount.name == \"%1\"").arg(im.name));
        check(im.readOnly, QStringLiteral("IsoMount.readOnly == true"));
        check(im.sizeBytes == qulonglong(fi1.size()), QStringLiteral("IsoMount.sizeBytes == %1").arg(im.sizeBytes));
    }

    const QStringList root1 = listRoot(mp1);
    out() << "  Raíz ISO 1 (" << root1.size() << " entradas): " << root1.join(QStringLiteral(", ")) << "\n";
    check(containsName(root1, QStringLiteral("hola.txt")), QStringLiteral("raíz ISO 1 contiene hola.txt"));
    {
        QFile f(mp1 + QStringLiteral("/hola.txt"));
        const bool ok = f.open(QIODevice::ReadOnly);
        const QByteArray data = f.readAll();
        check(ok && data == QByteArray("hola mundo\n"), QStringLiteral("lectura real de hola.txt: %1")
                                                              .arg(QString::fromLatin1(data).trimmed()));
    }
    testWritesFail(mp1, QStringLiteral("ISO 1"));
    check(sig.mounted == 1 && sig.changed == 1 && sig.lastMountedPoint == mp1 && sig.lastMountedIso == canon1,
          QStringLiteral("señales isoMounted/mountsChanged emitidas (%1/%2)").arg(sig.mounted).arg(sig.changed));
    out().flush();

    section(QStringLiteral("Doble mount del mismo ISO"));
    timer.restart();
    err.clear();
    const QString mp1b = mgr.mountIso(iso1, &err);
    const qint64 msDouble = timer.elapsed();
    check(mp1b == mp1, QStringLiteral("segundo mountIso devuelve el mismo punto (%1 ms)").arg(msDouble));
    check(err.isEmpty(), QStringLiteral("sin error en doble mount"));
    check(mgr.mounts().size() == 1, QStringLiteral("mounts() sigue con 1 entrada"));
    check(sig.mounted == 1 && sig.changed == 1, QStringLiteral("no emite señales nuevas en doble mount"));

    section(QStringLiteral("Montaje ISO 2 (nombre con espacios, apóstrofo y corchetes)"));
    err.clear();
    timer.restart();
    const QString mp2 = mgr.mountIso(iso2, &err);
    const qint64 ms2 = timer.elapsed();
    check(!mp2.isEmpty(), QStringLiteral("mountIso ISO 2 ok: %1%2").arg(mp2, mp2.isEmpty() ? QStringLiteral(" · error: ") + err : QString()));
    if (mp2.isEmpty())
        return finishTest();
    out() << "  Tiempo de montaje ISO 2: " << ms2 << " ms\n";
    out() << "  mountPoint: " << mp2 << "\n";
    out().flush();

    check(mp2 != mp1, QStringLiteral("punto de montaje distinto al ISO 1"));
    check(!mp2.contains(QLatin1Char(' ')) && !mp2.contains(QLatin1Char('\'')),
          QStringLiteral("slug de mountPoint seguro (sin espacios ni apóstrofes)"));
    check(mgr.isMounted(iso2) && mgr.isMounted(iso1), QStringLiteral("ambos ISOs montados a la vez"));
    check(mgr.mounts().size() == 2, QStringLiteral("mounts() tiene 2 entradas"));
    const QVector<IsoMount> list2 = mgr.mounts();
    const IsoMount *imTH = nullptr;
    for (const IsoMount &im : list2) {
        if (im.mountPoint == mp2)
            imTH = &im;
    }
    check(imTH && imTH->name == fi2.completeBaseName(), QStringLiteral("IsoMount.name ISO 2 == \"%1\"")
                                                                   .arg(imTH ? imTH->name : QStringLiteral("(falta)")));
    check(imTH && imTH->isoPath == canon2 && imTH->readOnly && imTH->sizeBytes == qulonglong(fi2.size()),
          QStringLiteral("IsoMount ISO 2: isoPath canónico, readOnly, sizeBytes==%1").arg(fi2.size()));

    bool ro2 = false;
    MiEntry mi2;
    const bool miOk2 = hasFuseIsoMount(mp2, &ro2, &mi2);
    check(miOk2 && ro2, QStringLiteral("mountinfo ISO 2 fuseiso + ro (%1 %2)").arg(mi2.fsType, mi2.mountOptions));

    const QStringList root2 = listRoot(mp2);
    out() << "  Raíz ISO 2 (" << root2.size() << " entradas): " << root2.join(QStringLiteral(", ")) << "\n";
    check(containsName(root2, QStringLiteral("hola.txt")), QStringLiteral("raíz ISO 2 contiene hola.txt"));
    {
        QFile f(mp2 + QStringLiteral("/hola.txt"));
        const bool ok = f.open(QIODevice::ReadOnly);
        const QByteArray data = f.readAll();
        check(ok && data == QByteArray("hola mundo\n"), QStringLiteral("lectura real de hola.txt ISO 2: %1")
                                                              .arg(QString::fromLatin1(data).trimmed()));
    }
    testWritesFail(mp2, QStringLiteral("ISO 2"));
    check(sig.mounted == 2 && sig.changed == 2, QStringLiteral("señales de montaje acumuladas (%1/%2)").arg(sig.mounted).arg(sig.changed));
    check(hasFuseIsoMount(mp1) && hasFuseIsoMount(mp2), QStringLiteral("ambos siguen en mountinfo"));
    out().flush();

    section(QStringLiteral("Otra instancia viva no limpia mis montajes"));
    {
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--cleanup-only")});
        const bool started = child.waitForStarted(5000);
        const bool finished = started && child.waitForFinished(15000);
        check(started && finished && child.exitCode() == 0,
              QStringLiteral("hijo --cleanup-only terminó ok (%1)").arg(QString::fromLocal8Bit(child.readAllStandardError()).simplified()));
        check(mgr.isMounted(iso1) && mgr.isMounted(iso2) && mgr.mounts().size() == 2
                  && hasFuseIsoMount(mp1) && hasFuseIsoMount(mp2),
              QStringLiteral("el hijo no desmontó los ISOs de la instancia padre (flock)"));
    }

    section(QStringLiteral("Desmontaje ISO 1"));
    err.clear();
    timer.restart();
    const bool um1 = mgr.unmountIso(iso1, &err);
    const qint64 msUm1 = timer.elapsed();
    check(um1, QStringLiteral("unmountIso(ISO 1) ok (%1 ms) %2").arg(msUm1).arg(err));
    check(err.isEmpty(), QStringLiteral("sin error al desmontar ISO 1"));
    check(!mgr.isMounted(iso1), QStringLiteral("isMounted(ISO 1) == false"));
    check(mgr.mountPointFor(iso1).isEmpty(), QStringLiteral("mountPointFor(ISO 1) vacío"));
    check(mgr.mounts().size() == 1, QStringLiteral("mounts() tiene 1 entrada (queda ISO 2)"));
    check(!hasFuseIsoMount(mp1) && !anyMountAt(mp1), QStringLiteral("ISO 1 desapareció de /proc/self/mountinfo"));
    check(!QFileInfo::exists(mp1), QStringLiteral("directorio de montaje ISO 1 eliminado"));
    check(mgr.isMounted(iso2), QStringLiteral("ISO 2 sigue montado"));
    check(sig.unmounted == 1 && sig.changed == 3 && sig.lastUnmountedIso == canon1,
          QStringLiteral("señales isoUnmounted/mountsChanged (%1/%2)").arg(sig.unmounted).arg(sig.changed));
    {
        QString err2;
        const bool again = mgr.unmountIso(iso1, &err2);
        check(!again && !err2.isEmpty(), QStringLiteral("desmontar ISO 1 de nuevo -> error: %1").arg(err2));
    }
    out().flush();

    section(QStringLiteral("Desmontaje ISO 2"));
    err.clear();
    timer.restart();
    const bool um2 = mgr.unmountIso(iso2, &err);
    const qint64 msUm2 = timer.elapsed();
    check(um2, QStringLiteral("unmountIso(ISO 2) ok (%1 ms) %2").arg(msUm2).arg(err));
    check(!mgr.isMounted(iso2), QStringLiteral("isMounted(ISO 2) == false"));
    check(mgr.mounts().isEmpty(), QStringLiteral("mounts() vacío"));
    check(!hasFuseIsoMount(mp2) && !anyMountAt(mp2), QStringLiteral("ISO 2 desapareció de /proc/self/mountinfo"));
    check(!QFileInfo::exists(mp2), QStringLiteral("directorio de montaje ISO 2 eliminado"));
    check(nonDotDirs(IsoManager::mountBaseDir()).isEmpty(), QStringLiteral("base sin directorios de montaje residuales"));
    check(sig.unmounted == 2 && sig.changed == 4, QStringLiteral("señales acumuladas (%1/%2)").arg(sig.unmounted).arg(sig.changed));
    out().flush();

    section(QStringLiteral("unmountAll con dos ISOs"));
    err.clear();
    const QString mpA = mgr.mountIso(iso1, &err);
    const QString mpB = mgr.mountIso(iso2, &err);
    check(!mpA.isEmpty() && !mpB.isEmpty(), QStringLiteral("dos ISOs montados para unmountAll()"));
    if (!mpA.isEmpty() && !mpB.isEmpty()) {
        timer.restart();
        const bool allOk = mgr.unmountAll();
        out() << "  unmountAll tardó " << timer.elapsed() << " ms\n";
        check(allOk, QStringLiteral("unmountAll() devolvió true"));
        check(mgr.mounts().isEmpty(), QStringLiteral("mounts() vacío tras unmountAll"));
        check(!hasFuseIsoMount(mpA) && !hasFuseIsoMount(mpB), QStringLiteral("ambos ausentes de mountinfo"));
        check(!QFileInfo::exists(mpA) && !QFileInfo::exists(mpB), QStringLiteral("directorios de montaje eliminados"));
    }
    out().flush();

    section(QStringLiteral("ISO borrado mientras está montado (mini ISO9660 del test)"));
    {
        const QString miniPath = temp.filePath(QStringLiteral("mini.iso"));
        const bool miniWritten = miniiso::writeMiniIso(miniPath);
        check(miniWritten, QStringLiteral("mini ISO9660 generado (%1 bytes)").arg(QFileInfo(miniPath).size()));
        const QString miniCanon = QFileInfo(miniPath).canonicalFilePath();
        err.clear();
        timer.restart();
        const QString mpMini = mgr.mountIso(miniPath, &err);
        out() << "  Montaje mini ISO: " << timer.elapsed() << " ms · " << mpMini << "\n";
        check(!mpMini.isEmpty(), QStringLiteral("mountIso(mini.iso) ok %1").arg(err));
        if (!mpMini.isEmpty()) {
            const QStringList rootMini = listRoot(mpMini);
            out() << "  Raíz mini ISO: " << rootMini.join(QStringLiteral(", ")) << "\n";
            check(containsName(rootMini, QStringLiteral("hola.txt")), QStringLiteral("mini ISO lista hola.txt"));
            QFile f(mpMini + QStringLiteral("/hola.txt"));
            const bool okRead = f.open(QIODevice::ReadOnly);
            const QByteArray data = f.readAll();
            f.close();
            check(okRead && data == QByteArray("hola mundo\n"), QStringLiteral("contenido mini ISO: hola mundo"));
            const bool removed = QFile::remove(miniPath);
            check(removed, QStringLiteral("archivo mini.iso temporal borrado mientras está montado"));
            check(mgr.isMounted(miniCanon), QStringLiteral("isMounted sigue true tras borrar el archivo"));
            err.clear();
            const bool umMini = mgr.unmountIso(miniCanon, &err);
            check(umMini, QStringLiteral("unmountIso tras borrar el ISO no rompe %1").arg(err));
            check(!hasFuseIsoMount(mpMini) && !anyMountAt(mpMini), QStringLiteral("mini ISO ausente de mountinfo tras unmount"));
            check(!QFileInfo::exists(mpMini), QStringLiteral("directorio mini ISO eliminado"));
        }
    }
    out().flush();

    section(QStringLiteral("Destructor de IsoManager desmonta todo"));
    {
        QString mpD;
        {
            IsoManager tempMgr;
            QString e;
            mpD = tempMgr.mountIso(iso1, &e);
            check(!mpD.isEmpty() && hasFuseIsoMount(mpD), QStringLiteral("ISO montado con manager temporal"));
        }
        if (!mpD.isEmpty()) {
            check(!hasFuseIsoMount(mpD) && !anyMountAt(mpD), QStringLiteral("destructor desmontó el ISO (mountinfo limpio)"));
            check(!QFileInfo::exists(mpD), QStringLiteral("directorio de montaje eliminado por destructor"));
        }
    }
    out().flush();

    section(QStringLiteral("Limpieza de mount huérfano al iniciar (hijo con _exit)"));
    {
        const QString exe = QCoreApplication::applicationFilePath();
        QProcess orphan;
        orphan.start(exe, {QStringLiteral("--crash-leftover"), iso1});
        const bool started = orphan.waitForStarted(5000);
        const bool finished = started && orphan.waitForFinished(20000);
        const QString stdOut = QString::fromLocal8Bit(orphan.readAllStandardOutput());
        const QString stdErr = QString::fromLocal8Bit(orphan.readAllStandardError());
        check(started && finished && orphan.exitCode() == 0,
              QStringLiteral("hijo --crash-leftover terminó con _exit(0) (stderr=%1)").arg(stdErr.simplified()));
        QString orphanMp;
        for (const QString &line : stdOut.split(QLatin1Char('\n'))) {
            const QString t = line.trimmed();
            if (t.startsWith(QLatin1Char('/'))) {
                orphanMp = t;
                break;
            }
        }
        check(!orphanMp.isEmpty(), QStringLiteral("hijo dejó mountPoint huérfano: %1").arg(orphanMp));
        if (!orphanMp.isEmpty()) {
            check(hasFuseIsoMount(orphanMp) && anyMountAt(orphanMp),
                  QStringLiteral("el montaje huérfano existe en /proc/self/mountinfo"));
            {
                IsoManager cleaner; // constructor -> cleanupOrphans()
                check(!hasFuseIsoMount(orphanMp) && !anyMountAt(orphanMp),
                      QStringLiteral("cleanupOrphans del constructor desmontó el huérfano"));
                check(!QFileInfo::exists(orphanMp), QStringLiteral("directorio del huérfano eliminado"));
                check(cleaner.mounts().isEmpty(), QStringLiteral("cleaner no registra montajes"));
            }
            check(!anyMountAt(orphanMp), QStringLiteral("sigue desmontado tras destruir cleaner"));
        }
    }
    out().flush();

    section(QStringLiteral("Estado final"));
    check(mgr.mounts().isEmpty(), QStringLiteral("manager principal sin montajes"));
    check(nonDotDirs(IsoManager::mountBaseDir()).isEmpty(), QStringLiteral("base sin directorios de montaje"));
    const QVector<MiEntry> finalEntries = readMi();
    int fuseIsoCount = 0;
    for (const MiEntry &e : finalEntries) {
        if (e.fsType.contains(QLatin1String("fuseiso"), Qt::CaseInsensitive) || e.source == QLatin1String("fuseiso"))
            ++fuseIsoCount;
    }
    check(fuseIsoCount == 0, QStringLiteral("no quedan montajes fuseiso en /proc/self/mountinfo"));
    out().flush();
    return finishTest();
}

int runCrashLeftover(const QString &iso)
{
    auto *mgr = new IsoManager; // a propósito: _exit no corre destructores
    QString err;
    const QString mp = mgr->mountIso(iso, &err);
    if (mp.isEmpty()) {
        out() << "ERROR: " << err << "\n";
        out().flush();
        ::_exit(2);
    }
    out() << mp << "\n";
    out().flush();
    ::_exit(0);
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("archivos-iso-test"));
    QCoreApplication::setOrganizationName(QStringLiteral("rexx"));
    QCoreApplication::setApplicationVersion(QStringLiteral("1.0"));

    const QStringList args = QCoreApplication::arguments();
    if (args.size() >= 2 && args.at(1) == QLatin1String("--crash-leftover")) {
        if (args.size() < 3)
            return 2;
        return runCrashLeftover(args.at(2));
    }
    if (args.size() >= 2 && args.at(1) == QLatin1String("--cleanup-only")) {
        {
            IsoManager mgr;
        }
        out() << "cleanup-only ok\n";
        out().flush();
        return 0;
    }
    return runAll();
}
