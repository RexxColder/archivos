#pragma once

#include <QDateTime>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

// Entrada de una papelera (freedesktop.org Trash spec).
// El id es estable mientras la entrada exista: "<trashDir>/<fileName>".
struct TrashEntry {
    QString id;
    QString name;            // nombre original (basename de originalPath)
    QString originalPath;    // ruta absoluta original, ya decodificada
    QDateTime deletionDate;  // fecha/hora local de borrado (puede ser inválida si el .trashinfo es raro)
    QString trashFilePath;   // ruta real dentro de <trashDir>/files/
    QString trashDir;        // raíz de la papelera (<XDG_DATA_HOME>/Trash o <vol>/.Trash-$uid o <vol>/.Trash/$uid)
    QString volumeRoot;      // raíz de montaje del volumen ("" para la papelera del sistema/home)
    QString volumeLabel;     // etiqueta para mostrar ("Sistema" o nombre/ruta del volumen)
    QString fileName;        // nombre dentro de files/ (base de info/<fileName>.trashinfo)
    bool isDir = false;
    bool fromExternal = false;
    qulonglong size = 0;     // tamaño aproximado (archivos: real; directorios: suma acotada)
};

class TrashManager : public QObject
{
    Q_OBJECT
public:
    explicit TrashManager(QObject *parent = nullptr);
    ~TrashManager() override;

    // --- Configuración / ganchos de test -----------------------------------
    // Raíces de volumen "externas" adicionales a las detectadas por
    // QStorageInfo::mountedVolumes(). En tests se usan directorios temporales
    // para simular un pendrive/disco externo sin montar nada.
    void setExtraMountRoots(const QStringList &roots);
    QStringList extraMountRoots() const { return m_extraRoots; }

    // Por defecto true. Con false sólo se usan las raíces de extraMountRoots()
    // (más la papelera del sistema), lo que evita tocar discos reales en tests.
    // La variable de entorno ARCHIVOS_TRASH_NO_AUTO_VOLUMES=1 también lo apaga.
    void setAutoDetectVolumes(bool enabled);
    bool autoDetectVolumes() const { return m_autoDetect; }

    // Papelera del home según $XDG_DATA_HOME (por defecto ~/.local/share/Trash).
    QString homeTrashDir() const;

    // Avisos del último escaneo (entradas huérfanas/desincronizadas). sync()
    // nunca borra ni modifica datos automáticamente.
    QStringList lastIssues() const { return m_issues; }

    // --- Consulta ------------------------------------------------------------
    // Último snapshot cacheado (no re-escanea).
    QVector<TrashEntry> entries() const { return m_cache; }

    // Re-escanea todas las papeleras (sistema + volúmenes), actualiza caché y
    // avisos, y devuelve el snapshot. No emite trashChanged().
    QVector<TrashEntry> listEntries();

    // Re-escanea, concilia (detecta huérfanos/desincronizados sin borrar nada)
    // y emite trashChanged(). Emite issuesDetected() si cambiaron los avisos.
    void sync();

    // --- Operaciones ---------------------------------------------------------
    // Mueve cada ruta a la papelera que le corresponde: papelera del home si
    // está en el mismo sistema de archivos, o papelera del volumen montado
    // (o raíz extra) que contiene la ruta. Devuelve true si todas se movieron.
    bool moveToTrash(const QStringList &paths, QString *error = nullptr);
    bool moveToTrash(const QStringList &paths, QStringList *errors);
    // Variante con callback de progreso (done, total, nombre actual); se invoca
    // en el hilo que llama a moveToTrash.
    bool moveToTrash(const QStringList &paths, QStringList *errors,
                     const std::function<void(int done, int total, const QString &current)> &progress);

    // Restaura cada entrada a su originalPath. Crea directorios padre; si el
    // destino ya existe lo resuelve con un sufijo único ("nombre (1).ext").
    // Borra el .trashinfo asociado y limpia papeleras externas vacías.
    bool restore(const QList<TrashEntry> &entries, QString *error = nullptr);
    bool restore(const QList<TrashEntry> &entries, QStringList *errors);

    // Elimina permanentemente las entradas indicadas (recursivo, sin seguir
    // symlinks) y sus .trashinfo. Continúa ante errores parciales.
    bool emptyTrash(const QList<TrashEntry> &entries, QString *error = nullptr);
    bool emptyTrash(const QList<TrashEntry> &entries, QStringList *errors);

    // Vacía todas las entradas listadas en todas las papeleras (sistema +
    // volúmenes). Los archivos huérfanos sin .trashinfo no se borran solos:
    // se informan en lastIssues().
    bool emptyAll(QString *error = nullptr);
    bool emptyAll(QStringList *errors);

signals:
    void trashChanged();
    void issuesDetected(const QStringList &issues);
    void operationFinished(bool ok, const QString &message);

private:
    struct TrashRoot {
        QString trashDir;
        QString volumeRoot;
        QString volumeLabel;
        bool fromExternal = false;
    };
    struct Target {
        QString trashDir;
        QString volumeRoot;
        QString volumeLabel;
        bool fromExternal = false;
    };
    struct ScanResult {
        QVector<TrashEntry> entries;
        QStringList issues;
    };

    QStringList effectiveVolumeRoots() const;
    QStringList existingVolumeTrashDirs(const QString &volumeRoot) const;
    QString labelForVolumeRoot(const QString &root) const;
    bool resolveTargetForPath(const QString &absPath, Target *target, QString *error) const;
    bool ensureHomeTrashLayout(const QString &trashDir, QString *error) const;
    bool ensureVolumeTrash(const QString &volumeRoot, QString *trashDir, QString *error) const;

    ScanResult scanAll() const;
    void scanTrashRoot(const TrashRoot &root, ScanResult &out) const;

    bool deleteEntriesInternal(const QList<TrashEntry> &entries, QStringList *errors, int *deletedCount) const;

    void updateFromScan(const ScanResult &res, bool emitEntriesChanged);
    QString joinErrors(const QStringList &errors) const;

    QStringList m_extraRoots;
    bool m_autoDetect = true;
    QVector<TrashEntry> m_cache;
    QStringList m_issues;
};
