#include "sidebar.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDir>
#include <QFontMetricsF>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include "iconprovider.h"
#include "pinnededitdialog.h"
#include "roundedmenu.h"
#include "theme.h"

using namespace theme;

namespace {
constexpr int kGroupPinned = 0;
constexpr int kGroupQuick = 1;
constexpr int kGroupTeam = 2;
constexpr int kGroupVirtual = 3;

} // namespace

Sidebar::Sidebar(QWidget *parent)
    : QWidget(parent)
{
    setFixedWidth(232);
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);

    const struct {
        const char *key;
        const char *label;
        const char *icon;
        const char *themeIcon;
        int group;
    } defs[] = {
        {"inicio", "Inicio", "i-home", "user-home", kGroupQuick},
        {"recientes", "Recientes", "i-clock", "", kGroupQuick},
        {"documentos", "Documentos", "i-doc", "folder-documents", kGroupQuick},
        {"descargas", "Descargas", "i-download", "folder-download", kGroupQuick},
        {"imagenes", "Imágenes", "i-image", "folder-pictures", kGroupQuick},
        {"musica", "Música", "i-music", "folder-music", kGroupQuick},
        {"videos", "Videos", "i-video", "folder-videos", kGroupQuick},
        {"root", "Este equipo", "i-monitor", "computer", kGroupTeam},
    };
    for (const auto &d : defs) {
        Item it;
        it.key = QString::fromLatin1(d.key);
        it.label = QString::fromUtf8(d.label);
        it.icon = QString::fromLatin1(d.icon);
        it.themeIcon = QString::fromLatin1(d.themeIcon);
        it.group = d.group;
        m_items.append(it);
    }
    m_groups.append({QStringLiteral("Pineados"), QRectF(), QRectF(), QRectF(), 0});
    m_groups.append({QStringLiteral("Acceso rápido"), QRectF(), QRectF(), QRectF(), 0});
    m_groups.append({QStringLiteral("Este equipo"), QRectF(), QRectF(), QRectF(), 0});
    m_groups.append({QStringLiteral("Medios virtuales"), QRectF(), QRectF(), QRectF(), 0});
    m_pinned = appsettings::pinnedEntries();
}

QSize Sidebar::sizeHint() const
{
    return QSize(232, 700);
}

void Sidebar::setActiveKey(const QString &key)
{
    if (m_activeKey == key)
        return;
    m_activeKey = key;
    update();
}

void Sidebar::setSnapshot(const DeviceSnapshot &snap)
{
    m_snap = snap;
    update();
}

void Sidebar::setMountedUnits(const QVector<MountedUnit> &units)
{
    m_units = units;
    relayout();
    update();
}

void Sidebar::setVirtualMedia(const QVector<IsoMount> &mounts)
{
    m_virtualMedia = mounts;
    m_hoverVirtual = -1;
    if (m_virtualMedia.isEmpty() && m_hoverHeader == kGroupVirtual)
        m_hoverHeader = -1;
    relayout();
    update();
}

void Sidebar::setCurrentFolderPath(const QString &path)
{
    if (m_currentFolderPath == path)
        return;
    m_currentFolderPath = path;
    update();
}

void Sidebar::reloadPinned()
{
    m_pinned = appsettings::pinnedEntries();
    m_hoverPinned = -1;
    m_pressPinned = -1;
    m_pinnedDragging = false;
    relayout();
    update();
}

bool Sidebar::teamExpanded() const
{
    return appsettings::sidebarTeamExpanded();
}

bool Sidebar::sectionExpanded(int group) const
{
    switch (group) {
    case kGroupQuick:
        return appsettings::sidebarQuickExpanded();
    case kGroupPinned:
        return appsettings::sidebarPinnedExpanded();
    case kGroupTeam:
        return appsettings::sidebarTeamExpanded();
    case kGroupVirtual:
        return appsettings::sidebarVirtualExpanded();
    default:
        return true;
    }
}

void Sidebar::toggleSection(int group)
{
    switch (group) {
    case kGroupQuick:
        appsettings::setSidebarQuickExpanded(!appsettings::sidebarQuickExpanded());
        break;
    case kGroupPinned:
        appsettings::setSidebarPinnedExpanded(!appsettings::sidebarPinnedExpanded());
        break;
    case kGroupTeam:
        appsettings::setSidebarTeamExpanded(!appsettings::sidebarTeamExpanded());
        break;
    case kGroupVirtual:
        appsettings::setSidebarVirtualExpanded(!appsettings::sidebarVirtualExpanded());
        break;
    default:
        break;
    }
    m_scroll = qMin(m_scroll, m_scrollMax);
    relayout();
    update();
}

