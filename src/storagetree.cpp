#include "storagetree.h"

#include <QContextMenuEvent>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include "theme.h"

using namespace theme;

namespace {
constexpr qreal kPadL = 24;
constexpr qreal kPadR = 24;
constexpr qreal kPadTop = 18;
constexpr qreal kPadBottom = 92;
constexpr qreal kColGap = 14;
constexpr qreal kDiskH = 74;
} // namespace

StorageTree::StorageTree(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    m_rootRect = QRectF(0, 76, 160, 34);
}

QSize StorageTree::sizeHint() const
{
    return QSize(1140, int(m_contentHeight));
}

void StorageTree::setSnapshot(const DeviceSnapshot &snap)
{
    m_snap = snap;
    m_layoutWidth = -1;
    rebuildLayout();
    update();
}

void StorageTree::setVirtualMedia(const QVector<IsoMount> &mounts)
{
    bool same = m_virtualMedia.size() == mounts.size();
    if (same) {
        for (int i = 0; i < mounts.size(); ++i) {
            const IsoMount &a = m_virtualMedia.at(i);
            const IsoMount &b = mounts.at(i);
            if (a.isoPath != b.isoPath || a.mountPoint != b.mountPoint || a.name != b.name
                || a.sizeBytes != b.sizeBytes || a.readOnly != b.readOnly) {
                same = false;
                break;
            }
        }
    }
    if (same)
        return;
    m_virtualMedia = mounts;
    m_hoverVirtual = -1;
    rebuildLayout();
    update();
}

void StorageTree::setBusyState(const QString &udi, const QString &text)
{
    if (udi.isEmpty())
        return;
    const bool had = m_busy.contains(udi);
    if (text.isEmpty()) {
        if (!had)
            return;
        m_busy.remove(udi);
    } else {
        if (had && m_busy.value(udi) == text)
            return;
        m_busy.insert(udi, text);
    }
    rebuildLayout();
    update();
}

void StorageTree::setHiddenPartitions(const QSet<QString> &keys)
{
    if (m_hidden == keys)
        return;
    m_hidden = keys;
    rebuildLayout();
    update();
}

void StorageTree::setShowHiddenPartitions(bool show)
{
    if (m_showHiddenPartitions == show)
        return;
    m_showHiddenPartitions = show;
    rebuildLayout();
    update();
}

void StorageTree::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (!qFuzzyCompare(m_layoutWidth, qreal(width())))
        rebuildLayout();
}

void StorageTree::layoutPart(const PartitionInfo &p, qreal x, qreal y, qreal w, bool compact, PartGeom &pg, qreal &outHeight)
{
    pg = PartGeom();
    pg.id = m_nextId++;
    pg.udi = p.udi;
    pg.dev = p.dev;
    pg.key = partitionKey(p);
    pg.root = isRootPartition(p);
    pg.boot = isBootPartition(p);
    pg.hidden = m_hidden.contains(pg.key);
    const QString dispLabel = partitionDisplayLabel(p);
    pg.label = dispLabel;
    pg.fs = p.fs;
    pg.sizeText = formatSize(p.sizeBytes);
    pg.mounts = p.mounts;
    pg.mounted = p.mounted();
    pg.busy = m_busy.contains(p.udi);
    pg.busyText = pg.busy ? m_busy.value(p.udi) : QString();
    pg.compact = compact;
    pg.nolabel = dispLabel.isEmpty();

    const int padX = compact ? 9 : 10;
    const int padTop = compact ? 7 : 8;
    const int padBottom = compact ? 8 : 9;
    const int metaH = 14;
    const int gapMeta = compact ? 4 : 5;
    const int badgeH = compact ? 17 : 18;
    const int badgePadX = compact ? 5 : 6;
    const int labelRowH = compact ? 16 : 18;
    const int badgeGap = 4;

    const QFont labelFont = pg.nolabel ? uiFont(compact ? 11 : 12) : uiFont(compact ? 12 : 13, QFont::DemiBold);
    const QFont badgeFont = uiFont(10, (pg.mounted || pg.busy) ? QFont::DemiBold : QFont::Normal);

    const qreal contentLeft = x + padX;
    const qreal contentW = w - 2 * padX;
    const qreal contentRight = contentLeft + contentW;

    const QString labelText = pg.nolabel ? QStringLiteral("Sin etiqueta") : pg.label;
    const qreal labelW = QFontMetricsF(labelFont).horizontalAdvance(labelText);

    struct BSpec {
        QString text;
        bool mounted;
        bool busy;
        qreal w;
    };
    QVector<BSpec> specs;
    QFontMetricsF bfm(badgeFont);
    if (pg.busy) {
        const QString t = pg.busyText.isEmpty() ? QStringLiteral("Montando…") : pg.busyText;
        specs.append({t, false, true, bfm.horizontalAdvance(t) + 2.0 * badgePadX});
    } else if (pg.mounts.isEmpty()) {
        specs.append({QStringLiteral("Sin montar"), false, false, bfm.horizontalAdvance(QStringLiteral("Sin montar")) + 2.0 * badgePadX});
    } else {
        for (const QString &m : pg.mounts)
            specs.append({m, true, false, bfm.horizontalAdvance(m) + 2.0 * badgePadX});
    }
    qreal totalBadgesW = 0;
    for (const auto &s : specs)
        totalBadgesW += s.w;
    totalBadgesW += badgeGap * (specs.size() - 1);

    const qreal mainTop = y + padTop + metaH + gapMeta;
    const bool singleRow = (labelW + 8 + totalBadgesW) <= contentW;

    pg.badges.clear();
    qreal cardH = 0;
    if (singleRow) {
        const qreal rowH = qMax<qreal>(labelRowH, badgeH);
        pg.labelRect = QRectF(contentLeft, mainTop, labelW + 2, rowH);
        qreal bx = contentRight - totalBadgesW;
        const qreal by = mainTop + (rowH - badgeH) / 2.0;
        for (const auto &s : specs) {
            pg.badges.append({QRectF(bx, by, s.w, badgeH), s.text, s.mounted, s.busy});
            bx += s.w + badgeGap;
        }
        cardH = padTop + metaH + gapMeta + rowH + padBottom;
    } else {
        pg.labelRect = QRectF(contentLeft, mainTop, contentW, labelRowH);
        qreal curY = mainTop + labelRowH + 4;
        qreal bx = contentLeft;
        for (const auto &s : specs) {
            if (bx > contentLeft && bx + s.w > contentRight) {
                bx = contentLeft;
                curY += badgeH + 4;
            }
            pg.badges.append({QRectF(bx, curY, s.w, badgeH), s.text, s.mounted, s.busy});
            bx += s.w + badgeGap;
        }
        curY += badgeH;
        cardH = (curY - y) + padBottom;
    }
    pg.card = QRectF(x, y, w, cardH);
    outHeight = cardH;
}

