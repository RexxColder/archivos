#include "transfermonitor.h"

#include <QDir>
#include <QEvent>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QtMath>

#include <utility>

#include <KNotification>

#include "theme.h"

using namespace theme;

namespace {
constexpr int kCardW = 388;
constexpr int kGap = 10;
constexpr int kHActive = 144;
constexpr int kHFinished = 86;
constexpr int kHError = 96;

QString successTitle(TransferInfo::Type type)
{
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
    return QStringLiteral("Copia completada");
}

QString errorTitle(TransferInfo::Type type)
{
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
    return QStringLiteral("Error al copiar");
}

QString destinationDisplay(const QUrl &url)
{
    if (url.isLocalFile()) {
        const QString p = QDir::cleanPath(url.toLocalFile());
        return p.isEmpty() ? QStringLiteral("/") : p;
    }
    return url.toString();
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
    return QStringLiteral("%1:%2")
        .arg(seconds / 60)
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}
} // namespace

TransferMonitor::TransferMonitor(TransferEngine *engine, QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);
    hide();
    if (parent)
        parent->installEventFilter(this);
    setEngine(engine);
}

void TransferMonitor::setEngine(TransferEngine *engine)
{
    if (m_engine)
        QObject::disconnect(m_engine.data(), nullptr, this, nullptr);
    m_engine = engine;
    if (m_engine) {
        connect(m_engine, &TransferEngine::transferStarted, this, &TransferMonitor::onStarted);
        connect(m_engine, &TransferEngine::transferProgress, this, &TransferMonitor::onProgress);
        connect(m_engine, &TransferEngine::transferFinished, this, &TransferMonitor::onFinished);
    }
}

TransferEngine *TransferMonitor::engine() const
{
    return m_engine.data();
}

void TransferMonitor::setAnchorMargins(int right, int bottom)
{
    m_marginRight = qMax(0, right);
    m_marginBottom = qMax(0, bottom);
    reposition();
}

int TransferMonitor::anchorRight() const
{
    return m_marginRight;
}

int TransferMonitor::anchorBottom() const
{
    return m_marginBottom;
}

void TransferMonitor::setNotificationsEnabled(bool enabled)
{
    m_notificationsEnabled = enabled;
}

bool TransferMonitor::notificationsEnabled() const
{
    return m_notificationsEnabled;
}

bool TransferMonitor::hasCards() const
{
    return !m_order.isEmpty();
}

int TransferMonitor::cardCount() const
{
    return int(m_order.size());
}

void TransferMonitor::onStarted(const TransferInfo &info)
{
    if (m_cards.contains(info.id))
        return;
    addCard(info);
}

void TransferMonitor::onProgress(const TransferInfo &info)
{
    auto it = m_cards.find(info.id);
    if (it == m_cards.end())
        return;
    if (it->state != CardState::Active)
        return;
    it->info = info;
    update();
}

void TransferMonitor::onFinished(int id, bool ok, const QString &error)
{
    auto it = m_cards.find(id);
    if (it == m_cards.end())
        return;

    TransferInfo info = it->info;
    Card &card = it.value();
    if (ok) {
        card.state = CardState::Success;
        card.info.percent = 100;
        card.error.clear();
    } else if (error == QLatin1String("Cancelado")) {
        card.state = CardState::Canceled;
        card.error = error;
    } else {
        card.state = CardState::Error;
        card.error = error;
    }
    info = card.info;

    layoutCards();
    if (card.state == CardState::Success) {
        if (card.pinned)
            stopCloseTimer(id);
        else
            startCloseTimer(id, 1600);
    } else if (card.state == CardState::Canceled) {
        startCloseTimer(id, 1000);
    } else {
        stopCloseTimer(id); // error: queda visible hasta que el usuario la cierre
    }
    update();

    if (card.state == CardState::Success)
        notifyFinished(true, info, QString());
    else if (card.state == CardState::Error)
        notifyFinished(false, info, error);
}

void TransferMonitor::addCard(const TransferInfo &info)
{
    Card c;
    c.info = info;
    c.state = CardState::Active;
    m_order.append(info.id);
    m_cards.insert(info.id, c);
    layoutCards();
    show();
    raise();
    update();
}

void TransferMonitor::removeCard(int id)
{
    stopCloseTimer(id);
    m_cards.remove(id);
    m_order.removeAll(id);
    m_rects.remove(id);
    if (m_hoverCard == id) {
        m_hoverCard = -1;
        m_hoverButton = Button::None;
        unsetCursor();
    }
    if (m_pressCard == id) {
        m_pressCard = -1;
        m_pressButton = Button::None;
    }
    if (m_order.isEmpty()) {
        hide();
        update();
        return;
    }
    layoutCards();
    update();
}