QString Sidebar::activeMountPath() const
{
    if (!m_activeKey.isEmpty() || m_currentFolderPath.isEmpty())
        return QString();
    QString best;
    int bestLen = -1;
    for (const auto &u : m_units) {
        bool match = false;
        if (u.mountPath == QLatin1String("/"))
            match = m_currentFolderPath.startsWith(QLatin1Char('/'));
        else
            match = m_currentFolderPath == u.mountPath || m_currentFolderPath.startsWith(u.mountPath + QLatin1Char('/'));
        if (match && u.mountPath.size() > bestLen) {
            best = u.mountPath;
            bestLen = int(u.mountPath.size());
        }
    }
    return best;
}

void Sidebar::relayout()
{
    const qreal w = width();
    const qreal left = 8;
    const qreal contentW = w - 2 * left;

    const qreal bottom = height() - 10;
    m_optionsRect = QRectF(left, bottom - 34, contentW, 34);
    const qreal storageBottom = m_optionsRect.top() - 12;
    m_storageRect = QRectF(left + 8, storageBottom - 78, contentW - 16, 78);
    m_storageBarRect = QRectF(m_storageRect.left(), m_storageRect.top() + 34, m_storageRect.width(), 4);
    m_footerTop = m_storageRect.top() - 6;

    qreal y = 8;
    m_trashRect = QRectF(left, y, contentW, 34);
    y += 34 + 6;

    m_unitRects.clear();
    m_virtualRects.clear();
    m_pinnedGeom.clear();
    m_pinnedEmptyRect = QRectF();

    for (int g = 0; g < m_groups.size(); ++g) {
        auto &head = m_groups[g];
        if (g == kGroupVirtual && m_virtualMedia.isEmpty()) {
            // Sin ISOs montadas, la sección no ocupa espacio.
            head.labelRect = QRectF();
            head.headerRect = QRectF();
            head.chevronRect = QRectF();
            head.lineY = 0;
            continue;
        }
        head.labelRect = QRectF(left + 10, y + 8, contentW - 50, 15);
        head.lineY = y + 8 + 15 + 7;
        head.headerRect = QRectF(left, y + 3, contentW, 27);
        head.chevronRect = QRectF(left + contentW - 26, y + 10, 14, 14);
        y = head.lineY + 1 + 6;
        const bool expanded = sectionExpanded(g);
        for (auto &it : m_items) {
            if (it.group != g)
                continue;
            it.rect = QRectF();
            if (expanded) {
                it.rect = QRectF(left, y, contentW, 34);
                y += 34;
            }
        }
        if (g == kGroupPinned && expanded) {
            if (m_pinned.isEmpty()) {
                m_pinnedEmptyRect = QRectF(left + 4, y, contentW - 8, 34);
                y += 38;
            } else {
                for (int i = 0; i < m_pinned.size(); ++i) {
                    m_pinnedGeom.append({QRectF(left, y, contentW, 34), i});
                    y += 34;
                }
            }
        }
        if (g == kGroupTeam && expanded) {
            for (const auto &u : m_units) {
                m_unitRects.append({QRectF(left, y, contentW, 52), u.mountPath});
                y += 52;
            }
        }
        if (g == kGroupVirtual && expanded) {
            for (const IsoMount &im : m_virtualMedia) {
                m_virtualRects.append({QRectF(left, y, contentW, 58), im.mountPoint, im.isoPath});
                y += 58;
            }
        }
        y += 6;
    }

    m_contentHeight = y;
    m_scrollMax = qMax<qreal>(0, m_contentHeight - m_footerTop + 4);
    m_scroll = qBound<qreal>(0, m_scroll, m_scrollMax);

    if (m_scroll > 0) {
        m_trashRect.translate(0, -m_scroll);
        for (auto &head : m_groups) {
            head.labelRect.translate(0, -m_scroll);
            head.headerRect.translate(0, -m_scroll);
            head.chevronRect.translate(0, -m_scroll);
            head.lineY -= m_scroll;
        }
        for (auto &it : m_items)
            it.rect.translate(0, -m_scroll);
        for (auto &ug : m_unitRects)
            ug.rect.translate(0, -m_scroll);
        for (auto &vg : m_virtualRects)
            vg.rect.translate(0, -m_scroll);
        for (auto &pg : m_pinnedGeom)
            pg.rect.translate(0, -m_scroll);
        m_pinnedEmptyRect.translate(0, -m_scroll);
    }
}

