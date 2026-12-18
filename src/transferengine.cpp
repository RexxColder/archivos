#include "transferengine.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QMimeData>
#include <QFileInfo>
#include <QMetaObject>
#include <QtMath>

#include <KJob>
#include <KJobUiDelegate>
#include <KIO/CopyJob>
#include <KIO/JobUiDelegateFactory>

namespace {
constexpr int kSampleIntervalMs = 180;

QList<QUrl> cleanSources(const QList<QUrl> &sources, const QUrl &destDir)
{
    QList<QUrl> out;
    for (const QUrl &raw : sources) {
        QUrl u = raw;
        if (u.scheme().isEmpty() && !u.toString().isEmpty())
            u = QUrl::fromLocalFile(u.toString());
        if (!u.isValid() || u.isEmpty())
            continue;
        if (destDir.isValid() && u == destDir)
            continue;
        if (!out.contains(u))
            out.append(u);
    }
    return out;
}

QUrl normalizedDest(const QUrl &destDir)
{
    QUrl u = destDir;
    if (u.scheme().isEmpty() && !u.toString().isEmpty())
        u = QUrl::fromLocalFile(u.toString());
    return u;
}

QList<QUrl> urlsFromMime(const QMimeData *mime, bool *cut = nullptr)
{
    if (cut)
        *cut = false;
    QList<QUrl> out;
    if (!mime)
        return out;
    bool isCut = false;
    if (mime->hasFormat(QStringLiteral("x-special/gnome-copied-files"))) {
        const QByteArray data = mime->data(QStringLiteral("x-special/gnome-copied-files"));
        if (data.startsWith("cut"))
            isCut = true;
    }
    if (mime->hasFormat(QStringLiteral("application/x-kde-cutselection"))) {
        const QByteArray data = mime->data(QStringLiteral("application/x-kde-cutselection"));
        if (!data.isEmpty() && data.trimmed() != "0")
            isCut = true;
    }
    if (mime->hasUrls()) {
        for (const QUrl &u : mime->urls()) {
            if (u.isValid() && !u.isEmpty() && !out.contains(u))
                out.append(u);
        }
    }
    if (out.isEmpty() && mime->hasFormat(QStringLiteral("text/uri-list"))) {
        const QByteArray data = mime->data(QStringLiteral("text/uri-list"));
        for (const QByteArray &rawLine : data.split('\n')) {
            const QByteArray line = rawLine.trimmed();
            if (line.isEmpty() || line.startsWith('#'))
                continue;
            const QUrl u = QUrl::fromEncoded(line);
            if (u.isValid() && !u.isEmpty() && !out.contains(u))
                out.append(u);
        }
    }
    if (cut)
        *cut = isCut && !out.isEmpty();
    return out;
}

QList<QUrl> systemClipboardUrls(bool *cut = nullptr)
{
    if (!QGuiApplication::clipboard())
        return {};
    return urlsFromMime(QGuiApplication::clipboard()->mimeData(), cut);
}

void setSystemClipboardUrls(const QList<QUrl> &urls, bool cut)
{
    QClipboard *cb = QGuiApplication::clipboard();
    if (!cb)
        return;
    auto *mime = new QMimeData;
    mime->setUrls(urls);
    QByteArray uriList;
    QByteArray gnome = cut ? QByteArrayLiteral("cut\n") : QByteArrayLiteral("copy\n");
    for (const QUrl &u : urls) {
        uriList += u.toEncoded() + "\r\n";
        gnome += u.toEncoded() + "\n";
    }
    mime->setData(QStringLiteral("text/uri-list"), uriList);
    mime->setData(QStringLiteral("x-special/gnome-copied-files"), gnome);
    mime->setData(QStringLiteral("application/x-kde-cutselection"), cut ? QByteArrayLiteral("1") : QByteArrayLiteral("0"));
    cb->setMimeData(mime);
}

QString sourceFileName(const QUrl &url)
{
    const QString name = url.fileName();
    if (!name.isEmpty())
        return name;
    if (url.isLocalFile()) {
        const QString local = QFileInfo(url.toLocalFile()).fileName();
        if (!local.isEmpty())
            return local;
    }
    return url.toString();
}

// Devuelve la URL final del duplicado y, por referencia, la carpeta contenedora.
QUrl duplicateTargetFor(const QUrl &source, QUrl *containerDir)
{
    if (source.isLocalFile()) {
        const QFileInfo fi(source.toLocalFile());
        const QString dirPath = fi.absolutePath();
        *containerDir = QUrl::fromLocalFile(dirPath);
        QString name = fi.fileName();
        if (name.isEmpty())
            name = QStringLiteral("archivo");
        const QString base = fi.isDir() ? name : fi.completeBaseName();
        const QString ext = (fi.isDir() || fi.suffix().isEmpty()) ? QString() : QStringLiteral(".%1").arg(fi.suffix());
        QString candidate = QStringLiteral("%1 (copia)%2").arg(base.isEmpty() ? name : base, ext);
        int n = 2;
        while (QFileInfo::exists(QDir(dirPath).filePath(candidate))) {
            candidate = QStringLiteral("%1 (copia %2)%3").arg(base.isEmpty() ? name : base).arg(n).arg(ext);
            ++n;
        }
        return QUrl::fromLocalFile(QDir(dirPath).filePath(candidate));
    }
    const QUrl parent = source.adjusted(QUrl::RemoveFilename);
    *containerDir = parent;
    QString name = source.fileName();
    if (name.isEmpty())
        name = QStringLiteral("archivo");
    QUrl target = parent;
    target.setPath(parent.path() + name + QStringLiteral(" (copia)"));
    return target;
}

bool sameUrlList(const QList<QUrl> &a, const QList<QUrl> &b)
{
    if (a.size() != b.size())
        return false;
    for (int i = 0; i < a.size(); ++i) {
        if (a[i] != b[i])
            return false;
    }
    return true;
}
} // namespace

