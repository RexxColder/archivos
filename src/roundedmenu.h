#pragma once

#include <QMenu>

// QMenu estilizado de Archivos: esquinas redondeadas, fondo semitransparente,
// borde sutil y blur de KWin detrás (KWindowEffects). Se usa en todos los menús
// contextuales de la app (archivos, particiones, sidebar, medios virtuales, etc.).
class RoundedMenu : public QMenu
{
    Q_OBJECT
public:
    explicit RoundedMenu(QWidget *parent = nullptr);
    explicit RoundedMenu(const QString &title, QWidget *parent = nullptr);

    void applyRoundedStyle();

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void applyBlur();
    void updateStyleForIcons();

    bool m_hasIcons = false;
    bool m_styleInitialized = false;
};