void StorageTree::rebuildLayout()
{
    m_layoutWidth = width();
    m_nextId = 1;
    m_hoverId = -1;
    m_hoverVirtual = -1;
    m_virtualRows.clear();
    m_virtualHeadingTop = 0;

    const Palette &c = pal();
    const qreal x0 = kPadL;
    const qreal innerW = qMax<qreal>(480.0, width() - kPadL - kPadR);
    m_headerRect = QRectF(x0, kPadTop, innerW, 48);

    m_rootTop = 76;
    m_rootBottom = 110;
    m_disksTop = 158;

    // root node width
    const QString rootChip = QStringLiteral("%1 %2").arg(m_snap.internal.size())
                                 .arg(m_snap.internal.size() == 1 ? QStringLiteral("disco") : QStringLiteral("discos"));
    const QFont rootFont = uiFont(13, QFont::DemiBold);
    const QFont chipFont = uiFont(10, QFont::DemiBold);
    const qreal rootW = 8 + 16 + 8 + QFontMetricsF(rootFont).horizontalAdvance(QStringLiteral("Este equipo")) + 8
        + QFontMetricsF(chipFont).horizontalAdvance(rootChip) + 12 + 10;
    m_rootRect = QRectF(x0 + innerW / 2.0 - rootW / 2.0, m_rootTop, rootW, m_rootBottom - m_rootTop);

    // internal disks
    m_internalGeom.clear();
    const int n = m_snap.internal.size();
    const int cols = qBound(1, n, 4);
    const qreal colW = (innerW - kColGap * (cols - 1)) / cols;
    qreal rowTop = m_disksTop;
    qreal maxBottom = rowTop;
    for (int rowStart = 0; rowStart < n; rowStart += 4) {
        const int inRow = qMin(4, n - rowStart);
        qreal bottom = rowTop + kDiskH;
        for (int col = 0; col < inRow; ++col) {
            const int di = rowStart + col;
            const DiskInfo &disk = m_snap.internal[di];
            DiskGeom dg;
            dg.dev = disk.dev;
            dg.model = disk.model;
            dg.bus = disk.bus;
            dg.sizeText = formatSize(disk.sizeBytes);
            dg.sizeBytes = double(disk.sizeBytes);
            const qreal cx = x0 + col * (colW + kColGap);
            dg.card = QRectF(cx, rowTop, colW, kDiskH);
            qreal py = rowTop + kDiskH + 14;
            const qreal px = cx + 22;
            const qreal pw = colW - 22;
            for (int j = 0; j < disk.parts.size(); ++j) {
                const PartitionInfo &part = disk.parts[j];
                const bool hidden = m_hidden.contains(partitionKey(part));
                if (hidden)
                    dg.hiddenCount++;
                if (hidden && !m_showHiddenPartitions)
                    continue;
                PartGeom pg;
                qreal h = 0;
                layoutPart(part, px, py, pw, false, pg, h);
                pg.diskIdx = di;
                pg.partIdx = j;
                dg.partBytes.append(double(part.sizeBytes));
                dg.parts.append(pg);
                py += h + 8;
                bottom = qMax(bottom, py - 8);
            }
            if (dg.parts.isEmpty() && dg.hiddenCount > 0)
                bottom = qMax(bottom, rowTop + kDiskH + 34);
            m_internalGeom.append(dg);
        }
        maxBottom = qMax(maxBottom, bottom);
        rowTop = bottom + 28;
    }
    if (n == 0)
        maxBottom = m_rootBottom;

    // external section
    m_extHeadingTop = maxBottom + 22;
    const qreal groupsTop = m_extHeadingTop + 38;
    const qreal groupW = (innerW - 2 * kColGap) / 3.0;
    m_extGroups.clear();
    m_extGroups.resize(3);
    qreal maxRequired = 154;
    const char *titles[3] = {"USB", "MTP", "Red"};
    for (int kind = 0; kind < 3; ++kind) {
        auto &eg = m_extGroups[kind];
        eg.kind = kind;
        eg.mtp.clear();
        const qreal gx = x0 + kind * (groupW + kColGap);
        eg.rect = QRectF(gx, groupsTop, groupW, 154);
        const qreal bodyLeft = gx + 12;
        const qreal bodyW = groupW - 24;
        qreal y = groupsTop + 58;
        qreal required = 154;
        if (kind == 0) {
            for (int di = 0; di < m_snap.externalUsb.size(); ++di) {
                const DiskInfo &disk = m_snap.externalUsb[di];
                DiskGeom dg;
                dg.dev = disk.dev;
                dg.model = disk.model;
                dg.bus = disk.bus;
                dg.sizeText = formatSize(disk.sizeBytes);
                dg.sizeBytes = double(disk.sizeBytes);
                y += 29; // línea del disco
                const qreal px = bodyLeft + 18;
                const qreal pw = bodyW - 18;
                for (int j = 0; j < disk.parts.size(); ++j) {
                    const PartitionInfo &part = disk.parts[j];
                    const bool hidden = m_hidden.contains(partitionKey(part));
                    if (hidden)
                        dg.hiddenCount++;
                    if (hidden && !m_showHiddenPartitions)
                        continue;
                    PartGeom pg;
                    qreal h = 0;
                    layoutPart(part, px, y, pw, true, pg, h);
                    pg.extDiskIdx = di;
                    pg.partIdx = j;
                    dg.partBytes.append(double(part.sizeBytes));
                    dg.parts.append(pg);
                    y += h + 7;
                }
                if (!dg.parts.isEmpty())
                    y -= 7;
                eg.disks.append(dg);
                y += 10;
            }
            if (!eg.disks.isEmpty())
                y -= 10;
            required = y - groupsTop + 12;
        } else if (kind == 1) {
            if (m_snap.externalMtp.isEmpty()) {
                required = 58 + 77 + 12;
            } else {
                qreal ry = groupsTop + 58;
                for (const auto &m : m_snap.externalMtp) {
                    MtpRowGeom row;
                    row.rect = QRectF(bodyLeft, ry, bodyW, 62);
                    row.name = m.name;
                    row.subtitle = m.vendor.isEmpty() ? QStringLiteral("MTP") : QStringLiteral("%1 · MTP").arg(m.vendor);
                    row.url = m.url;
                    eg.mtp.append(row);
                    ry += 62 + 8;
                }
                required = (ry - 8) - groupsTop + 12;
            }
        } else {
            required = 58 + 107 + 12;
        }
        eg.bodyRect = QRectF(bodyLeft, groupsTop + 58, bodyW, 154 - 58 - 12);
        Q_UNUSED(titles);
        maxRequired = qMax(maxRequired, required);
    }
    const qreal groupH = qMax<qreal>(154, maxRequired);
    for (auto &eg : m_extGroups) {
        eg.rect.setHeight(groupH);
        eg.bodyRect = QRectF(eg.rect.left() + 12, groupsTop + 58, eg.rect.width() - 24, groupH - 58 - 12);
    }

    // Medios virtuales (ISOs montados en solo lectura), debajo de las unidades externas.
    // Si no hay ISOs montadas no se dibuja ni ocupa espacio.
    if (!m_virtualMedia.isEmpty()) {
        m_virtualHeadingTop = groupsTop + groupH + 26;
        const qreal rowsTop = m_virtualHeadingTop + 38;
        qreal vy = rowsTop;
        for (const IsoMount &im : m_virtualMedia) {
            VirtualRowGeom row;
            row.rect = QRectF(x0, vy, innerW, 54);
            row.isoPath = im.isoPath;
            row.mountPoint = im.mountPoint;
            row.name = im.name;
            row.sizeBytes = im.sizeBytes;
            row.readOnly = im.readOnly;
            m_virtualRows.append(row);
            vy += 54 + 8;
        }
        m_contentHeight = (vy - 8) + 24 + kPadBottom;
    } else {
        m_contentHeight = groupsTop + groupH + 24 + kPadBottom;
    }
    setMinimumHeight(int(m_contentHeight));
    Q_UNUSED(c);
    updateGeometry();
}

