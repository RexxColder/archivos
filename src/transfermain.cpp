// archivos-transfer: ventana compacta e independiente (proceso separado) para
// copiar/mover archivos con KIO, con gráfico de velocidad estilo Windows 11,
// archivos restantes, archivo actual, transparencia y blur.
//   archivos-transfer --op copy|move --dest <url-destino> [--clear-clipboard]
//                     [--auto-close] [--screenshot <png>] -- <url>...

#include <QApplication>
#include <QElapsedTimer>
#include <QMetaObject>
#include <QClipboard>
#include <QCloseEvent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSet>
#include <QShowEvent>
#include <QStyle>
#include <QTextStream>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>
#include <QtMath>

#include <atomic>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <functional>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#include <KWindowEffects>

#include "theme.h"
#include "transferengine.h"
#include "trashmanager.h"

using namespace theme;

namespace {

QColor opaque(QColor c)
{
    c.setAlpha(255);
    return c;
}

QColor over(const QColor &fg, const QColor &bg)
{
    const qreal a = fg.alphaF();
    return QColor(int(qRound(fg.red() * a + bg.red() * (1.0 - a))),
                  int(qRound(fg.green() * a + bg.green() * (1.0 - a))),
                  int(qRound(fg.blue() * a + bg.blue() * (1.0 - a))), 255);
}

QColor blendBgCard()
{
    const Palette p = pal();
    const QColor bg = opaque(p.bg);
    const QColor card = opaque(p.card);
    if (isLight())
        return card;
    const QColor mixed((bg.red() * 2 + card.red()) / 3, (bg.green() * 2 + card.green()) / 3,
                       (bg.blue() * 2 + card.blue()) / 3);
    return over(p.card, mixed);
}

QString opTitle(TransferInfo::Type type, int items, bool done, bool error, bool canceled)
{
    if (error) {
        if (canceled) {
            if (type == TransferInfo::Type::Delete)
                return QStringLiteral("Eliminación cancelada");
            if (type == TransferInfo::Type::Trash)
                return QStringLiteral("Movimiento a la papelera cancelado");
            return QStringLiteral("Transferencia cancelada");
        }
        switch (type) {
        case TransferInfo::Type::Copy:
            return QStringLiteral("Error al copiar");
        case TransferInfo::Type::Move:
            return QStringLiteral("Error al mover");
        case TransferInfo::Type::Duplicate:
            return QStringLiteral("Error al duplicar");
        case TransferInfo::Type::Delete:
            return QStringLiteral("Error al eliminar");
        case TransferInfo::Type::Trash:
            return QStringLiteral("Error al mover a la papelera");
        }
    }
    if (done) {
        switch (type) {
        case TransferInfo::Type::Copy:
            return QStringLiteral("Copia completada");
        case TransferInfo::Type::Move:
            return QStringLiteral("Movimiento completado");
        case TransferInfo::Type::Duplicate:
            return QStringLiteral("Duplicado completado");
        case TransferInfo::Type::Delete:
            return QStringLiteral("Eliminación completada");
        case TransferInfo::Type::Trash:
            return QStringLiteral("Movimiento a la papelera completado");
        }
    }
    const QString itemsText = items == 1 ? QStringLiteral("1 elemento") : QStringLiteral("%1 elementos").arg(items);
    switch (type) {
    case TransferInfo::Type::Copy:
        return QStringLiteral("Copiando %1").arg(itemsText);
    case TransferInfo::Type::Move:
        return QStringLiteral("Moviendo %1").arg(itemsText);
    case TransferInfo::Type::Duplicate:
        return QStringLiteral("Duplicando %1").arg(itemsText);
    case TransferInfo::Type::Delete:
        return QStringLiteral("Eliminando %1").arg(itemsText);
    case TransferInfo::Type::Trash:
        return QStringLiteral("Moviendo a la papelera");
    }
    return QStringLiteral("Transferencia");
}

QString speedText(qreal bps)
{
    if (bps < 1.0)
        return QStringLiteral("—");
    return formatSize(qulonglong(qRound(bps))) + QStringLiteral("/s");
}

QString etaText(qint64 seconds)
{
    if (seconds < 0)
        return QStringLiteral("calculando…");
    if (seconds >= 3600) {
        return QStringLiteral("%1:%2:%3")
            .arg(seconds / 3600)
            .arg((seconds % 3600) / 60, 2, 10, QLatin1Char('0'))
            .arg(seconds % 60, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

QString displayUrl(const QUrl &url)
{
    if (url.isLocalFile()) {
        const QString p = QDir::cleanPath(url.toLocalFile());
        return p.isEmpty() ? QStringLiteral("/") : p;
    }
    return url.toString();
}

QString appStyleSheet()
{
    const Palette p = pal();
    const QColor base = blendBgCard();
    const QString card = over(p.card, base).name(QColor::HexRgb);
    const QString line = over(p.line, base).name(QColor::HexRgb);
    const QString lineStrong = over(p.lineStrong, base).name(QColor::HexRgb);
    const QString text = opaque(p.text).name(QColor::HexRgb);
    const QString dim = opaque(p.dim).name(QColor::HexRgb);
    const QString accent = opaque(p.accent).name(QColor::HexRgb);
    const QString hover = over(p.hover, base).name(QColor::HexRgb);
    const QString danger = opaque(p.danger).name(QColor::HexRgb);
    const QString accentText = isLight() ? QStringLiteral("#ffffff") : QStringLiteral("#101012");
    return QStringLiteral(
               "QWidget#transferRoot { background: transparent; color: %1; }"
               "QLabel { color: %1; background: transparent; }"
               "QLabel#trTitle { font-size: 20px; font-weight: 600; }"
               "QLabel#trDest { color: %2; font-size: 12px; }"
               "QLabel#trDetail { color: %2; font-size: 12px; }"
               "QLabel#trPct { font-size: 15px; font-weight: 600; }"
               "QLabel#trStat { color: %1; font-size: 12px; }"
               "QLabel#trRemaining { color: %1; font-size: 12px; font-weight: 600; }"
               "QLabel#trSurface { background-color: rgba(255,255,255,0.03); border: 1px solid %3;"
               " border-radius: 10px; padding: 10px 12px; color: %2; font-size: 12px; }"
               "QToolButton { background: transparent; border: none; border-radius: 7px; color: %2;"
               " font-size: 14px; padding: 0px; }"
               "QToolButton:hover { background-color: %4; color: %1; }"
               "QToolButton:pressed { background-color: %3; }"
               "QToolButton#trExpand { font-size: 13px; }"
               "QPushButton { background-color: rgba(255,255,255,0.05); color: %1; border: 1px solid %5;"
               " border-radius: 9px; padding: 8px 22px; font-size: 13px; font-weight: 500; }"
               "QPushButton:hover { background-color: %4; border-color: %6; }"
               "QPushButton#trPrimary { background-color: %7; color: %8; border: 1px solid %7; font-weight: 600; }"
               "QPushButton#trPrimary:hover { border-color: %1; }"
               "QPushButton:disabled { color: %2; }"
               "QFrame#trSep { background-color: %3; border: none; max-height: 1px; }")
        .arg(text, dim, line, hover, lineStrong, accent, accent, accentText);
}

// Gráfico de velocidad + progreso (estilo Windows 11): área/curva de velocidad
// en vivo dentro de una barra redondeada, con relleno de progreso y shimmer
// indeterminado cuando KIO todavía no informa el total.
class SpeedGraph : public QWidget
{
public:
    explicit SpeedGraph(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setMinimumHeight(62);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight(64);
        m_timer.setInterval(33);
        connect(&m_timer, &QTimer::timeout, this, [this]() {
            m_phase = std::fmod(m_phase + 0.022, 1.0);
            update();
        });
    }

    void setProgress(const TransferInfo &info)
    {
        m_percent = qBound(0, info.percent, 100);
        m_indeterminate = info.bytesTotal <= 0;
        if (info.speedBps > 0.0 || info.bytesDone > 0) {
            const qreal v = qMax<qreal>(0.0, info.speedBps);
            if (m_speeds.isEmpty())
                m_speeds.append(v);
            else
                m_speeds.append(m_speeds.last() * 0.55 + v * 0.45);
            while (m_speeds.size() > kMaxSamples)
                m_speeds.removeFirst();
        }
        if (m_indeterminate && !m_timer.isActive())
            m_timer.start();
        if (!m_indeterminate && m_timer.isActive())
            m_timer.stop();
        update();
    }

    void setFinished(bool ok, bool canceled)
    {
        m_indeterminate = false;
        m_timer.stop();
        m_finished = true;
        m_ok = ok;
        m_canceled = canceled;
        if (ok)
            m_percent = 100;
        if (ok && m_speeds.isEmpty())
            m_speeds.append(1.0);
        update();
    }

    void setFailedStyle()
    {
        update();
    }

    void reset()
    {
        m_percent = 0;
        m_speeds.clear();
        m_indeterminate = true;
        m_finished = false;
        m_ok = false;
        m_canceled = false;
        m_timer.start();
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const Palette p = pal();
        const QColor panelBase = blendBgCard();
        const QColor trackSolid = over(isLight() ? p.pill : p.track, panelBase);
        const QColor lineSolid = over(p.line, panelBase);
        const QColor lineStrongSolid = over(p.lineStrong, panelBase);
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const qreal radius = 11.0;
        QPainterPath clip;
        clip.addRoundedRect(r, radius, radius);

        // Fondo del gráfico
        QColor base = trackSolid;
        base.setAlpha(isLight() ? 200 : 210);
        g.fillPath(clip, base);

        g.save();
        g.setClipPath(clip);
        const qreal w = width();
        const qreal h = height();
        const qreal baseline = h - 5.0;

        const QColor accent = opaque(m_finished && !m_ok ? (m_canceled ? p.dim : p.danger) : p.accent);

        if (m_indeterminate && !m_finished) {
            // Shimmer animado
            const qreal bandW = w * 0.32;
            const qreal x = -bandW + (w + bandW) * m_phase;
            QLinearGradient sh(x, 0, x + bandW, 0);
            QColor a = accent;
            a.setAlpha(0);
            QColor b = accent;
            b.setAlpha(105);
            sh.setColorAt(0.0, a);
            sh.setColorAt(0.5, b);
            sh.setColorAt(1.0, a);
            g.fillRect(QRectF(x, 0, bandW, h), sh);
            g.restore();
            g.setPen(QPen(lineStrongSolid, 1.0));
            g.setBrush(Qt::NoBrush);
            g.drawPath(clip);
            return;
        }

        // Relleno de progreso (detrás del gráfico)
        if (m_percent > 0) {
            QColor fill = accent;
            fill.setAlpha(30);
            g.fillRect(QRectF(0, 0, w * m_percent / 100.0, h - 4), fill);
        }

        // Curva/área de velocidad
        if (!m_speeds.isEmpty()) {
            const int n = m_speeds.size();
            qreal maxV = 1.0;
            for (qreal v : m_speeds)
                maxV = qMax(maxV, v * 1.15);
            const qreal top = 9.0;
            const qreal usableH = qMax<qreal>(8.0, baseline - top);
            QVector<QPointF> pts;
            pts.reserve(n);
            const bool finished = m_finished;
            for (int i = 0; i < n; ++i) {
                qreal x;
                if (finished) {
                    x = (n == 1) ? 0.0 : (w * qreal(i) / qreal(n - 1));
                } else {
                    x = (n <= 1) ? 0.0 : (w * qreal(i) / qreal(kMaxSamples - 1));
                }
                qreal norm;
                if (n == 1)
                    norm = 0.58;
                else
                    norm = qBound<qreal>(0.05, m_speeds.at(i) / maxV, 1.0);
                const qreal y = baseline - norm * usableH;
                pts.append(QPointF(x, y));
            }
            if (n == 1)
                pts.append(QPointF(w, pts.first().y()));

            QPainterPath line;
            line.moveTo(pts.first());
            for (int i = 1; i < pts.size(); ++i)
                line.lineTo(pts.at(i));

            QPainterPath area = line;
            area.lineTo(pts.last().x(), baseline);
            area.lineTo(pts.first().x(), baseline);
            area.closeSubpath();

            QLinearGradient fillGrad(0, top, 0, baseline);
            QColor topC = accent;
            topC.setAlpha(150);
            QColor midC = accent;
            midC.setAlpha(65);
            QColor botC = accent;
            botC.setAlpha(8);
            fillGrad.setColorAt(0.0, topC);
            fillGrad.setColorAt(0.55, midC);
            fillGrad.setColorAt(1.0, botC);
            g.fillPath(area, fillGrad);

            QPen linePen(accent);
            linePen.setWidthF(2.0);
            linePen.setJoinStyle(Qt::RoundJoin);
            linePen.setCapStyle(Qt::RoundCap);
            g.setPen(linePen);
            g.setBrush(Qt::NoBrush);
            g.drawPath(line);
        }

        // Línea de progreso inferior (barra fina)
        const QRectF bar(0, h - 4.0, w, 4.0);
        QColor track = lineSolid;
        track.setAlpha(170);
        g.fillRect(bar, track);
        if (m_percent > 0) {
            const qreal bw = qMax<qreal>(6.0, w * m_percent / 100.0);
            QLinearGradient bg(0, 0, w, 0);
            bg.setColorAt(0.0, accent);
            bg.setColorAt(1.0, accent.lighter(115));
            g.fillRect(QRectF(0, h - 4.0, bw, 4.0), bg);
        }
        g.restore();

        QColor border = m_finished && !m_ok ? opaque(p.danger) : lineStrongSolid;
        border.setAlpha(140);
        g.setPen(QPen(border, 1.0));
        g.setBrush(Qt::NoBrush);
        g.drawPath(clip);
    }

private:
    static constexpr int kMaxSamples = 90;
    QVector<qreal> m_speeds;
    int m_percent = 0;
    bool m_indeterminate = true;
    bool m_finished = false;
    bool m_ok = false;
    bool m_canceled = false;
    qreal m_phase = 0.0;
    QTimer m_timer;
};

// Panel raíz translúcido con esquinas redondeadas, arrastre de ventana y blur.
class GlassPanel : public QWidget
{
public:
    explicit GlassPanel(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("transferRoot"));
        setMouseTracking(true);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const Palette p = pal();
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing, true);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath path;
        path.addRoundedRect(r, 16.0, 16.0);

        QColor bg = blendBgCard();
        const int alpha = currentStyle() == Style::Blur ? 212 : (isTranslucent() ? 220 : 236);
        bg.setAlpha(alpha);
        g.fillPath(path, bg);

        QLinearGradient sheen(0, 0, 0, qMin<qreal>(height(), 90.0));
        sheen.setColorAt(0.0, isLight() ? QColor(255, 255, 255, 90) : QColor(255, 255, 255, 20));
        sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
        g.fillPath(path, sheen);

        QColor border = over(p.lineStrong, blendBgCard());
        border.setAlpha(isLight() ? 150 : 180);
        g.setPen(QPen(border, 1.0));
        g.setBrush(Qt::NoBrush);
        g.drawPath(path);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && event->position().y() < 54.0 && window()) {
            if (QWindow *w = window()->windowHandle()) {
                if (w->startSystemMove()) {
                    event->accept();
                    return;
                }
            }
            m_dragging = true;
            m_dragOffset = event->globalPosition().toPoint() - window()->frameGeometry().topLeft();
            event->accept();
            return;
        }
        QWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_dragging && (event->buttons() & Qt::LeftButton) && window()) {
            window()->move(event->globalPosition().toPoint() - m_dragOffset);
            event->accept();
            return;
        }
        QWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        m_dragging = false;
        QWidget::mouseReleaseEvent(event);
    }

private:
    bool m_dragging = false;
    QPoint m_dragOffset;
};

