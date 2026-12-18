#include "folderview.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDir>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPixmap>
#include <QScrollArea>
#include <QScrollBar>

#include "appsettings.h"
#include "iconprovider.h"
#include "theme.h"

using namespace theme;

namespace {
constexpr qreal kPadL = 24;
constexpr qreal kPadR = 24;
constexpr qreal kPadTop = 18;
constexpr qreal kPadBottom = 92;
constexpr qreal kGridTop = 96;
constexpr qreal kTileGap = 4;

QString normalizeText(const QString &s)
{
    const QString d = s.normalized(QString::NormalizationForm_D);
    QString out;
    out.reserve(d.size());
    for (const QChar ch : d) {
        if (ch.category() != QChar::Mark_NonSpacing)
            out.append(ch.toLower());
    }
    return out;
}
} // namespace

FolderView::FolderView(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAcceptDrops(true);
    m_iconPx = appsettings::iconSizePx();
    m_sortKey = appsettings::sortKey();
    m_sortAsc = appsettings::sortAsc();
    // Repintar cuando lleguen previews asíncronas de KIO (carpetas / .exe).
    QPointer<FolderView> self(this);
    IconProvider::instance().setPreviewCallback([self]() {
        if (self)
            self->update();
    });
}

QSize FolderView::sizeHint() const
{
    return QSize(1140, int(m_contentHeight));
}

void FolderView::setHeader(const QString &title, const QString &sub)
{
    m_title = title;
    m_sub = sub;
    update();
}

void FolderView::setItems(const QVector<FileItemData> &items)
{
    const bool hadSelection = !m_selection.isEmpty();
    resetMarquee();
    resetRightMarquee();
    m_items = items;
    IconProvider::instance().requestPreviews(m_items);
    m_empty = false;
    m_selection.clear();
    m_anchor = -1;
    m_hover = -1;
    m_filter.clear();
    m_layoutWidth = -1;
    m_pressTile = -1;
    m_dragStarted = false;
    m_suppressClick = false;
    m_dropTile = -1;
    relayout();
    update();
    if (hadSelection)
        Q_EMIT selectionChanged();
}

void FolderView::setEmpty(const QString &icon, const QString &title, const QString &sub)
{
    const bool hadSelection = !m_selection.isEmpty();
    resetMarquee();
    resetRightMarquee();
    m_items.clear();
    m_empty = true;
    m_emptyIcon = icon;
    m_emptyTitle = title;
    m_emptySub = sub;
    m_selection.clear();
    m_anchor = -1;
    m_hover = -1;
    m_layoutWidth = -1;
    m_pressTile = -1;
    m_dragStarted = false;
    m_suppressClick = false;
    m_dropTile = -1;
    relayout();
    update();
    if (hadSelection)
        Q_EMIT selectionChanged();
}

void FolderView::setIconSizePx(int px)
{
    if (px == m_iconPx)
        return;
    resetMarquee();
    resetRightMarquee();
    m_iconPx = px;
    m_layoutWidth = -1;
    relayout();
    update();
}

void FolderView::setFilter(const QString &text)
{
    if (m_filter == text)
        return;
    const bool hadSelection = !m_selection.isEmpty();
    resetMarquee();
    resetRightMarquee();
    m_filter = text;
    m_selection.clear();
    m_anchor = -1;
    m_hover = -1;
    m_dropTile = -1;
    m_layoutWidth = -1;
    relayout();
    update();
    if (hadSelection)
        Q_EMIT selectionChanged();
}

void FolderView::setCurrentDirectory(const QString &path)
{
    QString clean;
    if (!path.isEmpty()) {
        clean = path.startsWith(QLatin1String("file://")) ? QUrl(path).toLocalFile() : path;
        clean = QDir::cleanPath(clean);
        if (clean.size() > 1 && clean.endsWith(QLatin1Char('/')))
            clean.chop(1);
    }
    if (m_currentDir == clean)
        return;
    resetMarquee();
    resetRightMarquee();
    m_currentDir = clean;
    m_dropTile = -1;
    update();
}

QString FolderView::currentDirectory() const
{
    return m_currentDir;
}

void FolderView::setSelection(const QSet<int> &next)
{
    if (next == m_selection)
        return;
    m_selection = next;
    update();
    Q_EMIT selectionChanged();
}

QVector<int> FolderView::selectedIndexes() const
{
    QVector<int> out;
    out.reserve(m_selection.size());
    for (int i = 0; i < m_tiles.size(); ++i) {
        if (m_selection.contains(i))
            out.append(i);
    }
    return out;
}

QStringList FolderView::selectedPaths() const
{
    QStringList out;
    out.reserve(m_selection.size());
    for (int i = 0; i < m_tiles.size(); ++i) {
        if (!m_selection.contains(i))
            continue;
        const int itemIndex = m_tiles[i].itemIndex;
        if (itemIndex >= 0 && itemIndex < m_items.size())
            out.append(m_items[itemIndex].path);
    }
    return out;
}

void FolderView::selectAll()
{
    QSet<int> next;
    for (int i = 0; i < m_tiles.size(); ++i)
        next.insert(i);
    if (!next.isEmpty() && (m_anchor < 0 || m_anchor >= m_tiles.size()))
        m_anchor = 0;
    setSelection(next);
}

void FolderView::clearSelection()
{
    m_anchor = -1;
    setSelection(QSet<int>());
}

