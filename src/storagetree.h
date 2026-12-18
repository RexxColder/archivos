#pragma once

#include <QHash>
#include <QRectF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "devices.h"
#include "isomanager.h"

class StorageTree : public QWidget
{
    Q_OBJECT
public:
    explicit StorageTree(QWidget *parent = nullptr);

    void setSnapshot(const DeviceSnapshot &snap);
    // ISOs montados (sección "MEDIOS VIRTUALES", debajo de unidades externas).
    void setVirtualMedia(const QVector<IsoMount> &mounts);
    // Muestra un cartel de estado (p.ej. "Montando…") en la partición con ese
    // UDI mientras la operación está en curso. text vacío limpia el estado.
    void setBusyState(const QString &udi, const QString &text);
    void setHiddenPartitions(const QSet<QString> &keys);
    void setShowHiddenPartitions(bool show);
    QSize sizeHint() const override;

signals:
    void openMount(const QString &path);
    void unmountedClicked(const QString &dev, const QString &label, const QString &udi);
    void partitionContextMenuRequested(const QPoint &globalPos, const QString &dev, const QString &label,
                                       const QString &udi, bool mounted, const QString &mountPath, bool hidden);
    void isoContextMenuRequested(const QPoint &globalPos, const QString &isoPath, const QString &mountPoint);
    void backgroundContextMenuRequested(const QPoint &globalPos, const QString &diskDev, int diskHiddenCount, int totalHiddenCount);
    void openUrl(const QString &url, const QString &title);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    struct BadgeGeom {
        QRectF rect;
        QString text;
        bool mounted = false;
        bool busy = false;
    };
    struct PartGeom {
        int id = -1;
        QRectF card;
        QRectF labelRect;
        QRectF badgeRowRect;
        QString udi, key, dev, label, fs, sizeText;
        QStringList mounts;
        QVector<BadgeGeom> badges;
        bool root = false;
        bool boot = false;
        bool hidden = false;
        bool mounted = false;
        bool busy = false;
        QString busyText;
        bool compact = false;
        bool nolabel = false;
        int diskIdx = -1;
        int partIdx = -1;
        int extDiskIdx = -1;
    };
    struct DiskGeom {
        QRectF card;
        QVector<PartGeom> parts;
        QString dev, model, bus, sizeText;
        qreal sizeBytes = 0;
        int hiddenCount = 0;
        QVector<qreal> partBytes;
    };
    struct MtpRowGeom {
        QRectF rect;
        QString name, subtitle, url;
    };
    struct ExtGroupGeom {
        int kind = 0;
        QRectF rect;
        QRectF bodyRect;
        QVector<DiskGeom> disks;
        QVector<MtpRowGeom> mtp;
    };
    struct VirtualRowGeom {
        QRectF rect;
        QString isoPath, mountPoint, name;
        qulonglong sizeBytes = 0;
        bool readOnly = true;
    };

    void rebuildLayout();
    void layoutPart(const PartitionInfo &p, qreal x, qreal y, qreal w, bool compact, PartGeom &pg, qreal &outHeight);
    PartGeom *partAt(const QPointF &pos);
    const PartGeom *partAt(const QPointF &pos) const;
    int virtualAt(const QPointF &pos) const;
    void paintPart(QPainter &p, const PartGeom &pg, bool hovered) const;
    void paintDiskCard(QPainter &p, const DiskGeom &dg, const QRectF &r, bool hovered) const;
    void paintHeader(QPainter &p) const;
    void paintExternal(QPainter &p) const;
    void paintVirtualMedia(QPainter &p) const;

    friend class MediosVirtualesTest;

    DeviceSnapshot m_snap;
    QSet<QString> m_hidden;
    bool m_showHiddenPartitions = false;
    QHash<QString, QString> m_busy; // udi -> texto de estado ("Montando…", "Desmontando…")
    QVector<IsoMount> m_virtualMedia;
    QVector<VirtualRowGeom> m_virtualRows;
    qreal m_layoutWidth = -1;
    qreal m_contentHeight = 800;
    qreal m_rootTop = 76, m_rootBottom = 110, m_disksTop = 158;
    QRectF m_rootRect;
    QVector<DiskGeom> m_internalGeom;
    QVector<ExtGroupGeom> m_extGroups;
    QRectF m_headerRect;
    qreal m_extHeadingTop = 0;
    qreal m_virtualHeadingTop = 0;
    int m_hoverId = -1;
    int m_hoverMtp = -1;
    int m_hoverVirtual = -1;
    int m_nextId = 1;
};