// Motor de eliminación permanente / envío a papelera en un hilo del proceso
// helper. No usa KIO: borra con POSIX recorriendo el árbol y reporta progreso
// (archivos restantes, archivo actual, bytes, velocidad, ETA) para la misma
// ventana compacta.
class DeleteEngine : public QObject
{
public:
    using StartedCb = std::function<void(const TransferInfo &)>;
    using ProgressCb = std::function<void(const TransferInfo &)>;
    using FinishedCb = std::function<void(int, bool, const QString &)>;

    DeleteEngine(QObject *context, StartedCb onStarted, ProgressCb onProgress, FinishedCb onFinished, int initialItems)
        : m_ctx(context)
        , m_onStarted(std::move(onStarted))
        , m_onProgress(std::move(onProgress))
        , m_onFinished(std::move(onFinished))
        , m_initialItems(qMax(1, initialItems))
    {
        qRegisterMetaType<TransferInfo>("TransferInfo");
    }

    ~DeleteEngine() override
    {
        m_cancel.store(true);
        if (m_thread.joinable())
            m_thread.join();
    }

    int activeJobId() const { return m_active ? m_id : -1; }

    void cancel(int id)
    {
        if (id == m_id)
            m_cancel.store(true);
    }

    int start(bool trashMode, const QList<QUrl> &sources)
    {
        QStringList paths;
        for (const QUrl &u : sources) {
            QString p;
            if (u.isLocalFile())
                p = u.toLocalFile();
            else if (u.scheme().isEmpty())
                p = u.toString();
            if (p.isEmpty())
                continue;
            p = QDir::cleanPath(p);
            if (!paths.contains(p))
                paths << p;
        }
        if (paths.isEmpty())
            return -1;
        if (m_thread.joinable())
            m_thread.join();
        m_cancel.store(false);
        m_id = ++m_nextId;
        m_active = true;
        const int id = m_id;
        TransferInfo startInfo;
        startInfo.id = id;
        startInfo.type = trashMode ? TransferInfo::Type::Trash : TransferInfo::Type::Delete;
        startInfo.filesTotal = m_initialItems;
        startInfo.filesDone = 0;
        startInfo.title = opTitle(startInfo.type, m_initialItems, false, false, false);
        if (m_onStarted)
            m_onStarted(startInfo);
        m_thread = std::thread([this, id, trashMode, paths]() { run(id, trashMode, paths); });
        return id;
    }

private:
    static QString errText(int e) { return QString::fromLocal8Bit(std::strerror(e)); }

