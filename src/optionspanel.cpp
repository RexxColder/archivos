#include "optionspanel.h"

#include <QColorDialog>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>

#include "appsettings.h"

using namespace theme;

OptionsPanel::OptionsPanel(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    hide();
}

void OptionsPanel::openPanel()
{
    if (parentWidget())
        setGeometry(parentWidget()->rect());
    refreshSystemAccent();
    m_hoverTab = -1;
    m_hoverOption = -1;
    m_hoverToggle = -1;
    m_hoverIconSize = -1;
    show();
    raise();
    setFocus(Qt::OtherFocusReason);
    update();
}

void OptionsPanel::setTabIndex(int tab)
{
    m_tab = qBound(0, tab, 2);
    m_hoverOption = -1;
    m_hoverToggle = -1;
    m_hoverIconSize = -1;
    update();
}

void OptionsPanel::closePanel()
{
    m_hoverTab = -1;
    m_hoverOption = -1;
    m_hoverToggle = -1;
    m_hoverIconSize = -1;
    m_hoverClose = false;
    m_hoverSlider = false;
    m_hoverKde = false;
    m_hoverPick = false;
    m_draggingSlider = false;
    hide();
}

QRectF OptionsPanel::cardRect() const
{
    const qreal w = 620, h = 396;
    return QRectF((width() - w) / 2.0, (height() - h) / 2.0, w, h);
}

QRectF OptionsPanel::closeRect() const
{
    const QRectF c = cardRect();
    return QRectF(c.right() - 22 - 28, c.top() + 15, 28, 28);
}

QRectF OptionsPanel::tabRect(int index) const
{
    const QRectF c = cardRect();
    const qreal y = c.top() + 52;
    static const char *labels[] = {"Apariencia", "General", "Vistas"};
    const QFont f = uiFont(13, QFont::DemiBold);
    qreal x = c.left() + 22;
    for (int i = 0; i < 3; ++i) {
        const qreal w = QFontMetricsF(f).horizontalAdvance(QString::fromLatin1(labels[i])) + 26;
        if (i == index)
            return QRectF(x, y, w, 30);
        x += w + 4;
    }
    return QRectF();
}

QRectF OptionsPanel::optionRect(int index) const
{
    const QRectF c = cardRect();
    const qreal gap = 12;
    const qreal left = c.left() + 22;
    const qreal w = (c.width() - 44 - gap * (kCount - 1)) / kCount;
    return QRectF(left + index * (w + gap), c.top() + 92, w, 126);
}

QRectF OptionsPanel::sliderTrackRect() const
{
    const QRectF c = cardRect();
    const qreal centerY = c.top() + 280;
    return QRectF(c.left() + 212, centerY - 2, 328, 4);
}

QRectF OptionsPanel::sliderHitRect() const
{
    return sliderTrackRect().adjusted(-8, -14, 8, 14);
}

QRectF OptionsPanel::accentKdeRect() const
{
    const QRectF c = cardRect();
    const QRectF pick = accentPickRect();
    return QRectF(pick.left() - 8 - 52, c.top() + 308, 52, 28);
}

QRectF OptionsPanel::accentPickRect() const
{
    const QRectF c = cardRect();
    return QRectF(c.right() - 22 - 126, c.top() + 308, 126, 28);
}

QRectF OptionsPanel::rowRect(int index) const
{
    const QRectF c = cardRect();
    return QRectF(c.left() + 22, c.top() + 100 + index * 58, c.width() - 44, 58);
}

QRectF OptionsPanel::toggleRect(int index) const
{
    const QRectF r = rowRect(index);
    return QRectF(r.right() - 34, r.center().y() - 9, 34, 18);
}

QRectF OptionsPanel::toggleHitRect(int index) const
{
    return toggleRect(index).adjusted(-10, -10, 10, 10);
}

QRectF OptionsPanel::iconSizeRect(int index) const
{
    const QRectF r = rowRect(2);
    const qreal bw = 62, gap = 4;
    const qreal total = 3 * bw + 2 * gap;
    const qreal x0 = r.right() - total;
    return QRectF(x0 + index * (bw + gap), r.center().y() - 13, bw, 26);
}

