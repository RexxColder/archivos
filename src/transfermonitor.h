#pragma once

#include <QHash>
#include <QPointer>
#include <QRectF>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include "transferengine.h"

class QEvent;
class QMouseEvent;
class QPainter;
class QPaintEvent;

// Overlay flotante con tarjetas de progreso para las transferencias del engine.
//
// Se ancla abajo a la derecha de su widget padre (por defecto 24 px a la derecha y
// 78 px arriba del borde inferior, para quedar por encima del dock de 52 px).
// El propio monitor escucha los resize del padre y se reposiciona; también se puede
// llamar reposition() a mano. Sólo ocupa el rectángulo de las tarjetas, así no
// intercepta el mouse del resto de la ventana.
class TransferMonitor : public QWidget
{
    Q_OBJECT
public:
    explicit TransferMonitor(TransferEngine *engine = nullptr, QWidget *parent = nullptr);

    void setEngine(TransferEngine *engine);
    TransferEngine *engine() const;

    void setAnchorMargins(int right, int bottom);
    int anchorRight() const;
    int anchorBottom() const;

    void setNotificationsEnabled(bool enabled);
    bool notificationsEnabled() const;

    void reposition();
    bool hasCards() const;
    int cardCount() const;

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class CardState { Active, Success, Canceled, Error };
    enum class Button { None, Pin, Close };

    struct Card {
        TransferInfo info;
        CardState state = CardState::Active;
        QString error;
        bool pinned = false;
    };

    void onStarted(const TransferInfo &info);
    void onProgress(const TransferInfo &info);
    void onFinished(int id, bool ok, const QString &error);

    void addCard(const TransferInfo &info);
    void removeCard(int id);
    void startCloseTimer(int id, int ms);
    void stopCloseTimer(int id);
    void clearCards();

    void layoutCards();
    int cardHeight(CardState state) const;
    QRectF cardRect(int id) const;
    QRectF pinRect(int id) const;
    QRectF closeRect(int id) const;
    int cardAt(const QPointF &pos) const;
    Button buttonAt(int id, const QPointF &pos) const;

    void paintCard(QPainter &p, const Card &card, const QRectF &r) const;
    void paintPinGlyph(QPainter &p, const QRectF &r, const QColor &color, bool filled) const;
    void notifyFinished(bool ok, const TransferInfo &info, const QString &error) const;

    QPointer<TransferEngine> m_engine;
    QVector<int> m_order;
    QHash<int, Card> m_cards;
    QHash<int, QRectF> m_rects;
    QHash<int, QTimer *> m_closeTimers;
    int m_marginRight = 24;
    int m_marginBottom = 78;
    bool m_notificationsEnabled = true;
    int m_hoverCard = -1;
    Button m_hoverButton = Button::None;
    int m_pressCard = -1;
    Button m_pressButton = Button::None;
};