    void postProgress(const TransferInfo &info)
    {
        QMetaObject::invokeMethod(m_ctx, [this, info]() {
            if (m_onProgress)
                m_onProgress(info);
        }, Qt::QueuedConnection);
    }

    void finish(int id, bool ok, const QString &error)
    {
        QMetaObject::invokeMethod(m_ctx, [this, id, ok, error]() {
            if (m_thread.joinable())
                m_thread.join();
            m_active = false;
            if (m_onFinished)
                m_onFinished(id, ok, error);
        }, Qt::QueuedConnection);
    }

    void runTrash(int id, const QStringList &paths)
    {
        const int total = int(paths.size());
        int lastPercent = -1;
        bool canceledByUser = false;
        TrashManager tm;
        tm.setAutoDetectVolumes(true);
        QStringList errs;
        const bool ok = tm.moveToTrash(paths, &errs, [&](int done, int tot, const QString &cur) {
            TransferInfo pi;
            pi.id = id;
            pi.type = TransferInfo::Type::Trash;
            pi.filesTotal = qMax(1, tot);
            pi.filesDone = qBound(0, done, pi.filesTotal);
            pi.bytesTotal = pi.filesTotal;
            pi.bytesDone = pi.filesDone;
            pi.percent = pi.filesTotal > 0 ? qBound(0, int(pi.bytesDone * 100 / pi.bytesTotal), 100) : 0;
            pi.currentFile = (cur == QStringLiteral("Actualizando papelera…")) ? QString() : cur;
            lastPercent = pi.percent;
            postProgress(pi);
        });
        if (m_cancel.load())
            canceledByUser = true;
        TransferInfo fin;
        fin.id = id;
        fin.type = TransferInfo::Type::Trash;
        fin.filesTotal = qMax(1, total);
        fin.filesDone = fin.filesTotal;
        fin.bytesTotal = fin.filesTotal;
        fin.bytesDone = fin.filesTotal;
        fin.percent = 100;
        postProgress(fin);
        Q_UNUSED(lastPercent);
        if (canceledByUser) {
            finish(id, false, QStringLiteral("Cancelado"));
        } else if (!ok) {
            finish(id, false, errs.isEmpty() ? QStringLiteral("No se pudo mover a la papelera") : errs.first());
        } else {
            finish(id, true, QString());
        }
    }