void TransferMonitor::startCloseTimer(int id, int ms)
{
    stopCloseTimer(id);
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, this, [this, id]() { removeCard(id); });
    m_closeTimers.insert(id, timer);
    timer->start(ms);
}

void TransferMonitor::stopCloseTimer(int id)
{
    QTimer *timer = m_closeTimers.take(id);
    if (!timer)
        return;
    timer->stop();
    timer->deleteLater();
}

void TransferMonitor::clearCards()
{
    for (QTimer *t : std::as_const(m_closeTimers)) {
        if (t) {
            t->stop();
            t->deleteLater();
        }
    }
    m_closeTimers.clear();
    m_order.clear();
    m_cards.clear();
    m_rects.clear();
    m_hoverCard = -1;
    m_hoverButton = Button::None;
    m_pressCard = -1;
    m_pressButton = Button::None;
    hide();
    update();
}

int TransferMonitor::cardHeight(CardState state) const
{
    switch (state) {
    case CardState::Active:
        return kHActive;
    case CardState::Success:
    case CardState::Canceled:
        return kHFinished;
    case CardState::Error:
        return kHError;
    }
    return kHActive;
}

void TransferMonitor::layoutCards()
{
    m_rects.clear();
    if (m_order.isEmpty()) {
        hide();
        return;
    }
    qreal cursorY = 0;
    bool first = true;
    for (int id : m_order) {
        const auto it = m_cards.constFind(id);
        if (it == m_cards.constEnd())
            continue;
        if (!first)
            cursorY += kGap;
        const qreal ch = cardHeight(it->state);
        m_rects.insert(id, QRectF(0, cursorY, kCardW, ch));
        cursorY += ch;
        first = false;
    }
    const int w = kCardW;
    const int h = int(qCeil(cursorY));
    QWidget *pw = parentWidget();
    if (pw) {
        int gx = pw->width() - m_marginRight - w;
        int gy = pw->height() - m_marginBottom - h;
        gx = qMax(0, gx);
        gy = qMax(0, gy);
        setGeometry(gx, gy, w, h);
    } else {
        setGeometry(x(), y(), w, h);
    }
}

void TransferMonitor::reposition()
{
    layoutCards();
    update();
}

QRectF TransferMonitor::cardRect(int id) const
{
    return m_rects.value(id);
}

QRectF TransferMonitor::closeRect(int id) const
{
    const QRectF r = cardRect(id);
    if (!r.isValid())
        return QRectF();
    return QRectF(r.right() - 14 - 26, r.top() + 10, 26, 26);
}

QRectF TransferMonitor::pinRect(int id) const
{
    const QRectF cr = closeRect(id);
    if (!cr.isValid())
        return QRectF();
    return QRectF(cr.left() - 4 - 26, cr.top(), 26, 26);
}

int TransferMonitor::cardAt(const QPointF &pos) const
{
    for (int id : m_order) {
        const QRectF r = m_rects.value(id);
        if (r.isValid() && r.contains(pos))
            return id;
    }
    return -1;
}

TransferMonitor::Button TransferMonitor::buttonAt(int id, const QPointF &pos) const
{
    const auto it = m_cards.constFind(id);
    if (it == m_cards.constEnd())
        return Button::None;
    if (closeRect(id).contains(pos))
        return Button::Close;
    const bool hasPin = it->state == CardState::Active || it->state == CardState::Success;
    if (hasPin && pinRect(id).contains(pos))
        return Button::Pin;
    return Button::None;
}

void TransferMonitor::paintPinGlyph(QPainter &p, const QRectF &r, const QColor &color, bool filled) const
{
    const QRectF b = r.adjusted(7, 7, -7, -7);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(color, 1.6);
    pen.setCapStyle(Qt::RoundCap);
    p.setPen(pen);
    const qreal rad = qMin(b.width(), b.height()) * 0.26;
    const QPointF center(b.center().x(), b.top() + b.height() * 0.30 + rad * 0.4);
    if (filled)
        p.setBrush(color);
    else
        p.setBrush(Qt::NoBrush);
    p.drawEllipse(center, rad, rad);
    p.setBrush(Qt::NoBrush);
    p.drawLine(QPointF(center.x(), center.y() + rad + 0.5), QPointF(center.x(), b.bottom()));
    p.restore();
}