TransferEngine::TransferEngine(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<TransferInfo>("TransferInfo");
    m_timer.setInterval(kSampleIntervalMs);
    m_timer.setTimerType(Qt::CoarseTimer);
    connect(&m_timer, &QTimer::timeout, this, [this]() { sampleActive(false); });
}

TransferEngine::~TransferEngine()
{
    m_timer.stop();
    m_hasActive = false;
    m_queue.clear();
    if (KIO::CopyJob *job = m_active.job.data()) {
        QObject::disconnect(job, nullptr, this, nullptr);
        job->kill(KJob::Quietly);
    }
    m_active = ActiveState{};
}

void TransferEngine::setParentWidget(QWidget *parentWidget)
{
    m_parentWidget = parentWidget;
}

QWidget *TransferEngine::parentWidget() const
{
    return m_parentWidget.data();
}

QWidget *TransferEngine::resolveParent(const PendingJob &pending) const
{
    if (pending.parentWidget)
        return pending.parentWidget.data();
    return m_parentWidget.data();
}

QString TransferEngine::typeTitle(TransferInfo::Type type)
{
    switch (type) {
    case TransferInfo::Type::Copy:
        return QStringLiteral("Copiando");
    case TransferInfo::Type::Move:
        return QStringLiteral("Moviendo");
    case TransferInfo::Type::Duplicate:
        return QStringLiteral("Duplicando");
    case TransferInfo::Type::Delete:
        return QStringLiteral("Eliminando");
    case TransferInfo::Type::Trash:
        return QStringLiteral("Moviendo a la papelera");
    }
    return QStringLiteral("Copiando");
}

int TransferEngine::enqueue(const PendingJob &pending)
{
    PendingJob p = pending;
    p.id = m_nextId++;
    m_queue.append(p);
    if (!m_hasActive)
        startNext();
    return p.id;
}

int TransferEngine::copyTo(const QList<QUrl> &sources, const QUrl &destDir)
{
    const QUrl cleanDest = normalizedDest(destDir);
    if (!cleanDest.isValid() || cleanDest.isEmpty())
        return -1;
    const QList<QUrl> clean = cleanSources(sources, cleanDest);
    if (clean.isEmpty())
        return -1;
    PendingJob p;
    p.type = TransferInfo::Type::Copy;
    p.sources = clean;
    p.destination = cleanDest;
    return enqueue(p);
}

int TransferEngine::moveTo(const QList<QUrl> &sources, const QUrl &destDir)
{
    const QUrl cleanDest = normalizedDest(destDir);
    if (!cleanDest.isValid() || cleanDest.isEmpty())
        return -1;
    const QList<QUrl> clean = cleanSources(sources, cleanDest);
    if (clean.isEmpty())
        return -1;
    PendingJob p;
    p.type = TransferInfo::Type::Move;
    p.sources = clean;
    p.destination = cleanDest;
    return enqueue(p);
}

