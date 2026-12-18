#include "dockbar.h"

#include <QEvent>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>

#include "theme.h"

using namespace theme;

DockBar::DockBar(QWidget *parent)
    : QWidget(parent)
    , m_placeholder(QStringLiteral("Buscar en Este Equipo"))
{
    setMouseTracking(true);
    m_search = new QLineEdit(this);
    m_search->setFrame(false);
    m_search->setClearButtonEnabled(false);
    m_search->setFont(uiFont(13));
    m_search->setPlaceholderText(m_placeholder);
    m_search->setAttribute(Qt::WA_MacShowFocusRect, false);
    m_search->installEventFilter(this);
    connect(m_search, &QLineEdit::textChanged, this, &DockBar::searchChanged);

    m_addressEdit = new QLineEdit(this);
    m_addressEdit->setFrame(false);
    m_addressEdit->setFont(uiFont(13));
    m_addressEdit->setAttribute(Qt::WA_MacShowFocusRect, false);
    m_addressEdit->installEventFilter(this);
    m_addressEdit->hide();
    connect(m_addressEdit, &QLineEdit::returnPressed, this, [this]() {
        const QString text = m_addressEdit->text().trimmed();
        if (text.isEmpty())
            return;
        m_editing = false;
        m_addressEdit->hide();
        Q_EMIT pathEntered(text);
        update();
    });
    refreshTheme();
}

void DockBar::refreshTheme()
{
    const Palette &c = pal();
    QPalette p = m_search->palette();
    p.setColor(QPalette::Text, c.text);
    p.setColor(QPalette::PlaceholderText, c.dim);
    p.setColor(QPalette::Highlight, c.accent);
    p.setColor(QPalette::HighlightedText, QColor("#ffffff"));
    m_search->setPalette(p);
    m_search->setStyleSheet(QStringLiteral("QLineEdit { background: transparent; border: 0; padding: 0; margin: 0; }"));
    if (m_addressEdit) {
        QPalette ap = m_addressEdit->palette();
        ap.setColor(QPalette::Text, c.text);
        ap.setColor(QPalette::PlaceholderText, c.dim);
        ap.setColor(QPalette::Highlight, c.accent);
        ap.setColor(QPalette::HighlightedText, QColor("#ffffff"));
        m_addressEdit->setPalette(ap);
        m_addressEdit->setStyleSheet(QStringLiteral("QLineEdit { background: transparent; border: 0; padding: 0; margin: 0; }"));
    }
    update();
}

void DockBar::setNavState(bool canBack, bool canFwd, bool canUp)
{
    if (m_canBack == canBack && m_canFwd == canFwd && m_canUp == canUp)
        return;
    m_canBack = canBack;
    m_canFwd = canFwd;
    m_canUp = canUp;
    update();
}

void DockBar::setCrumbs(bool isRoot, const QString &current)
{
    m_isRoot = isRoot;
    m_currentCrumb = current;
    if (m_editing)
        endEditing();
    update();
}

void DockBar::setCurrentPath(const QString &path)
{
    m_currentPath = path;
}

void DockBar::startEditing()
{
    if (m_editing)
        return;
    relayout();
    m_editing = true;
    m_hover = Hit::None;
    m_addressEdit->setGeometry(int(m_l.address.left() + 34), int(m_l.address.top() + 2),
                               int(m_l.address.width() - 44), int(m_l.address.height() - 4));
    m_addressEdit->setText(m_currentPath.isEmpty() ? QStringLiteral("/") : m_currentPath);
    m_addressEdit->show();
    m_addressEdit->raise();
    m_addressEdit->setFocus(Qt::OtherFocusReason);
    m_addressEdit->selectAll();
    update();
}

void DockBar::endEditing(bool returnFocus)
{
    if (!m_editing)
        return;
    m_editing = false;
    m_addressFocused = false;
    if (m_addressEdit)
        m_addressEdit->hide();
    if (returnFocus)
        setFocus(Qt::OtherFocusReason);
    update();
}

void DockBar::setViewMode(bool treeActive)
{
    if (m_treeActive == treeActive)
        return;
    m_treeActive = treeActive;
    update();
}

void DockBar::setSearchPlaceholder(const QString &text)
{
    if (m_placeholder == text)
        return;
    m_placeholder = text;
    m_search->setPlaceholderText(text);
}

void DockBar::clearSearch()
{
    if (m_search->text().isEmpty())
        return;
    QSignalBlocker blocker(m_search);
    m_search->clear();
}

void DockBar::focusSearch()
{
    if (m_search) {
        m_search->setFocus(Qt::ShortcutFocusReason);
        m_search->selectAll();
    }
}