StorageTree::PartGeom *StorageTree::partAt(const QPointF &pos)
{
    for (auto &dg : m_internalGeom)
        for (auto &pg : dg.parts)
            if (pg.card.contains(pos))
                return &pg;
    for (auto &eg : m_extGroups)
        for (auto &dg : eg.disks)
            for (auto &pg : dg.parts)
                if (pg.card.contains(pos))
                    return &pg;
    return nullptr;
}

const StorageTree::PartGeom *StorageTree::partAt(const QPointF &pos) const
{
    return const_cast<StorageTree *>(this)->partAt(pos);
}

int StorageTree::virtualAt(const QPointF &pos) const
{
    for (int i = 0; i < m_virtualRows.size(); ++i) {
        if (m_virtualRows.at(i).rect.contains(pos))
            return i;
    }
    return -1;
}

void StorageTree::paintHeader(QPainter &p) const
{
    const Palette &c = pal();
    const qreal x0 = kPadL;
    const qreal innerW = width() - kPadL - kPadR;
    drawText(p, QRectF(x0, kPadTop, innerW - 200, 26), Qt::AlignLeft | Qt::AlignVCenter, c.text, uiFont(20, QFont::DemiBold), QStringLiteral("Este Equipo"));

    // subtitle with highlighted numbers
    const QFont normal = uiFont(12);
    const QFont strong = uiFont(12, QFont::DemiBold);
    const int n = int(m_snap.internal.size());
    const int ext = m_snap.externalCount();
    const QString total = bytesToTotal(m_snap.internalTotalBytes);
    struct Seg {
        QString text;
        QColor color;
        QFont font;
    };
    const QVector<Seg> segs = {
        {QStringLiteral("%1 %2 interno%3").arg(n).arg(n == 1 ? QStringLiteral("disco") : QStringLiteral("discos")).arg(n == 1 ? QString() : QStringLiteral("s")), c.text2, strong},
        {QStringLiteral(" · "), c.dim, normal},
        {total, c.text2, strong},
        {QStringLiteral(" en total · "), c.dim, normal},
        {QStringLiteral("%1 %2 extraíble%3").arg(ext).arg(ext == 1 ? QStringLiteral("unidad") : QStringLiteral("unidades")).arg(ext == 1 ? QString() : QStringLiteral("s")), c.text2, strong},
    };
    qreal sx = x0;
    const qreal sy = kPadTop + 28;
    for (const auto &s : segs) {
        const qreal w = QFontMetricsF(s.font).horizontalAdvance(s.text);
        drawText(p, QRectF(sx, sy, w + 2, 16), Qt::AlignLeft | Qt::AlignVCenter, s.color, s.font, s.text);
        sx += w;
    }

    // legend (right aligned, at the subtitle line)
    const QFont lf = uiFont(11);
    const qreal right = x0 + innerW;
    const QString l1 = QStringLiteral("Montado");
    const QString l2 = QStringLiteral("Sin montar");
    const qreal w2 = QFontMetricsF(lf).horizontalAdvance(l2);
    const qreal w1 = QFontMetricsF(lf).horizontalAdvance(l1);
    qreal lx = right;
    lx -= w2;
    drawText(p, QRectF(lx, sy, w2 + 2, 16), Qt::AlignLeft | Qt::AlignVCenter, c.dim, lf, l2);
    lx -= 6 + 8;
    {
        QPen pen(c.dim);
        pen.setWidthF(1.0);
        pen.setStyle(Qt::DashLine);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(lx, sy + 4, 8, 8), 2, 2);
    }
    lx -= 14 + w1;
    drawText(p, QRectF(lx, sy, w1 + 2, 16), Qt::AlignLeft | Qt::AlignVCenter, c.dim, lf, l1);
    lx -= 6 + 8;
    fillRound(p, QRectF(lx, sy + 4, 8, 8), c.accent, 2);
}