int OptionsPanel::tabAt(const QPointF &pos) const
{
    for (int i = 0; i < 3; ++i) {
        if (tabRect(i).contains(pos))
            return i;
    }
    return -1;
}

int OptionsPanel::optionAt(const QPointF &pos) const
{
    for (int i = 0; i < kCount; ++i) {
        if (optionRect(i).contains(pos))
            return i;
    }
    return -1;
}

int OptionsPanel::toggleAt(const QPointF &pos) const
{
    const int n = m_tab == General ? 2 : (m_tab == Views ? 2 : 0);
    for (int i = 0; i < n; ++i) {
        if (toggleHitRect(i).contains(pos))
            return i;
    }
    return -1;
}

int OptionsPanel::iconSizeAt(const QPointF &pos) const
{
    if (m_tab != Views)
        return -1;
    for (int i = 0; i < 3; ++i) {
        if (iconSizeRect(i).contains(pos))
            return i;
    }
    return -1;
}

static Style styleForIndex(int i)
{
    switch (i) {
    case 0:
        return Style::Light;
    case 1:
        return Style::Dark;
    case 2:
        return Style::Translucent;
    default:
        return Style::Blur;
    }
}

void OptionsPanel::paintToggle(QPainter &p, const QRectF &track, bool on, bool hover, const Palette &c) const
{
    const QColor trackCol = on ? QColor(c.accent) : (hover ? QColor(255, 255, 255, 58) : QColor(255, 255, 255, 40));
    const QColor offCol = isLight()
        ? (hover ? QColor(28, 26, 22, 62) : QColor(28, 26, 22, 40))
        : (hover ? QColor(255, 255, 255, 68) : QColor(255, 255, 255, 46));
    fillRound(p, track, on ? trackCol : offCol, track.height() / 2.0);
    const qreal knobD = track.height() - 4;
    const qreal knobX = on ? track.right() - 2 - knobD : track.left() + 2;
    const QColor knob = isLight() ? QColor("#fffdf9") : QColor("#f5f5f7");
    fillRound(p, QRectF(knobX, track.top() + 2, knobD, knobD), knob, knobD / 2.0);
}

void OptionsPanel::paintPreview(QPainter &p, const QRectF &r, Style s) const
{
    const Palette c = paletteForStyle(s);
    const qreal rad = 6;

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath clip;
    clip.addRoundedRect(r, rad, rad);
    p.setClipPath(clip);

    if (c.bg.alpha() < 250) {
        QLinearGradient g(r.topLeft(), r.bottomRight());
        g.setColorAt(0.0, QColor("#18324a"));
        g.setColorAt(0.5, QColor("#3a2b5c"));
        g.setColorAt(1.0, QColor("#1d3d3a"));
        p.fillRect(r, g);
        if (s == Style::Blur) {
            for (int i = 0; i < 3; ++i) {
                QRadialGradient rg(r.left() + r.width() * (0.25 + i * 0.25),
                                   r.top() + r.height() * (0.3 + (i % 2) * 0.4), r.height() * 0.7);
                const QColor cs[] = {QColor(64, 156, 255, 110), QColor(170, 110, 250, 90), QColor(70, 210, 180, 85)};
                rg.setColorAt(0.0, cs[i]);
                rg.setColorAt(1.0, QColor(0, 0, 0, 0));
                p.fillRect(r, rg);
            }
        } else if (s == Style::Translucent) {
            p.fillRect(QRectF(r.left() + r.width() * 0.66, r.top() + 8, 28, 16), QColor(255, 255, 255, 28));
            p.fillRect(QRectF(r.left() + r.width() * 0.20, r.top() + 40, 22, 14), QColor(255, 255, 255, 20));
        } else {
            p.fillRect(QRectF(r.left() + r.width() * 0.66, r.top() + 8, 28, 16), QColor(255, 255, 255, 26));
        }
        p.fillRect(r, c.bg);
    } else {
        p.fillRect(r, c.bg);
    }

    const QRectF side(r.left(), r.top(), 30, r.height());
    p.fillRect(side, c.bg);
    p.fillRect(QRectF(side.right() - 0.5, side.top(), 1, side.height()), c.line);
    p.fillRect(QRectF(side.left() + 9, side.top() + 14, 12, 3), c.accent);
    p.fillRect(QRectF(side.left() + 6, side.top() + 23, 18, 3), c.dim);
    p.fillRect(QRectF(side.left() + 6, side.top() + 31, 14, 3), c.dim);

    p.setBrush(c.card);
    QPen pen(c.line);
    pen.setWidthF(1);
    p.setPen(pen);
    p.drawRoundedRect(QRectF(r.left() + 42, r.top() + 14, 38, 20), 4, 4);
    p.drawRoundedRect(QRectF(r.left() + 86, r.top() + 14, 26, 20), 4, 4);
    p.setPen(Qt::NoPen);
    p.setBrush(c.accentBg);
    p.drawRoundedRect(QRectF(r.left() + 48, r.top() + 21, 16, 5), 2, 2);
    p.setBrush(c.dim);
    p.drawRoundedRect(QRectF(r.left() + 44, r.top() + 43, 46, 4), 2, 2);
    p.drawRoundedRect(QRectF(r.left() + 44, r.top() + 51, 30, 4), 2, 2);
    p.restore();

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen border(c.line);
    border.setWidthF(1);
    p.setPen(border);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), rad, rad);
    p.restore();
}

