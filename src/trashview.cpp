#include "trashview.h"

#include <QAbstractButton>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPushButton>
#include <QMessageBox>

#include "theme.h"

using namespace theme;

namespace {

constexpr qreal kPadL = 24;
constexpr qreal kPadR = 24;
constexpr qreal kPadTop = 18;
constexpr qreal kPadBottom = 92;
constexpr qreal kRowH = 66;
constexpr qreal kRowGap = 6;
constexpr qreal kGroupH = 38;
constexpr qreal kIssueH = 24;

bool sameGroup(const TrashEntry &a, const TrashEntry &b)
{
    if (a.fromExternal != b.fromExternal)
        return false;
    if (!a.fromExternal)
        return true;
    return a.volumeRoot == b.volumeRoot;
}

} // namespace

TrashView::TrashView(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    m_statusTimer.setSingleShot(true);
    m_statusTimer.setInterval(5000);
    connect(&m_statusTimer, &QTimer::timeout, this, [this]() {
        m_status.clear();
        update();
    });
}

TrashView::TrashView(TrashManager *manager, QWidget *parent)
    : TrashView(parent)
{
    setManager(manager);
}

TrashView::~TrashView() = default;

void TrashView::setManager(TrashManager *manager)
{
    if (m_manager == manager) {
        reloadFromManager();
        return;
    }
    if (m_manager)
        disconnect(m_manager, nullptr, this, nullptr);
    m_manager = manager;
    if (m_manager) {
        connect(m_manager, &TrashManager::trashChanged, this, &TrashView::onTrashChanged);
        connect(m_manager, &TrashManager::operationFinished, this, &TrashView::onOperationFinished);
    }
    m_selected.clear();
    reloadFromManager();
}

void TrashView::setConfirmDelete(bool confirm)
{
    m_confirmDelete = confirm;
}

void TrashView::setConfirmEmpty(bool confirm)
{
    m_confirmEmpty = confirm;
}

void TrashView::onTrashChanged()
{
    reloadFromManager();
}

void TrashView::onOperationFinished(bool ok, const QString &message)
{
    setStatus(message, ok);
}

void TrashView::setStatus(const QString &text, bool ok)
{
    m_status = text;
    m_statusOk = ok;
    m_statusTimer.start();
    update();
}

void TrashView::reloadFromManager()
{
    if (m_manager) {
        m_entries = m_manager->entries();
        m_issues = m_manager->lastIssues();
    } else {
        m_entries.clear();
        m_issues.clear();
    }
    pruneSelection();
    m_hoverRow = -1;
    m_layoutWidth = -1;
    relayout();
    update();
    Q_EMIT entriesChanged(m_entries.size());
}

void TrashView::pruneSelection()
{
    if (m_selected.isEmpty())
        return;
    QSet<QString> valid;
    for (const TrashEntry &e : m_entries)
        valid.insert(e.id);
    for (auto it = m_selected.begin(); it != m_selected.end();) {
        if (!valid.contains(*it))
            it = m_selected.erase(it);
        else
            ++it;
    }
}

void TrashView::refresh()
{
    if (m_manager)
        m_manager->sync();
    else
        reloadFromManager();
}

QSize TrashView::sizeHint() const
{
    return QSize(1140, int(m_contentHeight));
}