    void run(int id, bool trashMode, const QStringList &paths)
    {
        if (trashMode) {
            runTrash(id, paths);
            return;
        }

        // Fase 1: contar archivos y bytes (indeterminado en la ventana).
        uint64_t totalFiles = 0;
        uint64_t totalBytes = 0;
        QString firstError;
        QElapsedTimer scanClock;
        scanClock.start();
        bool scanEmit = false;
        QString scanCurrent;
        TransferInfo scanInfo;
        scanInfo.id = id;
        scanInfo.type = TransferInfo::Type::Delete;

        std::function<void(const QString &)> scanPath = [&](const QString &p) {
            if (m_cancel.load())
                return;
            struct stat st;
            const QByteArray enc = QFile::encodeName(p);
            if (::lstat(enc.constData(), &st) != 0) {
                if (firstError.isEmpty())
                    firstError = QStringLiteral("No se pudo consultar «%1»: %2").arg(p, errText(errno));
                return;
            }
            scanCurrent = QFileInfo(p).fileName();
            if (scanClock.elapsed() >= 110) {
                scanClock.restart();
                scanInfo.currentFile = scanCurrent;
                postProgress(scanInfo);
            }
            if (S_ISDIR(st.st_mode)) {
                DIR *dir = ::opendir(enc.constData());
                if (!dir) {
                    if (firstError.isEmpty())
                        firstError = QStringLiteral("No se pudo abrir «%1»: %2").arg(p, errText(errno));
                    return;
                }
                QStringList names;
                while (struct dirent *de = ::readdir(dir)) {
                    if (std::strcmp(de->d_name, ".") == 0 || std::strcmp(de->d_name, "..") == 0)
                        continue;
                    names << QString::fromLocal8Bit(de->d_name);
                }
                ::closedir(dir);
                for (const QString &n : names) {
                    scanPath(p + QLatin1Char('/') + n);
                    if (m_cancel.load())
                        return;
                }
            } else {
                ++totalFiles;
                if (S_ISREG(st.st_mode))
                    totalBytes += uint64_t(st.st_size);
            }
        };
        for (const QString &p : paths) {
            scanPath(p);
            if (m_cancel.load()) {
                finish(id, false, QStringLiteral("Cancelado"));
                return;
            }
        }
        Q_UNUSED(scanEmit);

        const uint64_t shownFiles = qMax<uint64_t>(1, totalFiles);
        const bool useBytes = totalBytes > 0;
        {
            TransferInfo pi;
            pi.id = id;
            pi.type = TransferInfo::Type::Delete;
            pi.filesTotal = int(shownFiles);
            pi.filesDone = 0;
            pi.bytesTotal = useBytes ? totalBytes : shownFiles;
            pi.bytesDone = 0;
            pi.percent = 0;
            pi.etaSeconds = -1;
            postProgress(pi);
        }

        // Fase 2: borrar recursivamente con progreso.
        uint64_t filesDone = 0;
        uint64_t bytesDone = 0;
        QElapsedTimer totalClock;
        QElapsedTimer emitClock;
        totalClock.start();
        emitClock.start();
        QString current;

        auto emitProgress = [&](bool force) {
            if (!force && emitClock.elapsed() < 70)
                return;
            emitClock.restart();
            TransferInfo pi;
            pi.id = id;
            pi.type = TransferInfo::Type::Delete;
            pi.filesTotal = int(shownFiles);
            pi.filesDone = int(qMin(filesDone, shownFiles));
            pi.bytesTotal = useBytes ? totalBytes : shownFiles;
            pi.bytesDone = useBytes ? bytesDone : filesDone;
            if (pi.bytesTotal > 0)
                pi.percent = qBound(0, int(pi.bytesDone * 100 / pi.bytesTotal), 100);
            else
                pi.percent = 100;
            const qreal secs = totalClock.elapsed() / 1000.0;
            pi.speedBps = (useBytes && secs > 0.02) ? qreal(bytesDone) / secs : 0.0;
            if (useBytes && pi.bytesDone < pi.bytesTotal && pi.speedBps > 1.0)
                pi.etaSeconds = qint64(qCeil(qreal(pi.bytesTotal - pi.bytesDone) / pi.speedBps));
            else if (!useBytes && pi.filesDone < pi.filesTotal)
                pi.etaSeconds = -1;
            else
                pi.etaSeconds = 0;
            pi.currentFile = current;
            postProgress(pi);
        };

        std::function<bool(const QString &)> deletePath = [&](const QString &p) -> bool {
            if (m_cancel.load())
                return false;
            struct stat st;
            const QByteArray enc = QFile::encodeName(p);
            if (::lstat(enc.constData(), &st) != 0) {
                if (errno == ENOENT)
                    return true;
                if (firstError.isEmpty())
                    firstError = QStringLiteral("No se pudo consultar «%1»: %2").arg(p, errText(errno));
                return false;
            }
            if (S_ISDIR(st.st_mode)) {
                DIR *dir = ::opendir(enc.constData());
                if (!dir) {
                    if (firstError.isEmpty())
                        firstError = QStringLiteral("No se pudo abrir «%1»: %2").arg(p, errText(errno));
                    return false;
                }
                QStringList names;
                while (struct dirent *de = ::readdir(dir)) {
                    if (std::strcmp(de->d_name, ".") == 0 || std::strcmp(de->d_name, "..") == 0)
                        continue;
                    names << QString::fromLocal8Bit(de->d_name);
                }
                ::closedir(dir);
                bool allOk = true;
                for (const QString &n : names) {
                    if (m_cancel.load())
                        return false;
                    if (!deletePath(p + QLatin1Char('/') + n))
                        allOk = false;
                }
                if (m_cancel.load())
                    return false;
                if (::rmdir(enc.constData()) != 0 && errno != ENOENT) {
                    if (firstError.isEmpty())
                        firstError = QStringLiteral("No se pudo eliminar la carpeta «%1»: %2").arg(p, errText(errno));
                    allOk = false;
                }
                return allOk;
            }
            current = QFileInfo(p).fileName();
            if (::unlink(enc.constData()) != 0 && errno != ENOENT) {
                if (firstError.isEmpty())
                    firstError = QStringLiteral("No se pudo eliminar «%1»: %2").arg(p, errText(errno));
                return false;
            }
            ++filesDone;
            if (S_ISREG(st.st_mode))
                bytesDone += uint64_t(st.st_size);
            emitProgress(false);
            return true;
        };

        for (const QString &p : paths) {
            if (m_cancel.load()) {
                finish(id, false, QStringLiteral("Cancelado"));
                return;
            }
            deletePath(p);
            if (m_cancel.load()) {
                finish(id, false, QStringLiteral("Cancelado"));
                return;
            }
        }
        filesDone = shownFiles;
        if (useBytes)
            bytesDone = totalBytes;
        emitProgress(true);
        finish(id, firstError.isEmpty(), firstError);
    }

