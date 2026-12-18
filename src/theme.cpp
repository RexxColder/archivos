#include "theme.h"

#include <QApplication>
#include <QFontMetricsF>
#include <QSettings>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QSvgRenderer>

#include <KConfigGroup>
#include <KSharedConfig>

namespace theme {

namespace {

QColor rgba(int r, int g, int b, int a)
{
    return QColor(r, g, b, a);
}

// Estilo Normal del fork WinRust: bg #161618, line #2e2e32, accent #0a84ff.
const Palette kDark = {
    QColor("#161618"), QColor("#111113"), QColor("#1b1b1e"), QColor("#242428"),
    QColor("#0e0e10"), QColor("#242428"), QColor("#2c2c31"),
    QColor("#2e2e32"), QColor("#404046"), QColor("#f5f5f7"), QColor("#c7c7cc"),
    QColor("#8e8e93"), QColor("#5d5d63"),
    QColor("#0a84ff"), QColor("#123a63"),
    QColor(245, 245, 247, 36), QColor(245, 245, 247, 51), QColor(245, 245, 247, 14),
    QColor(245, 245, 247, 31),
    QColor("#ff453a"), QColor("#3a3a3f"),
    QColor("#3b9eff"), QColor("#7aa2e8"), QColor("#4cb782"), QColor("#e58a5b"),
    QColor("#a685ee"), QColor("#4fc3a1"), QColor("#d6a64b"), QColor("#9aa4b2"),
};

// Estilo "Road" claro del WinRust fork: ivory + oro.
const Palette kLight = {
    QColor("#f7f5f0"), QColor("#fffdf9"), QColor("#fffdf9"), QColor("#f0ebe1"),
    QColor("#fffdf9"), QColor("#eee9de"), QColor("#e8e1d2"),
    QColor("#e2dccf"), QColor("#cfc6b4"), QColor("#1c1a16"), QColor("#403c35"),
    QColor("#7c7568"), QColor("#a39b8c"),
    QColor("#b08634"), QColor("#e3d8c2"),
    QColor(28, 26, 22, 31), QColor(28, 26, 22, 43), QColor(28, 26, 22, 14),
    QColor(28, 26, 22, 31),
    QColor("#c43b31"), QColor("#cfc6b4"),
    QColor("#2f7fd6"), QColor("#5b82c9"), QColor("#2f9965"), QColor("#d3703f"),
    QColor("#8365d6"), QColor("#2c9f85"), QColor("#b5852a"), QColor("#74808f"),
};

// Translúcido: mismo esquema oscuro, superficies con alfa (se ve el fondo de escritorio sin blur).
const Palette kTranslucent = {
    rgba(22, 22, 24, 192), rgba(15, 15, 17, 180), rgba(28, 28, 32, 205), rgba(42, 42, 48, 220),
    rgba(10, 10, 12, 178), rgba(44, 44, 50, 204), rgba(58, 58, 66, 224),
    rgba(255, 255, 255, 44), rgba(255, 255, 255, 78), QColor("#f5f5f7"), QColor("#d4d4d9"),
    QColor("#b4b4ba"), QColor("#7c7c84"),
    QColor("#0a84ff"), rgba(18, 58, 99, 228),
    QColor(245, 245, 247, 36), QColor(245, 245, 247, 51), QColor(245, 245, 247, 14),
    rgba(255, 255, 255, 36),
    QColor("#ff453a"), rgba(70, 70, 78, 222),
    QColor("#4da3ff"), QColor("#86aeee"), QColor("#5cc796"), QColor("#eb976b"),
    QColor("#b294f2"), QColor("#5fd1b0"), QColor("#e0b45c"), QColor("#a8b3c2"),
};

// Blur: fondo translúcido + blur real del compositor (KWin) por detrás de la ventana.
const Palette kBlur = {
    rgba(20, 20, 23, 182), rgba(12, 12, 15, 196), rgba(30, 30, 35, 218), rgba(50, 50, 58, 228),
    rgba(8, 8, 10, 182), rgba(56, 56, 64, 212), rgba(72, 72, 82, 230),
    rgba(255, 255, 255, 46), rgba(255, 255, 255, 84), QColor("#f5f5f7"), QColor("#d6d6db"),
    QColor("#c0c0c6"), QColor("#8a8a92"),
    QColor("#0a84ff"), rgba(18, 58, 99, 236),
    QColor(245, 245, 247, 36), QColor(245, 245, 247, 51), QColor(245, 245, 247, 14),
    rgba(255, 255, 255, 38),
    QColor("#ff453a"), rgba(78, 78, 86, 224),
    QColor("#4da3ff"), QColor("#86aeee"), QColor("#5cc796"), QColor("#eb976b"),
    QColor("#b294f2"), QColor("#5fd1b0"), QColor("#e0b45c"), QColor("#a8b3c2"),
};

const Palette &basePaletteFor(Style s)
{
    switch (s) {
    case Style::Light:
        return kLight;
    case Style::Dark:
        return kDark;
    case Style::Translucent:
        return kTranslucent;
    case Style::Blur:
        return kBlur;
    }
    return kBlur;
}

const char *styleKey(Style s)
{
    switch (s) {
    case Style::Light:
        return "light";
    case Style::Dark:
        return "dark";
    case Style::Translucent:
        return "translucent";
    case Style::Blur:
        return "blur";
    }
    return "blur";
}

QColor mixRgb(const QColor &a, const QColor &b, qreal t)
{
    auto m = [&](int ca, int cb) { return int(qRound(ca + (cb - ca) * t)); };
    return QColor(m(a.red(), b.red()), m(a.green(), b.green()), m(a.blue(), b.blue()));
}

QColor readKdeAccent()
{
    QColor c;
    KSharedConfig::Ptr cfg = KSharedConfig::openConfig(QStringLiteral("kdeglobals"));
    c = cfg->group(QStringLiteral("General")).readEntry(QStringLiteral("AccentColor"), QColor());
    if (!c.isValid())
        c = cfg->group(QStringLiteral("Colors:Selection")).readEntry(QStringLiteral("BackgroundNormal"), QColor());
    if (!c.isValid()) {
        const QColor h = QApplication::palette().color(QPalette::Highlight);
        if (h.isValid() && h.alpha() > 0)
            c = h;
    }
    if (c.isValid())
        c.setAlpha(255);
    return c;
}

Style g_style = Style::Blur;
int g_opacities[4] = {100, 100, 78, 71};
bool g_accentSystem = true;
QColor g_customAccent;
QColor g_systemAccent;
Palette g_currentPalette;
bool g_dirty = true;

QPalette makeOpaquePalette(const Palette &p);
QPalette makeOpaquePalette(const Palette &p)
{
    QPalette qp;
    auto op = [](QColor c) {
        c.setAlpha(255);
        return c;
    };
    qp.setColor(QPalette::Window, op(p.bg));
    qp.setColor(QPalette::WindowText, p.text);
    qp.setColor(QPalette::Base, op(p.list));
    qp.setColor(QPalette::AlternateBase, op(p.card));
    qp.setColor(QPalette::Text, p.text);
    qp.setColor(QPalette::Button, op(p.card));
    qp.setColor(QPalette::ButtonText, p.text);
    qp.setColor(QPalette::Highlight, p.accent);
    qp.setColor(QPalette::HighlightedText, QColor("#ffffff"));
    qp.setColor(QPalette::ToolTipBase, op(p.card));
    qp.setColor(QPalette::ToolTipText, p.text);
    qp.setColor(QPalette::PlaceholderText, p.dim);
    qp.setColor(QPalette::Mid, op(p.line));
    qp.setColor(QPalette::Dark, op(p.lineStrong));
    return qp;
}

Palette computePalette(Style s)
{
    const Palette base = basePaletteFor(s);
    Palette p = base;

    const int pct = qBound(20, g_opacities[int(s)], 100);
    const int bgA = qRound(255.0 * pct / 100.0);

    auto setA = [](QColor &c, int a) { c.setAlpha(qBound(0, a, 255)); };
    if (pct < 100) {
        setA(p.bg, bgA);
        setA(p.list, qMin(255, bgA + 14));
        setA(p.card, qMin(255, bgA + 36));
        setA(p.cardHover, qMin(255, bgA + 50));
        setA(p.pill, qMin(255, bgA + 2));
        setA(p.hover, qMin(255, bgA + 58));
        setA(p.active, qMin(255, bgA + 76));
        if (base.line.alpha() == 255)
            setA(p.line, qMin(255, bgA + 40));
        if (base.lineStrong.alpha() == 255)
            setA(p.lineStrong, qMin(255, bgA + 90));
        if (base.switchBg.alpha() == 255)
            setA(p.switchBg, qMin(255, bgA + 70));
        if (base.faint.alpha() == 255 && s == Style::Light) {
            // en claro translúcido el texto tenue se mantiene legible
            p.faint = QColor("#8a8375");
        }
    } else {
        // opacidad 100 %: superficies sólidas aunque el estilo base sea translúcido/blur
        for (QColor *c : {&p.bg, &p.list, &p.card, &p.cardHover, &p.pill, &p.hover, &p.active, &p.switchBg})
            c->setAlpha(255);
        if (base.line.alpha() < 255) {
            // líneas blancas translúcidas sobre oscuro sólido
            setA(p.line, qMin(255, base.line.alpha() + 30));
            setA(p.lineStrong, qMin(255, base.lineStrong.alpha() + 30));
        }
    }

    // Color de acento: custom, o el de KDE por defecto, o el del estilo si no hay sistema
    QColor acc;
    if (!g_accentSystem && g_customAccent.isValid())
        acc = g_customAccent;
    else if (g_accentSystem && g_systemAccent.isValid())
        acc = g_systemAccent;
    else
        acc = base.accent;
    acc.setAlpha(255);
    p.accent = acc;
    p.fileFolder = acc;

    QColor baseBg = base.bg;
    baseBg.setAlpha(255);
    QColor tag = mixRgb(baseBg, acc, 0.30);
    tag.setAlpha(pct >= 100 ? 255 : qMin(255, bgA + 52));
    p.accentBg = tag;
    return p;
}

QSvgRenderer *rendererFor(const QString &name)
{
    static QHash<QString, QSvgRenderer *> cache;
    auto it = cache.find(name);
    if (it != cache.end())
        return it.value();
    auto *rend = new QSvgRenderer(QStringLiteral(":/icons/%1.svg").arg(name));
    cache.insert(name, rend);
    return rend;
}

} // namespace

Palette paletteForStyle(Style s)
{
    return computePalette(s);
}

const Palette &pal()
{
    if (g_dirty) {
        g_currentPalette = computePalette(g_style);
        g_dirty = false;
    }
    return g_currentPalette;
}

Style currentStyle()
{
    return g_style;
}

void setCurrentStyle(Style s)
{
    g_style = s;
    g_dirty = true;
}

bool isLight()
{
    return g_style == Style::Light;
}

bool isTranslucent()
{
    return g_style == Style::Translucent || g_style == Style::Blur;
}

QString styleName(Style s)
{
    switch (s) {
    case Style::Light:
        return QStringLiteral("Claro");
    case Style::Dark:
        return QStringLiteral("Oscuro");
    case Style::Translucent:
        return QStringLiteral("Translúcido");
    case Style::Blur:
        return QStringLiteral("Blur");
    }
    return QStringLiteral("Blur");
}

Style styleFromString(const QString &text, Style fallback)
{
    const QString t = text.trimmed().toLower();
    if (t == QLatin1String("light") || t == QLatin1String("claro"))
        return Style::Light;
    if (t == QLatin1String("dark") || t == QLatin1String("oscuro"))
        return Style::Dark;
    if (t == QLatin1String("translucent") || t == QLatin1String("translucido") || t == QStringLiteral("translúcido"))
        return Style::Translucent;
    if (t == QLatin1String("blur") || t == QLatin1String("blurred") || t == QLatin1String("borroso"))
        return Style::Blur;
    return fallback;
}

int defaultOpacityForStyle(Style s)
{
    switch (s) {
    case Style::Light:
        return 100;
    case Style::Dark:
        return 100;
    case Style::Translucent:
        return 78;
    case Style::Blur:
        return 71;
    }
    return 100;
}

int opacityForStyle(Style s)
{
    return g_opacities[int(s)];
}

void setOpacityPercentForStyle(Style s, int percent)
{
    g_opacities[int(s)] = qBound(20, percent, 100);
    if (s == g_style)
        g_dirty = true;
}

bool usesSystemAccent()
{
    return g_accentSystem;
}

QColor systemAccent()
{
    return g_systemAccent;
}

QColor customAccent()
{
    return g_customAccent;
}

QColor effectiveAccent()
{
    return pal().accent;
}

void useSystemAccent()
{
    g_accentSystem = true;
    g_systemAccent = readKdeAccent();
    g_dirty = true;
}

void setCustomAccent(const QColor &color)
{
    if (!color.isValid())
        return;
    g_customAccent = color;
    g_customAccent.setAlpha(255);
    g_accentSystem = false;
    g_dirty = true;
}

void refreshSystemAccent()
{
    g_systemAccent = readKdeAccent();
    g_dirty = true;
}

void loadSettings()
{
    QSettings qs;
    int st = qs.value(QStringLiteral("appearance/style"), int(Style::Blur)).toInt();
    if (st < int(Style::Light) || st > int(Style::Blur))
        st = int(Style::Blur);
    g_style = static_cast<Style>(st);

    const Style all[] = {Style::Light, Style::Dark, Style::Translucent, Style::Blur};
    for (Style s : all) {
        const int def = defaultOpacityForStyle(s);
        const int v = qs.value(QStringLiteral("appearance/opacity_%1").arg(QLatin1String(styleKey(s))), def).toInt();
        g_opacities[int(s)] = qBound(20, v, 100);
    }
    g_accentSystem = qs.value(QStringLiteral("appearance/accent_system"), true).toBool();
    const QString cs = qs.value(QStringLiteral("appearance/accent_color")).toString();
    g_customAccent = QColor(cs);
    if (!g_customAccent.isValid())
        g_customAccent = QColor("#0a84ff");
    g_customAccent.setAlpha(255);
    g_systemAccent = readKdeAccent();
    g_dirty = true;
}

void saveSettings()
{
    QSettings qs;
    qs.setValue(QStringLiteral("appearance/style"), int(g_style));
    const Style all[] = {Style::Light, Style::Dark, Style::Translucent, Style::Blur};
    for (Style s : all)
        qs.setValue(QStringLiteral("appearance/opacity_%1").arg(QLatin1String(styleKey(s))), g_opacities[int(s)]);
    qs.setValue(QStringLiteral("appearance/accent_system"), g_accentSystem);
    qs.setValue(QStringLiteral("appearance/accent_color"), g_customAccent.name(QColor::HexRgb));
}

QFont uiFont(int px, QFont::Weight weight)
{
    QFont f(QStringLiteral("Noto Sans"));
    f.setPixelSize(px);
    f.setWeight(weight);
    f.setKerning(true);
    return f;
}

void fillRound(QPainter &p, const QRectF &r, const QColor &c, qreal radius)
{
    if (r.width() <= 0 || r.height() <= 0)
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawRoundedRect(r, radius, radius);
    p.restore();
}

void strokeRound(QPainter &p, const QRectF &r, const QColor &fill, const QColor &border, qreal radius, qreal borderWidth)
{
    if (r.width() <= 0 || r.height() <= 0)
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(fill);
    QPen pen(border);
    pen.setWidthF(borderWidth);
    p.setPen(pen);
    const qreal inset = borderWidth / 2.0;
    p.drawRoundedRect(r.adjusted(inset, inset, -inset, -inset), radius, radius);
    p.restore();
}

void drawText(QPainter &p, const QRectF &r, int flags, const QColor &c, const QFont &f, const QString &text)
{
    p.save();
    p.setFont(f);
    p.setPen(c);
    p.drawText(r, flags, text);
    p.restore();
}

QPixmap iconPixmap(const QString &name, const QColor &color, int size)
{
    const QString key = QStringLiteral("%1|%2|%3").arg(name, QString::number(color.rgba()), QString::number(size));
    static QHash<QString, QPixmap> cache;
    auto it = cache.find(key);
    if (it != cache.end())
        return it.value();

    const int px = size * 2;
    QImage img(px, px, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    {
        QPainter ip(&img);
        ip.setRenderHint(QPainter::Antialiasing, true);
        QSvgRenderer *rend = rendererFor(name);
        if (rend && rend->isValid()) {
            rend->render(&ip, QRectF(0, 0, px, px));
        }
        ip.setCompositionMode(QPainter::CompositionMode_SourceIn);
        ip.fillRect(QRect(0, 0, px, px), color);
    }
    QPixmap pm = QPixmap::fromImage(img);
    pm.setDevicePixelRatio(2.0);
    cache.insert(key, pm);
    return pm;
}

void drawIcon(QPainter &p, const QString &name, const QRectF &rect, const QColor &color)
{
    const int px = qMax(8, qRound(qMax(rect.width(), rect.height())));
    const QPixmap pm = iconPixmap(name, color, px);
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QRectF target(rect.center().x() - (qreal(pm.width()) / pm.devicePixelRatio()) / 2.0,
                        rect.center().y() - (qreal(pm.height()) / pm.devicePixelRatio()) / 2.0,
                        rect.width(), rect.height());
    p.drawPixmap(target, pm, QRectF(0, 0, pm.width(), pm.height()));
    p.restore();
}

QString formatSize(qulonglong bytes)
{
    static const char *units[] = {"B", "KB", "MB", "GB", "TB"};
    double v = double(bytes);
    int u = 0;
    while (v >= 1024.0 && u < 4) {
        v /= 1024.0;
        ++u;
    }
    if (u == 0)
        return QStringLiteral("%1 B").arg(bytes);
    QString s = QString::number(v, 'f', 1);
    if (s.endsWith(QLatin1String(".0")))
        s.chop(2);
    s.replace(QLatin1Char('.'), QLatin1Char(','));
    return QStringLiteral("%1 %2").arg(s, QLatin1String(units[u]));
}

QString bytesToTotal(qulonglong bytes)
{
    // TB decimales (1 TB = 10^12 B), como los fabricantes de discos.
    const double tb = double(bytes) / 1.0e12;
    QString s = QString::number(tb, 'f', 2);
    s.replace(QLatin1Char('.'), QLatin1Char(','));
    return s + QStringLiteral(" TB");
}

QString elide(const QFont &f, const QString &text, qreal width)
{
    return QFontMetricsF(f).elidedText(text, Qt::ElideRight, width);
}

void applyAppPalette()
{
    if (auto *app = qobject_cast<QApplication *>(QCoreApplication::instance()))
        app->setPalette(makeOpaquePalette(pal()));
}

} // namespace theme