int FolderView::selectPaths(const QStringList &paths)
{
    if (paths.isEmpty() || m_tiles.isEmpty())
        return 0;
    QStringList clean;
    clean.reserve(paths.size());
    for (const QString &p : paths) {
        QString c = p;
        if (c.startsWith(QLatin1String("file://")))
            c = QUrl(c).toLocalFile();
        if (!c.isEmpty())
            clean << QDir::cleanPath(c);
    }
    QSet<int> next;
    int first = -1;
    for (int ti = 0; ti < m_tiles.size(); ++ti) {
        const int ii = m_tiles.at(ti).itemIndex;
        if (ii < 0 || ii >= m_items.size())
            continue;
        const QString itemPath = QDir::cleanPath(m_items.at(ii).path);
        if (clean.contains(itemPath)) {
            next.insert(ti);
            if (first < 0)
                first = ti;
        }
    }
    if (next.isEmpty())
        return 0;
    m_anchor = first;
    setSelection(next);
    // Desplazar el scroll para que el primer seleccionado quede visible.
    if (QScrollArea *sa = qobject_cast<QScrollArea *>(parentWidget() ? parentWidget()->parentWidget() : nullptr)) {
        if (QScrollBar *vb = sa->verticalScrollBar()) {
            const QRectF tr = m_tiles.at(first).rect;
            const QPoint vpTop = mapFrom(sa->viewport(), QPoint(0, 0));
            const qreal viewTop = -vpTop.y() + vb->value();
            if (tr.top() < viewTop)
                vb->setValue(qMax(0, int(tr.top()) - 12));
            else if (tr.bottom() > viewTop + sa->viewport()->height())
                vb->setValue(qMax(0, int(tr.bottom()) - sa->viewport()->height() + 12));
        }
    }
    return int(next.size());
}

// ---------------------------------------------------------------------------
// Marquee / selección por lazo
// ---------------------------------------------------------------------------

void FolderView::resetMarquee()
{
    m_marqueePending = false;
    m_marqueeActive = false;
    m_marqueeAdditive = false;
    m_marqueeOrigin = QPointF();
    m_marqueeCurrent = QPointF();
    m_marqueeRect = QRectF();
    m_marqueeBase.clear();
    m_marqueeBaseAnchor = -1;
}

QRectF FolderView::marqueeBounds() const
{
    QRectF bounds = QRectF(rect());
    // Si FolderView vive dentro del viewport de un QScrollArea, limitar el lazo
    // a la parte visible del viewport (en coordenadas del propio FolderView).
    if (QWidget *p = parentWidget()) {
        if (auto *sa = qobject_cast<QScrollArea *>(p->parentWidget())) {
            if (QWidget *vp = sa->viewport()) {
                const QRect vpRect(mapFrom(vp, QPoint(0, 0)), vp->size());
                const QRectF visible = bounds.intersected(QRectF(vpRect));
                if (visible.width() > 0.0 && visible.height() > 0.0)
                    bounds = visible;
            }
        }
    }
    return bounds;
}

QPointF FolderView::clampToMarqueeBounds(const QPointF &pos) const
{
    const QRectF b = marqueeBounds();
    return QPointF(qBound(b.left(), pos.x(), b.right()), qBound(b.top(), pos.y(), b.bottom()));
}

void FolderView::beginMarquee(const QPointF &pos, Qt::KeyboardModifiers mods)
{
    m_marqueePending = true;
    m_marqueeActive = false;
    m_marqueeAdditive = mods.testFlag(Qt::ControlModifier) || mods.testFlag(Qt::ShiftModifier);
    m_marqueeBase = m_selection;
    m_marqueeBaseAnchor = m_anchor;
    m_marqueeOrigin = clampToMarqueeBounds(pos);
    m_marqueeCurrent = m_marqueeOrigin;
    m_marqueeRect = QRectF(m_marqueeOrigin, m_marqueeOrigin);
    m_hover = -1;
    m_hoverSort = false;
    unsetCursor();
}

void FolderView::updateMarquee(const QPointF &pos)
{
    if (!m_marqueePending && !m_marqueeActive)
        return;
    m_marqueeCurrent = clampToMarqueeBounds(pos);
    m_marqueeRect = QRectF(m_marqueeOrigin, m_marqueeCurrent).normalized();
    QSet<int> next;
    if (m_marqueeAdditive)
        next = m_marqueeBase;
    // Intersección real de rectángulos (no sólo centro del tile): alcanza con
    // que el lazo toque cualquier porción del tile para seleccionarlo.
    for (int i = 0; i < m_tiles.size(); ++i) {
        if (m_tiles[i].rect.intersects(m_marqueeRect))
            next.insert(i);
    }
    setSelection(next);
    update();
}

void FolderView::cancelMarquee()
{
    if (!m_marqueePending && !m_marqueeActive)
        return;
    const bool hadChanged = m_marqueeActive;
    m_marqueePending = false;
    m_marqueeActive = false;
    m_marqueeRect = QRectF();
    m_anchor = m_marqueeBaseAnchor;
    if (hadChanged)
        setSelection(m_marqueeBase);
    m_suppressClick = true; // ignorar el release que llega después de Esc
    m_pressTile = -1;
    update();
}

void FolderView::drawMarquee(QPainter &p) const
{
    if (!m_marqueeActive)
        return;
    const QRectF r = m_marqueeRect.normalized();
    if (r.width() < 1.0 && r.height() < 1.0)
        return;
    const Palette &c = pal();
    p.save();
    // Wash translúcido derivado del color text (~12.5 %): se adapta a temas
    // claro, oscuro, translúcido y blur sin colores hardcodeados.
    QColor wash = c.text;
    wash.setAlpha(32);
    p.fillRect(r, wash);
    if (r.width() > 1.0 && r.height() > 1.0) {
        QColor edge = c.text;
        edge.setAlpha(190);
        p.setRenderHint(QPainter::Antialiasing, false);
        QPen pen(edge);
        pen.setWidthF(1.0);
        pen.setCosmetic(true);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        // Borde de 1 px nítido, alineado a píxeles y dentro del rectángulo.
        p.drawRect(QRectF(r.left() + 0.5, r.top() + 0.5, r.width() - 1.0, r.height() - 1.0));
    }
    p.restore();
}

void FolderView::resetRightMarquee()
{
    m_rightPressActive = false;
    m_rightMarqueePending = false;
    m_rightMarqueeActive = false;
    m_rightMarqueeAdditive = false;
    m_rightPressPos = QPointF();
    m_rightOrigin = QPointF();
    m_rightCurrent = QPointF();
    m_rightRect = QRectF();
    m_rightBase.clear();
    m_rightBaseAnchor = -1;
}