    QObject *m_ctx = nullptr;
    StartedCb m_onStarted;
    ProgressCb m_onProgress;
    FinishedCb m_onFinished;
    int m_initialItems = 1;
    int m_nextId = 0;
    int m_id = 0;
    bool m_active = false;
    std::atomic_bool m_cancel{false};
    std::thread m_thread;
};

class TransferWindow : public QMainWindow
{
public:
    TransferWindow(const QUrl &dest, const QList<QUrl> &sources, bool clearClipboard,
                   bool autoClose, const QString &screenshotPath)
        : m_sources(sources)
        , m_clearClipboard(clearClipboard)
        , m_autoClose(autoClose)
        , m_screenshotPath(screenshotPath)
    {
        setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setWindowTitle(QStringLiteral("Transferencia — Archivos"));

        auto *panel = new GlassPanel(this);
        panel->setStyleSheet(appStyleSheet());
        setCentralWidget(panel);

        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(24, 18, 24, 18);
        layout->setSpacing(8);

        // Header: título + botones (expandir, minimizar, cerrar)
        auto *header = new QHBoxLayout;
        header->setSpacing(4);
        m_title = new QLabel(QStringLiteral("Preparando transferencia…"), panel);
        m_title->setObjectName(QStringLiteral("trTitle"));
        header->addWidget(m_title, 1);
        auto *minBtn = new QToolButton(panel);
        minBtn->setText(QStringLiteral("—"));
        minBtn->setToolTip(QStringLiteral("Minimizar"));
        minBtn->setFixedSize(28, 28);
        minBtn->setCursor(Qt::PointingHandCursor);
        connect(minBtn, &QToolButton::clicked, this, [this]() { showMinimized(); });
        header->addWidget(minBtn);
        auto *closeBtn = new QToolButton(panel);
        closeBtn->setText(QStringLiteral("✕"));
        closeBtn->setToolTip(QStringLiteral("Cerrar"));
        closeBtn->setFixedSize(28, 28);
        closeBtn->setCursor(Qt::PointingHandCursor);
        connect(closeBtn, &QToolButton::clicked, this, [this]() { close(); });
        header->addWidget(closeBtn);
        layout->addLayout(header);

        // Origen y destino (compacto: una línea cada uno, elididos al medio)
        m_originLabel = new QLabel(panel);
        m_originLabel->setObjectName(QStringLiteral("trDest"));
        m_originLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        layout->addWidget(m_originLabel);
        m_compactDest = new QLabel(panel);
        m_compactDest->setObjectName(QStringLiteral("trDest"));
        m_compactDest->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        layout->addWidget(m_compactDest);

        // Gráfico de velocidad + progreso
        m_graph = new SpeedGraph(panel);
        layout->addWidget(m_graph);

        // Fila de estadísticas: % | velocidad | ETA
        auto *statsRow = new QHBoxLayout;
        statsRow->setSpacing(10);
        m_pct = new QLabel(QStringLiteral("0 %"), panel);
        m_pct->setObjectName(QStringLiteral("trPct"));
        statsRow->addWidget(m_pct);
        statsRow->addStretch(1);
        m_speed = new QLabel(QString(), panel);
        m_speed->setObjectName(QStringLiteral("trStat"));
        statsRow->addWidget(m_speed);
        m_eta = new QLabel(QStringLiteral("calculando…"), panel);
        m_eta->setObjectName(QStringLiteral("trDest"));
        statsRow->addWidget(m_eta);
        layout->addLayout(statsRow);

        // Archivos restantes y archivo actual (siempre visibles en modo compacto)
        m_remaining = new QLabel(QStringLiteral("Quedan %1 elementos").arg(m_sources.size()), panel);
        m_remaining->setObjectName(QStringLiteral("trRemaining"));
        layout->addWidget(m_remaining);
        m_currentFile = new QLabel(QStringLiteral("Archivo actual: —"), panel);
        m_currentFile->setObjectName(QStringLiteral("trDetail"));
        m_currentFile->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        layout->addWidget(m_currentFile);

        layout->addStretch(1);

        // Botón principal (Cancelar / Cerrar)
        auto *footer = new QHBoxLayout;
        footer->addStretch(1);
        m_button = new QPushButton(QStringLiteral("Cancelar"), panel);
        m_button->setCursor(Qt::PointingHandCursor);
        m_button->setMinimumWidth(116);
        connect(m_button, &QPushButton::clicked, this, &TransferWindow::onButton);
        footer->addWidget(m_button);
        layout->addLayout(footer);

        // Textos base
        m_destString = displayUrl(dest);
        m_compactDestFull = QStringLiteral("A: %1").arg(m_destString);
        m_originFull = QStringLiteral("De: %1").arg(originSummary(sources));

        resize(kWidth, kCompactHeight);
        updateCompactTexts();
    }