void DockBar::relayout()
{
    const qreal w = width();
    const qreal h = height();
    const qreal yBtn = (h - 34) / 2.0;
    const qreal yPill = (h - 36) / 2.0;

    qreal x = 8;
    m_l.back = QRectF(x, yBtn, 34, 34);
    x += 34 + 2;
    m_l.fwd = QRectF(x, yBtn, 34, 34);
    x += 34 + 2;
    m_l.up = QRectF(x, yBtn, 34, 34);
    x = m_l.up.right() + 5;
    m_l.sep1X = x;
    x += 8;
    const qreal addressLeft = x;

    const qreal right = w - 8;
    m_l.seg = QRectF(right - 72, yPill, 72, 36);
    m_l.segTree = QRectF(m_l.seg.left() + 3, m_l.seg.top() + 4, 30, 28);
    m_l.segGrid = QRectF(m_l.seg.left() + 3 + 32, m_l.seg.top() + 4, 30, 28);
    const qreal sep2 = m_l.seg.left() - 7;
    m_l.sep2X = sep2;
    m_l.search = QRectF(sep2 - 8 - 194, yPill, 194, 36);
    const qreal addressRight = m_l.search.left() - 6;
    m_l.address = QRectF(addressLeft, yPill, qMax<qreal>(100, addressRight - addressLeft), 36);

    if (m_search)
        m_search->setGeometry(int(m_l.search.left() + 30), int(m_l.search.top() + 1),
                              int(m_l.search.width() - 40), int(m_l.search.height() - 2));
    if (m_addressEdit && m_editing)
        m_addressEdit->setGeometry(int(m_l.address.left() + 34), int(m_l.address.top() + 2),
                                   int(m_l.address.width() - 44), int(m_l.address.height() - 4));
}

void DockBar::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    relayout();
}

DockBar::Hit DockBar::hitAt(const QPointF &p) const
{
    if (m_l.back.contains(p))
        return m_canBack ? Hit::Back : Hit::None;
    if (m_l.fwd.contains(p))
        return m_canFwd ? Hit::Fwd : Hit::None;
    if (m_l.up.contains(p))
        return m_canUp ? Hit::Up : Hit::None;
    if (!m_isRoot && m_l.rootCrumb.contains(p))
        return Hit::Root;
    if (m_l.segTree.contains(p))
        return Hit::Tree;
    if (m_l.segGrid.contains(p))
        return Hit::Grid;
    if (m_l.address.contains(p))
        return Hit::Address;
    return Hit::None;
}