void TrashView::relayout()
{
    m_layoutWidth = width();
    const qreal w = qMax<qreal>(1.0, width());
    const qreal innerW = qMax<qreal>(320.0, w - kPadL - kPadR);
    const qreal x0 = kPadL;

    m_buttons.clear();
    m_selectAllRect = QRectF();
    m_groups.clear();
    m_rows.clear();
    m_issueRect = QRectF();

    const QFont btnFont = uiFont(12, QFont::DemiBold);
    struct Def {
        int id;
        const char *icon;
        const char *text;
    };
    const Def defs[] = {
        {BtnRestore, "i-arrow-left", "Restaurar"},
        {BtnDelete, "i-x", "Eliminar definitivamente"},
        {BtnEmpty, "i-trash", "Vaciar papelera"},
        {BtnSync, "i-sort", "Sincronizar"},
    };
    qreal totalW = 0;
    for (const Def &d : defs) {
        const qreal tw = QFontMetricsF(btnFont).horizontalAdvance(QString::fromUtf8(d.text));
        const qreal bw = 12 + 14 + 6 + tw + 12;
        ButtonLayout b;
        b.id = d.id;
        b.icon = QString::fromLatin1(d.icon);
        b.text = QString::fromUtf8(d.text);
        b.rect = QRectF(0, 0, bw, 28);
        m_buttons.append(b);
        totalW += bw;
    }
    totalW += 8 * (m_buttons.size() - 1);

    const qreal titleW = QFontMetricsF(uiFont(20, QFont::DemiBold)).horizontalAdvance(QStringLiteral("Papelera"));
    bool secondRow = false;
    qreal toolbarY = kPadTop + 10;
    m_listTop = 100;
    if (innerW < titleW + 28 + totalW) {
        secondRow = true;
        toolbarY = kPadTop + 62;
        m_listTop = 142;
    }
    qreal bx = x0 + innerW - totalW;
    for (ButtonLayout &b : m_buttons) {
        b.rect.moveTo(bx, toolbarY);
        bx += b.rect.width() + 8;
    }

    if (!m_entries.isEmpty()) {
        const bool allSel = m_selected.size() == m_entries.size();
        const QString selText = allSel ? QStringLiteral("Quitar selección") : QStringLiteral("Seleccionar todo");
        const QFont selFont = uiFont(11, QFont::DemiBold);
        const qreal sw = QFontMetricsF(selFont).horizontalAdvance(selText) + 22;
        m_selectAllRect = QRectF(x0 + innerW - sw, kPadTop + 41, sw, 22);
    }

    qreal y = m_listTop;
    if (m_entries.isEmpty()) {
        qreal contentEnd = m_listTop + 248;
        if (!m_issues.isEmpty()) {
            m_issueRect = QRectF(x0, contentEnd, innerW, kIssueH);
            contentEnd += kIssueH + 6;
        }
        m_contentHeight = contentEnd + kPadBottom;
        setMinimumHeight(int(m_contentHeight));
        updateGeometry();
        return;
    }

    for (int i = 0; i < m_entries.size(); ++i) {
        const TrashEntry &e = m_entries[i];
        if (m_groups.isEmpty() || !sameGroup(m_entries[i - 1], e)) {
            GroupLayout g;
            g.external = e.fromExternal;
            g.title = e.fromExternal ? QStringLiteral("Externo · %1").arg(e.volumeLabel)
                                     : QStringLiteral("Sistema");
            g.sub = (e.fromExternal && e.volumeLabel != e.volumeRoot) ? e.volumeRoot : QString();
            g.count = 0;
            g.rect = QRectF(x0, y, innerW, kGroupH);
            m_groups.append(g);
            y += kGroupH;
        }
        m_groups.last().count++;
        RowLayout row;
        row.entryIndex = i;
        row.rect = QRectF(x0, y, innerW, kRowH);
        m_rows.append(row);
        y += kRowH + kRowGap;
    }

    if (!m_issues.isEmpty()) {
        y += 4;
        m_issueRect = QRectF(x0, y, innerW, kIssueH);
        y += kIssueH + 6;
    }
    m_contentHeight = y + kPadBottom;
    setMinimumHeight(int(m_contentHeight));
    updateGeometry();
    Q_UNUSED(secondRow);
}

void TrashView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (!qFuzzyCompare(m_layoutWidth, qreal(width())))
        relayout();
}

int TrashView::rowAt(const QPointF &pos) const
{
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows[i].rect.contains(pos))
            return i;
    }
    return -1;
}

bool TrashView::buttonEnabled(int id) const
{
    switch (id) {
    case BtnRestore:
    case BtnEmpty:
        return m_manager && !m_entries.isEmpty();
    case BtnDelete:
        return m_manager && !m_selected.isEmpty();
    case BtnSync:
        return m_manager != nullptr;
    case BtnSelectAll:
        return m_manager && !m_entries.isEmpty();
    default:
        return false;
    }
}

int TrashView::buttonAt(const QPointF &pos) const
{
    if (!m_entries.isEmpty() && m_selectAllRect.contains(pos))
        return buttonEnabled(BtnSelectAll) ? BtnSelectAll : -1;
    for (const ButtonLayout &b : m_buttons) {
        if (b.rect.contains(pos))
            return buttonEnabled(b.id) ? b.id : -1;
    }
    return -1;
}