    void setControl(std::function<int()> activeId, std::function<void(int)> cancel)
    {
        m_activeIdFn = std::move(activeId);
        m_cancelFn = std::move(cancel);
    }

    void connectEngine(TransferEngine *engine)
    {
        setControl([engine]() { return engine->activeJobId(); }, [engine](int id) { engine->cancel(id); });
        connect(engine, &TransferEngine::transferStarted, this, &TransferWindow::onStarted);
        connect(engine, &TransferEngine::transferProgress, this, &TransferWindow::onProgress);
        connect(engine, &TransferEngine::transferFinished, this, &TransferWindow::onFinished);
    }

    void acceptStarted(const TransferInfo &info) { onStarted(info); }
    void acceptProgress(const TransferInfo &info) { onProgress(info); }
    void acceptFinished(int id, bool ok, const QString &error) { onFinished(id, ok, error); }

    void begin()

    {
        m_graph->reset();
    }

protected:
    void showEvent(QShowEvent *event) override
    {
        QMainWindow::showEvent(event);
        QTimer::singleShot(0, this, [this]() {
            if (QWindow *w = windowHandle())
                KWindowEffects::enableBlurBehind(w, true);
        });
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QMainWindow::resizeEvent(event);
        updateCompactTexts();
    }

    void closeEvent(QCloseEvent *event) override
    {
        if (m_active) {
            m_closeAfterFinish = true;
            cancelActive();
            event->ignore();
            return;
        }
        event->accept();
    }

private:
    static constexpr int kWidth = 540;
    static constexpr int kCompactHeight = 316;


    static QString originSummary(const QList<QUrl> &sources)
    {
        if (sources.isEmpty())
            return QStringLiteral("—");
        if (sources.size() == 1)
            return displayUrl(sources.first());
        QSet<QString> parents;
        QString firstParent;
        for (const QUrl &u : sources) {
            const QUrl dir = u.adjusted(QUrl::RemoveFilename);
            const QString p = displayUrl(dir.isEmpty() ? u : dir);
            if (firstParent.isEmpty())
                firstParent = p;
            parents.insert(p);
        }
        if (parents.size() == 1)
            return firstParent;
        return QStringLiteral("%1 elementos").arg(sources.size());
    }