void StorageTree::paintDiskCard(QPainter &p, const DiskGeom &dg, const QRectF &r, bool hovered) const
{
    const Palette &c = pal();
    strokeRound(p, r, hovered ? c.cardHover : c.card, hovered ? c.lineStrong : c.line, 10);
    drawIcon(p, QStringLiteral("i-drive"), QRectF(r.left() + 12, r.top() + 12, 16, 16), c.dim);
    drawText(p, QRectF(r.left() + 36, r.top() + 9, r.width() - 100, 18), Qt::AlignLeft | Qt::AlignVCenter, c.text,
             uiFont(13, QFont::DemiBold), elide(uiFont(13, QFont::DemiBold), dg.dev, r.width() - 100));
    drawText(p, QRectF(r.right() - 92, r.top() + 10, 80, 16), Qt::AlignRight | Qt::AlignVCenter, c.dim, uiFont(11), dg.sizeText);
    const QFont modelFont = uiFont(11);
    const qreal busW = QFontMetricsF(uiFont(10, QFont::DemiBold)).horizontalAdvance(dg.bus.toUpper()) + 4;
    drawText(p, QRectF(r.left() + 12, r.top() + 32, r.width() - 24 - busW - 8, 15), Qt::AlignLeft | Qt::AlignVCenter, c.dim,
             modelFont, elide(modelFont, dg.model, r.width() - 24 - busW - 8));
    drawText(p, QRectF(r.right() - 12 - busW, r.top() + 32, busW, 15), Qt::AlignRight | Qt::AlignVCenter, c.faint,
             uiFont(10, QFont::DemiBold), dg.bus.toUpper());

    // barra segmentada
    const QRectF track(r.left() + 12, r.bottom() - 15, r.width() - 24, 4);
    fillRound(p, track, c.track, 2);
    const qreal gap = 2;
    qreal total = 0;
    for (qreal b : dg.partBytes)
        total += b;
    if (total <= 0)
        total = dg.sizeBytes > 0 ? dg.sizeBytes : 1;
    int segIndex = 0;
    qreal sx = track.left();
    const qreal usable = track.width() - gap * qMax(0, dg.partBytes.size() - 1);
    const qreal alphas[] = {1.0, 0.62, 0.38};
    for (qreal b : dg.partBytes) {
        const qreal sw = qMax<qreal>(3.0, usable * (b / total));
        QColor col = c.accent;
        col.setAlphaF(alphas[qMin(segIndex, 2)]);
        fillRound(p, QRectF(sx, track.top(), qMin(sw, track.right() - sx), track.height()), col, 2);
        sx += sw + gap;
        ++segIndex;
    }
    if (dg.parts.isEmpty() && dg.hiddenCount > 0) {
        const QString txt = dg.hiddenCount == 1 ? QStringLiteral("1 partición oculta")
                                                : QStringLiteral("%1 particiones ocultas").arg(dg.hiddenCount);
        drawText(p, QRectF(r.left() + 22, r.bottom() + 9, r.width() - 22, 16), Qt::AlignLeft | Qt::AlignVCenter, c.dim,
                 uiFont(11), txt);
    }
}