void Sidebar::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    relayout();
}

int Sidebar::itemAt(const QPointF &p) const
{
    if (p.y() > m_footerTop)
        return -1;
    for (int i = 0; i < m_items.size(); ++i) {
        if (!m_items[i].rect.isEmpty() && m_items[i].rect.contains(p))
            return i;
    }
    return -1;
}

int Sidebar::unitAt(const QPointF &p) const
{
    if (p.y() > m_footerTop)
        return -1;
    for (int i = 0; i < m_unitRects.size(); ++i) {
        if (m_unitRects[i].rect.contains(p))
            return i;
    }
    return -1;
}

int Sidebar::virtualMediaAt(const QPointF &p) const
{
    if (p.y() > m_footerTop)
        return -1;
    for (int i = 0; i < m_virtualRects.size(); ++i) {
        if (m_virtualRects[i].rect.contains(p))
            return i;
    }
    return -1;
}

int Sidebar::pinnedAt(const QPointF &p) const
{
    if (p.y() > m_footerTop)
        return -1;
    for (const auto &pg : m_pinnedGeom) {
        if (pg.rect.contains(p))
            return pg.index;
    }
    return -1;
}

int Sidebar::headerAt(const QPointF &p) const
{
    if (p.y() > m_footerTop)
        return -1;
    for (int g = 0; g < m_groups.size(); ++g) {
        if (m_groups[g].headerRect.contains(p))
            return g;
    }
    return -1;
}

void Sidebar::paintChevron(QPainter &p, int, const QRectF &chevron, bool expanded, bool hover) const
{
    const Palette &c = pal();
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.translate(chevron.center());
    if (expanded)
        p.rotate(90);
    drawIcon(p, QStringLiteral("i-chevron-right"), QRectF(-7, -7, 14, 14), hover ? c.text : c.dim);
    p.restore();
}

