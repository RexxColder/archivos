#pragma once

#include <QColor>
#include <QFont>
#include <QPainter>
#include <QRectF>
#include <QString>

namespace theme {

enum class Style { Light, Dark, Translucent, Blur };

struct Palette {
    QColor bg, list, card, cardHover, pill, hover, active;
    QColor line, lineStrong, text, text2, dim, faint;
    QColor accent, accentBg;
    QColor sel, selHover, wash, track;
    QColor danger, switchBg;
    QColor fileFolder, fileDoc, fileSheet, fileImage, fileVideo, fileMusic, fileArchive, fileCode;
};

const Palette &pal();
Palette paletteForStyle(Style s);
Style currentStyle();
void setCurrentStyle(Style s);
bool isLight();
bool isTranslucent();
QString styleName(Style s);
Style styleFromString(const QString &text, Style fallback = Style::Blur);

// Personalización
int defaultOpacityForStyle(Style s);
int opacityForStyle(Style s);
void setOpacityPercentForStyle(Style s, int percent);
bool usesSystemAccent();
QColor systemAccent();
QColor customAccent();
QColor effectiveAccent();
void useSystemAccent();
void setCustomAccent(const QColor &color);
void refreshSystemAccent();
void loadSettings();
void saveSettings();

QFont uiFont(int px, QFont::Weight weight = QFont::Normal);

void fillRound(QPainter &p, const QRectF &r, const QColor &c, qreal radius);
void strokeRound(QPainter &p, const QRectF &r, const QColor &fill, const QColor &border, qreal radius, qreal borderWidth = 1.0);
void drawText(QPainter &p, const QRectF &r, int flags, const QColor &c, const QFont &f, const QString &text);

void drawIcon(QPainter &p, const QString &name, const QRectF &rect, const QColor &color);
QPixmap iconPixmap(const QString &name, const QColor &color, int size);

QString formatSize(qulonglong bytes);
QString bytesToTotal(qulonglong bytes);
QString elide(const QFont &f, const QString &text, qreal width);
void applyAppPalette();

} // namespace theme