int TransferEngine::duplicate(const QUrl &source)
{
    QUrl src = source;
    if (src.scheme().isEmpty() && !src.toString().isEmpty())
        src = QUrl::fromLocalFile(src.toString());
    if (!src.isValid() || src.isEmpty())
        return -1;
    PendingJob p;
    p.type = TransferInfo::Type::Duplicate;
    p.sources = {src};
    QUrl container;
    p.copyAsTarget = duplicateTargetFor(src, &container);
    p.destination = container;
    return enqueue(p);
}

QList<int> TransferEngine::duplicate(const QList<QUrl> &sources)
{
    QList<int> ids;
    for (const QUrl &u : sources) {
        const int id = duplicate(u);
        if (id > 0)
            ids.append(id);
    }
    return ids;
}

int TransferEngine::paste(const QUrl &destDir, QWidget *parent)
{
    if (m_clipUrls.isEmpty()) {
        bool cut = false;
        const QList<QUrl> sysUrls = systemClipboardUrls(&cut);
        if (sysUrls.isEmpty())
            return -1;
        m_clipUrls = sysUrls;
        m_clipCut = cut;
        emit clipboardChanged();
    }
    const QUrl cleanDest = normalizedDest(destDir);
    if (!cleanDest.isValid() || cleanDest.isEmpty())
        return -1;
    PendingJob p;
    p.type = m_clipCut ? TransferInfo::Type::Move : TransferInfo::Type::Copy;
    p.sources = m_clipUrls;
    p.destination = cleanDest;
    p.clearClipboardOnSuccess = m_clipCut;
    if (parent)
        p.parentWidget = parent;
    return enqueue(p);
}

void TransferEngine::setClipboardUrls(const QList<QUrl> &urls, bool cut)
{
    QList<QUrl> clean;
    for (const QUrl &raw : urls) {
        QUrl u = raw;
        if (u.scheme().isEmpty() && !u.toString().isEmpty())
            u = QUrl::fromLocalFile(u.toString());
        if (u.isValid() && !u.isEmpty() && !clean.contains(u))
            clean.append(u);
    }
    if (clean.isEmpty()) {
        clearClipboard();
        return;
    }
    m_clipUrls = clean;
    m_clipCut = cut;
    setSystemClipboardUrls(clean, cut);
    emit clipboardChanged();
}

void TransferEngine::clearClipboard()
{
    if (m_clipUrls.isEmpty() && !m_clipCut)
        return;
    const QList<QUrl> old = m_clipUrls;
    m_clipUrls.clear();
    m_clipCut = false;
    // Si el portapapeles del sistema sigue teniendo exactamente lo nuestro, limpiarlo.
    bool cut = false;
    const QList<QUrl> sys = systemClipboardUrls(&cut);
    if (!old.isEmpty() && sys.size() == old.size()) {
        bool same = true;
        for (int i = 0; i < old.size(); ++i) {
            if (sys.at(i) != old.at(i)) {
                same = false;
                break;
            }
        }
        if (same && QGuiApplication::clipboard())
            QGuiApplication::clipboard()->clear();
    }
    emit clipboardChanged();
}

bool TransferEngine::hasClipboardUrls() const
{
    return !m_clipUrls.isEmpty();
}

bool TransferEngine::canPaste() const
{
    if (!m_clipUrls.isEmpty())
        return true;
    return !systemClipboardUrls().isEmpty();
}

QList<QUrl> TransferEngine::clipboardUrls() const
{
    return m_clipUrls;
}

bool TransferEngine::clipboardIsCut() const
{
    return m_clipCut;
}

QList<QUrl> TransferEngine::resolvedClipboardUrls(bool *cut)
{
    if (m_clipUrls.isEmpty()) {
        bool sysCut = false;
        const QList<QUrl> sysUrls = systemClipboardUrls(&sysCut);
        if (!sysUrls.isEmpty()) {
            m_clipUrls = sysUrls;
            m_clipCut = sysCut;
            Q_EMIT clipboardChanged();
        }
    }
    if (cut)
        *cut = m_clipCut && !m_clipUrls.isEmpty();
    return m_clipUrls;
}