void TransferMonitor::paintCard(QPainter &p, const Card &card, const QRectF &r) const
{
    const Palette &c = pal();
    const TransferInfo &info = card.info;
    const bool hovered = (m_hoverCard == info.id);
    const bool active = card.state == CardState::Active;
    const bool success = card.state == CardState::Success;
    const bool canceled = card.state == CardState::Canceled;
    const bool error = card.state == CardState::Error;

    strokeRound(p, r, c.card, c.line, 12);

    const qreal left = r.left() + 16;
    const qreal contentW = r.width() - 32;
    const qreal top = r.top();

    const QRectF cr = closeRect(info.id);
    const bool hasPin = active || success;
    const QRectF pr = pinRect(info.id);

    if (hasPin) {
        const bool pinHover = hovered && m_hoverButton == Button::Pin;
        if (card.pinned)
            fillRound(p, pr, c.accentBg, 8);
        else if (pinHover)
            fillRound(p, pr, c.hover, 8);
        paintPinGlyph(p, pr, card.pinned ? c.accent : (pinHover ? c.text : c.dim), card.pinned);
    }
    const bool closeHover = hovered && m_hoverButton == Button::Close;
    if (closeHover)
        fillRound(p, cr, c.hover, 8);
    drawIcon(p, QStringLiteral("i-x"), cr.adjusted(6, 6, -6, -6), closeHover ? c.text : c.dim);

    QString title;
    QColor titleColor = c.text;
    if (active) {
        title = info.title.isEmpty() ? TransferEngine::typeTitle(info.type) : info.title;
    } else if (success) {
        title = successTitle(info.type);
    } else if (canceled) {
        title = QStringLiteral("Cancelado");
        titleColor = c.text2;
    } else {
        title = errorTitle(info.type);
        titleColor = c.danger;
    }

    const QRectF rightLimit = hasPin ? pr : cr;
    QRectF titleRect;
    if (active || success) {
        const QRectF pctRect(rightLimit.left() - 78, top + 12, 68, 22);
        const QString pct = QStringLiteral("%1 %").arg(active ? info.percent : 100);
        drawText(p, pctRect, Qt::AlignRight | Qt::AlignVCenter, c.accent, uiFont(13, QFont::DemiBold), pct);
        titleRect = QRectF(left, top + 11, pctRect.left() - 8 - left, 24);
    } else {
        titleRect = QRectF(left, top + 11, rightLimit.left() - 8 - left, 24);
    }
    const QFont titleFont = uiFont(13, QFont::DemiBold);
    drawText(p, titleRect, Qt::AlignLeft | Qt::AlignVCenter, titleColor, titleFont,
             elide(titleFont, title, titleRect.width()));

    // Destino
    const QFont destFont = uiFont(11);
    const qreal destTop = top + 40;
    drawIcon(p, QStringLiteral("i-folder"), QRectF(left, destTop + 2, 12, 12), c.dim);
    const QRectF destRect(left + 19, destTop, contentW - 19, 16);
    const QString destText = QFontMetricsF(destFont).elidedText(destinationDisplay(info.destination), Qt::ElideMiddle, destRect.width());
    drawText(p, destRect, Qt::AlignLeft | Qt::AlignVCenter, c.dim, destFont, destText);

    if (active) {
        const QRectF bar(left, top + 64, contentW, 6);
        fillRound(p, bar, c.track, 3);
        const int pct = qBound(0, info.percent, 100);
        if (pct > 0) {
            qreal fw = bar.width() * pct / 100.0;
            fw = qMax<qreal>(fw, bar.height());
            fillRound(p, QRectF(bar.left(), bar.top(), qMin(fw, bar.width()), bar.height()), c.accent, 3);
        }

        const QFont small = uiFont(11);
        const QString bytes = QStringLiteral("%1 de %2")
                                  .arg(formatSize(info.bytesDone),
                                       info.bytesTotal > 0 ? formatSize(info.bytesTotal) : QStringLiteral("?"));
        const qreal bytesW = contentW * 0.5;
        const QRectF bytesRect(left, top + 78, bytesW, 15);
        drawText(p, bytesRect, Qt::AlignLeft | Qt::AlignVCenter, c.text2, small, elide(small, bytes, bytesRect.width()));

        QString speedStr;
        if (info.speedBps > 0.5) {
            speedStr = speedText(info.speedBps);
            if (info.etaSeconds >= 0)
                speedStr += QStringLiteral(" · faltan %1").arg(etaText(info.etaSeconds));
        } else {
            speedStr = QStringLiteral("Calculando…");
        }
        const QRectF speedRect(left + bytesW + 6, top + 78, contentW - bytesW - 6, 15);
        drawText(p, speedRect, Qt::AlignRight | Qt::AlignVCenter, c.dim, small, elide(small, speedStr, speedRect.width()));

        const QString cur = info.currentFile.isEmpty() ? QStringLiteral("Preparando…") : info.currentFile;
        drawIcon(p, QStringLiteral("i-file"), QRectF(left, top + 99, 12, 12), c.dim);
        const QRectF curRect(left + 19, top + 97, contentW - 19, 15);
        drawText(p, curRect, Qt::AlignLeft | Qt::AlignVCenter, info.currentFile.isEmpty() ? c.dim : c.text2, small,
                 elide(small, cur, curRect.width()));

        const QFont tiny = uiFont(10);
        const QString rw = QStringLiteral("Lectura %1 · Escritura %2 · %3/%4 archivos")
                               .arg(speedText(info.readBps), speedText(info.writeBps))
                               .arg(info.filesDone)
                               .arg(qMax(info.filesTotal, info.filesDone));
        const QRectF rwRect(left, top + 116, contentW, 13);
        drawText(p, rwRect, Qt::AlignLeft | Qt::AlignVCenter, c.dim, tiny, elide(tiny, rw, rwRect.width()));
    } else if (success || canceled) {
        const QRectF bar(left, top + 64, contentW, 4);
        fillRound(p, bar, success ? c.accent : c.lineStrong, 2);
    } else if (error) {
        const QFont small = uiFont(11);
        const QRectF errRect(left, top + 64, contentW, 16);
        drawText(p, errRect, Qt::AlignLeft | Qt::AlignVCenter, c.text2, small,
                 elide(small, card.error, errRect.width()));
    }
}

