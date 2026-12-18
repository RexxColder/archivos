#pragma once

#include <QObject>
#include <QString>
#include <QVector>

// Datos de un ISO montado (consulta de solo lectura).
struct IsoMount {
    QString isoPath;      // ruta canónica/absoluta del archivo ISO
    QString mountPoint;   // punto de montaje FUSE
    QString name;         // nombre visible (sin extensión .iso)
    bool readOnly = true;
    qulonglong sizeBytes = 0;
};

// Montaje dinámico, solo lectura, de imágenes ISO9660 con fuseiso.
//
// - Puntos de montaje propios bajo $XDG_RUNTIME_DIR/archivos-isos/ (fallback
//   ~/.cache/archivos/iso-mounts/ y /tmp/archivos-isos-$uid), permisos 0700,
//   sin seguir symlinks.
// - Los argumentos se pasan a fuseiso/fusermount como lista (sin shell).
// - Se verifica el montaje en /proc/self/mountinfo (fuse.fuseiso + opción ro).
// - unmountIso/unmountAll y el destructor desmontan todo para no dejar FUSE
//   colgado. Al construir se limpian mounts huérfanos propios (con flock por
//   punto de montaje para no tocar los de otra instancia viva).
class IsoManager : public QObject
{
    Q_OBJECT
public:
    explicit IsoManager(QObject *parent = nullptr);
    ~IsoManager() override;

    // Monta isoPath (solo lectura) y devuelve el punto de montaje, o QString()
    // con *error si falla. Si ya estaba montado por esta instancia devuelve el
    // punto existente sin remontar ni emitir señales.
    QString mountIso(const QString &isoPath, QString *error = nullptr);

    // Desmonta un ISO montado por esta instancia. Verifica que desaparezca de
    // /proc/self/mountinfo y elimina el directorio de montaje si quedó vacío.
    bool unmountIso(const QString &isoPath, QString *error = nullptr);

    // Desmonta todos los ISOs montados. Devuelve false si alguno falló.
    bool unmountAll();

    bool isMounted(const QString &isoPath) const;
    QString mountPointFor(const QString &isoPath) const;
    QVector<IsoMount> mounts() const;

    // true si path es un archivo regular .iso (sin distinguir mayúsculas) o
    // tiene firma ISO9660 ("CD001" en offset 0x8001).
    static bool isIsoPath(const QString &path);

    // Directorio base preferido para los puntos de montaje (diagnóstico).
    static QString mountBaseDir();

signals:
    void isoMounted(const QString &isoPath, const QString &mountPoint);
    void isoUnmounted(const QString &isoPath);
    void mountsChanged();
    void error(const QString &message);

private:
    struct Record {
        IsoMount info;
        QString lockPath;
        int lockFd = -1;
        QString dirName;
    };

    void reportError(QString *error, const QString &message);
    int findIsoIndex(const QString &normalizedIso) const;
    void releaseRecord(int index, bool removeMountDir);
    void cleanupStaleRecord(int index);
    void cleanupOrphans();
    bool ensureBaseAndLocksDir(QString *locksDir);

    QVector<Record> m_mounts;
};