void FolderView::beginRightMarquee(const QPointF &pos, Qt::KeyboardModifiers mods)
{
    m_rightPressActive = true;
    m_rightMarqueePending = true;
    m_rightMarqueeActive = false;
    m_rightMarqueeAdditive = mods.testFlag(Qt::ControlModifier) || mods.testFlag(Qt::ShiftModifier);
    m_rightBase = m_selection;
    m_rightBaseAnchor = m_anchor;
    m_rightOrigin = clampToMarqueeBounds(pos);
    m_rightCurrent = m_rightOrigin;
    m_rightRect = QRectF(m_rightOrigin, m_rightOrigin);
    m_hover = -1;
    m_hoverSort = false;
    unsetCursor();
}

void FolderView::updateRightMarquee(const QPointF &pos)
{
    if (!m_rightMarqueePending && !m_rightMarqueeActive)
        return;
    m_rightCurrent = clampToMarqueeBounds(pos);
    m_rightRect = QRectF(m_rightOrigin, m_rightCurrent).normalized();
    QSet<int> next;
    if (m_rightMarqueeAdditive)
        next = m_rightBase;
    for (int i = 0; i < m_tiles.size(); ++i) {
        if (m_tiles[i].rect.intersects(m_rightRect))
            next.insert(i);
    }
    setSelection(next);
    update();
}

void FolderView::cancelRightMarquee()
{
    if (!m_rightPressActive && !m_rightMarqueePending && !m_rightMarqueeActive)
        return;
    const bool hadChanged = m_rightMarqueeActive;
    m_rightPressActive = false;
    m_rightMarqueePending = false;
    m_rightMarqueeActive = false;
    m_rightMarqueeAdditive = false;
    m_rightRect = QRectF();
    m_anchor = m_rightBaseAnchor;
    if (hadChanged)
        setSelection(m_rightBase);
    unsetCursor();
    update();
}

void FolderView::drawRightMarquee(QPainter &p) const
{
    if (!m_rightMarqueeActive)
        return;
    const QRectF r = m_rightRect.normalized();
    if (r.width() < 1.0 && r.height() < 1.0)
        return;
    const Palette &c = pal();
    p.save();
    QColor wash = c.text;
    wash.setAlpha(32);
    p.fillRect(r, wash);
    if (r.width() > 1.0 && r.height() > 1.0) {
        QColor edge = c.text;
        edge.setAlpha(190);
        p.setRenderHint(QPainter::Antialiasing, false);
        QPen pen(edge);
        pen.setWidthF(1.0);
        pen.setCosmetic(true);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(r.left() + 0.5, r.top() + 0.5, r.width() - 1.0, r.height() - 1.0));
    }
    p.restore();
}

void FolderView::showContextMenuAt(const QPointF &localPos, const QPoint &globalPos)
{
    const int ti = tileAt(localPos);
    if (ti >= 0) {
        if (!m_selection.contains(ti)) {
            m_anchor = ti;
            setSelection(QSet<int>{ti});
        }
        const FileItemData &it = m_items[m_tiles[ti].itemIndex];
        Q_EMIT contextMenuRequested(globalPos, true, it.path, it.isDir);
    } else {
        if (!m_selection.isEmpty()) {
            m_anchor = -1;
            setSelection(QSet<int>());
        }
        Q_EMIT contextMenuRequested(globalPos, false, QString(), false);
    }
}

void FolderView::relayout()
{
    m_layoutWidth = width();
    m_tiles.clear();
    const qreal innerW = qMax<qreal>(320.0, width() - kPadL - kPadR);

    // chips del encabezado
    const QFont chipFont = uiFont(11);
    const QFontMetricsF cfm(chipFont);
    const bool empty = m_empty || m_items.isEmpty();
    const int itemCount = m_empty ? 0 : int(m_items.size());
    const QString chip1 = QStringLiteral("%1 %2").arg(itemCount).arg(itemCount == 1 ? QStringLiteral("elemento") : QStringLiteral("elementos"));
    static const char *sortNames[] = {"Nombre", "Tamaño", "Fecha"};
    const QString chip2 = QString::fromUtf8(sortNames[qBound(0, m_sortKey, 2)]) + (m_sortAsc ? QStringLiteral(" ↑") : QStringLiteral(" ↓"));
    const qreal w1 = 12 + 4 + cfm.horizontalAdvance(chip1) + 16;
    const qreal w2 = 12 + 4 + cfm.horizontalAdvance(chip2) + 16;
    const qreal chipsY = kPadTop + 32;
    m_sortChipRect = QRectF(kPadL + innerW - w2, chipsY, w2, 24);
    m_countChipRect = QRectF(m_sortChipRect.left() - 6 - w1, chipsY, w1, 24);

    QVector<int> order;
    order.reserve(m_items.size());
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_filter.trimmed().isEmpty() || normalizeText(m_items[i].name).contains(normalizeText(m_filter.trimmed())))
            order.append(i);
    }
    const bool foldersFirst = appsettings::foldersFirst();
    const int sortKey = m_sortKey;
    const bool asc = m_sortAsc;
    std::sort(order.begin(), order.end(), [&](int ia, int ib) {
        const FileItemData &a = m_items[ia];
        const FileItemData &b = m_items[ib];
        if (foldersFirst && a.isDir != b.isDir)
            return a.isDir;
        int c = 0;
        if (sortKey == 1) {
            if (a.size != b.size)
                c = a.size < b.size ? -1 : 1;
        } else if (sortKey == 2) {
            if (a.modified != b.modified)
                c = a.modified < b.modified ? -1 : 1;
        } else {
            c = QString::localeAwareCompare(a.name.toLower(), b.name.toLower());
            if (c == 0)
                c = QString::compare(a.name, b.name);
        }
        if (c == 0)
            c = QString::localeAwareCompare(a.name.toLower(), b.name.toLower());
        return asc ? c < 0 : c > 0;
    });

    const int visibleCount = order.size();
    if (m_empty || visibleCount == 0) {
        m_contentHeight = kGridTop + 240 + kPadBottom;
        setMinimumHeight(int(m_contentHeight));
        updateGeometry();
        return;
    }
    const qreal tileH = m_iconPx + 64;
    const qreal minTileW = m_iconPx + 62;
    const int cols = qMax(1, int((innerW + kTileGap) / (minTileW + kTileGap)));
    m_cols = cols;
    const qreal tileW = (innerW - kTileGap * (cols - 1)) / cols;
    int idx = 0;
    for (int itemIndex : order) {
        const int col = idx % cols;
        const int row = idx / cols;
        const QRectF r(kPadL + col * (tileW + kTileGap), kGridTop + row * (tileH + kTileGap), tileW, tileH);
        m_tiles.append({itemIndex, r});
        ++idx;
    }
    const int rows = (idx + cols - 1) / cols;
    m_contentHeight = kGridTop + rows * (tileH + kTileGap) + kPadBottom;
    setMinimumHeight(int(m_contentHeight));
    updateGeometry();
}

