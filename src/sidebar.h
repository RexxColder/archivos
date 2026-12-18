#pragma once

#include <QPoint>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>
#include <QWidget>

#include "appsettings.h"
#include "devices.h"
#include "isomanager.h"

struct MountedUnit {
    QString label;
    QString dev;
    QString mountPath;
    QString fs;
    qulonglong totalBytes = 0;
    qulonglong freeBytes = 0;
    bool readOnly = false;
    QString infoText;
    QString iconName; // i-drive interno, i-usb extraíble, i-dvd ISO virtual
};

class Sidebar : public QWidget
{
    Q_OBJECT
public:
    explicit Sidebar(QWidget *parent = nullptr);

    void setActiveKey(const QString &key);
    void setSnapshot(const DeviceSnapshot &snap);
    void setMountedUnits(const QVector<MountedUnit> &units);
    // ISOs montados (sección "Medios virtuales", debajo de "Este equipo").
    void setVirtualMedia(const QVector<IsoMount> &mounts);
    void setCurrentFolderPath(const QString &path);
    void reloadPinned();
    QSize sizeHint() const override;

signals:
    void locationClicked(const QString &key);
    void mountClicked(const QString &mountPath);
    void isoContextMenuRequested(const QPoint &globalPos, const QString &isoPath, const QString &mountPoint);
    void optionsClicked();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    struct Item {
        QString key;
        QString label;
        QString icon;
        QString themeIcon; // ícono Breeze sólido; si falla se usa icon
        int group = 0;
        QRectF rect;
    };
    struct GroupHead {
        QString label;
        QRectF labelRect;
        QRectF headerRect;
        QRectF chevronRect;
        qreal lineY = 0;
    };
    struct UnitGeom {
        QRectF rect;
        QString mountPath;
    };
    struct PinnedGeom {
        QRectF rect;
        int index = -1;
    };
    struct VirtualGeom {
        QRectF rect;
        QString mountPath;
        QString isoPath;
    };

    void relayout();
    bool sectionExpanded(int group) const;
    void toggleSection(int group);
    bool teamExpanded() const;
    int itemAt(const QPointF &p) const;
    int unitAt(const QPointF &p) const;
    int pinnedAt(const QPointF &p) const;
    int virtualMediaAt(const QPointF &p) const;
    int headerAt(const QPointF &p) const;
    QString activeMountPath() const;
    void showPinnedMenu(int index, const QPoint &globalPos);
    void paintChevron(QPainter &p, int group, const QRectF &chevron, bool expanded, bool hover) const;

    friend class MediosVirtualesTest;

    QVector<Item> m_items;
    QVector<GroupHead> m_groups;
    QVector<MountedUnit> m_units;
    QVector<UnitGeom> m_unitRects;
    QVector<IsoMount> m_virtualMedia;
    QVector<VirtualGeom> m_virtualRects;
    QVector<PinnedEntry> m_pinned;
    QVector<PinnedGeom> m_pinnedGeom;
    QRectF m_pinnedEmptyRect;
    QRectF m_trashRect;
    QRectF m_optionsRect;
    QRectF m_storageRect;
    QRectF m_storageBarRect;
    QString m_activeKey = QStringLiteral("root");
    QString m_currentFolderPath;
    int m_hoverItem = -1;
    int m_hoverUnit = -1;
    int m_hoverVirtual = -1;
    int m_hoverPinned = -1;
    int m_hoverHeader = -1;
    bool m_hoverTrash = false;
    bool m_hoverOptions = false;
    int m_pressPinned = -1;
    QPointF m_pressPos;
    bool m_pinnedDragging = false;
    int m_pinnedDropGap = -1; // 0..n: posición de inserción entre filas
    qreal m_footerTop = 0;
    qreal m_contentHeight = 0;
    qreal m_scroll = 0;
    qreal m_scrollMax = 0;
    DeviceSnapshot m_snap;
};
