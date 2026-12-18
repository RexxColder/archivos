#pragma once

#include <QDateTime>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVector>
#include <QWidget>

class QContextMenuEvent;
class QDragEnterEvent;
class QDragLeaveEvent;
class QDragMoveEvent;
class QDropEvent;
class QKeyEvent;
class QMimeData;
class QPixmap;

struct FileItemData {
    QString name;
    QString path;
    QString mime;
    QString iconName;
    bool isDir = false;
    qulonglong size = 0;
    QDateTime modified;
};

class FolderView : public QWidget
{
    Q_OBJECT
public:
    explicit FolderView(QWidget *parent = nullptr);

    void setHeader(const QString &title, const QString &sub);
    void setItems(const QVector<FileItemData> &items);
    void setEmpty(const QString &icon, const QString &title, const QString &sub);
    void setFilter(const QString &text);
    void setIconSizePx(int px);
    void setCurrentDirectory(const QString &path);
    QString currentDirectory() const;

    // Multi-selección (índices de tiles visibles).
    QStringList selectedPaths() const;
    QVector<int> selectedIndexes() const;
    bool hasSelection() const { return !m_selection.isEmpty(); }
    int selectionCount() const { return int(m_selection.size()); }
    void selectAll();
    void clearSelection();
    // Selecciona los ítems cuyas rutas coinciden (limpiando la ruta); devuelve cuántos encontró.
    int selectPaths(const QStringList &paths);

    QSize sizeHint() const override;

signals:
    void folderActivated(const QString &path);
    void fileActivated(const QString &path);
    void selectionChanged();
    void contextMenuRequested(const QPoint &globalPos, bool onItem, const QString &itemPath, bool itemIsDir);
    void dropRequested(const QList<QUrl> &urls, const QString &destPath, bool move);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    struct VisibleTile {
        int itemIndex = -1;
        QRectF rect;
    };
    void relayout();
    int tileAt(const QPointF &pos) const;
    void setSelection(const QSet<int> &next);
    void drawWrappedName(QPainter &p, const QRectF &rect, const QFont &f, const QColor &color, const QString &text) const;
    void drawKindIcon(QPainter &p, const QRectF &rect, const FileItemData &it) const;

    // Marquee / selección por lazo con el mouse
    void drawMarquee(QPainter &p) const;
    QRectF marqueeBounds() const;
    QPointF clampToMarqueeBounds(const QPointF &pos) const;
    void beginMarquee(const QPointF &pos, Qt::KeyboardModifiers mods);
    void updateMarquee(const QPointF &pos);
    void cancelMarquee();
    void resetMarquee();

    // Marquee con botón derecho: selecciona igual que el izquierdo y al soltar
    // dispara el menú contextual del conjunto seleccionado.
    void drawRightMarquee(QPainter &p) const;
    void beginRightMarquee(const QPointF &pos, Qt::KeyboardModifiers mods);
    void updateRightMarquee(const QPointF &pos);
    void cancelRightMarquee();
    void resetRightMarquee();
    void showContextMenuAt(const QPointF &localPos, const QPoint &globalPos);

    // Drag & drop
    void handleDragMove(QDropEvent *event);
    QString dropDestinationAt(const QPointF &pos, int *tileIndex = nullptr) const;
    QList<QUrl> mimeUrls(const QMimeData *mime) const;
    bool canDropUrls(const QList<QUrl> &urls, const QString &destPath) const;
    Qt::DropAction chooseDropAction(const QDropEvent *event) const;
    void setDropTarget(int tile, bool move);
    void startDragForTile(int ti);
    QPixmap dragPixmapFor(const FileItemData &it, int count) const;

    QString m_title;
    QString m_sub;
    QString m_filter;
    QString m_currentDir;
    bool m_empty = false;
    QString m_emptyIcon, m_emptyTitle, m_emptySub;
    QVector<FileItemData> m_items;
    QVector<VisibleTile> m_tiles;
    int m_hover = -1;
    QSet<int> m_selection;
    int m_anchor = -1;
    qreal m_layoutWidth = -1;
    qreal m_contentHeight = 600;
    int m_iconPx = 44;
    int m_cols = 1;
    int m_sortKey = 0;
    bool m_sortAsc = true;
    bool m_hoverSort = false;
    QRectF m_countChipRect;
    QRectF m_sortChipRect;

    QPointF m_pressPos;
    int m_pressTile = -1;
    bool m_dragStarted = false;
    bool m_suppressClick = false;
    int m_dropTile = -1;
    bool m_dropMove = false;

    // Marquee (selección por lazo)
    bool m_marqueePending = false;  // botón izquierdo apretado en fondo, aún sin superar el umbral
    bool m_marqueeActive = false;   // lazo visible y seleccionando en vivo
    bool m_marqueeAdditive = false; // Ctrl o Shift al iniciar: suma a m_marqueeBase
    QPointF m_marqueeOrigin;
    QPointF m_marqueeCurrent;
    QRectF m_marqueeRect;
    QSet<int> m_marqueeBase;
    int m_marqueeBaseAnchor = -1;

    bool m_rightPressActive = false;
    bool m_rightMarqueePending = false;
    bool m_rightMarqueeActive = false;
    bool m_rightMarqueeAdditive = false;
    QPointF m_rightPressPos;
    QPointF m_rightOrigin;
    QPointF m_rightCurrent;
    QRectF m_rightRect;
    QSet<int> m_rightBase;
    int m_rightBaseAnchor = -1;
    qint64 m_lastMenuShownAt = 0;
};