void FolderView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (!qFuzzyCompare(m_layoutWidth, qreal(width())))
        relayout();
}

int FolderView::tileAt(const QPointF &pos) const
{
    for (int i = 0; i < m_tiles.size(); ++i) {
        if (m_tiles[i].rect.contains(pos))
            return i;
    }
    return -1;
}

void FolderView::drawKindIcon(QPainter &p, const QRectF &rect, const FileItemData &it) const
{
    const Palette &c = pal();
    QString icon = QStringLiteral("i-file");
    QColor color = c.fileDoc;
    if (it.isDir) {
        icon = QStringLiteral("i-folder");
        color = c.fileFolder;
    } else if (it.mime.startsWith(QLatin1String("image/"))) {
        icon = QStringLiteral("i-image");
        color = c.fileImage;
    } else if (it.mime.startsWith(QLatin1String("video/"))) {
        icon = QStringLiteral("i-play");
        color = c.fileVideo;
    } else if (it.mime.startsWith(QLatin1String("audio/"))) {
        icon = QStringLiteral("i-music");
        color = c.fileMusic;
    } else if (it.name.endsWith(QLatin1String(".iso"), Qt::CaseInsensitive) || it.mime.contains(QLatin1String("x-iso"))) {
        icon = QStringLiteral("i-dvd");
        color = c.fileArchive;
    } else if (it.mime.contains(QLatin1String("zip")) || it.mime.contains(QLatin1String("compressed"))
               || it.mime.contains(QLatin1String("7z")) || it.mime.contains(QLatin1String("tar"))
               || it.mime.contains(QLatin1String("zstd")) || it.mime.contains(QLatin1String("rar"))
               || it.mime.contains(QLatin1String("x-iso"))) {
        icon = QStringLiteral("i-archive");
        color = c.fileArchive;
    } else if (it.mime.contains(QLatin1String("spreadsheet")) || it.mime.contains(QLatin1String("excel"))
               || it.name.endsWith(QLatin1String(".xlsx"), Qt::CaseInsensitive)) {
        icon = QStringLiteral("i-sheet");
        color = c.fileSheet;
    } else if (it.mime.startsWith(QLatin1String("text/x-")) || it.mime.contains(QLatin1String("json"))
               || it.mime.contains(QLatin1String("xml")) || it.mime.contains(QLatin1String("shellscript"))) {
        icon = QStringLiteral("i-code");
        color = c.fileCode;
    }
    drawIcon(p, icon, rect, color);
}

void FolderView::drawWrappedName(QPainter &p, const QRectF &rect, const QFont &f, const QColor &color, const QString &text) const
{
    const QFontMetricsF fm(f);
    const qreal maxW = rect.width() - 6;
    QStringList rawLines;
    QString cur;
    const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    auto flush = [&]() {
        if (!cur.isEmpty()) {
            rawLines.append(cur);
            cur.clear();
        }
    };
    for (const QString &word : words) {
        const QString test = cur.isEmpty() ? word : cur + QLatin1Char(' ') + word;
        if (fm.horizontalAdvance(test) <= maxW) {
            cur = test;
            continue;
        }
        flush();
        if (fm.horizontalAdvance(word) <= maxW) {
            cur = word;
            continue;
        }
        // palabra más ancha que la celda: partir por caracteres en dos líneas
        QString chunk;
        for (const QChar ch : word) {
            if (!chunk.isEmpty() && fm.horizontalAdvance(chunk + ch) > maxW) {
                rawLines.append(chunk);
                chunk = QString(ch);
            } else {
                chunk.append(ch);
            }
        }
        cur = chunk;
    }
    flush();
    if (rawLines.isEmpty())
        rawLines.append(text);

    QStringList lines = rawLines.mid(0, 2);
    if (rawLines.size() > 2)
        lines[1] = fm.elidedText(lines[1] + QStringLiteral("\u2026"), Qt::ElideRight, maxW);
    for (int i = 0; i < lines.size(); ++i) {
        QString line = lines[i];
        if (fm.horizontalAdvance(line) > maxW)
            line = fm.elidedText(line, Qt::ElideRight, maxW);
        const QRectF lr(rect.left(), rect.top() + i * 15, rect.width(), 15);
        drawText(p, lr, Qt::AlignHCenter | Qt::AlignVCenter, color, f, line);
    }
}