void Sidebar::paintEvent(QPaintEvent *)
{
    const Palette &c = pal();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), c.bg);
    p.setPen(QPen(c.line, 1));
    p.drawLine(QPointF(width() - 0.5, 0), QPointF(width() - 0.5, height()));

    auto drawNavRow = [&](const QRectF &r, const QString &iconName, const QString &label, bool active, bool hover,
                          const QString &badge, const QString &themeIcon = QString()) {
        if (r.isEmpty())
            return;
        if (active || hover)
            fillRound(p, r, active ? c.active : c.hover, 8);
        if (active)
            fillRound(p, QRectF(r.left(), r.top() + 9, 3, r.height() - 18), c.accent, 1.5);
        const QColor icoColor = active ? c.accent : c.dim;
        const QColor txtColor = active ? c.text : (hover ? c.text : c.text2);
        const QRectF icoRect(r.left() + 10, r.top() + 9, 16, 16);
        if (!themeIcon.isEmpty())
            IconProvider::instance().drawThemedIcon(p, themeIcon, icoRect, devicePixelRatioF(), iconName, icoColor, 32);
        else
            drawIcon(p, iconName, icoRect, icoColor);
        drawText(p, QRectF(r.left() + 36, r.top(), r.width() - 80, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                 txtColor, uiFont(13), label);
        if (!badge.isEmpty()) {
            const QFont bf = uiFont(10, QFont::DemiBold);
            const qreal bw = QFontMetricsF(bf).horizontalAdvance(badge) + 12;
            const QRectF br(r.right() - 10 - bw, r.top() + (r.height() - 16) / 2.0, bw, 16);
            fillRound(p, br, c.accentBg, 3);
            drawText(p, br, Qt::AlignCenter, c.text, bf, badge);
        }
    };

    p.save();
    p.setClipRect(QRectF(0, 0, width(), qMax<qreal>(0, m_footerTop)));

    drawNavRow(m_trashRect, QStringLiteral("i-trash"), QStringLiteral("Papelera"),
               m_activeKey == QLatin1String("papelera"), m_hoverTrash, QString(), QStringLiteral("user-trash"));

    for (int g = 0; g < m_groups.size(); ++g) {
        const auto &head = m_groups[g];
        if (g == kGroupVirtual && (m_virtualMedia.isEmpty() || head.headerRect.isEmpty()))
            continue;
        const bool hoverHead = m_hoverHeader == g;
        drawText(p, head.labelRect, Qt::AlignLeft | Qt::AlignVCenter, hoverHead ? c.text2 : c.dim,
                 uiFont(11, QFont::DemiBold), head.label.toUpper());
        if ((g == kGroupPinned && !m_pinned.isEmpty()) || (g == kGroupVirtual && !m_virtualMedia.isEmpty())) {
            const int n = g == kGroupPinned ? int(m_pinned.size()) : int(m_virtualMedia.size());
            const QString cnt = QString::number(n);
            drawText(p, QRectF(head.chevronRect.left() - 24, head.labelRect.top(), 20, head.labelRect.height()),
                     Qt::AlignRight | Qt::AlignVCenter, c.dim, uiFont(10), cnt);
        }
        p.setPen(QPen(c.line, 1));
        p.drawLine(QPointF(head.labelRect.left(), head.lineY), QPointF(width() - 16, head.lineY));
        paintChevron(p, g, head.chevronRect, sectionExpanded(g), hoverHead);
    }

    const QString activeMount = activeMountPath();
    for (int i = 0; i < m_items.size(); ++i) {
        const auto &it = m_items[i];
        const bool active = it.key == m_activeKey;
        const bool hover = i == m_hoverItem;
        QString badge;
        if (it.key == QLatin1String("root"))
            badge = QString::number(m_snap.internal.size());
        drawNavRow(it.rect, it.icon, it.label, active, hover, badge, it.themeIcon);
    }

    // Pineados
    if (sectionExpanded(kGroupPinned)) {
        if (m_pinned.isEmpty() && !m_pinnedEmptyRect.isEmpty()) {
            const QFont hintFont = uiFont(11);
            drawText(p, QRectF(m_pinnedEmptyRect.left() + 36, m_pinnedEmptyRect.top() + 1, m_pinnedEmptyRect.width() - 36, 15),
                     Qt::AlignLeft | Qt::AlignVCenter, c.dim, hintFont, QStringLiteral("Clic derecho en una carpeta"));
            drawText(p, QRectF(m_pinnedEmptyRect.left() + 36, m_pinnedEmptyRect.top() + 15, m_pinnedEmptyRect.width() - 36, 15),
                     Qt::AlignLeft | Qt::AlignVCenter, c.dim, hintFont, QStringLiteral("para anclarla acá"));
            drawIcon(p, QStringLiteral("i-pin"), QRectF(m_pinnedEmptyRect.left() + 10, m_pinnedEmptyRect.top() + 9, 16, 16), c.dim);
        } else {
            for (const auto &pg : m_pinnedGeom) {
                if (pg.index < 0 || pg.index >= m_pinned.size())
                    continue;
                const PinnedEntry &e = m_pinned.at(pg.index);
                const QRectF r = pg.rect;
                const bool active = m_activeKey == QStringLiteral("pin:") + e.path;
                const bool hover = pg.index == m_hoverPinned;
                const bool dragging = m_pinnedDragging && m_pressPinned == pg.index;
                if (!dragging) {
                    if (active || hover)
                        fillRound(p, r, active ? c.active : c.hover, 8);
                    if (active)
                        fillRound(p, QRectF(r.left(), r.top() + 9, 3, r.height() - 18), c.accent, 1.5);
                }
                const QColor icoColor = active ? c.accent : c.dim;
                const QColor txtColor = active ? c.text : (hover ? c.text : c.text2);
                p.save();
                if (dragging)
                    p.setOpacity(0.45);
                drawIcon(p, e.icon.isEmpty() ? QStringLiteral("i-folder") : e.icon,
                         QRectF(r.left() + 10, r.top() + 9, 16, 16), icoColor);
                const QFont lf = uiFont(13);
                drawText(p, QRectF(r.left() + 36, r.top(), r.width() - 46, r.height()), Qt::AlignLeft | Qt::AlignVCenter,
                         txtColor, lf, elide(lf, e.label, r.width() - 46));
                p.restore();
            }
            if (m_pinnedDragging && m_pinnedDropGap >= 0 && !m_pinnedGeom.isEmpty()) {
                qreal lineY = -1;
                if (m_pinnedDropGap < m_pinnedGeom.size()) {
                    for (const auto &pg : m_pinnedGeom) {
                        if (pg.index == m_pinnedDropGap) {
                            lineY = pg.rect.top() - 2;
                            break;
                        }
                    }
                } else {
                    lineY = m_pinnedGeom.last().rect.bottom() - 1;
                }
                if (lineY >= 0) {
                    const QRectF ref = m_pinnedGeom.first().rect;
                    fillRound(p, QRectF(ref.left() + 8, lineY, ref.width() - 16, 3), c.accent, 1.5);
                }
            }
        }
    }

    // Unidades montadas dentro de "Este equipo"
    for (int i = 0; i < m_unitRects.size() && i < m_units.size(); ++i) {
        const auto &u = m_units.at(i);
        const QRectF r = m_unitRects.at(i).rect;
        const bool active = !activeMount.isEmpty() && u.mountPath == activeMount;
        const bool hover = i == m_hoverUnit;
        if (active || hover)
            fillRound(p, r, active ? c.active : c.hover, 8);
        if (active)
            fillRound(p, QRectF(r.left(), r.top() + 9, 3, r.height() - 18), c.accent, 1.5);
        const QString unitIcon = !u.iconName.isEmpty() ? u.iconName
            : (u.readOnly ? QStringLiteral("i-dvd") : QStringLiteral("i-drive"));
        drawIcon(p, unitIcon, QRectF(r.left() + 10, r.top() + 8, 16, 16), active ? c.accent : c.dim);
        const QFont labelFont = uiFont(12, QFont::DemiBold);
        const QFont devFont = uiFont(10);
        const qreal devW = QFontMetricsF(devFont).horizontalAdvance(u.dev) + 2;
        drawText(p, QRectF(r.left() + 36, r.top() + 4, r.width() - 46 - devW, 17), Qt::AlignLeft | Qt::AlignVCenter,
                 active ? c.text : c.text2, labelFont, elide(labelFont, u.label, r.width() - 46 - devW));
        drawText(p, QRectF(r.right() - 10 - devW, r.top() + 6, devW, 14), Qt::AlignRight | Qt::AlignVCenter, c.dim,
                 devFont, u.dev);

        const qreal barX = r.left() + 36;
        const qreal barW = qMax<qreal>(20, r.width() - 36 - 12);
        const QRectF track(barX, r.top() + 25, barW, 4);
        fillRound(p, track, c.track, 2);
        const qreal total = u.totalBytes > 0 ? double(u.totalBytes) : 1.0;
        const double used = u.readOnly ? 0.0 : qBound(0.0, (total - double(u.freeBytes)) / total, 1.0);
        const qreal fillW = u.readOnly ? barW : qMax<qreal>(3.0, barW * used);
        const bool danger = !u.readOnly && used > 0.9;
        QColor fillCol = danger ? c.danger : c.accent;
        if (u.readOnly)
            fillCol.setAlphaF(0.35);
        fillRound(p, QRectF(barX, track.top(), fillW, track.height()), fillCol, 2);

        const QFont small = uiFont(10);
        const QString info = u.readOnly
            ? (u.infoText.isEmpty() ? QStringLiteral("Solo lectura") : u.infoText)
            : QStringLiteral("%1 libres · %2 usados")
                  .arg(formatSize(u.freeBytes), formatSize(qMax<qulonglong>(0, u.totalBytes - u.freeBytes)));
        drawText(p, QRectF(barX, r.top() + 33, barW + 4, 14), Qt::AlignLeft | Qt::AlignVCenter, c.dim, small,
                 elide(small, info, barW + 4));
    }

    // Medios virtuales: ISOs montados en solo lectura (sección propia, fuera de "Este equipo").
    for (int i = 0; i < m_virtualRects.size() && i < m_virtualMedia.size(); ++i) {
        const IsoMount &im = m_virtualMedia.at(i);
        const QRectF r = m_virtualRects.at(i).rect;
        const bool active = m_activeKey.isEmpty() && !m_currentFolderPath.isEmpty()
            && (m_currentFolderPath == im.mountPoint || m_currentFolderPath.startsWith(im.mountPoint + QLatin1Char('/')));
        const bool hover = i == m_hoverVirtual;
        if (active || hover)
            fillRound(p, r, active ? c.active : c.hover, 8);
        if (active)
            fillRound(p, QRectF(r.left(), r.top() + 8, 3, r.height() - 16), c.accent, 1.5);
        drawIcon(p, QStringLiteral("i-dvd"), QRectF(r.left() + 10, r.top() + 9, 16, 16), active ? c.accent : c.dim);
        const QFont nameFont = uiFont(12, QFont::DemiBold);
        const QFont small = uiFont(10);
        const QFont isoFont = uiFont(9, QFont::DemiBold);
        const qreal isoW = 26;
        drawText(p, QRectF(r.left() + 36, r.top() + 4, r.width() - 46 - isoW, 17), Qt::AlignLeft | Qt::AlignVCenter,
                 active ? c.text : c.text2, nameFont, elide(nameFont, im.name, r.width() - 46 - isoW));
        drawText(p, QRectF(r.right() - 10 - isoW, r.top() + 6, isoW, 14), Qt::AlignRight | Qt::AlignVCenter, c.dim,
                 isoFont, QStringLiteral("ISO"));
        const QString mpText = QFontMetricsF(small).elidedText(im.mountPoint, Qt::ElideMiddle, qMax<qreal>(40, r.width() - 46));
        drawText(p, QRectF(r.left() + 36, r.top() + 22, r.width() - 46, 13), Qt::AlignLeft | Qt::AlignVCenter, c.dim, small, mpText);
        const QString stateText = im.readOnly
            ? QStringLiteral("Solo lectura · %1").arg(formatSize(im.sizeBytes))
            : formatSize(im.sizeBytes);
        drawText(p, QRectF(r.left() + 36, r.top() + 37, r.width() - 46, 14), Qt::AlignLeft | Qt::AlignVCenter, c.dim, small,
                 elide(small, stateText, r.width() - 46));
    }

    if (m_scrollMax > 0.5) {
        const qreal trackTop = 8, trackBottom = m_footerTop - 4;
        const qreal th = qMax<qreal>(20, trackBottom - trackTop);
        const qreal visible = th * th / m_contentHeight;
        const qreal thumb = qMax<qreal>(24, visible);
        const qreal pos = trackTop + (th - thumb) * (m_scroll / m_scrollMax);
        fillRound(p, QRectF(width() - 6, trackTop, 3, th), QColor(c.text.red(), c.text.green(), c.text.blue(), 18), 1.5);
        fillRound(p, QRectF(width() - 6, pos, 3, thumb), QColor(c.text.red(), c.text.green(), c.text.blue(), 90), 1.5);
    }
    p.restore();

    // Footer fijo
    const QFont labelFont = uiFont(11, QFont::DemiBold);
    const QFont valueFont = uiFont(11, QFont::DemiBold);
    const QRectF headRow(m_storageRect.left(), m_storageRect.top(), m_storageRect.width(), 17);
    drawText(p, headRow, Qt::AlignLeft | Qt::AlignVCenter, c.dim, labelFont, QStringLiteral("CAPACIDAD TOTAL"));
    drawText(p, headRow, Qt::AlignRight | Qt::AlignVCenter, c.text, valueFont, bytesToTotal(m_snap.internalTotalBytes));
    p.setPen(QPen(c.line, 1));
    p.drawLine(QPointF(m_storageRect.left(), m_storageRect.top() + 25), QPointF(m_storageRect.right(), m_storageRect.top() + 25));

    fillRound(p, m_storageBarRect, c.track, 2);
    if (!m_snap.internal.isEmpty() && m_snap.internalTotalBytes > 0) {
        const qreal gap = 2;
        const qreal usable = m_storageBarRect.width() - gap * (m_snap.internal.size() - 1);
        qreal x = m_storageBarRect.left();
        const qreal alphas[] = {1.0, 0.72, 0.5, 0.32, 0.22};
        for (int i = 0; i < m_snap.internal.size(); ++i) {
            const auto &d = m_snap.internal[i];
            const qreal wSeg = usable * double(d.sizeBytes) / double(m_snap.internalTotalBytes);
            QColor col = c.accent;
            col.setAlphaF(alphas[qMin(i, 4)]);
            fillRound(p, QRectF(x, m_storageBarRect.top(), qMax<qreal>(2, wSeg), m_storageBarRect.height()), col, 2);
            x += wSeg + gap;
        }
    }
    const int nInt = int(m_snap.internal.size());
    const int nExt = m_snap.externalCount();
    QString sub = QStringLiteral("%1 %2 interno%3")
        .arg(nInt).arg(nInt == 1 ? QStringLiteral("disco") : QStringLiteral("discos"))
        .arg(nInt == 1 ? QString() : QStringLiteral("s"));
    if (nExt > 0)
        sub += QStringLiteral(" · %1 extraíble%2").arg(nExt).arg(nExt == 1 ? QString() : QStringLiteral("s"));
    drawText(p, QRectF(m_storageRect.left(), m_storageRect.top() + 46, m_storageRect.width(), 16),
             Qt::AlignLeft | Qt::AlignVCenter, c.dim, uiFont(11), sub);

    if (m_hoverOptions)
        fillRound(p, m_optionsRect, c.hover, 8);
    drawIcon(p, QStringLiteral("i-options"), QRectF(m_optionsRect.left() + 10, m_optionsRect.top() + 9, 16, 16),
             m_hoverOptions ? c.text : c.dim);
    drawText(p, QRectF(m_optionsRect.left() + 36, m_optionsRect.top(), m_optionsRect.width() - 80, m_optionsRect.height()),
             Qt::AlignLeft | Qt::AlignVCenter, m_hoverOptions ? c.text : c.dim, uiFont(13), QStringLiteral("Opciones"));
    drawText(p, QRectF(m_optionsRect.right() - 130, m_optionsRect.top(), 120, m_optionsRect.height()),
             Qt::AlignRight | Qt::AlignVCenter, c.dim, uiFont(11), styleName(currentStyle()));
}