void StorageTree::paintPart(QPainter &p, const PartGeom &pg, bool hovered) const
{
    const Palette &c = pal();
    const QRectF r = pg.card;
    const int padX = pg.compact ? 9 : 10;
    const int padTop = pg.compact ? 7 : 8;

    if (pg.hidden)
        p.setOpacity(0.55);
    const QColor fill = hovered ? c.hover : (pg.mounted ? c.list : Qt::transparent);
    const QColor border = pg.root ? c.accent : (hovered ? c.lineStrong : c.line);
    strokeRound(p, r, fill, border, 8, pg.root ? 1.5 : 1.0);

    // meta
    const QFont devFont = uiFont(pg.compact ? 10 : 11, QFont::DemiBold);
    const QFont fsFont = uiFont(pg.compact ? 9 : 10, QFont::DemiBold);
    const QFont sizeFont = uiFont(pg.compact ? 10 : 11);
    const qreal metaY = r.top() + padTop;
    const qreal metaH = 14;
    const qreal mx = r.left() + padX;
    const qreal devW = QFontMetricsF(devFont).horizontalAdvance(pg.dev);
    drawText(p, QRectF(mx, metaY, devW + 4, metaH), Qt::AlignLeft | Qt::AlignVCenter, c.text2, devFont, pg.dev);
    if (!pg.fs.isEmpty()) {
        const QString fsUp = pg.fs.toUpper();
        drawText(p, QRectF(mx + devW + 6, metaY, r.width(), metaH), Qt::AlignLeft | Qt::AlignVCenter, c.faint, fsFont, fsUp);
    }
    drawText(p, QRectF(r.left() + 30, metaY, r.width() - 30 - padX, metaH), Qt::AlignRight | Qt::AlignVCenter, c.dim, sizeFont, pg.sizeText);

    // label
    const QFont labelFont = pg.nolabel ? uiFont(pg.compact ? 11 : 12) : uiFont(pg.compact ? 12 : 13, QFont::DemiBold);
    drawText(p, pg.labelRect, Qt::AlignLeft | Qt::AlignVCenter, pg.nolabel ? c.dim : c.text, labelFont,
             pg.nolabel ? QStringLiteral("Sin etiqueta") : pg.label);

    // badges de montaje
    const int badgePadX = pg.compact ? 5 : 6;
    const QFont badgeFont = uiFont(10, (pg.mounted || pg.busy) ? QFont::DemiBold : QFont::Normal);
    for (const auto &b : pg.badges) {
        if (b.mounted) {
            fillRound(p, b.rect, c.accentBg, 3);
            drawText(p, b.rect, Qt::AlignCenter, c.text, badgeFont, b.text);
        } else if (b.busy) {
            fillRound(p, b.rect, c.accentBg, 3);
            drawText(p, b.rect, Qt::AlignCenter, c.accent, badgeFont, b.text);
        } else {
            p.save();
            p.setRenderHint(QPainter::Antialiasing, true);
            QPen pen(c.lineStrong);
            pen.setWidthF(1.0);
            pen.setStyle(Qt::DashLine);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(b.rect.adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
            p.restore();
            drawText(p, b.rect, Qt::AlignCenter, c.dim, badgeFont, b.text);
        }
        Q_UNUSED(badgePadX);
    }
    if (pg.hidden)
        p.setOpacity(1.0);
}

void StorageTree::paintExternal(QPainter &p) const
{
    const Palette &c = pal();
    const qreal x0 = kPadL;
    const qreal innerW = width() - kPadL - kPadR;
    const QFont headFont = uiFont(11, QFont::DemiBold);
    const QString head = QStringLiteral("UNIDADES EXTERNAS");
    drawText(p, QRectF(x0, m_extHeadingTop, 260, 20), Qt::AlignLeft | Qt::AlignVCenter, c.dim, headFont, head);
    const qreal headW = QFontMetricsF(headFont).horizontalAdvance(head);
    drawText(p, QRectF(x0 + headW + 10, m_extHeadingTop, innerW - headW - 10, 20), Qt::AlignLeft | Qt::AlignVCenter, c.faint, uiFont(11),
             QStringLiteral("Árboles separados por tipo de dispositivo"));
    p.setPen(QPen(c.line, 1));
    p.drawLine(QPointF(x0, m_extHeadingTop + 26), QPointF(x0 + innerW, m_extHeadingTop + 26));

    const char *titles[] = {"USB", "MTP", "Red"};
    const char *types[] = {"almacenamiento extraíble", "teléfonos y reproductores", "SMB · SFTP · NFS"};
    const char *icons[] = {"i-usb", "i-phone", "i-rj45"};

    for (const auto &eg : m_extGroups) {
        const QRectF gr = eg.rect;
        strokeRound(p, gr, c.card, c.line, 10);
        const int kind = eg.kind;
        const int count = kind == 0 ? int(m_snap.externalUsb.size())
                                    : (kind == 1 ? int(m_snap.externalMtp.size()) : 0);

        // header
        drawIcon(p, QString::fromLatin1(icons[kind]), QRectF(gr.left() + 12, gr.top() + 17, 16, 16), c.dim);
        drawText(p, QRectF(gr.left() + 38, gr.top() + 10, gr.width() - 90, 16), Qt::AlignLeft | Qt::AlignVCenter, c.text,
                 uiFont(12, QFont::DemiBold), QString::fromLatin1(titles[kind]));
        drawText(p, QRectF(gr.left() + 38, gr.top() + 27, gr.width() - 80, 15), Qt::AlignLeft | Qt::AlignVCenter, c.dim, uiFont(11),
                 QString::fromUtf8(types[kind]));
        drawText(p, QRectF(gr.right() - 60, gr.top() + 16, 48, 16), Qt::AlignRight | Qt::AlignVCenter, c.dim, uiFont(11), QString::number(count));
        p.setPen(QPen(c.line, 1));
        p.drawLine(QPointF(gr.left() + 12, gr.top() + 48), QPointF(gr.right() - 12, gr.top() + 48));

        if (kind == 1 && !eg.mtp.isEmpty()) {
            for (int i = 0; i < eg.mtp.size(); ++i) {
                const auto &row = eg.mtp.at(i);
                const bool hovered = i == m_hoverMtp;
                strokeRound(p, row.rect, hovered ? c.hover : c.list, hovered ? c.lineStrong : c.line, 8);
                drawIcon(p, QStringLiteral("i-phone"), QRectF(row.rect.left() + 12, row.rect.center().y() - 8, 16, 16), c.dim);
                drawText(p, QRectF(row.rect.left() + 38, row.rect.top() + 9, row.rect.width() - 70, 18), Qt::AlignLeft | Qt::AlignVCenter,
                         c.text, uiFont(12, QFont::DemiBold), elide(uiFont(12, QFont::DemiBold), row.name, row.rect.width() - 70));
                drawText(p, QRectF(row.rect.left() + 38, row.rect.top() + 28, row.rect.width() - 70, 16), Qt::AlignLeft | Qt::AlignVCenter,
                         c.dim, uiFont(11), elide(uiFont(11), row.subtitle, row.rect.width() - 70));
                drawIcon(p, QStringLiteral("i-chevron-right"), QRectF(row.rect.right() - 24, row.rect.center().y() - 6, 12, 12), c.faint);
            }
        } else if (kind == 0 && !eg.disks.isEmpty()) {
            for (const auto &dg : eg.disks) {
                qreal lineTop = eg.bodyRect.top();
                if (!dg.parts.isEmpty())
                    lineTop = dg.parts.first().card.top() - 29;
                const qreal lx = eg.bodyRect.left();
                const qreal lw = eg.bodyRect.width();
                const QFont devFont = uiFont(12, QFont::DemiBold);
                const qreal devW = QFontMetricsF(devFont).horizontalAdvance(dg.dev);
                drawText(p, QRectF(lx, lineTop + 2, devW + 4, 18), Qt::AlignLeft | Qt::AlignVCenter, c.text, devFont, dg.dev);
                const QFont modelFont = uiFont(11);
                const qreal capW = QFontMetricsF(uiFont(11)).horizontalAdvance(dg.sizeText);
                const qreal modelLeft = lx + devW + 8;
                const qreal modelAvail = lw - devW - 8 - capW - 8;
                drawText(p, QRectF(modelLeft, lineTop + 2, qMax<qreal>(0, modelAvail), 18), Qt::AlignLeft | Qt::AlignVCenter, c.dim,
                         modelFont, elide(modelFont, dg.model, modelAvail));
                drawText(p, QRectF(lx + lw - capW - 2, lineTop + 2, capW + 2, 18), Qt::AlignRight | Qt::AlignVCenter, c.dim, uiFont(11), dg.sizeText);

                // rails de particiones
                if (!dg.parts.isEmpty()) {
                    const qreal railX = lx + 6;
                    const qreal firstTop = dg.parts.first().card.top();
                    const qreal lastTick = dg.parts.last().card.top() + 18.5;
                    p.setPen(QPen(c.line, 1));
                    p.drawLine(QPointF(railX, firstTop), QPointF(railX, lastTick));
                    for (const auto &pg : dg.parts) {
                        const qreal tickY = pg.card.top() + 18.5;
                        p.drawLine(QPointF(railX, tickY), QPointF(pg.card.left(), tickY));
                    }
                }
                for (const auto &pg : dg.parts)
                    paintPart(p, pg, pg.id == m_hoverId);
            }
        } else {
            // estado vacío centrado en el cuerpo
            const QRectF body = eg.bodyRect;
            const qreal totalH = kind == 2 ? (38 + 5 + 16 + 4 + 14 + 6 + 24) : (38 + 5 + 16 + 4 + 14);
            qreal y = body.center().y() - totalH / 2.0;
            const QRectF ico(body.center().x() - 19, y, 38, 38);
            p.save();
            p.setRenderHint(QPainter::Antialiasing, true);
            QPen pen(c.lineStrong);
            pen.setWidthF(1.0);
            pen.setStyle(Qt::DashLine);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(ico.adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
            p.restore();
            drawIcon(p, QString::fromLatin1(icons[kind]), QRectF(ico.center().x() - 8, ico.center().y() - 8, 16, 16), c.dim);
            y += 38 + 5;
            const QString emptyTitle = kind == 0 ? QStringLiteral("Sin dispositivos USB")
                                                  : (kind == 1 ? QStringLiteral("Sin dispositivos MTP") : QStringLiteral("Sin ubicaciones de red"));
            const QString emptySub = kind == 0 ? QStringLiteral("Conectá un pendrive o disco extraíble")
                                               : (kind == 1 ? QStringLiteral("Se listan acá por nombre al conectarlos") : QStringLiteral("SMB · SFTP · NFS"));
            drawText(p, QRectF(body.left(), y, body.width(), 16), Qt::AlignCenter, c.text2, uiFont(12, QFont::DemiBold), emptyTitle);
            y += 16 + 4;
            drawText(p, QRectF(body.left(), y, body.width(), 14), Qt::AlignCenter, c.dim, uiFont(11), emptySub);
            if (kind == 2) {
                y += 14 + 6;
                const QFont bf = uiFont(11, QFont::DemiBold);
                const QString btnText = QStringLiteral("Agregar conexión");
                const qreal tw = QFontMetricsF(bf).horizontalAdvance(btnText);
                const qreal bw = 12 + 5 + tw + 20;
                const QRectF br(body.center().x() - bw / 2.0, y, bw, 24);
                strokeRound(p, br, Qt::transparent, c.lineStrong, 6);
                drawIcon(p, QStringLiteral("i-plus"), QRectF(br.left() + 8, br.center().y() - 6, 12, 12), c.text);
                drawText(p, QRectF(br.left() + 23, br.top(), bw - 23, br.height()), Qt::AlignLeft | Qt::AlignVCenter, c.text, bf, btnText);
            }
        }
    }
}

void StorageTree::paintVirtualMedia(QPainter &p) const
{
    if (m_virtualRows.isEmpty())
        return;
    const Palette &c = pal();
    const qreal x0 = kPadL;
    const qreal innerW = width() - kPadL - kPadR;
    const QFont headFont = uiFont(11, QFont::DemiBold);
    const QString head = QStringLiteral("MEDIOS VIRTUALES");
    drawText(p, QRectF(x0, m_virtualHeadingTop, 260, 20), Qt::AlignLeft | Qt::AlignVCenter, c.dim, headFont, head);
    const qreal headW = QFontMetricsF(headFont).horizontalAdvance(head);
    drawText(p, QRectF(x0 + headW + 10, m_virtualHeadingTop, innerW - headW - 10, 20), Qt::AlignLeft | Qt::AlignVCenter, c.faint, uiFont(11),
             QStringLiteral("ISOs montados en solo lectura"));
    p.setPen(QPen(c.line, 1));
    p.drawLine(QPointF(x0, m_virtualHeadingTop + 26), QPointF(x0 + innerW, m_virtualHeadingTop + 26));

    for (int i = 0; i < m_virtualRows.size(); ++i) {
        const VirtualRowGeom &row = m_virtualRows.at(i);
        const bool hovered = i == m_hoverVirtual;
        const QRectF r = row.rect;
        strokeRound(p, r, hovered ? c.cardHover : c.card, hovered ? c.lineStrong : c.line, 8);
        drawIcon(p, QStringLiteral("i-dvd"), QRectF(r.left() + 14, r.center().y() - 8, 16, 16), hovered ? c.accent : c.dim);
        const QFont nameFont = uiFont(13, QFont::DemiBold);
        const QFont mpFont = uiFont(11);
        const QFont sizeFont = uiFont(11);
        const QFont badgeFont = uiFont(10, QFont::DemiBold);
        const QString badgeText = row.readOnly ? QStringLiteral("Solo lectura") : QStringLiteral("Lectura/escritura");
        const qreal badgeW = QFontMetricsF(badgeFont).horizontalAdvance(badgeText) + 16;
        const QRectF badgeRect(r.right() - 16 - badgeW, r.center().y() - 9, badgeW, 18);
        fillRound(p, badgeRect, row.readOnly ? c.accentBg : c.track, 4);
        drawText(p, badgeRect, Qt::AlignCenter, row.readOnly ? c.text : c.text2, badgeFont, badgeText);
        const QString sizeText = formatSize(row.sizeBytes);
        const qreal sizeW = QFontMetricsF(sizeFont).horizontalAdvance(sizeText);
        drawText(p, QRectF(badgeRect.left() - 10 - sizeW, r.top() + 9, sizeW, 16), Qt::AlignRight | Qt::AlignVCenter, c.dim, sizeFont, sizeText);
        const qreal textW = qMax<qreal>(120, badgeRect.left() - 28 - (r.left() + 42));
        drawText(p, QRectF(r.left() + 42, r.top() + 8, textW, 18), Qt::AlignLeft | Qt::AlignVCenter, c.text, nameFont,
                 elide(nameFont, row.name, textW));
        drawText(p, QRectF(r.left() + 42, r.top() + 28, textW, 15), Qt::AlignLeft | Qt::AlignVCenter, c.dim, mpFont,
                 elide(mpFont, row.mountPoint, textW));
    }
}

void StorageTree::paintEvent(QPaintEvent *)
{
    const Palette &c = pal();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), c.bg);

    paintHeader(p);

    // conectores del árbol interno
    const int cols = qBound(1, int(m_internalGeom.size()), 4);
    if (cols > 0) {
        const qreal rootCx = m_rootRect.center().x();
        const qreal busY = m_rootBottom + (m_disksTop - m_rootBottom) * 0.56;
        QVector<qreal> centers;
        for (int i = 0; i < cols; ++i)
            centers.append(m_internalGeom[i].card.center().x());
        qreal minX = rootCx, maxX = rootCx;
        for (qreal x : centers) {
            minX = qMin(minX, x);
            maxX = qMax(maxX, x);
        }
        p.setPen(QPen(c.line, 1));
        p.drawLine(QPointF(rootCx, m_rootBottom), QPointF(rootCx, busY));
        p.drawLine(QPointF(minX, busY), QPointF(maxX, busY));
        for (int i = 0; i < cols; ++i) {
            const qreal cx = centers[i];
            p.drawLine(QPointF(cx, busY), QPointF(cx, m_disksTop));
            p.setBrush(c.bg);
            p.setPen(QPen(c.lineStrong, 1));
            p.drawEllipse(QPointF(cx, busY), 2.5, 2.5);
            p.drawEllipse(QPointF(cx, m_disksTop), 2.0, 2.0);
        }
        p.setBrush(c.bg);
        p.setPen(QPen(c.lineStrong, 1));
        p.drawEllipse(QPointF(rootCx, busY), 2.5, 2.5);
    }

    // root node
    strokeRound(p, m_rootRect, c.card, c.line, 8);
    drawIcon(p, QStringLiteral("i-monitor"), QRectF(m_rootRect.left() + 8, m_rootRect.center().y() - 8, 16, 16), c.dim);
    const QFont rootFont = uiFont(13, QFont::DemiBold);
    const QString rootText = QStringLiteral("Este equipo");
    const qreal rootTextW = QFontMetricsF(rootFont).horizontalAdvance(rootText);
    drawText(p, QRectF(m_rootRect.left() + 32, m_rootRect.top(), rootTextW + 2, m_rootRect.height()), Qt::AlignLeft | Qt::AlignVCenter, c.text, rootFont, rootText);
    const QString chip = QStringLiteral("%1 %2").arg(m_snap.internal.size())
                             .arg(m_snap.internal.size() == 1 ? QStringLiteral("disco") : QStringLiteral("discos"));
    const QFont chipFont = uiFont(10, QFont::DemiBold);
    const qreal chipW = QFontMetricsF(chipFont).horizontalAdvance(chip) + 12;
    const QRectF chipRect(m_rootRect.right() - 10 - chipW, m_rootRect.center().y() - 8, chipW, 16);
    fillRound(p, chipRect, c.accentBg, 3);
    drawText(p, chipRect, Qt::AlignCenter, c.text, chipFont, chip);

    // discos internos
    for (int di = 0; di < m_internalGeom.size(); ++di) {
        const auto &dg = m_internalGeom[di];
        paintDiskCard(p, dg, dg.card, false);
        if (!dg.parts.isEmpty()) {
            const qreal railX = dg.card.left() + 8;
            const qreal firstTop = dg.card.bottom();
            const qreal lastTick = dg.parts.last().card.top() + 21.5;
            p.setPen(QPen(c.line, 1));
            p.drawLine(QPointF(railX, firstTop), QPointF(railX, lastTick));
            for (const auto &pg : dg.parts) {
                const qreal tickY = pg.card.top() + 21.5;
                p.drawLine(QPointF(railX, tickY), QPointF(pg.card.left(), tickY));
                paintPart(p, pg, pg.id == m_hoverId);
            }
        }
    }

    paintExternal(p);
    paintVirtualMedia(p);
}