void FolderView::paintEvent(QPaintEvent *)
{
    relayout();
    const Palette &c = pal();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), c.bg);

    const qreal x0 = kPadL;
    const qreal innerW = width() - kPadL - kPadR;

    // header
    drawText(p, QRectF(x0, kPadTop, 260, 14), Qt::AlignLeft | Qt::AlignVCenter, c.dim, uiFont(10, QFont::DemiBold), QStringLiteral("UBICACIÓN"));
    drawText(p, QRectF(x0, kPadTop + 14, innerW - 220, 26), Qt::AlignLeft | Qt::AlignVCenter, c.text, uiFont(20, QFont::DemiBold), m_title);
    drawText(p, QRectF(x0, kPadTop + 40, innerW - 220, 16), Qt::AlignLeft | Qt::AlignVCenter, c.dim, uiFont(12), m_sub);

    // head chips
    const QFont chipFont = uiFont(11);
    const int visibleCount = m_tiles.size();
    const QString chip1 = QStringLiteral("%1 %2").arg(visibleCount).arg(visibleCount == 1 ? QStringLiteral("elemento") : QStringLiteral("elementos"));
    static const char *sortNames[] = {"Nombre", "Tamaño", "Fecha"};
    const QString chip2 = QString::fromUtf8(sortNames[qBound(0, m_sortKey, 2)]) + (m_sortAsc ? QStringLiteral(" ↑") : QStringLiteral(" ↓"));
    const QRectF r1 = m_countChipRect;
    const QRectF r2 = m_sortChipRect;
    strokeRound(p, r1, Qt::transparent, c.line, 6);
    drawIcon(p, QStringLiteral("i-layers"), QRectF(r1.left() + 8, r1.center().y() - 6, 12, 12), c.dim);
    drawText(p, QRectF(r1.left() + 24, r1.top(), r1.width() - 24, r1.height()), Qt::AlignLeft | Qt::AlignVCenter, c.dim, chipFont, chip1);
    strokeRound(p, r2, m_hoverSort ? c.hover : QColor(0, 0, 0, 0), m_hoverSort ? c.lineStrong : c.line, 6);
    drawIcon(p, QStringLiteral("i-sort"), QRectF(r2.left() + 8, r2.center().y() - 6, 12, 12), m_hoverSort ? c.text : c.dim);
    drawText(p, QRectF(r2.left() + 24, r2.top(), r2.width() - 24, r2.height()), Qt::AlignLeft | Qt::AlignVCenter,
             m_hoverSort ? c.text : c.dim, chipFont, chip2);

    if (m_empty || m_tiles.isEmpty()) {
        const QString iconName = m_empty ? m_emptyIcon : QStringLiteral("i-folder");
        const QString title = m_empty ? m_emptyTitle : QStringLiteral("Carpeta vacía");
        const QString sub = m_empty ? m_emptySub : QStringLiteral("No hay elementos para mostrar.");
        qreal y = kGridTop + 48;
        const QRectF ico(width() / 2.0 - 28, y, 56, 56);
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        QPen pen(c.lineStrong);
        pen.setWidthF(1.0);
        pen.setStyle(Qt::DashLine);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(ico.adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
        p.restore();
        drawIcon(p, iconName, QRectF(ico.center().x() - 12, ico.center().y() - 12, 24, 24), c.dim);
        y += 56 + 8;
        drawText(p, QRectF(x0, y, innerW, 18), Qt::AlignCenter, c.text2, uiFont(13, QFont::DemiBold), title);
        y += 20;
        drawText(p, QRectF(x0, y, innerW, 16), Qt::AlignCenter, c.dim, uiFont(12), sub);
        drawMarquee(p);
        drawRightMarquee(p);
        return;
    }

    const QFont nameFont = uiFont(12);
    const QFont metaFont = uiFont(10);
    for (int ti = 0; ti < m_tiles.size(); ++ti) {
        const auto &tile = m_tiles[ti];
        const FileItemData &it = m_items[tile.itemIndex];
        const QRectF r = tile.rect;
        const bool hovered = ti == m_hover;
        const bool selected = m_selection.contains(ti);
        const bool dropTarget = ti == m_dropTile;
        if (dropTarget)
            fillRound(p, r, c.accentBg, 8);
        else if (selected)
            fillRound(p, r, c.sel, 8);
        else if (hovered)
            fillRound(p, r, c.wash, 8);

        const QRectF iconRect(r.center().x() - m_iconPx / 2.0, r.top() + 10, m_iconPx, m_iconPx);
        IconProvider::instance().drawFileIcon(p, it, iconRect, devicePixelRatioF());

        const qreal nameTop = r.top() + 10 + m_iconPx + 6;
        const QRectF nameRect(r.left() + 4, nameTop, r.width() - 8, 30);
        drawWrappedName(p, nameRect, nameFont, dropTarget ? c.accent : c.text, it.name);

        if (!it.isDir && it.size > 0) {
            drawText(p, QRectF(r.left() + 4, nameTop + 30, r.width() - 8, 13), Qt::AlignCenter, c.dim, metaFont, formatSize(it.size));
        }
        if (dropTarget)
            strokeRound(p, r.adjusted(1, 1, -1, -1), Qt::transparent, c.accent, 8, 2.0);
    }
    // El lazo se dibuja por encima de los tiles.
    drawMarquee(p);
    drawRightMarquee(p);
}