void TransferEngine::forgetClipboardState()
{
    if (m_clipUrls.isEmpty() && !m_clipCut)
        return;
    m_clipUrls.clear();
    m_clipCut = false;
    Q_EMIT clipboardChanged();
}

void TransferEngine::cancel(int id)
{
    if (m_hasActive && m_active.pending.id == id) {
        if (m_active.finishing)
            return;
        if (KIO::CopyJob *job = m_active.job.data()) {
            m_active.canceling = true;
            // EmitResult hace que KJob emita result() y podamos finalizar por el camino normal.
            if (!job->kill(KJob::EmitResult)) {
                if (m_hasActive && m_active.pending.id == id)
                    finishActive(false, QStringLiteral("Cancelado"));
            }
        } else if (m_hasActive && m_active.pending.id == id) {
            finishActive(false, QStringLiteral("Cancelado"));
        }
        return;
    }
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue[i].id == id) {
            m_queue.removeAt(i);
            emit transferFinished(id, false, QStringLiteral("Cancelado"));
            return;
        }
    }
}

int TransferEngine::activeJobId() const
{
    return m_hasActive ? m_active.pending.id : -1;
}

bool TransferEngine::isBusy() const
{
    return m_hasActive || !m_queue.isEmpty();
}

void TransferEngine::startNext()
{
    if (m_hasActive || m_queue.isEmpty())
        return;

    const PendingJob pending = m_queue.takeFirst();
    m_active = ActiveState{};
    m_active.pending = pending;

    KIO::CopyJob *job = nullptr;
    switch (pending.type) {
    case TransferInfo::Type::Copy:
        job = KIO::copy(pending.sources, pending.destination, KIO::HideProgressInfo);
        break;
    case TransferInfo::Type::Move:
        job = KIO::move(pending.sources, pending.destination, KIO::HideProgressInfo);
        break;
    case TransferInfo::Type::Duplicate:
        job = KIO::copyAs(pending.sources.value(0), pending.copyAsTarget, KIO::HideProgressInfo);
        break;
    }

    if (!job) {
        emit transferFinished(pending.id, false, QStringLiteral("No se pudo iniciar la transferencia"));
        QTimer::singleShot(0, this, &TransferEngine::startNext);
        return;
    }

    if (pending.type == TransferInfo::Type::Duplicate)
        job->setAutoRename(true);

    // Diálogos de conflicto/renombre/aviso con el delegate por defecto de KIO.
    QWidget *dialogParent = resolveParent(pending);
    if (KJobUiDelegate *delegate = KIO::createDefaultJobUiDelegate(KJobUiDelegate::AutoWarningHandlingEnabled, dialogParent))
        job->setUiDelegate(delegate);

    m_active.job = job;
    m_hasActive = true;
    m_active.clock.start();
    m_active.lastNs = 0;
    m_active.lastBytes = job->processedAmount(KJob::Bytes);
    m_active.speed = 0.0;
    m_active.filesDone = 0;
    m_active.filesTotal = (pending.type == TransferInfo::Type::Duplicate)
                              ? 1
                              : qMax(1, int(pending.sources.size()));
    m_active.currentFile = pending.sources.isEmpty() ? QString() : sourceFileName(pending.sources.first());

    connect(job, &KIO::CopyJob::copying, this, [this, job](KIO::Job *, const QUrl &src, const QUrl &) {
        if (m_hasActive && m_active.job == job) {
            const QString name = sourceFileName(src);
            if (!name.isEmpty())
                m_active.currentFile = name;
        }
    });
    connect(job, &KIO::CopyJob::moving, this, [this, job](KIO::Job *, const QUrl &src, const QUrl &) {
        if (m_hasActive && m_active.job == job) {
            const QString name = sourceFileName(src);
            if (!name.isEmpty())
                m_active.currentFile = name;
        }
    });
    connect(job, &KIO::CopyJob::processedFiles, this, [this, job](KIO::Job *, unsigned long files) {
        if (m_hasActive && m_active.job == job)
            m_active.filesDone = int(files);
    });

    connect(job, &KJob::result, this, [this, job](KJob *finishedJob) {
        if (!m_hasActive || m_active.job != job)
            return;
        const int err = finishedJob->error();
        const bool ok = (err == 0);
        QString errorString;
        if (!ok) {
            if (m_active.canceling || err == KJob::KilledJobError)
                errorString = QStringLiteral("Cancelado");
            else
                errorString = finishedJob->errorString();
            if (errorString.isEmpty())
                errorString = QStringLiteral("Error desconocido");
        }
        if (ok) {
            m_active.finishing = true;
            sampleActive(true);
            // Un slot de transferProgress pudo haber cancelado el trabajo.
            if (!m_hasActive || m_active.job != job)
                return;
        }
        finishActive(ok, errorString);
    });

    TransferInfo info;
    info.id = pending.id;
    info.type = pending.type;
    info.destination = pending.destination;
    info.title = typeTitle(pending.type);
    info.currentFile = m_active.currentFile;
    info.filesTotal = m_active.filesTotal;
    info.filesDone = 0;
    m_active.info = info;

    m_timer.start();
    // Último paso: un slot conectado a transferStarted puede cancelar o encolar.
    emit transferStarted(m_active.info);
}