void StorageTree::mouseMoveEvent(QMouseEvent *event)
{
    PartGeom *pg = partAt(event->position());
    const int id = pg ? pg->id : -1;
    int mtpHover = -1;
    if (!pg && m_extGroups.size() > 1) {
        const auto &rows = m_extGroups.at(1).mtp;
        for (int i = 0; i < rows.size(); ++i) {
            if (rows.at(i).rect.contains(event->position())) {
                mtpHover = i;
                break;
            }
        }
    }
    const int virtHover = virtualAt(event->position());
    if (id != m_hoverId || mtpHover != m_hoverMtp || virtHover != m_hoverVirtual) {
        m_hoverId = id;
        m_hoverMtp = mtpHover;
        m_hoverVirtual = virtHover;
        setCursor((pg || mtpHover >= 0 || virtHover >= 0) ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void StorageTree::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        if (PartGeom *pg = partAt(event->position())) {
            if (pg->busy)
                return;
            if (pg->mounted && !pg->mounts.isEmpty())
                Q_EMIT openMount(pg->mounts.first());
            else
                Q_EMIT unmountedClicked(pg->dev, pg->label, pg->udi);
            return;
        }
        const int vid = virtualAt(event->position());
        if (vid >= 0 && vid < m_virtualRows.size()) {
            Q_EMIT openMount(m_virtualRows.at(vid).mountPoint);
            return;
        }
        if (m_extGroups.size() > 1) {
            const auto &rows = m_extGroups.at(1).mtp;
            for (const auto &row : rows) {
                if (row.rect.contains(event->position())) {
                    Q_EMIT openUrl(row.url, row.name);
                    return;
                }
            }
        }
    }
    QWidget::mouseReleaseEvent(event);
}

void StorageTree::contextMenuEvent(QContextMenuEvent *event)
{
    const int vid = virtualAt(event->pos());
    if (vid >= 0 && vid < m_virtualRows.size()) {
        const VirtualRowGeom &row = m_virtualRows.at(vid);
        Q_EMIT isoContextMenuRequested(event->globalPos(), row.isoPath, row.mountPoint);
        event->accept();
        return;
    }
    if (PartGeom *pg = partAt(event->pos())) {
        if (pg->busy) {
            event->ignore();
            return;
        }
        const QString label = pg->label.isEmpty() ? QString() : pg->label;
        Q_EMIT partitionContextMenuRequested(event->globalPos(), pg->dev, label, pg->udi, pg->mounted,
                                              pg->mounts.isEmpty() ? QString() : pg->mounts.first(), pg->hidden);
        event->accept();
        return;
    }
    int totalHidden = 0;
    for (const DiskInfo &d : m_snap.internal) {
        for (const PartitionInfo &p : d.parts) {
            if (m_hidden.contains(partitionKey(p)))
                ++totalHidden;
        }
    }
    for (const DiskInfo &d : m_snap.externalUsb) {
        for (const PartitionInfo &p : d.parts) {
            if (m_hidden.contains(partitionKey(p)))
                ++totalHidden;
        }
    }
    QString diskDev;
    int diskHidden = 0;
    for (const DiskGeom &dg : m_internalGeom) {
        if (dg.card.contains(event->pos())) {
            diskDev = dg.dev;
            diskHidden = dg.hiddenCount;
            break;
        }
    }
    Q_EMIT backgroundContextMenuRequested(event->globalPos(), diskDev, diskHidden, totalHidden);
    event->accept();
}

void StorageTree::leaveEvent(QEvent *event)
{
    if (m_hoverId != -1 || m_hoverMtp != -1 || m_hoverVirtual != -1) {
        m_hoverId = -1;
        m_hoverMtp = -1;
        m_hoverVirtual = -1;
        unsetCursor();
        update();
    }
    QWidget::leaveEvent(event);
}