void FolderView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        setFocus(Qt::MouseFocusReason);
        m_pressPos = event->position();
        m_pressTile = tileAt(m_pressPos);
        m_dragStarted = false;
        m_suppressClick = false;
        if (m_marqueePending || m_marqueeActive) {
            // Un nuevo press descarta cualquier lazo previo colgado.
            resetMarquee();
            update();
        }
        resetRightMarquee();
        const bool onChips = m_countChipRect.contains(m_pressPos) || m_sortChipRect.contains(m_pressPos);
        if (m_pressTile < 0 && !onChips)
            beginMarquee(m_pressPos, event->modifiers());
        event->accept();
        return;
    }
    if (event->button() == Qt::RightButton) {
        setFocus(Qt::MouseFocusReason);
        resetMarquee();
        resetRightMarquee();
        m_rightPressActive = true;
        m_rightPressPos = event->position();
        const bool onChips = m_countChipRect.contains(m_rightPressPos) || m_sortChipRect.contains(m_rightPressPos);
        if (tileAt(m_rightPressPos) < 0 && !onChips)
            beginRightMarquee(m_rightPressPos, event->modifiers());
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void FolderView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_marqueePending || m_marqueeActive) {
        if (m_marqueePending) {
            const QPointF delta = event->position() - m_pressPos;
            if (delta.manhattanLength() < QApplication::startDragDistance()) {
                QWidget::mouseMoveEvent(event);
                return;
            }
            m_marqueePending = false;
            m_marqueeActive = true;
        }
        updateMarquee(event->position());
        return;
    }
    if (m_rightPressActive && (event->buttons() & Qt::RightButton)) {
        if (m_rightMarqueePending) {
            const QPointF delta = event->position() - m_rightPressPos;
            if (delta.manhattanLength() < QApplication::startDragDistance()) {
                QWidget::mouseMoveEvent(event);
                return;
            }
            m_rightMarqueePending = false;
            m_rightMarqueeActive = true;
        }
        if (m_rightMarqueeActive) {
            updateRightMarquee(event->position());
            return;
        }
    }
    const int ti = tileAt(event->position());
    const bool sortHover = m_sortChipRect.contains(event->position());
    if (ti != m_hover || sortHover != m_hoverSort) {
        m_hover = ti;
        m_hoverSort = sortHover;
        setCursor((ti >= 0 || sortHover) ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
    if ((event->buttons() & Qt::LeftButton) && m_pressTile >= 0 && !m_dragStarted && !m_hoverSort) {
        const QPointF delta = event->position() - m_pressPos;
        if (delta.manhattanLength() >= QApplication::startDragDistance()) {
            const int dragTile = m_pressTile;
            m_dragStarted = true;
            m_suppressClick = true;
            m_pressTile = -1;
            if (dragTile < m_tiles.size() && !m_selection.contains(dragTile)) {
                m_anchor = dragTile;
                setSelection(QSet<int>{dragTile});
            }
            startDragForTile(dragTile);
            m_dragStarted = false;
            m_hover = -1;
            unsetCursor();
            return;
        }
    }
    QWidget::mouseMoveEvent(event);
}

void FolderView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const QPointF releasePos = event->position();
        if (m_marqueeActive) {
            // Último ajuste con la posición final (clampeada al área visible).
            updateMarquee(releasePos);
            m_marqueeActive = false;
            m_marqueePending = false;
            m_marqueeRect = QRectF();
            m_pressTile = -1;
            m_suppressClick = false;
            m_hover = tileAt(releasePos);
            m_hoverSort = m_sortChipRect.contains(releasePos);
            setCursor((m_hover >= 0 || m_hoverSort) ? Qt::PointingHandCursor : Qt::ArrowCursor);
            m_anchor = -1;
            for (int i = 0; i < m_tiles.size(); ++i) {
                if (m_selection.contains(i)) {
                    m_anchor = i;
                    break;
                }
            }
            update();
            QWidget::mouseReleaseEvent(event);
            return;
        }
        if (m_marqueePending) {
            // Click en fondo sin superar el umbral de arrastre: sigue el
            // manejo normal de release (limpiar selección salvo Ctrl).
            m_marqueePending = false;
            m_marqueeRect = QRectF();
            update();
        }
        if (m_suppressClick) {
            m_suppressClick = false;
            m_pressTile = -1;
            m_marqueePending = false;
            m_marqueeActive = false;
            m_marqueeRect = QRectF();
            QWidget::mouseReleaseEvent(event);
            return;
        }
        const int pressedTile = m_pressTile;
        m_pressTile = -1;
        setFocus(Qt::MouseFocusReason);
        if (m_sortChipRect.contains(releasePos)) {
            if (m_sortAsc) {
                m_sortAsc = false;
            } else {
                m_sortAsc = true;
                m_sortKey = (m_sortKey + 1) % 3;
            }
            appsettings::setSortKey(m_sortKey);
            appsettings::setSortAsc(m_sortAsc);
            m_layoutWidth = -1;
            relayout();
            update();
            return;
        }
        int ti = tileAt(releasePos);
        // Click con movimiento mínimo que suelta justo fuera del tile: mantener
        // el tile apretado en vez de limpiar la selección.
        if (ti < 0 && pressedTile >= 0 && pressedTile < m_tiles.size()
            && (releasePos - m_pressPos).manhattanLength() < QApplication::startDragDistance())
            ti = pressedTile;
        const Qt::KeyboardModifiers mods = event->modifiers();
        if (mods.testFlag(Qt::ControlModifier)) {
            if (ti >= 0) {
                QSet<int> next = m_selection;
                if (next.contains(ti))
                    next.remove(ti);
                else
                    next.insert(ti);
                m_anchor = ti;
                setSelection(next);
            }
        } else if (mods.testFlag(Qt::ShiftModifier)) {
            if (ti >= 0) {
                const int anchor = (m_anchor >= 0 && m_anchor < m_tiles.size()) ? m_anchor : ti;
                QSet<int> next;
                const int lo = qMin(anchor, ti);
                const int hi = qMax(anchor, ti);
                for (int i = lo; i <= hi; ++i)
                    next.insert(i);
                if (m_anchor < 0)
                    m_anchor = anchor;
                setSelection(next);
            } else {
                m_anchor = -1;
                setSelection(QSet<int>());
            }
        } else {
            if (ti >= 0) {
                m_anchor = ti;
                setSelection(QSet<int>{ti});
            } else {
                m_anchor = -1;
                setSelection(QSet<int>());
            }
        }
    } else if (event->button() == Qt::RightButton) {
        if (!m_rightPressActive) {
            QWidget::mouseReleaseEvent(event);
            return;
        }
        const QPointF rel = event->position();
        const QPoint globalPos = mapToGlobal(rel.toPoint());
        if (m_rightMarqueeActive) {
            updateRightMarquee(rel);
            m_rightMarqueeActive = false;
            m_rightMarqueePending = false;
            m_rightPressActive = false;
            m_rightRect = QRectF();
            m_hover = tileAt(rel);
            m_hoverSort = m_sortChipRect.contains(rel);
            setCursor((m_hover >= 0 || m_hoverSort) ? Qt::PointingHandCursor : Qt::ArrowCursor);
            m_anchor = -1;
            for (int i = 0; i < m_tiles.size(); ++i) {
                if (m_selection.contains(i)) {
                    m_anchor = i;
                    break;
                }
            }
            update();
            m_lastMenuShownAt = QDateTime::currentMSecsSinceEpoch();
            if (!m_selection.isEmpty()) {
                QString itemPath;
                bool isDir = false;
                for (int i = 0; i < m_tiles.size(); ++i) {
                    if (!m_selection.contains(i))
                        continue;
                    const FileItemData &it = m_items[m_tiles[i].itemIndex];
                    itemPath = it.path;
                    isDir = it.isDir;
                    break;
                }
                Q_EMIT contextMenuRequested(globalPos, true, itemPath, isDir);
            } else {
                Q_EMIT contextMenuRequested(globalPos, false, QString(), false);
            }
            event->accept();
            return;
        }
        resetRightMarquee();
        m_lastMenuShownAt = QDateTime::currentMSecsSinceEpoch();
        showContextMenuAt(rel, globalPos);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void FolderView::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const int ti = tileAt(event->position());
        if (ti >= 0) {
            const FileItemData &it = m_items[m_tiles[ti].itemIndex];
            if (it.isDir)
                Q_EMIT folderActivated(it.path);
            else
                Q_EMIT fileActivated(it.path);
            return;
        }
    }
    QWidget::mouseDoubleClickEvent(event);
}