void Sidebar::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const int pin = pinnedAt(event->position());
        if (pin >= 0) {
            m_pressPinned = pin;
            m_pressPos = event->position();
            m_pinnedDragging = false;
            m_pinnedDropGap = -1;
            setFocus(Qt::MouseFocusReason);
        } else {
            m_pressPinned = -1;
        }
    }
    QWidget::mousePressEvent(event);
}

void Sidebar::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF pos = event->position();
    if ((event->buttons() & Qt::LeftButton) && m_pressPinned >= 0) {
        if (!m_pinnedDragging && (pos - m_pressPos).manhattanLength() >= QApplication::startDragDistance())
            m_pinnedDragging = true;
        if (m_pinnedDragging) {
            int gap = int(m_pinned.size());
            bool found = false;
            for (const auto &pg : m_pinnedGeom) {
                if (pos.y() < pg.rect.center().y()) {
                    gap = pg.index;
                    found = true;
                    break;
                }
            }
            if (!found)
                gap = int(m_pinned.size());
            gap = qBound(0, gap, int(m_pinned.size()));
            if (gap != m_pinnedDropGap) {
                m_pinnedDropGap = gap;
                update();
            }
            setCursor(Qt::ClosedHandCursor);
            return;
        }
    }
    const int idx = itemAt(pos);
    const int uid = unitAt(pos);
    const int vid = virtualMediaAt(pos);
    const int pin = pinnedAt(pos);
    const int hdr = headerAt(pos);
    const bool trashHover = m_trashRect.contains(pos) && pos.y() <= m_footerTop;
    const bool optionsHover = m_optionsRect.contains(pos);
    if (idx != m_hoverItem || uid != m_hoverUnit || vid != m_hoverVirtual || pin != m_hoverPinned || hdr != m_hoverHeader
        || trashHover != m_hoverTrash || optionsHover != m_hoverOptions) {
        m_hoverItem = idx;
        m_hoverUnit = uid;
        m_hoverVirtual = vid;
        m_hoverPinned = pin;
        m_hoverHeader = hdr;
        m_hoverTrash = trashHover;
        m_hoverOptions = optionsHover;
        const bool any = idx >= 0 || uid >= 0 || vid >= 0 || pin >= 0 || hdr >= 0 || trashHover || optionsHover;
        setCursor(any ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void Sidebar::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        if (m_pinnedDragging) {
            const int from = m_pressPinned;
            const int gap = m_pinnedDropGap;
            m_pinnedDragging = false;
            m_pressPinned = -1;
            m_pinnedDropGap = -1;
            unsetCursor();
            int to = gap;
            if (gap > from && from >= 0)
                to = gap - 1;
            if (from >= 0 && gap >= 0 && to != from && to >= 0 && to < int(m_pinned.size())) {
                appsettings::movePinnedEntry(from, to);
                reloadPinned();
            } else {
                update();
            }
            return;
        }
        if (m_pressPinned >= 0) {
            const int pressed = m_pressPinned;
            m_pressPinned = -1;
            if (pinnedAt(event->position()) == pressed && pressed < m_pinned.size()) {
                Q_EMIT locationClicked(QStringLiteral("pin:") + m_pinned.at(pressed).path);
            }
            return;
        }
        const QPointF pos = event->position();
        if (m_optionsRect.contains(pos)) {
            Q_EMIT optionsClicked();
            return;
        }
        if (pos.y() <= m_footerTop) {
            if (m_trashRect.contains(pos)) {
                Q_EMIT locationClicked(QStringLiteral("papelera"));
                return;
            }
            const int hdr = headerAt(pos);
            if (hdr >= 0) {
                toggleSection(hdr);
                return;
            }
            const int idx = itemAt(pos);
            if (idx >= 0) {
                Q_EMIT locationClicked(m_items[idx].key);
                return;
            }
            const int uid = unitAt(pos);
            if (uid >= 0 && uid < m_units.size()) {
                Q_EMIT mountClicked(m_units.at(uid).mountPath);
                return;
            }
            const int vid = virtualMediaAt(pos);
            if (vid >= 0 && vid < m_virtualMedia.size()) {
                Q_EMIT mountClicked(m_virtualMedia.at(vid).mountPoint);
                return;
            }
        }
    }
    QWidget::mouseReleaseEvent(event);
}

