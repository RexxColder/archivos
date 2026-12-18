#pragma once

#include <QRectF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include "trashmanager.h"

class QMouseEvent;
class QPainter;

// Vista de la papelera con estética propia (paleta theme::pal()).
// Muestra las entradas agrupadas por volumen (Sistema / externos) y permite
// selección múltiple, restaurar, eliminar definitivamente, vaciar y sincronizar.
// Pensada para embeberse dentro de un QScrollArea (como FolderView).
class TrashView : public QWidget
{
    Q_OBJECT
public:
    explicit TrashView(QWidget *parent = nullptr);
    explicit TrashView(TrashManager *manager, QWidget *parent = nullptr);
    ~TrashView() override;

    void setManager(TrashManager *manager);
    TrashManager *manager() const { return m_manager; }

    // Confirmaciones (por defecto true). MainWindow puede conectarlas a Opciones.
    void setConfirmDelete(bool confirm);
    bool confirmDelete() const { return m_confirmDelete; }
    void setConfirmEmpty(bool confirm);
    bool confirmEmpty() const { return m_confirmEmpty; }

    // Re-escanea todas las papeleras (manager->sync()) y refresca la vista.
    void refresh();
    int entryCount() const { return m_entries.size(); }
    QVector<TrashEntry> entries() const { return m_entries; }

    // Acciones (también disparadas por la barra de botones y testeables).
    void restoreSelectedOrAll();
    void deleteSelectedPermanently();
    void emptyTrashAll();
    void syncNow();
    void setAllSelected(bool selected);
    void setEntrySelected(int index, bool selected);

    QSize sizeHint() const override;

signals:
    void entriesChanged(int count);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    enum ButtonId { BtnRestore = 0, BtnDelete = 1, BtnEmpty = 2, BtnSync = 3, BtnSelectAll = 4 };

    struct ButtonLayout {
        int id = -1;
        QRectF rect;
        QString icon;
        QString text;
    };
    struct RowLayout {
        int entryIndex = -1;
        QRectF rect;
    };
    struct GroupLayout {
        QString title;
        QString sub;
        int count = 0;
        bool external = false;
        QRectF rect;
    };

    void onTrashChanged();
    void onOperationFinished(bool ok, const QString &message);
    void reloadFromManager();
    bool askConfirm(const QString &title, const QString &text);
    void pruneSelection();
    void relayout();
    void drawButton(QPainter &p, const ButtonLayout &b, bool enabled) const;
    bool buttonEnabled(int id) const;
    int rowAt(const QPointF &pos) const;
    int buttonAt(const QPointF &pos) const;
    QVector<TrashEntry> selectedEntries() const;
    QVector<TrashEntry> selectedOrAllEntries() const;
    void setStatus(const QString &text, bool ok);

    TrashManager *m_manager = nullptr;
    QVector<TrashEntry> m_entries;
    QStringList m_issues;
    QSet<QString> m_selected;
    bool m_confirmDelete = true;
    bool m_confirmEmpty = true;
    int m_hoverRow = -1;
    int m_hoverButton = -1;
    QString m_status;
    bool m_statusOk = true;
    QTimer m_statusTimer;
    qreal m_contentHeight = 600;
    qreal m_layoutWidth = -1;
    qreal m_listTop = 100;
    QVector<ButtonLayout> m_buttons;
    QRectF m_selectAllRect;
    QVector<RowLayout> m_rows;
    QVector<GroupLayout> m_groups;
    QRectF m_issueRect;
};