void FolderView::keyPressEvent(QKeyEvent *event)
{
    const bool ctrl = event->modifiers().testFlag(Qt::ControlModifier);
    const bool shift = event->modifiers().testFlag(Qt::ShiftModifier);
    const bool onlyCtrl = (event->modifiers() & ~Qt::ControlModifier) == Qt::NoModifier;
    if ((ctrl && onlyCtrl && event->key() == Qt::Key_A) || event->matches(QKeySequence::SelectAll)) {
        selectAll();
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && (m_marqueePending || m_marqueeActive || m_rightPressActive || m_rightMarqueePending || m_rightMarqueeActive)) {
        if (m_marqueePending || m_marqueeActive)
            cancelMarquee();
        if (m_rightPressActive || m_rightMarqueePending || m_rightMarqueeActive)
            cancelRightMarquee();
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && !m_selection.isEmpty()) {
        clearSelection();
        event->accept();
        return;
    }
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && !m_selection.isEmpty()) {
        if (m_selection.size() == 1) {
            for (int i = 0; i < m_tiles.size(); ++i) {
                if (!m_selection.contains(i))
                    continue;
                const FileItemData &it = m_items[m_tiles[i].itemIndex];
                if (it.isDir)
                    Q_EMIT folderActivated(it.path);
                else
                    Q_EMIT fileActivated(it.path);
                event->accept();
                return;
            }
        }
    }
    if (!m_tiles.isEmpty() && !ctrl &&
        (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right || event->key() == Qt::Key_Up
         || event->key() == Qt::Key_Down || event->key() == Qt::Key_Home || event->key() == Qt::Key_End)) {
        int cur = -1;
        if (m_anchor >= 0 && m_anchor < m_tiles.size())
            cur = m_anchor;
        else if (!m_selection.isEmpty())
            cur = *m_selection.begin();
        if (cur < 0)
            cur = 0;
        int target = cur;
        switch (event->key()) {
        case Qt::Key_Left:
            target = cur - 1;
            break;
        case Qt::Key_Right:
            target = cur + 1;
            break;
        case Qt::Key_Up:
            target = cur - m_cols;
            break;
        case Qt::Key_Down:
            target = cur + m_cols;
            break;
        case Qt::Key_Home:
            target = 0;
            break;
        case Qt::Key_End:
            target = int(m_tiles.size()) - 1;
            break;
        default:
            break;
        }
        if (target < 0)
            target = 0;
        if (target >= m_tiles.size())
            target = int(m_tiles.size()) - 1;
        if (shift) {
            const int anchor = (m_anchor >= 0 && m_anchor < m_tiles.size()) ? m_anchor : target;
            QSet<int> next;
            for (int i = qMin(anchor, target); i <= qMax(anchor, target); ++i)
                next.insert(i);
            if (m_anchor < 0)
                m_anchor = anchor;
            setSelection(next);
        } else {
            m_anchor = target;
            setSelection(QSet<int>{target});
        }
        if (auto *sa = qobject_cast<QScrollArea *>(parentWidget() ? parentWidget()->parentWidget() : nullptr)) {
            const QRectF r = m_tiles[target].rect;
            sa->ensureVisible(int(r.center().x()), int(r.center().y()), 40, 80);
        }
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void FolderView::contextMenuEvent(QContextMenuEvent *event)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // Si el click derecho lo maneja nuestro mousePress/Release (para permitir
    // el marquee con botón derecho), ignoramos el evento duplicado del sistema.
    if (m_rightPressActive || m_rightMarqueePending || m_rightMarqueeActive
        || (m_lastMenuShownAt > 0 && now - m_lastMenuShownAt < 700)) {
        event->accept();
        return;
    }
    m_lastMenuShownAt = now;
    showContextMenuAt(QPointF(event->pos()), event->globalPos());
    event->accept();
}

void FolderView::leaveEvent(QEvent *event)
{
    if (m_hover != -1 || m_hoverSort) {
        m_hover = -1;
        m_hoverSort = false;
        unsetCursor();
        update();
    }
    QWidget::leaveEvent(event);
}

// ---------------------------------------------------------------------------
// Drag & drop
// ---------------------------------------------------------------------------

QList<QUrl> FolderView::mimeUrls(const QMimeData *mime) const
{
    QList<QUrl> raw;
    if (!mime)
        return raw;
    if (mime->hasUrls())
        raw = mime->urls();
    if (raw.isEmpty() && mime->hasFormat(QStringLiteral("text/uri-list"))) {
        const QByteArray data = mime->data(QStringLiteral("text/uri-list"));
        const QList<QByteArray> lines = data.split('\n');
        for (const QByteArray &line : lines) {
            const QByteArray trimmed = line.trimmed();
            if (trimmed.isEmpty() || trimmed.startsWith('#'))
                continue;
            const QUrl u = QUrl::fromEncoded(trimmed);
            if (u.isValid())
                raw.append(u);
        }
    }
    QList<QUrl> out;
    for (const QUrl &u : raw) {
        if (!u.isValid() || u.isEmpty())
            continue;
        if (!out.contains(u))
            out.append(u);
    }
    return out;
}

