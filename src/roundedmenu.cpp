#include "roundedmenu.h"

#include <QAction>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QShowEvent>
#include <QTimer>
#include <QWindow>

#include <KWindowEffects>

#include "theme.h"

using namespace theme;

namespace {
constexpr qreal kRadius = 12.0;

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

QColor menuBaseColor()
{
    const Palette p = pal();
    const QColor bg = opaque(p.bg);
    const QColor card = opaque(p.card);
    if (isLight())
        return card;
    return QColor((bg.red() * 2 + card.red()) / 3, (bg.green() * 2 + card.green()) / 3,
                  (bg.blue() * 2 + card.blue()) / 3);
}

QString cssRgba(const QColor &c, int alpha)
{
    return QStringLiteral("rgba(%1, %2, %3, %4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(alpha);
}
} // namespace

RoundedMenu::RoundedMenu(QWidget *parent)
    : QMenu(parent)
{
    setWindowFlags(windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    QPalette qp = palette();
    qp.setColor(QPalette::Window, QColor(0, 0, 0, 0));
    setPalette(qp);
    setFont(uiFont(13));
    applyRoundedStyle();
}

RoundedMenu::RoundedMenu(const QString &title, QWidget *parent)
    : QMenu(title, parent)
{
    setWindowFlags(windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    QPalette qp = palette();
    qp.setColor(QPalette::Window, QColor(0, 0, 0, 0));
    setPalette(qp);
    setFont(uiFont(13));
    applyRoundedStyle();
}

void RoundedMenu::applyRoundedStyle()
{
    const Palette p = pal();
    const QColor text = opaque(p.text);
    const QColor dim = opaque(p.dim);
    QPalette qp = palette();
    qp.setColor(QPalette::Window, QColor(0, 0, 0, 0));
    qp.setColor(QPalette::WindowText, text);
    qp.setColor(QPalette::Text, text);
    qp.setColor(QPalette::Button, QColor(0, 0, 0, 0));
    qp.setColor(QPalette::ButtonText, text);
    qp.setColor(QPalette::Highlight, QColor(p.accent.red(), p.accent.green(), p.accent.blue(), 64));
    qp.setColor(QPalette::HighlightedText, text);
    qp.setColor(QPalette::Disabled, QPalette::Text, dim);
    qp.setColor(QPalette::Disabled, QPalette::WindowText, dim);
    setPalette(qp);
    updateStyleForIcons();
}

void RoundedMenu::updateStyleForIcons()
{
    const Palette p = pal();
    const QColor base = menuBaseColor();
    const QColor text = opaque(p.text);
    const QColor dim = opaque(p.dim);
    const QColor sep = over(p.line, base);
    const QString sel = cssRgba(p.accent, 70);
    const QString selBorder = cssRgba(p.accent, 115);
    const QString sepCss = cssRgba(sep, 170);
    const QString itemPad = m_hasIcons ? QStringLiteral("padding: 8px 30px 8px 36px;")
                                       : QStringLiteral("padding: 8px 26px 8px 14px;");
    const QString iconRule = m_hasIcons ? QStringLiteral("QMenu::icon { position: absolute; left: 13px; }") : QString();
    const QString sheet = QStringLiteral(
                              "QMenu { background: transparent; border: none; padding: 8px 5px; color: %1; }"
                              "QMenu::item { %2 margin: 2px 4px; border-radius: 7px; background-color: transparent;"
                              " border: 1px solid transparent; color: %1; }"
                              "QMenu::item:selected { background-color: %3; border: 1px solid %4; color: %1; }"
                              "QMenu::item:disabled { color: %5; }"
                              "QMenu::separator { height: 1px; background: %6; margin: 6px 12px; }"
                              "%7")
                              .arg(opaque(text).name(QColor::HexRgb), itemPad, sel, selBorder,
                                   opaque(dim).name(QColor::HexRgb), sepCss, iconRule);
    setStyleSheet(sheet);
}

void RoundedMenu::showEvent(QShowEvent *event)
{
    bool hasIcons = false;
    const QList<QAction *> acts = actions();
    for (const QAction *a : acts) {
        if (a && !a->icon().isNull()) {
            hasIcons = true;
            break;
        }
    }
    if (hasIcons != m_hasIcons || !m_styleInitialized) {
        m_hasIcons = hasIcons;
        m_styleInitialized = true;
        updateStyleForIcons();
    }
    QMenu::showEvent(event);
    QTimer::singleShot(0, this, [this]() { applyBlur(); });
}

void RoundedMenu::resizeEvent(QResizeEvent *event)
{
    QMenu::resizeEvent(event);
    if (isVisible())
        QTimer::singleShot(0, this, [this]() { applyBlur(); });
}

void RoundedMenu::applyBlur()
{
    if (!isVisible())
        return;
    QWindow *win = windowHandle();
    if (!win)
        return;
    KWindowEffects::enableBlurBehind(win, true);
}

void RoundedMenu::paintEvent(QPaintEvent *event)
{
    // Primero los ítems (el QSS deja el fondo del QMenu transparente), luego el
    // panel redondeado semitransparente por debajo con DestinationOver.
    QMenu::paintEvent(event);

    const Palette p = pal();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath path;
    path.addRoundedRect(r, kRadius, kRadius);

    const bool light = isLight();
    const int alpha = currentStyle() == Style::Blur ? 205 : (isTranslucent() ? 214 : 228);
    const QColor base = menuBaseColor();
    QColor bg = base;
    bg.setAlpha(alpha);

    painter.setCompositionMode(QPainter::CompositionMode_DestinationOver);
    painter.fillPath(path, bg);
    // Brillo superior muy sutil
    QLinearGradient sheen(0, 0, 0, qMin<qreal>(height(), 64.0));
    sheen.setColorAt(0.0, light ? QColor(255, 255, 255, 80) : QColor(255, 255, 255, 18));
    sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
    painter.fillPath(path, sheen);

    QColor border = over(p.lineStrong, base);
    border.setAlpha(light ? 150 : 180);
    QPen pen(border);
    pen.setWidthF(1.0);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
}