void TrashView::drawButton(QPainter &p, const ButtonLayout &b, bool enabled) const
{
    const Palette &c = pal();
    const bool hover = enabled && (b.id == m_hoverButton);
    QColor fill = c.card;
    QColor border = c.line;
    QColor fg = c.text2;

    if (b.id == BtnRestore) {
        if (enabled) {
            fill = hover ? c.accent.lighter(112) : c.accent;
            border = fill;
            fg = QColor("#ffffff");
        } else {
            fg = c.dim;
        }
    } else if (b.id == BtnDelete || b.id == BtnEmpty) {
        if (enabled) {
            if (hover) {
                QColor soft = c.danger;
                soft.setAlpha(44);
                fill = soft;
                border = c.danger;
            }
            fg = c.danger;
        } else {
            fg = c.dim;
        }
    } else {
        if (enabled) {
            fill = hover ? c.cardHover : c.card;
            fg = hover ? c.text : c.text2;
        } else {
            fg = c.dim;
        }
    }

    strokeRound(p, b.rect, fill, border, 7);
    drawIcon(p, b.icon, QRectF(b.rect.left() + 12, b.rect.center().y() - 7, 14, 14), fg);
    const QFont f = uiFont(12, QFont::DemiBold);
    drawText(p, QRectF(b.rect.left() + 32, b.rect.top(), b.rect.width() - 44, b.rect.height()),
             Qt::AlignLeft | Qt::AlignVCenter, fg, f, b.text);
}