    void updateCompactTexts()
    {
        if (!m_compactDest)
            return;
        const int avail = qMax(80, width() - 48);
        if (m_originLabel && !m_originFull.isEmpty()) {
            m_originLabel->setText(m_originLabel->fontMetrics().elidedText(m_originFull, Qt::ElideMiddle, avail));
            m_originLabel->setToolTip(m_originFull);
        }
        m_compactDest->setText(m_compactDest->fontMetrics().elidedText(m_compactDestFull, Qt::ElideMiddle, avail));
        m_compactDest->setToolTip(m_compactDestFull);
        if (m_currentFile) {
            const QString full = !m_errorText.isEmpty()
                                     ? m_errorText
                                     : (m_fileCurrent.isEmpty() ? QStringLiteral("Archivo actual: —")
                                                                : QStringLiteral("Archivo actual: %1").arg(m_fileCurrent));
            m_currentFile->setText(m_currentFile->fontMetrics().elidedText(full, Qt::ElideMiddle, avail));
            m_currentFile->setToolTip(full);
        }
    }

    void cancelActive()
    {
        if (!m_active)
            return;
        m_button->setEnabled(false);
        m_button->setText(QStringLiteral("Cancelando…"));
        const int id = m_activeIdFn ? m_activeIdFn() : -1;
        if (id >= 0 && m_cancelFn)
            m_cancelFn(id);
    }

    void onButton()
    {
        if (m_active)
            cancelActive();
        else
            close();
    }

    QString displayTitle() const
    {
        return m_title ? m_title->text() : QStringLiteral("Transferencia");
    }

    void applyPrimaryButton(bool primary)
    {
        if (!m_button)
            return;
        m_button->setObjectName(primary ? QStringLiteral("trPrimary") : QString());
        m_button->style()->unpolish(m_button);
        m_button->style()->polish(m_button);
    }

    void onStarted(const TransferInfo &info)
    {
        m_info = info;
        m_type = info.type;
        m_active = true;
        m_finished = false;
        m_errorText.clear();
        const int items = info.filesTotal > 0 ? info.filesTotal : int(m_sources.size());
        m_itemsTotal = items;
        m_title->setText(opTitle(info.type, items, false, false, false));
        setWindowTitle(m_title->text() + QStringLiteral(" — Archivos"));
        const bool destructive = info.type == TransferInfo::Type::Delete || info.type == TransferInfo::Type::Trash;
        m_compactDest->setVisible(!destructive);
        m_destString = destructive ? QString() : displayUrl(info.destination);
        m_compactDestFull = destructive ? QString() : QStringLiteral("A: %1").arg(m_destString);
        m_originFull = QStringLiteral("De: %1").arg(originSummary(m_sources));
        updateCompactTexts();
        m_graph->reset();
        m_pct->setText(QStringLiteral("0 %"));
        m_speed->clear();
        m_eta->setText(QStringLiteral("calculando…"));
        m_fileCurrent.clear();
        m_remaining->setText(remainingText(items, 0));
        const QString originFirst = m_sources.isEmpty() ? QString() : m_sources.first().fileName();
        if (!originFirst.isEmpty() && info.currentFile.isEmpty()) {
            m_fileCurrent = originFirst;
        }
        updateCompactTexts();
        applyPrimaryButton(false);
        m_button->setEnabled(true);
        m_button->setText(QStringLiteral("Cancelar"));
    }

    void onProgress(const TransferInfo &info)
    {
        if (!m_active)
            return;
        m_info = info;
        m_graph->setProgress(info);
        if (info.bytesTotal <= 0 && info.filesTotal <= 0) {
            m_pct->setText(QStringLiteral("…"));
            m_speed->clear();
            m_eta->setText(QStringLiteral("calculando…"));
            if (!info.currentFile.isEmpty())
                m_fileCurrent = info.currentFile;
            m_remaining->setText(QStringLiteral("Calculando…"));
            updateCompactTexts();
            return;
        }
        if (info.bytesTotal > 0) {
            m_pct->setText(QStringLiteral("%1 %").arg(info.percent));
            m_speed->setText(speedText(info.speedBps));
            if (info.etaSeconds >= 0)
                m_eta->setText(QStringLiteral("faltan %1").arg(etaText(info.etaSeconds)));
            else
                m_eta->setText(QStringLiteral("calculando…"));
        } else {
            m_pct->setText(QStringLiteral("…"));
            m_speed->setText(speedText(info.speedBps));
            m_eta->setText(QStringLiteral("calculando…"));
        }
        if (!info.currentFile.isEmpty())
            m_fileCurrent = info.currentFile;
        const int total = info.filesTotal > 0 ? info.filesTotal : m_itemsTotal;
        m_remaining->setText(remainingText(total, info.filesDone));
        updateCompactTexts();
    }

    static QString remainingText(int total, int done)
    {
        const int rem = qMax(0, total - qMax(0, done));
        if (rem == 0)
            return QStringLiteral("Quedan 0 archivos");
        return rem == 1 ? QStringLiteral("Queda 1 archivo") : QStringLiteral("Quedan %1 archivos").arg(rem);
    }