void TransferEngine::sampleActive(bool finalSample)
{
    if (!m_hasActive || !m_active.job)
        return;
    KIO::CopyJob *job = m_active.job;

    const qint64 nowNs = m_active.clock.nsecsElapsed();
    const double dt = double(nowNs - m_active.lastNs) / 1.0e9;
    const qulonglong done = job->processedAmount(KJob::Bytes);
    const qulonglong total = job->totalAmount(KJob::Bytes);

    if (dt >= 0.03) {
        const qulonglong delta = done >= m_active.lastBytes ? done - m_active.lastBytes : 0;
        const double instant = double(delta) / dt;
        if (m_active.speed <= 0.0)
            m_active.speed = instant;
        else
            m_active.speed = 0.4 * instant + 0.6 * m_active.speed;
        if (m_active.speed < 0.0)
            m_active.speed = 0.0;
        m_active.lastBytes = done;
        m_active.lastNs = nowNs;
    }

    TransferInfo info = m_active.info;
    info.id = m_active.pending.id;
    info.type = m_active.pending.type;
    info.destination = m_active.pending.destination;
    info.title = typeTitle(m_active.pending.type);
    info.bytesDone = done;
    info.bytesTotal = total;
    info.percent = int(qBound<unsigned long>(0, job->percent(), 100));
    if (info.percent == 0 && total > 0 && done >= total)
        info.percent = 100;
    if (finalSample && info.percent < 100 && (total == 0 || done >= total))
        info.percent = 100;

    const qulonglong jobFilesTotal = job->totalAmount(KJob::Files);
    if (jobFilesTotal > 0 && jobFilesTotal < 1000000000ULL)
        m_active.filesTotal = int(jobFilesTotal);
    info.filesTotal = m_active.filesTotal;
    info.filesDone = finalSample ? info.filesTotal : qBound(0, m_active.filesDone, qMax(1, info.filesTotal));

    info.speedBps = m_active.speed;
    // KIO no expone lectura y escritura por separado; informamos la velocidad calculada en ambas.
    info.readBps = m_active.speed;
    info.writeBps = m_active.speed;
    if (finalSample) {
        info.etaSeconds = 0;
        if (info.bytesTotal > 0)
            info.bytesDone = info.bytesTotal;
    } else if (total > done && info.speedBps > 1.0) {
        info.etaSeconds = qint64(qCeil(double(total - done) / info.speedBps));
    } else if (total > 0 && done >= total) {
        info.etaSeconds = 0;
    } else {
        info.etaSeconds = -1;
    }
    info.currentFile = m_active.currentFile;
    m_active.info = info;
    emit transferProgress(m_active.info);
}

void TransferEngine::finishActive(bool ok, const QString &error)
{
    if (!m_hasActive)
        return;
    const PendingJob pending = m_active.pending;
    const QPointer<KIO::CopyJob> job = m_active.job;

    m_hasActive = false;
    m_active = ActiveState{};
    m_timer.stop();

    if (job)
        QObject::disconnect(job.data(), nullptr, this, nullptr);

    if (ok && pending.clearClipboardOnSuccess && m_clipCut && sameUrlList(m_clipUrls, pending.sources))
        clearClipboard();

    emit transferFinished(pending.id, ok, error);

    // Arrancar el siguiente en el próximo ciclo del event loop evita reentrancia
    // si un slot de transferFinished encola o cancela trabajos.
    QTimer::singleShot(0, this, &TransferEngine::startNext);
}