void TrashView::paintEvent(QPaintEvent *)
{
    if (!qFuzzyCompare(m_layoutWidth, qreal(width())))
        relayout();

    const Palette &c = pal();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), c.bg);

    const qreal x0 = kPadL;
    const qreal innerW = qMax<qreal>(320.0, width() - kPadL - kPadR);

    // Encabezado
    drawText(p, QRectF(x0, kPadTop, 260, 14), Qt::AlignLeft | Qt::AlignVCenter, c.dim,
             uiFont(10, QFont::DemiBold), QStringLiteral("UBICACIÓN"));
    drawText(p, QRectF(x0, kPadTop + 14, innerW - 280, 26), Qt::AlignLeft | Qt::AlignVCenter, c.text,
             uiFont(20, QFont::DemiBold), QStringLiteral("Papelera"));

    QString sub;
    if (!m_status.isEmpty()) {
        sub = m_status;
    } else {
        const int n = m_entries.size();
        const int sel = m_selected.size();
        if (n == 0) {
            sub = QStringLiteral("Sin elementos · Papelera del sistema y discos externos");
        } else {
            sub = QStringLiteral("%1 %2 · Sistema y discos externos")
                      .arg(n).arg(n == 1 ? QStringLiteral("elemento") : QStringLiteral("elementos"));
            if (sel > 0)
                sub += QStringLiteral(" · %1 seleccionado%2").arg(sel).arg(sel == 1 ? QString() : QStringLiteral("s"));
        }
    }
    const QColor subColor = m_status.isEmpty() ? c.dim : (m_statusOk ? c.accent : c.danger);
    const qreal subW = innerW - (m_entries.isEmpty() ? 0 : 172);
    const QFont subFont = uiFont(12);
    drawText(p, QRectF(x0, kPadTop + 40, qMax(120.0, subW), 18), Qt::AlignLeft | Qt::AlignVCenter,
             subColor, subFont, elide(subFont, sub, qMax(120.0, subW)));

    // Botones de la barra
    for (const ButtonLayout &b : m_buttons)
        drawButton(p, b, buttonEnabled(b.id));

    if (!m_entries.isEmpty() && m_selectAllRect.isValid()) {
        const bool hover = m_hoverButton == BtnSelectAll;
        const bool allSel = m_selected.size() == m_entries.size();
        const QString text = allSel ? QStringLiteral("Quitar selección") : QStringLiteral("Seleccionar todo");
        QColor fill = Qt::transparent;
        if (hover) {
            fill = c.hover;
            if (fill.alpha() == 0)
                fill = c.cardHover;
        }
        strokeRound(p, m_selectAllRect, fill, c.line, 6);
        drawText(p, m_selectAllRect.adjusted(10, 0, -10, 0), Qt::AlignCenter, hover ? c.text : c.dim,
                 uiFont(11, QFont::DemiBold), text);
    }

    if (m_entries.isEmpty()) {
        // Estado vacío
        qreal y = m_listTop + 48;
        const QRectF ico(width() / 2.0 - 28, y, 56, 56);
        p.save();
        QPen pen(c.lineStrong);
        pen.setWidthF(1.0);
        pen.setStyle(Qt::DashLine);
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(ico.adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
        p.restore();
        drawIcon(p, QStringLiteral("i-trash"), QRectF(ico.center().x() - 12, ico.center().y() - 12, 24, 24), c.dim);
        y += 56 + 10;
        drawText(p, QRectF(x0, y, innerW, 18), Qt::AlignCenter, c.text2, uiFont(13, QFont::DemiBold),
                 QStringLiteral("La papelera está vacía"));
        y += 22;
        drawText(p, QRectF(x0, y, innerW, 16), Qt::AlignCenter, c.dim, uiFont(12),
                 QStringLiteral("Los archivos que elimines van a aparecer acá."));
        y += 19;
        drawText(p, QRectF(x0, y, innerW, 16), Qt::AlignCenter, c.dim, uiFont(12),
                 QStringLiteral("Se sincronizan la papelera del sistema y las de discos externos."));
    } else {
        // Cabeceras de grupo por volumen
        const QFont groupFont = uiFont(12, QFont::DemiBold);
        const QFont subG = uiFont(11);
        const QFont countFont = uiFont(11, QFont::DemiBold);
        for (const GroupLayout &g : m_groups) {
            drawIcon(p, g.external ? QStringLiteral("i-drive") : QStringLiteral("i-monitor"),
                     QRectF(g.rect.left() + 2, g.rect.center().y() - 7.5, 15, 15), c.dim);
            const QString countText = QStringLiteral("%1 %2").arg(g.count)
                                          .arg(g.count == 1 ? QStringLiteral("elemento") : QStringLiteral("elementos"));
            const qreal countW = QFontMetricsF(countFont).horizontalAdvance(countText);
            const QRectF chip(g.rect.right() - countW - 22, g.rect.center().y() - 10, countW + 18, 20);
            strokeRound(p, chip, Qt::transparent, c.line, 6);
            drawText(p, chip.adjusted(8, 0, -8, 0), Qt::AlignCenter, c.dim, countFont, countText);

            const qreal titleX = g.rect.left() + 24;
            const QString titleElided = elide(groupFont, g.title, qMax(80.0, chip.left() - titleX - 12));
            const qreal titleW = QFontMetricsF(groupFont).horizontalAdvance(titleElided);
            drawText(p, QRectF(titleX, g.rect.top(), titleW + 4, g.rect.height()),
                     Qt::AlignLeft | Qt::AlignVCenter, c.text2, groupFont, titleElided);
            if (!g.sub.isEmpty()) {
                const qreal subX = titleX + titleW + 10;
                const qreal subAvail = chip.left() - 12 - subX;
                if (subAvail > 40) {
                    drawText(p, QRectF(subX, g.rect.top(), subAvail, g.rect.height()),
                             Qt::AlignLeft | Qt::AlignVCenter, c.dim, subG, elide(subG, g.sub, subAvail));
                }
            }
        }

        // Filas
        const QFont nameFont = uiFont(13, QFont::DemiBold);
        const QFont metaFont = uiFont(11);
        const QFont pathFont = uiFont(11);
        for (int ri = 0; ri < m_rows.size(); ++ri) {
            const RowLayout &row = m_rows[ri];
            const TrashEntry &it = m_entries[row.entryIndex];
            const bool selected = m_selected.contains(it.id);
            const bool hovered = ri == m_hoverRow;

            const QColor fill = selected ? c.sel : (hovered ? c.cardHover : c.card);
            const QColor border = selected ? c.accent : c.line;
            strokeRound(p, row.rect, fill, border, 10, selected ? 1.4 : 1.0);

            // Checkbox
            const QRectF cb(row.rect.left() + 14, row.rect.center().y() - 9, 18, 18);
            if (selected) {
                fillRound(p, cb, c.accent, 5);
                p.save();
                QPen pen(QColor("#ffffff"), 2.0);
                pen.setCapStyle(Qt::RoundCap);
                pen.setJoinStyle(Qt::RoundJoin);
                p.setPen(pen);
                p.drawLine(QPointF(cb.left() + 4.5, cb.center().y() + 0.5), QPointF(cb.left() + 7.8, cb.center().y() + 3.8));
                p.drawLine(QPointF(cb.left() + 7.8, cb.center().y() + 3.8), QPointF(cb.left() + 13.2, cb.center().y() - 3.4));
                p.restore();
            } else {
                strokeRound(p, cb, Qt::transparent, c.lineStrong, 5, 1.2);
            }

            // Icono
            const QRectF icoBox(row.rect.left() + 44, row.rect.center().y() - 18, 36, 36);
            QColor soft = it.isDir ? c.fileFolder : c.fileDoc;
            soft.setAlpha(32);
            fillRound(p, icoBox, soft, 9);
            drawIcon(p, it.isDir ? QStringLiteral("i-folder") : QStringLiteral("i-file"),
                     icoBox.adjusted(8, 8, -8, -8), it.isDir ? c.fileFolder : c.fileDoc);

            // Metadatos a la derecha: fecha y tamaño
            const qreal metaRight = row.rect.right() - 16;
            const QRectF sizeRect(metaRight - 70, row.rect.top(), 70, row.rect.height());
            const QRectF dateRect(metaRight - 70 - 10 - 112, row.rect.top(), 112, row.rect.height());
            const QString dateText = it.deletionDate.isValid()
                                         ? it.deletionDate.toString(QStringLiteral("dd/MM/yyyy HH:mm"))
                                         : QStringLiteral("—");
            const QString sizeText = it.size > 0 ? formatSize(it.size)
                                                 : (it.isDir ? QStringLiteral("—") : QStringLiteral("0 B"));
            drawText(p, sizeRect, Qt::AlignRight | Qt::AlignVCenter, c.text2, metaFont, sizeText);
            drawText(p, dateRect, Qt::AlignRight | Qt::AlignVCenter, c.dim, metaFont, dateText);

            // Nombre y ubicación original
            const qreal textLeft = row.rect.left() + 92;
            const qreal textRight = dateRect.left() - 12;
            const qreal textW = qMax<qreal>(80.0, textRight - textLeft);
            drawText(p, QRectF(textLeft, row.rect.top() + 9, textW, 20), Qt::AlignLeft | Qt::AlignVCenter,
                     c.text, nameFont, elide(nameFont, it.name, textW));
            drawText(p, QRectF(textLeft, row.rect.top() + 32, textW, 18), Qt::AlignLeft | Qt::AlignVCenter,
                     c.dim, pathFont, elide(pathFont, it.originalPath, textW));
        }
    }

    // Avisos de sincronización (huérfanos/desincronizados)
    if (!m_issues.isEmpty() && m_issueRect.isValid()) {
        const QFont f = uiFont(11);
        const QString first = m_issues.first();
        const QString text = m_issues.size() == 1
                                 ? QStringLiteral("Sincronización: %1").arg(first)
                                 : QStringLiteral("Sincronización: %1 avisos · %2").arg(m_issues.size()).arg(first);
        drawIcon(p, QStringLiteral("i-sort"),
                 QRectF(m_issueRect.left() + 2, m_issueRect.center().y() - 6, 12, 12), c.dim);
        const QRectF tr(m_issueRect.left() + 22, m_issueRect.top(), m_issueRect.width() - 22, m_issueRect.height());
        drawText(p, tr, Qt::AlignLeft | Qt::AlignVCenter, c.dim, f, elide(f, text, tr.width()));
    }
}