void DockBar::paintEvent(QPaintEvent *)
{
    relayout();
    const Palette &c = pal();

    // root crumb hit rect depends on text width
    const QFont rootFont = uiFont(13);
    const qreal rootCrumbW = 12 + 15 + 6 + QFontMetricsF(rootFont).horizontalAdvance(QStringLiteral("Este Equipo")) + 6;
    m_l.rootCrumb = QRectF(m_l.address.left() + 2, m_l.address.top(), rootCrumbW, m_l.address.height());

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    strokeRound(p, QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), c.card, c.line, 8);

    // separators
    p.setPen(QPen(c.line, 1));
    p.drawLine(QPointF(m_l.sep1X, 15), QPointF(m_l.sep1X, height() - 15));
    p.drawLine(QPointF(m_l.sep2X, 15), QPointF(m_l.sep2X, height() - 15));

    auto navBtn = [&](const QRectF &r, const QString &icon, bool enabled, Hit h) {
        const bool hover = enabled && m_hover == h;
        if (hover)
            fillRound(p, r, c.hover, 8);
        drawIcon(p, icon, QRectF(r.left() + 9, r.top() + 9, 16, 16), enabled ? c.text : c.faint);
    };
    navBtn(m_l.back, QStringLiteral("i-arrow-left"), m_canBack, Hit::Back);
    navBtn(m_l.fwd, QStringLiteral("i-arrow-right"), m_canFwd, Hit::Fwd);
    navBtn(m_l.up, QStringLiteral("i-arrow-up"), m_canUp, Hit::Up);

    // address pill
    strokeRound(p, m_l.address, c.pill, m_editing ? c.accent : c.line, 18);
    const QFont crumbFont = uiFont(13);
    const QFont crumbCur = uiFont(13, QFont::Medium);
    if (m_editing) {
        drawIcon(p, QStringLiteral("i-folder"), QRectF(m_l.address.left() + 12, m_l.address.top() + 10, 15, 15), c.accent);
    } else if (m_isRoot) {
        drawIcon(p, QStringLiteral("i-monitor"), QRectF(m_l.address.left() + 12, m_l.address.top() + 10, 15, 15), c.dim);
        drawText(p, m_l.address.adjusted(33, 0, -10, 0), Qt::AlignLeft | Qt::AlignVCenter, c.text, crumbCur, QStringLiteral("Este Equipo"));
    } else {
        const bool hoverRoot = m_hover == Hit::Root;
        if (hoverRoot)
            fillRound(p, m_l.rootCrumb, c.hover, 6);
        drawIcon(p, QStringLiteral("i-monitor"), QRectF(m_l.address.left() + 12, m_l.address.top() + 10, 15, 15), c.dim);
        const QRectF rootTextRect(m_l.address.left() + 33, m_l.address.top(), rootCrumbW - 39, m_l.address.height());
        drawText(p, rootTextRect, Qt::AlignLeft | Qt::AlignVCenter, hoverRoot ? c.text : c.dim, rootFont, QStringLiteral("Este Equipo"));
        const qreal chevX = m_l.rootCrumb.right() + 2;
        drawIcon(p, QStringLiteral("i-chevron-right"), QRectF(chevX, m_l.address.top() + 12, 12, 12), c.faint);
        const qreal textLeft = chevX + 12 + 6;
        const qreal avail = m_l.address.right() - 12 - textLeft;
        const QString shown = elide(crumbCur, m_currentCrumb, avail);
        drawText(p, QRectF(textLeft, m_l.address.top(), avail, m_l.address.height()),
                 Qt::AlignLeft | Qt::AlignVCenter, c.text, crumbCur, shown);
    }

    // search pill
    strokeRound(p, m_l.search, c.pill, m_searchFocused ? c.accent : c.line, 18);
    drawIcon(p, QStringLiteral("i-search"), QRectF(m_l.search.left() + 12, m_l.search.top() + 10, 15, 15), c.dim);

    // segmented tree/grid
    strokeRound(p, m_l.seg, c.pill, c.line, 18);
    auto segBtn = [&](const QRectF &r, const QString &icon, bool active, Hit h) {
        if (active)
            fillRound(p, r, c.accentBg, 14);
        else if (m_hover == h)
            fillRound(p, r, c.hover, 14);
        drawIcon(p, icon, QRectF(r.left() + 7.5, r.top() + 6.5, 15, 15), active ? c.text : c.dim);
    };
    segBtn(m_l.segTree, QStringLiteral("i-tree"), m_treeActive, Hit::Tree);
    segBtn(m_l.segGrid, QStringLiteral("i-grid"), !m_treeActive, Hit::Grid);
}

void DockBar::mouseMoveEvent(QMouseEvent *event)
{
    const Hit h = hitAt(event->position());
    if (h != m_hover) {
        m_hover = h;
        setCursor(h == Hit::None ? Qt::ArrowCursor : (h == Hit::Address ? Qt::IBeamCursor : Qt::PointingHandCursor));
        update();
    }
    QWidget::mouseMoveEvent(event);
}

void DockBar::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        switch (hitAt(event->position())) {
        case Hit::Back:
            Q_EMIT backClicked();
            return;
        case Hit::Fwd:
            Q_EMIT forwardClicked();
            return;
        case Hit::Up:
            Q_EMIT upClicked();
            return;
        case Hit::Root:
            Q_EMIT rootClicked();
            return;
        case Hit::Tree:
            Q_EMIT treeClicked();
            return;
        case Hit::Grid:
            Q_EMIT gridClicked();
            return;
        case Hit::Address:
            startEditing();
            return;
        default:
            break;
        }
    }
    QWidget::mouseReleaseEvent(event);
}

void DockBar::leaveEvent(QEvent *event)
{
    if (m_hover != Hit::None) {
        m_hover = Hit::None;
        update();
    }
    QWidget::leaveEvent(event);
}

bool DockBar::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_addressEdit) {
        if (event->type() == QEvent::FocusIn) {
            m_addressFocused = true;
            update();
        } else if (event->type() == QEvent::FocusOut) {
            m_addressFocused = false;
            if (m_editing) {
                QTimer::singleShot(0, this, [this]() {
                    if (m_editing && !m_addressEdit->hasFocus())
                        endEditing();
                });
            }
            update();
        } else if (event->type() == QEvent::KeyPress) {
            auto *ke = static_cast<QKeyEvent *>(event);
            if (ke->key() == Qt::Key_Escape) {
                endEditing(true);
                return true;
            }
        }
    }
    if (watched == m_search) {
        if (event->type() == QEvent::FocusIn) {
            m_searchFocused = true;
            update();
        } else if (event->type() == QEvent::FocusOut) {
            m_searchFocused = false;
            update();
        } else if (event->type() == QEvent::KeyPress) {
            auto *ke = static_cast<QKeyEvent *>(event);
            if (ke->key() == Qt::Key_Escape) {
                if (!m_search->text().isEmpty())
                    m_search->clear();
                else
                    m_search->clearFocus();
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}