void OptionsPanel::paintAppearanceTab(QPainter &p, const QRectF &card, const Palette &c) const
{
    const Style cur = currentStyle();
    for (int i = 0; i < kCount; ++i) {
        const Style s = styleForIndex(i);
        const QRectF r = optionRect(i);
        const bool active = s == cur;
        const bool hover = i == m_hoverOption;
        const QColor fill = active ? QColor(c.active) : (hover ? QColor(c.hover) : QColor(0, 0, 0, 0));
        strokeRound(p, r, fill, active ? c.accent : (hover ? c.lineStrong : c.line), 10, active ? 1.5 : 1.0);
        paintPreview(p, QRectF(r.left() + 12, r.top() + 12, r.width() - 24, 62), s);
        drawText(p, QRectF(r.left() + 12, r.top() + 82, r.width() - 24, 20), Qt::AlignLeft | Qt::AlignVCenter,
                 active ? c.text : c.text2, uiFont(13, active ? QFont::DemiBold : QFont::Normal), styleName(s));
        drawText(p, QRectF(r.left() + 12, r.top() + 102, r.width() - 24, 14), Qt::AlignLeft | Qt::AlignVCenter,
                 active ? c.accent : c.faint, uiFont(10, active ? QFont::DemiBold : QFont::Normal),
                 active ? QStringLiteral("Activo") : QString());
    }

    drawText(p, QRectF(card.left() + 22, card.top() + 232, 300, 15), Qt::AlignLeft | Qt::AlignVCenter, c.dim,
             uiFont(11, QFont::DemiBold), QStringLiteral("PERSONALIZACIÓN"));
    p.setPen(QPen(c.line, 1));
    p.drawLine(QPointF(card.left() + 22, card.top() + 255), QPointF(card.right() - 22, card.top() + 255));

    drawText(p, QRectF(card.left() + 22, card.top() + 266, 190, 28), Qt::AlignLeft | Qt::AlignVCenter, c.text2,
             uiFont(13), QStringLiteral("Opacidad del fondo"));
    const QRectF track = sliderTrackRect();
    fillRound(p, track, c.track, 2);
    const int pct = opacityForStyle(cur);
    const qreal ratio = (pct - 20) / 80.0;
    const qreal knobX = track.left() + track.width() * ratio;
    fillRound(p, QRectF(track.left(), track.top(), qMax<qreal>(2, knobX - track.left()), track.height()), c.accent, 2);
    const qreal knobR = (m_hoverSlider || m_draggingSlider) ? 7.0 : 6.0;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(c.accent, 2));
    p.setBrush(c.card);
    p.drawEllipse(QPointF(knobX, track.center().y()), knobR, knobR);
    p.restore();
    drawText(p, QRectF(card.right() - 22 - 52, card.top() + 266, 52, 28), Qt::AlignRight | Qt::AlignVCenter, c.text,
             uiFont(12, QFont::DemiBold), QStringLiteral("%1%").arg(pct));

    drawText(p, QRectF(card.left() + 22, card.top() + 303, 300, 18), Qt::AlignLeft | Qt::AlignVCenter, c.text2,
             uiFont(13), QStringLiteral("Color de acento"));
    drawText(p, QRectF(card.left() + 22, card.top() + 322, 320, 14), Qt::AlignLeft | Qt::AlignVCenter, c.dim,
             uiFont(11), QStringLiteral("Por defecto sigue el color de acento de KDE"));

    const QRectF kdeR = accentKdeRect();
    const bool kdeActive = usesSystemAccent();
    const QColor kdeFill = kdeActive ? QColor(c.accentBg) : (m_hoverKde ? QColor(c.hover) : QColor(0, 0, 0, 0));
    const QColor kdeBorder = kdeActive ? c.accent : (m_hoverKde ? c.lineStrong : c.line);
    strokeRound(p, kdeR, kdeFill, kdeBorder, 6);
    drawText(p, kdeR, Qt::AlignCenter, kdeActive ? c.text : c.text2, uiFont(11, QFont::DemiBold), QStringLiteral("KDE"));

    const QRectF pickR = accentPickRect();
    strokeRound(p, pickR, m_hoverPick ? c.hover : QColor(0, 0, 0, 0), m_hoverPick ? c.lineStrong : c.line, 6);
    const QColor eff = effectiveAccent();
    strokeRound(p, QRectF(pickR.left() + 8, pickR.center().y() - 8, 16, 16), eff, c.line, 4);
    drawText(p, QRectF(pickR.left() + 31, pickR.top(), pickR.width() - 36, pickR.height()), Qt::AlignLeft | Qt::AlignVCenter,
             c.text, uiFont(11), QStringLiteral("Elegir color…"));
}