void TrashView::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF pos = event->position();
    const int btn = buttonAt(pos);
    const int row = rowAt(pos);
    if (btn != m_hoverButton || row != m_hoverRow) {
        m_hoverButton = btn;
        m_hoverRow = row;
        setCursor((btn >= 0 || row >= 0) ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void TrashView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const QPointF pos = event->position();
        const int btn = buttonAt(pos);
        if (btn >= 0) {
            switch (btn) {
            case BtnRestore:
                restoreSelectedOrAll();
                break;
            case BtnDelete:
                deleteSelectedPermanently();
                break;
            case BtnEmpty:
                emptyTrashAll();
                break;
            case BtnSync:
                syncNow();
                break;
            case BtnSelectAll:
                setAllSelected(m_selected.size() != m_entries.size());
                break;
            default:
                break;
            }
            return;
        }
        const int row = rowAt(pos);
        if (row >= 0 && row < m_rows.size()) {
            const TrashEntry &e = m_entries[m_rows[row].entryIndex];
            if (m_selected.contains(e.id))
                m_selected.remove(e.id);
            else
                m_selected.insert(e.id);
            update();
        }
    }
    QWidget::mouseReleaseEvent(event);
}

void TrashView::leaveEvent(QEvent *event)
{
    if (m_hoverRow != -1 || m_hoverButton != -1) {
        m_hoverRow = -1;
        m_hoverButton = -1;
        unsetCursor();
        update();
    }
    QWidget::leaveEvent(event);
}