void TransferMonitor::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    for (int id : m_order) {
        const auto it = m_cards.constFind(id);
        if (it == m_cards.constEnd())
            continue;
        const QRectF r = m_rects.value(id);
        if (!r.isValid())
            continue;
        paintCard(p, it.value(), r);
    }
}

void TransferMonitor::mouseMoveEvent(QMouseEvent *event)
{
    const int card = cardAt(event->position());
    const Button b = card >= 0 ? buttonAt(card, event->position()) : Button::None;
    if (card != m_hoverCard || b != m_hoverButton) {
        m_hoverCard = card;
        m_hoverButton = b;
        if (b != Button::None)
            setCursor(Qt::PointingHandCursor);
        else
            unsetCursor();
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void TransferMonitor::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_pressCard = cardAt(event->position());
        m_pressButton = m_pressCard >= 0 ? buttonAt(m_pressCard, event->position()) : Button::None;
    }
    QWidget::mousePressEvent(event);
}

void TransferMonitor::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const int card = cardAt(event->position());
        const Button b = card >= 0 ? buttonAt(card, event->position()) : Button::None;
        const bool click = (card >= 0 && card == m_pressCard && b == m_pressButton && b != Button::None);
        m_pressCard = -1;
        m_pressButton = Button::None;
        if (click) {
            const auto it = m_cards.constFind(card);
            if (it != m_cards.constEnd()) {
                if (b == Button::Pin) {
                    Card &c = m_cards[card];
                    c.pinned = !c.pinned;
                    if (c.pinned)
                        stopCloseTimer(card);
                    else if (c.state == CardState::Success || c.state == CardState::Canceled)
                        startCloseTimer(card, 1600);
                    update();
                } else if (b == Button::Close) {
                    if (it->state == CardState::Active) {
                        if (m_engine)
                            m_engine->cancel(card);
                    } else {
                        removeCard(card);
                    }
                }
            }
        }
    }
    QWidget::mouseReleaseEvent(event);
}

void TransferMonitor::leaveEvent(QEvent *event)
{
    if (m_hoverCard != -1 || m_hoverButton != Button::None) {
        m_hoverCard = -1;
        m_hoverButton = Button::None;
        unsetCursor();
        update();
    }
    QWidget::leaveEvent(event);
}

bool TransferMonitor::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize)
        layoutCards();
    return QWidget::eventFilter(watched, event);
}

void TransferMonitor::notifyFinished(bool ok, const TransferInfo &info, const QString &error) const
{
    if (!m_notificationsEnabled)
        return;
    // Evita ruido/errores en sesiones sin bus de sesión (tests offscreen, etc.).
    if (!qEnvironmentVariableIsSet("DBUS_SESSION_BUS_ADDRESS"))
        return;

    const QString dest = destinationDisplay(info.destination);
    QString title;
    QString text;
    if (ok) {
        title = successTitle(info.type);
        const int n = qMax(1, info.filesTotal > 0 ? info.filesTotal : 1);
        text = QStringLiteral("%1 · %2 archivo%3").arg(dest).arg(n).arg(n == 1 ? QString() : QStringLiteral("s"));
    } else {
        title = errorTitle(info.type);
        text = error.isEmpty() ? dest : QStringLiteral("%1 — %2").arg(dest, error);
    }
    if (text.size() > 240)
        text = text.left(239) + QStringLiteral("…");

    KNotification::event(QStringLiteral("archivosTransferFinished"), title, text, QPixmap(),
                         KNotification::CloseOnTimeout, QStringLiteral("archivos"));
}