static void paintSettingRow(QPainter &p, const QRectF &r, const QString &label, const QString &sub, const Palette &c)
{
    drawText(p, QRectF(r.left(), r.top() + 9, r.width() - 50, 18), Qt::AlignLeft | Qt::AlignVCenter, c.text, uiFont(13), label);
    drawText(p, QRectF(r.left(), r.top() + 28, r.width() - 50, 15), Qt::AlignLeft | Qt::AlignVCenter, c.dim, uiFont(11), sub);
    p.setPen(QPen(c.line, 1));
    p.drawLine(QPointF(r.left(), r.bottom()), QPointF(r.right(), r.bottom()));
}

void OptionsPanel::paintGeneralTab(QPainter &p, const QRectF &card, const Palette &c) const
{
    Q_UNUSED(card);
    const QRectF r0 = rowRect(0);
    const QRectF r1 = rowRect(1);
    paintSettingRow(p, r0, QStringLiteral("Confirmar antes de eliminar"),
                    QStringLiteral("Pide confirmación antes de mover a la papelera o borrar."), c);
    paintSettingRow(p, r1, QStringLiteral("Confirmar al vaciar la papelera"),
                    QStringLiteral("Pide confirmación antes de vaciar las papeleras."), c);
    paintToggle(p, toggleRect(0), appsettings::confirmDelete(), m_hoverToggle == 0, c);
    paintToggle(p, toggleRect(1), appsettings::confirmEmptyTrash(), m_hoverToggle == 1, c);
}