bool TrashView::askConfirm(const QString &title, const QString &text)
{
    QMessageBox box(QMessageBox::Question, title, text, QMessageBox::Yes | QMessageBox::No, this);
    box.setDefaultButton(QMessageBox::No);
    if (QAbstractButton *yes = box.button(QMessageBox::Yes))
        yes->setText(QStringLiteral("Sí, continuar"));
    if (QAbstractButton *no = box.button(QMessageBox::No))
        no->setText(QStringLiteral("Cancelar"));
    return box.exec() == QMessageBox::Yes;
}

QVector<TrashEntry> TrashView::selectedEntries() const
{
    QVector<TrashEntry> out;
    if (m_selected.isEmpty())
        return out;
    for (const TrashEntry &e : m_entries) {
        if (m_selected.contains(e.id))
            out.append(e);
    }
    return out;
}

QVector<TrashEntry> TrashView::selectedOrAllEntries() const
{
    const QVector<TrashEntry> sel = selectedEntries();
    if (!sel.isEmpty())
        return sel;
    return m_entries;
}

void TrashView::restoreSelectedOrAll()
{
    if (!m_manager)
        return;
    const QVector<TrashEntry> targets = selectedOrAllEntries();
    if (targets.isEmpty()) {
        setStatus(QStringLiteral("No hay elementos para restaurar."), true);
        return;
    }
    QList<TrashEntry> list;
    for (const TrashEntry &e : targets)
        list.append(e);
    QString error;
    const bool ok = m_manager->restore(list, &error);
    if (ok)
        m_selected.clear();
    else
        pruneSelection();
    update();
}

void TrashView::deleteSelectedPermanently()
{
    if (!m_manager)
        return;
    const QVector<TrashEntry> targets = selectedEntries();
    if (targets.isEmpty()) {
        setStatus(QStringLiteral("Seleccioná al menos un elemento para eliminar."), false);
        return;
    }
    if (m_confirmDelete) {
        const QString text = targets.size() == 1
                                 ? QStringLiteral("¿Eliminar definitivamente «%1»?\nEsta acción no se puede deshacer.").arg(targets.first().name)
                                 : QStringLiteral("¿Eliminar definitivamente %1 elementos?\nEsta acción no se puede deshacer.").arg(targets.size());
        if (!askConfirm(QStringLiteral("Eliminar definitivamente"), text))
            return;
    }
    QList<TrashEntry> list;
    for (const TrashEntry &e : targets)
        list.append(e);
    QString error;
    const bool ok = m_manager->emptyTrash(list, &error);
    if (ok)
        m_selected.clear();
    else
        pruneSelection();
    update();
}

void TrashView::emptyTrashAll()
{
    if (!m_manager)
        return;
    if (m_entries.isEmpty()) {
        setStatus(QStringLiteral("La papelera ya está vacía."), true);
        return;
    }
    if (m_confirmEmpty) {
        const QString text = m_entries.size() == 1
                                 ? QStringLiteral("¿Vaciar la papelera?\nSe eliminará permanentemente 1 elemento.")
                                 : QStringLiteral("¿Vaciar la papelera?\nSe eliminarán permanentemente %1 elementos.").arg(m_entries.size());
        if (!askConfirm(QStringLiteral("Vaciar papelera"), text))
            return;
    }
    QString error;
    const bool ok = m_manager->emptyAll(&error);
    if (ok)
        m_selected.clear();
    else
        pruneSelection();
    update();
}

void TrashView::syncNow()
{
    if (!m_manager)
        return;
    m_manager->sync();
    const int n = m_entries.size();
    setStatus(n == 0 ? QStringLiteral("Papelera sincronizada · vacía")
                     : QStringLiteral("Papelera sincronizada · %1 %2").arg(n).arg(n == 1 ? QStringLiteral("elemento") : QStringLiteral("elementos")),
              true);
}

void TrashView::setAllSelected(bool selected)
{
    if (selected) {
        for (const TrashEntry &e : m_entries)
            m_selected.insert(e.id);
    } else {
        m_selected.clear();
    }
    update();
}

void TrashView::setEntrySelected(int index, bool selected)
{
    if (index < 0 || index >= m_entries.size())
        return;
    if (selected)
        m_selected.insert(m_entries[index].id);
    else
        m_selected.remove(m_entries[index].id);
    update();
}
