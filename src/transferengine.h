#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QWidget>

class KJob;
namespace KIO {
class CopyJob;
}

// Estado público de una transferencia (copia, movimiento o duplicado).
struct TransferInfo {
    enum class Type { Copy, Move, Duplicate, Delete, Trash };

    int id = 0;
    Type type = Type::Copy;
    QUrl destination;          // carpeta destino (o carpeta contenedora en Duplicate)
    int percent = 0;           // 0..100
    qulonglong bytesDone = 0;
    qulonglong bytesTotal = 0; // 0 si KIO todavía no lo sabe
    qreal speedBps = 0.0;      // bytes/segundo (suavizado, muestreado cada ~180 ms)
    qreal readBps = 0.0;       // KIO no separa lectura/escritura: igual a speedBps
    qreal writeBps = 0.0;      // KIO no separa lectura/escritura: igual a speedBps
    qint64 etaSeconds = -1;    // -1 = desconocido
    QString currentFile;       // nombre del archivo actual (señal copying/moving de CopyJob)
    QString title;             // "Copiando" / "Moviendo" / "Duplicando"
    int filesDone = 0;         // archivos procesados informados por KIO (aprox.)
    int filesTotal = 0;        // total de archivos si KIO lo informa; si no, cantidad de fuentes
};
Q_DECLARE_METATYPE(TransferInfo)

// Motor de transferencias asíncrono basado en KIO::CopyJob (KIO::copy / KIO::move /
// KIO::copyAs) con un solo trabajo activo y una cola FIFO.
//
// - Los diálogos de conflicto/renombre/aviso los muestra KIO mediante el UI delegate
//   por defecto (KIO::createDefaultJobUiDelegate(AutoWarningHandlingEnabled, parent)).
// - El monitoreo de progreso es propio: un QTimer muestrea el CopyJob activo cada
//   180 ms y emite transferStarted/transferProgress/transferFinished.
// - Portapapeles interno sincronizado con el del sistema (text/uri-list,
//   x-special/gnome-copied-files, application/x-kde-cutselection) para interoperar
//   con Dolphin/Nautilus y otras apps: setClipboardUrls/cut, paste(), clearClipboard().
class TransferEngine : public QObject
{
    Q_OBJECT
public:
    explicit TransferEngine(QObject *parent = nullptr);
    ~TransferEngine() override;

    // Ventana padre para los diálogos del UI delegate de KIO (puede ser nullptr).
    void setParentWidget(QWidget *parentWidget);
    QWidget *parentWidget() const;

    // Encolan una transferencia y devuelven el id (jobId) asignado, o -1 si los
    // parámetros son inválidos. Una sola transferencia corre a la vez; el resto espera.
    int copyTo(const QList<QUrl> &sources, const QUrl &destDir);
    int moveTo(const QList<QUrl> &sources, const QUrl &destDir);
    // Duplicado: copia cada fuente a "<nombre> (copia).<ext>" (o "(copia N)") en su
    // misma carpeta. Devuelve un id por fuente (cada uno es un trabajo en la cola).
    int duplicate(const QUrl &source);
    QList<int> duplicate(const QList<QUrl> &sources);

    // Pega el portapapeles interno en destDir. Si el portapapeles es "cortar", hace
    // move y, al terminar con éxito, lo limpia. Devuelve el id o -1 si está vacío.
    int paste(const QUrl &destDir, QWidget *parent = nullptr);

    // Portapapeles interno.
    void setClipboardUrls(const QList<QUrl> &urls, bool cut);
    void clearClipboard();
    bool hasClipboardUrls() const;
    bool canPaste() const; // interno o portapapeles del sistema con URLs
    QList<QUrl> clipboardUrls() const;
    bool clipboardIsCut() const;
    // Devuelve las URLs del portapapeles (interno o del sistema) y si es "cortar",
    // cacheando lo leído del sistema igual que paste().
    QList<QUrl> resolvedClipboardUrls(bool *cut = nullptr);
    // Olvida el estado interno del portapapeles sin tocar el portapapeles del sistema.
    void forgetClipboardState();

    // Cancela un trabajo activo (job->kill(EmitResult)) o uno en cola.
    void cancel(int id);

    int activeJobId() const;
    bool isBusy() const; // hay trabajo activo o en cola

    static QString typeTitle(TransferInfo::Type type);

signals:
    void transferStarted(const TransferInfo &info);
    void transferProgress(const TransferInfo &info);
    void transferFinished(int id, bool ok, const QString &errorString);
    void clipboardChanged();

private:
    struct PendingJob {
        int id = 0;
        TransferInfo::Type type = TransferInfo::Type::Copy;
        QList<QUrl> sources;
        QUrl destination;     // carpeta destino
        QUrl copyAsTarget;    // sólo Duplicate: URL final archivo por archivo
        bool clearClipboardOnSuccess = false;
        QPointer<QWidget> parentWidget;
    };

    struct ActiveState {
        PendingJob pending;
        QPointer<KIO::CopyJob> job;
        TransferInfo info;
        QElapsedTimer clock;
        qint64 lastNs = 0;
        qulonglong lastBytes = 0;
        qreal speed = 0.0;
        int filesDone = 0;
        int filesTotal = 1;
        QString currentFile;
        bool canceling = false;
        bool finishing = false;
    };

    int enqueue(const PendingJob &pending);
    void startNext();
    void sampleActive(bool finalSample);
    void finishActive(bool ok, const QString &error);
    QWidget *resolveParent(const PendingJob &pending) const;

    QList<PendingJob> m_queue;
    ActiveState m_active;
    bool m_hasActive = false;
    int m_nextId = 1;
    QTimer m_timer;
    QList<QUrl> m_clipUrls;
    bool m_clipCut = false;
    QPointer<QWidget> m_parentWidget;
};