QString FolderView::dropDestinationAt(const QPointF &pos, int *tileIndex) const
{
    if (tileIndex)
        *tileIndex = -1;
    const int ti = tileAt(pos);
    if (ti >= 0 && ti < m_tiles.size()) {
        const int itemIndex = m_tiles[ti].itemIndex;
        if (itemIndex >= 0 && itemIndex < m_items.size() && m_items[itemIndex].isDir) {
            if (tileIndex)
                *tileIndex = ti;
            return m_items[itemIndex].path;
        }
    }
    return m_currentDir;
}

bool FolderView::canDropUrls(const QList<QUrl> &urls, const QString &destPath) const
{
    if (urls.isEmpty() || destPath.isEmpty())
        return false;
    const QString dest = QDir::cleanPath(destPath);
    if (!QFileInfo(dest).isDir())
        return false;
    for (const QUrl &url : urls) {
        if (!url.isLocalFile())
            continue;
        const QString src = QDir::cleanPath(url.toLocalFile());
        if (src == dest)
            return false;
        if (QFileInfo(src).isDir() && (dest == src || dest.startsWith(src + QLatin1Char('/'))))
            return false;
    }
    return true;
}

Qt::DropAction FolderView::chooseDropAction(const QDropEvent *event) const
{
    const Qt::DropActions possible = event->possibleActions();
    const bool canCopy = possible.testFlag(Qt::CopyAction);
    const bool canMove = possible.testFlag(Qt::MoveAction);
    bool move = false;
    if (event->modifiers().testFlag(Qt::ControlModifier))
        move = false;
    else if (event->modifiers().testFlag(Qt::ShiftModifier))
        move = true;
    else if (event->dropAction() == Qt::MoveAction || event->proposedAction() == Qt::MoveAction)
        move = true;
    if (move && !canMove)
        move = false;
    if (!move && !canCopy)
        move = canMove;
    return move ? Qt::MoveAction : Qt::CopyAction;
}

void FolderView::setDropTarget(int tile, bool move)
{
    if (m_dropTile == tile && m_dropMove == move)
        return;
    m_dropTile = tile;
    m_dropMove = move;
    update();
}

void FolderView::handleDragMove(QDropEvent *event)
{
    if (!event->mimeData()) {
        setDropTarget(-1, false);
        event->ignore();
        return;
    }
    const QList<QUrl> urls = mimeUrls(event->mimeData());
    const Qt::DropActions possible = event->possibleActions();
    if (urls.isEmpty() || !(possible & (Qt::CopyAction | Qt::MoveAction))) {
        setDropTarget(-1, false);
        event->ignore();
        return;
    }
    int ti = -1;
    const QString dest = dropDestinationAt(event->position(), &ti);
    if (dest.isEmpty() || !canDropUrls(urls, dest)) {
        setDropTarget(-1, false);
        event->ignore();
        return;
    }
    const Qt::DropAction action = chooseDropAction(event);
    setDropTarget(ti, action == Qt::MoveAction);
    event->setDropAction(action);
    event->accept();
}

void FolderView::dragEnterEvent(QDragEnterEvent *event)
{
    handleDragMove(event);
}

void FolderView::dragMoveEvent(QDragMoveEvent *event)
{
    handleDragMove(event);
}

void FolderView::dragLeaveEvent(QDragLeaveEvent *event)
{
    setDropTarget(-1, false);
    QWidget::dragLeaveEvent(event);
}

void FolderView::dropEvent(QDropEvent *event)
{
    const QList<QUrl> urls = mimeUrls(event->mimeData());
    int ti = -1;
    const QString dest = dropDestinationAt(event->position(), &ti);
    const bool valid = !urls.isEmpty() && !dest.isEmpty() && canDropUrls(urls, dest);
    setDropTarget(-1, false);
    if (!valid) {
        event->ignore();
        return;
    }
    const Qt::DropAction action = chooseDropAction(event);
    event->setDropAction(action);
    event->accept();
    Q_EMIT dropRequested(urls, dest, action == Qt::MoveAction);
}

void FolderView::startDragForTile(int ti)
{
    if (ti < 0 || ti >= m_tiles.size())
        return;
    const int itemIndex = m_tiles[ti].itemIndex;
    if (itemIndex < 0 || itemIndex >= m_items.size())
        return;
    const QStringList paths = selectedPaths();
    if (paths.isEmpty())
        return;

    QList<QUrl> urls;
    urls.reserve(paths.size());
    for (const QString &p : paths) {
        if (!p.startsWith(QLatin1Char('/')) && !QUrl(p).scheme().isEmpty())
            urls.append(QUrl(p));
        else
            urls.append(QUrl::fromLocalFile(p));
    }

    auto *mime = new QMimeData;
    mime->setUrls(urls);

    QDrag drag(this);
    drag.setMimeData(mime);
    const QPixmap pm = dragPixmapFor(m_items[itemIndex], paths.size());
    if (!pm.isNull()) {
        drag.setPixmap(pm);
        drag.setHotSpot(QPoint(18, 18));
    }
    drag.exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction);
}

QPixmap FolderView::dragPixmapFor(const FileItemData &it, int count) const
{
    const Palette &c = pal();
    const QSize sz(196, 40);
    QPixmap pm(sz);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    strokeRound(p, QRectF(0.5, 0.5, sz.width() - 1, sz.height() - 1), c.card, c.line, 9);
    IconProvider::instance().drawFileIcon(p, it, QRectF(10, 10, 20, 20), devicePixelRatioF());
    const QFont f = uiFont(12, QFont::Medium);
    const QRectF textRect(38, 0, sz.width() - 48, sz.height());
    const QString text = count > 1 ? QStringLiteral("%1 elementos").arg(count) : it.name;
    drawText(p, textRect, Qt::AlignLeft | Qt::AlignVCenter, c.text, f, elide(f, text, textRect.width()));
    p.end();
    return pm;
}