void OptionsPanel::paintViewsTab(QPainter &p, const QRectF &card, const Palette &c) const
{
    Q_UNUSED(card);
    const QRectF r0 = rowRect(0);
    const QRectF r1 = rowRect(1);
    const QRectF r2 = rowRect(2);
    paintSettingRow(p, r0, QStringLiteral("Mostrar archivos ocultos"),
                    QStringLiteral("Incluye archivos y carpetas que empiezan con punto."), c);
    paintSettingRow(p, r1, QStringLiteral("Carpetas primero"),
                    QStringLiteral("Ordena las carpetas antes que los archivos."), c);
    drawText(p, QRectF(r2.left(), r2.top() + 9, r2.width() - 220, 18), Qt::AlignLeft | Qt::AlignVCenter, c.text, uiFont(13),
             QStringLiteral("Tamaño de iconos"));
    drawText(p, QRectF(r2.left(), r2.top() + 28, r2.width() - 220, 15), Qt::AlignLeft | Qt::AlignVCenter, c.dim, uiFont(11),
             QStringLiteral("Tamaño de los iconos en la grilla de carpetas."));
    p.setPen(QPen(c.line, 1));
    p.drawLine(QPointF(r2.left(), r2.bottom()), QPointF(r2.right(), r2.bottom()));

    paintToggle(p, toggleRect(0), appsettings::showHidden(), m_hoverToggle == 0, c);
    paintToggle(p, toggleRect(1), appsettings::foldersFirst(), m_hoverToggle == 1, c);

    static const char *names[] = {"Chico", "Mediano", "Grande"};
    const int curSize = appsettings::iconSizeIndex();
    for (int i = 0; i < 3; ++i) {
        const QRectF r = iconSizeRect(i);
        const bool active = i == curSize;
        const bool hover = i == m_hoverIconSize;
        const QColor fill = active ? QColor(c.accentBg) : (hover ? QColor(c.hover) : QColor(0, 0, 0, 0));
        strokeRound(p, r, fill, active ? c.accent : (hover ? c.lineStrong : c.line), 6);
        drawText(p, r, Qt::AlignCenter, active ? c.text : c.text2, uiFont(11, active ? QFont::DemiBold : QFont::Normal),
                 QString::fromLatin1(names[i]));
    }
}

void OptionsPanel::paintEvent(QPaintEvent *)
{
    const Palette &c = pal();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.fillRect(rect(), isLight() ? QColor(20, 20, 20, 65) : QColor(0, 0, 0, 110));

    const QRectF card = cardRect();
    const QColor cardFill = isTranslucent() ? QColor(24, 24, 28, 244) : c.card;
    strokeRound(p, card, cardFill, c.lineStrong, 14);

    // header
    drawText(p, QRectF(card.left() + 22, card.top() + 16, 300, 26), Qt::AlignLeft | Qt::AlignVCenter, c.text,
             uiFont(18, QFont::DemiBold), QStringLiteral("Opciones"));
    const QRectF cr = closeRect();
    if (m_hoverClose)
        fillRound(p, cr, c.hover, 8);
    drawIcon(p, QStringLiteral("i-x"), QRectF(cr.left() + 7, cr.top() + 7, 14, 14), m_hoverClose ? c.text : c.dim);

    // tabs
    static const char *tabNames[] = {"Apariencia", "General", "Vistas"};
    for (int i = 0; i < 3; ++i) {
        const QRectF tr = tabRect(i);
        const bool active = i == m_tab;
        const bool hover = i == m_hoverTab;
        if (hover && !active)
            fillRound(p, tr, c.hover, 6);
        drawText(p, tr, Qt::AlignCenter, active ? c.text : (hover ? c.text2 : c.dim),
                 uiFont(13, active ? QFont::DemiBold : QFont::Normal), QString::fromLatin1(tabNames[i]));
        if (active)
            fillRound(p, QRectF(tr.left() + 9, tr.bottom() - 4, tr.width() - 18, 3), c.accent, 1.5);
    }
    p.setPen(QPen(c.line, 1));
    p.drawLine(QPointF(card.left() + 22, card.top() + 84), QPointF(card.right() - 22, card.top() + 84));

    switch (m_tab) {
    case Appearance:
        paintAppearanceTab(p, card, c);
        break;
    case General:
        paintGeneralTab(p, card, c);
        break;
    case Views:
        paintViewsTab(p, card, c);
        break;
    }

    // pie
    drawText(p, QRectF(card.left() + 22, card.top() + 356, card.width() - 150, 16), Qt::AlignLeft | Qt::AlignVCenter,
             c.dim, uiFont(11), QStringLiteral("Se aplica al instante y se recuerda para la próxima vez."));
    drawText(p, QRectF(card.right() - 130, card.top() + 356, 108, 16), Qt::AlignRight | Qt::AlignVCenter,
             c.faint, uiFont(11), QStringLiteral("Esc para cerrar"));
}

void OptionsPanel::setOpacityFromX(qreal x)
{
    const QRectF track = sliderTrackRect();
    const qreal t = qBound<qreal>(0.0, (x - track.left()) / track.width(), 1.0);
    const int pct = 20 + int(qRound(t * 80.0));
    if (pct != opacityForStyle(currentStyle())) {
        Q_EMIT opacityChanged(pct);
        update();
    }
}