    void onFinished(int, bool ok, const QString &error)
    {
        m_active = false;
        m_finished = true;
        const bool canceled = !ok && error.contains(QStringLiteral("cancel"), Qt::CaseInsensitive);
        m_graph->setFinished(ok, canceled);
        m_title->setText(opTitle(m_type, m_itemsTotal, ok, !ok, canceled));
        setWindowTitle(m_title->text() + QStringLiteral(" — Archivos"));
        m_button->setEnabled(true);
        m_button->setText(QStringLiteral("Cerrar"));
        applyPrimaryButton(true);
        if (ok) {
            m_pct->setText(QStringLiteral("100 %"));
            m_speed->clear();
            m_eta->setText(QStringLiteral("Listo"));
            m_remaining->setText(QStringLiteral("Quedan 0 archivos"));
            if (m_clearClipboard) {
                if (QClipboard *cb = QGuiApplication::clipboard())
                    cb->clear();
            }
        } else if (canceled) {
            m_eta->setText(QStringLiteral("Cancelado"));
            m_graph->setFailedStyle();
        } else {
            m_eta->setText(QStringLiteral("Error"));
            m_errorText = error.isEmpty() ? QStringLiteral("La operación no se pudo completar.") : error;
            m_graph->setFailedStyle();
        }
        updateCompactTexts();
        if (!m_screenshotPath.isEmpty()) {
            QTimer::singleShot(420, this, [this]() {
                grab().save(m_screenshotPath);
                close();
            });
        } else if (m_autoClose) {
            QTimer::singleShot(350, this, &QWidget::close);
        } else if (m_closeAfterFinish) {
            QTimer::singleShot(0, this, &QWidget::close);
        }
    }

    std::function<int()> m_activeIdFn;
    std::function<void(int)> m_cancelFn;
    QList<QUrl> m_sources;
    bool m_clearClipboard = false;
    bool m_autoClose = false;
    QString m_screenshotPath;
    bool m_active = false;
    bool m_finished = false;
    bool m_closeAfterFinish = false;
    TransferInfo m_info;
    TransferInfo::Type m_type = TransferInfo::Type::Copy;
    int m_itemsTotal = 1;
    QString m_destString;
    QString m_compactDestFull;
    QString m_originFull;
    QString m_fileCurrent;
    QString m_errorText;

    QLabel *m_title = nullptr;
    QLabel *m_originLabel = nullptr;
    QLabel *m_compactDest = nullptr;
    QLabel *m_pct = nullptr;
    QLabel *m_speed = nullptr;
    QLabel *m_eta = nullptr;
    QLabel *m_remaining = nullptr;
    QLabel *m_currentFile = nullptr;
    SpeedGraph *m_graph = nullptr;
    QPushButton *m_button = nullptr;
};

QUrl urlFromArg(const QString &arg)
{
    QUrl u = QUrl::fromEncoded(arg.toUtf8());
    if (!u.isValid() || u.scheme().isEmpty())
        u = QUrl::fromLocalFile(arg);
    return u;
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("rexx"));
    QApplication::setApplicationName(QStringLiteral("archivos"));
    QApplication::setApplicationDisplayName(QStringLiteral("Archivos"));
    QApplication::setDesktopFileName(QStringLiteral("org.rexx.archivos"));

    QString op;
    QString destArg;
    bool clearClipboard = false;
    bool autoClose = false;
    QString screenshotPath;
    QStringList sourceArgs;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString &a = args.at(i);
        if (a == QLatin1String("--")) {
            for (int j = i + 1; j < args.size(); ++j)
                sourceArgs << args.at(j);
            break;
        }
        if (a == QLatin1String("--op") && i + 1 < args.size()) {
            op = args.at(++i);
        } else if (a == QLatin1String("--dest") && i + 1 < args.size()) {
            destArg = args.at(++i);
        } else if (a == QLatin1String("--clear-clipboard")) {
            clearClipboard = true;
        } else if (a == QLatin1String("--auto-close")) {
            autoClose = true;
        } else if (a == QLatin1String("--screenshot") && i + 1 < args.size()) {
            screenshotPath = args.at(++i);
        }
    }
    const bool isCopyMove = (op == QLatin1String("copy") || op == QLatin1String("move"));
    const bool isDeleteOp = (op == QLatin1String("delete") || op == QLatin1String("trash"));
    if ((!isCopyMove && !isDeleteOp) || (isCopyMove && destArg.isEmpty()) || sourceArgs.isEmpty()) {
        QTextStream(stderr) << "Uso: archivos-transfer --op copy|move|delete|trash [--dest <url>] [--clear-clipboard] [--auto-close] -- <url-fuente>...\n";
        return 2;
    }

    theme::loadSettings();
    theme::applyAppPalette();

    QList<QUrl> sources;
    for (const QString &s : sourceArgs)
        sources << urlFromArg(s);
    const QUrl dest = destArg.isEmpty() ? QUrl() : urlFromArg(destArg);

    TransferWindow window(dest, sources, clearClipboard, autoClose, screenshotPath);
    window.begin();

    if (isCopyMove) {
        TransferEngine engine;
        window.connectEngine(&engine);
        engine.setParentWidget(&window);
        window.show();
        const int id = (op == QLatin1String("move")) ? engine.moveTo(sources, dest) : engine.copyTo(sources, dest);
        if (id < 0) {
            QTextStream(stderr) << "archivos-transfer: no hay fuentes válidas para transferir\n";
            return 1;
        }
        return app.exec();
    }

    DeleteEngine engine(&window,
                        [&window](const TransferInfo &i) { window.acceptStarted(i); },
                        [&window](const TransferInfo &i) { window.acceptProgress(i); },
                        [&window](int id, bool ok, const QString &e) {
                            if (!ok)
                                QTextStream(stderr) << "archivos-transfer: " << e << "\n";
                            window.acceptFinished(id, ok, e);
                        },
                        int(sources.size()));
    window.setControl([&engine]() { return engine.activeJobId(); }, [&engine](int id) { engine.cancel(id); });
    const int id = engine.start(op == QLatin1String("trash"), sources);
    if (id < 0) {
        QTextStream(stderr) << "archivos-transfer: no hay rutas válidas para eliminar\n";
        return 1;
    }
    window.show();
    return app.exec();
}
