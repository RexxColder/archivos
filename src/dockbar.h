#pragma once

#include <QLineEdit>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QWidget>

class DockBar : public QWidget
{
    Q_OBJECT
public:
    explicit DockBar(QWidget *parent = nullptr);

    void setNavState(bool canBack, bool canFwd, bool canUp);
    void setCrumbs(bool isRoot, const QString &current);
    void setCurrentPath(const QString &path);
    void startEditing();
    void setViewMode(bool treeActive);
    void setSearchPlaceholder(const QString &text);
    void clearSearch();
    void focusSearch();
    void refreshTheme();

signals:
    void backClicked();
    void forwardClicked();
    void upClicked();
    void rootClicked();
    void pathEntered(const QString &path);
    void searchChanged(const QString &text);
    void treeClicked();
    void gridClicked();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class Hit { None, Back, Fwd, Up, Root, Tree, Grid, Address };
    void relayout();
    Hit hitAt(const QPointF &p) const;
    void endEditing(bool returnFocus = false);

    struct Layout {
        QRectF back, fwd, up, address, search, seg, segTree, segGrid, rootCrumb;
        qreal sep1X = 0, sep2X = 0;
    } m_l;

    QPointer<QLineEdit> m_search;
    QPointer<QLineEdit> m_addressEdit;
    bool m_canBack = false, m_canFwd = false, m_canUp = false;
    bool m_treeActive = true;
    bool m_isRoot = true;
    bool m_searchFocused = false;
    bool m_editing = false;
    bool m_addressFocused = false;
    QString m_currentCrumb;
    QString m_currentPath;
    QString m_placeholder;
    Hit m_hover = Hit::None;
};