void OptionsPanel::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_tab == Appearance && sliderHitRect().contains(event->position())) {
        m_draggingSlider = true;
        setOpacityFromX(event->position().x());
        return;
    }
    QWidget::mousePressEvent(event);
}

void OptionsPanel::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF pos = event->position();
    if (m_draggingSlider) {
        setOpacityFromX(pos.x());
        return;
    }
    const int tab = tabAt(pos);
    const bool closeHover = closeRect().contains(pos);
    int opt = -1, tog = -1, isz = -1;
    bool sliderHover = false, kdeHover = false, pickHover = false;
    if (m_tab == Appearance) {
        opt = optionAt(pos);
        sliderHover = sliderHitRect().contains(pos);
        kdeHover = accentKdeRect().contains(pos);
        pickHover = accentPickRect().contains(pos);
    } else {
        tog = toggleAt(pos);
        isz = iconSizeAt(pos);
    }
    if (tab != m_hoverTab || opt != m_hoverOption || tog != m_hoverToggle || isz != m_hoverIconSize
        || closeHover != m_hoverClose || sliderHover != m_hoverSlider || kdeHover != m_hoverKde
        || pickHover != m_hoverPick) {
        m_hoverTab = tab;
        m_hoverOption = opt;
        m_hoverToggle = tog;
        m_hoverIconSize = isz;
        m_hoverClose = closeHover;
        m_hoverSlider = sliderHover;
        m_hoverKde = kdeHover;
        m_hoverPick = pickHover;
        setCursor((tab >= 0 || closeHover || opt >= 0 || tog >= 0 || isz >= 0 || sliderHover || kdeHover || pickHover)
                      ? Qt::PointingHandCursor
                      : Qt::ArrowCursor);
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void OptionsPanel::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        if (m_draggingSlider) {
            m_draggingSlider = false;
            update();
            return;
        }
        const QPointF pos = event->position();
        if (closeRect().contains(pos)) {
            closePanel();
            return;
        }
        const int tab = tabAt(pos);
        if (tab >= 0) {
            if (m_tab != tab) {
                m_tab = tab;
                m_hoverOption = -1;
                m_hoverToggle = -1;
                m_hoverIconSize = -1;
                m_hoverSlider = false;
                m_hoverKde = false;
                m_hoverPick = false;
                update();
            }
            return;
        }
        if (m_tab == Appearance) {
            const int opt = optionAt(pos);
            if (opt >= 0) {
                Q_EMIT styleSelected(opt);
                update();
                return;
            }
            if (accentKdeRect().contains(pos)) {
                Q_EMIT systemAccentRequested();
                update();
                return;
            }
            if (accentPickRect().contains(pos)) {
                const QColor picked = QColorDialog::getColor(effectiveAccent(), this, QStringLiteral("Color de acento"));
                if (picked.isValid()) {
                    Q_EMIT accentSelected(picked);
                    update();
                }
                return;
            }
        } else if (m_tab == General) {
            const int tog = toggleAt(pos);
            if (tog == 0) {
                appsettings::setConfirmDelete(!appsettings::confirmDelete());
                Q_EMIT generalSettingsChanged();
                update();
                return;
            }
            if (tog == 1) {
                appsettings::setConfirmEmptyTrash(!appsettings::confirmEmptyTrash());
                Q_EMIT generalSettingsChanged();
                update();
                return;
            }
        } else if (m_tab == Views) {
            const int tog = toggleAt(pos);
            if (tog == 0) {
                appsettings::setShowHidden(!appsettings::showHidden());
                Q_EMIT viewSettingsChanged();
                update();
                return;
            }
            if (tog == 1) {
                appsettings::setFoldersFirst(!appsettings::foldersFirst());
                Q_EMIT viewSettingsChanged();
                update();
                return;
            }
            const int isz = iconSizeAt(pos);
            if (isz >= 0) {
                appsettings::setIconSizeIndex(isz);
                Q_EMIT viewSettingsChanged();
                update();
                return;
            }
        }
        if (!cardRect().contains(pos))
            closePanel();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void OptionsPanel::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        closePanel();
        return;
    }
    QWidget::keyPressEvent(event);
}
