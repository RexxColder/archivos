#pragma once

#include <QColor>
#include <QRectF>
#include <QWidget>

#include "theme.h"

class OptionsPanel : public QWidget
{
    Q_OBJECT
public:
    explicit OptionsPanel(QWidget *parent = nullptr);

    void openPanel();
    void closePanel();
    void setTabIndex(int tab);

signals:
    void styleSelected(int index); // 0 Claro, 1 Oscuro, 2 Translúcido, 3 Blur
    void opacityChanged(int percent);
    void accentSelected(const QColor &color);
    void systemAccentRequested();
    void viewSettingsChanged();
    void generalSettingsChanged();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    enum Tab { Appearance = 0, General = 1, Views = 2 };

    QRectF cardRect() const;
    QRectF closeRect() const;
    QRectF tabRect(int index) const;
    QRectF optionRect(int index) const;
    QRectF sliderTrackRect() const;
    QRectF sliderHitRect() const;
    QRectF accentKdeRect() const;
    QRectF accentPickRect() const;
    QRectF rowRect(int index) const;
    QRectF toggleRect(int index) const;
    QRectF toggleHitRect(int index) const;
    QRectF iconSizeRect(int index) const;

    int tabAt(const QPointF &pos) const;
    int optionAt(const QPointF &pos) const;
    int toggleAt(const QPointF &pos) const;
    int iconSizeAt(const QPointF &pos) const;
    void setOpacityFromX(qreal x);

    void paintAppearanceTab(QPainter &p, const QRectF &card, const theme::Palette &c) const;
    void paintGeneralTab(QPainter &p, const QRectF &card, const theme::Palette &c) const;
    void paintViewsTab(QPainter &p, const QRectF &card, const theme::Palette &c) const;
    void paintPreview(QPainter &p, const QRectF &r, theme::Style s) const;
    void paintToggle(QPainter &p, const QRectF &track, bool on, bool hover, const theme::Palette &c) const;

    int m_tab = Appearance;
    int m_hoverTab = -1;
    int m_hoverOption = -1;
    int m_hoverToggle = -1;
    int m_hoverIconSize = -1;
    bool m_hoverClose = false;
    bool m_hoverSlider = false;
    bool m_hoverKde = false;
    bool m_hoverPick = false;
    bool m_draggingSlider = false;
    static constexpr int kCount = 4;
};