void Sidebar::contextMenuEvent(QContextMenuEvent *event)
{
    const int vid = virtualMediaAt(QPointF(event->pos()));
    if (vid >= 0 && vid < m_virtualMedia.size()) {
        const IsoMount &im = m_virtualMedia.at(vid);
        Q_EMIT isoContextMenuRequested(event->globalPos(), im.isoPath, im.mountPoint);
        event->accept();
        return;
    }
    const int pin = pinnedAt(QPointF(event->pos()));
    if (pin >= 0 && pin < m_pinned.size()) {
        showPinnedMenu(pin, event->globalPos());
        event->accept();
        return;
    }
    QWidget::contextMenuEvent(event);
}

void Sidebar::showPinnedMenu(int index, const QPoint &globalPos)
{
    if (index < 0 || index >= m_pinned.size())
        return;
    const PinnedEntry e = m_pinned.at(index);
    RoundedMenu menu(this);
    menu.setFont(uiFont(13));
    QAction *open = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-folder"), pal().accent, 16)), QStringLiteral("Abrir"));
    QAction *edit = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-options"), pal().dim, 16)), QStringLiteral("Editar…"));
    QAction *unpin = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-pin"), pal().dim, 16)), QStringLiteral("Quitar de Pineados"));
    menu.addSeparator();
    QAction *up = menu.addAction(QStringLiteral("Subir"));
    up->setEnabled(index > 0);
    QAction *down = menu.addAction(QStringLiteral("Bajar"));
    down->setEnabled(index < m_pinned.size() - 1);
    QAction *chosen = menu.exec(globalPos);
    if (!chosen)
        return;
    if (chosen == open) {
        Q_EMIT locationClicked(QStringLiteral("pin:") + e.path);
    } else if (chosen == edit) {
        PinEditDialog dlg(e, this);
        if (dlg.exec() == QDialog::Accepted) {
            appsettings::updatePinnedEntry(index, dlg.entry());
            reloadPinned();
        }
    } else if (chosen == unpin) {
        appsettings::removePinnedEntry(e.path);
        reloadPinned();
    } else if (chosen == up) {
        appsettings::movePinnedEntry(index, index - 1);
        reloadPinned();
    } else if (chosen == down) {
        appsettings::movePinnedEntry(index, index + 1);
        reloadPinned();
    }
}

void Sidebar::leaveEvent(QEvent *event)
{
    m_hoverItem = -1;
    m_hoverUnit = -1;
    m_hoverVirtual = -1;
    m_hoverPinned = -1;
    m_hoverHeader = -1;
    m_hoverTrash = false;
    m_hoverOptions = false;
    if (!m_pinnedDragging)
        unsetCursor();
    update();
    QWidget::leaveEvent(event);
}

void Sidebar::wheelEvent(QWheelEvent *event)
{
    if (m_scrollMax > 0.5) {
        const qreal step = (event->angleDelta().y() / 120.0) * 68.0;
        m_scroll = qBound<qreal>(0, m_scroll - step, m_scrollMax);
        relayout();
        update();
        event->accept();
        return;
    }
    QWidget::wheelEvent(event);
}
