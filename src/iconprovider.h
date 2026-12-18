#pragma once

#include <QColor>
#include <QHash>
#include <QImage>
#include <functional>
#include <QList>
#include <QPixmap>
#include <QSet>
#include <QString>
#include <QVector>

class QPainter;
class QRectF;
struct FileItemData;

// Proveedor central de íconos para Archivos.
//
// - Resuelve íconos temáticos de KDE usando Breeze (Breeze-Dark para estilos
//   oscuros/translúcidos/blur y Breeze para el estilo claro), a través de
//   QIcon::fromTheme() con KIconLoader::global() como respaldo para íconos de
//   aplicaciones que Breeze no trae (p. ej. Icon=firefox en un .desktop).
// - Si el tema no está disponible o no existe el ícono, cae a los íconos de
//   línea propios (resources/icons/i-*.svg) y a una carpeta sólida pintada
//   (rellena, con sombreado) para que nunca quede un hueco.
// - Para archivos de imagen genera miniaturas reales (cover, bordes redondeados)
//   cacheadas por ruta + mtime + tamaño + px + dpr + variante de tema.
//
// Variables de entorno (para pruebas / diagnóstico):
//   ARCHIVOS_ICON_THEME=breeze | breeze-dark  -> fuerza esa variante
//   ARCHIVOS_ICON_THEME=none                   -> desactiva íconos temáticos
//                                                 (usa sólo el fallback propio)
//
// Todas las llamadas deben hacerse desde el hilo GUI (QPixmap).
class IconProvider
{
public:
    static IconProvider &instance();

    // --- Resolución principal ---
    // px es el tamaño lógico (36/44/56...). dpr <= 0 usa el DPR de la aplicación.
    // Devuelve siempre un QPixmap no nulo con devicePixelRatio() == dpr normalizado.
    QPixmap fileIcon(const FileItemData &item, int px, qreal dpr = 0.0);
    // Ícono temático por nombre; si no existe, fallback a ícono de línea i-file.
    QPixmap iconByName(const QString &themeName, int px, qreal dpr = 0.0);
    // Miniatura real de una imagen local; QPixmap nulo si no se puede generar.
    QPixmap thumbnailFor(const QString &path, int px, qreal dpr = 0.0);

    // --- Pintado ---
    void drawFileIcon(QPainter &p, const FileItemData &item, const QRectF &rect, qreal dpr = 0.0);
    void drawThemedIcon(QPainter &p, const QString &themeName, const QRectF &rect, qreal dpr = 0.0,
                        const QString &fallbackLineIcon = QString(), const QColor &fallbackColor = QColor(),
                        int minRenderPx = 0);
    static void paintPixmap(QPainter &p, const QPixmap &pm, const QRectF &rect);

    // --- Diagnóstico / tests ---
    QString activeTheme(); // "breeze-dark", "breeze" o "none"
    bool themedIconsEnabled();
    // Nombre Breeze resuelto, o "#solid-folder" / "i-*" / "file:/ruta" si usa fallback propio.
    QString resolveIconName(const FileItemData &item);
    bool isImageItem(const FileItemData &item);
    void clearCache();

    // Miniaturas Dolphin/KIO asíncronas para carpetas (directorythumbnail) y
    // ejecutables de Windows (windowsexethumbnail: .exe con ícono embebido).
    void requestPreviews(const QVector<FileItemData> &items);
    void setPreviewCallback(std::function<void()> callback);
    bool hasPendingPreviews() const { return !m_asyncPending.isEmpty(); }

    // Detección de imágenes (para miniaturas y fallback).
    static bool isImageFile(const QString &fileName, const QString &mime = QString());
    static bool isThumbnailableImage(const QString &fileName, const QString &mime = QString());

private:
    IconProvider();

    enum class IconSource { QtTheme, KIconLoader };
    enum class ResolvedKind { None, Theme, IconFile, SolidFolder, LineFallback };
    struct Resolved {
        ResolvedKind kind = ResolvedKind::None;
        IconSource source = IconSource::QtTheme;
        QString themeName;
        QString iconFile;
        QString lineIcon;
        QColor lineColor;
    };

    void ensureTheme();
    bool probeTheme(const QString &name, IconSource *source = nullptr);
    Resolved resolve(const FileItemData &item);
    Resolved computeResolved(const FileItemData &item);
    QString folderThemeIcon(const FileItemData &item) const;
    QString desktopIconValue(const QString &path) const;

    QPixmap renderThemed(const QString &name, IconSource source, int px, qreal dpr);
    QString themedIconPath(const QString &name, int physPx);
    QPixmap renderIconFile(const QString &path, int px, qreal dpr);
    QPixmap solidFolderPixmap(int px, qreal dpr);
    QPixmap linePixmap(const QString &lineIcon, const QColor &color, int px, qreal dpr);
    QPixmap makeThumbnail(const QString &path, int px, qreal dpr);

    // Carpetas con miniaturas del contenido real (documentos, fotos, subcarpetas).
    struct PreviewChild {
        QString path;
        QString name;
        bool isDir = false;
        bool isImage = false;
    };
    struct PreviewChildrenEntry {
        qint64 dirMtime = -1;
        QVector<PreviewChild> children;
    };
    struct PreviewFolderEntry {
        QPixmap pm;
        qint64 dirMtime = -1;
        QString childSig;
        qint64 checkedAt = 0;
    };
    QPixmap folderPreviewPixmap(const FileItemData &item, int px, qreal dpr);
    const QVector<PreviewChild> &previewChildrenFor(const QString &dirPath, qint64 dirMtime);
    void paintPreviewFolder(QPainter &p, const QVector<PreviewChild> &children, int px, qreal dpr);

    static qreal normalizeDpr(qreal dpr);
    static int clampPx(int px);
    static QString dprKey(qreal dpr);
    static QString styleVariant();

    // Cachés
    QHash<QString, QPixmap> m_themeCache;   // íconos temáticos + archivos de ícono
    QHash<QString, QPixmap> m_lineCache;    // fallback de línea
    QHash<QString, QPixmap> m_folderCache;  // carpeta sólida de fallback
    QHash<QString, PreviewChildrenEntry> m_previewChildrenCache; // hijos elegidos por carpeta
    QHash<QString, PreviewFolderEntry> m_previewFolderCache;     // carpetas con preview compuesto

    struct AsyncPreviewEntry {
        QImage image;
        qint64 mtime = 0;
        qint64 size = 0;
        bool failed = false;
    };
    QPixmap asyncPreviewPixmap(const FileItemData &item, int px, qreal dpr);
    void storeAsyncPreview(const QString &path, const QImage &image, bool failed);
    void removeAsyncPending(const QString &path);
    QHash<QString, AsyncPreviewEntry> m_asyncPreviews; // path -> preview KIO
    QSet<QString> m_asyncPending;                      // path\nmtime|size en curso
    QHash<QString, QPixmap> m_asyncPixCache;           // path|mtime|size|px|dpr -> pixmap
    std::function<void()> m_previewCallback;

    // Extracción propia de íconos embebidos en ejecutables Windows (PE .exe):
    // respaldo cuando KIO/thumbnail no está disponible o no puede leer el
    // archivo (p. ej. dentro de un montaje FUSE de una ISO).
    QPixmap peIconPixmap(const FileItemData &item, int px, qreal dpr);
    QImage extractPeIcon(const QString &path);
    QHash<QString, QImage> m_peIconCache;   // path|mtime|size -> QImage (nulo = sin ícono)
    QHash<QString, QPixmap> m_pePixCache;   // path|mtime|size|px|dpr -> pixmap
    QHash<QString, QPixmap> m_thumbCache;   // miniaturas
    QList<QString> m_thumbOrder;
    QSet<QString> m_thumbFailed;
    QHash<QString, Resolved> m_resolveCache;
    QHash<QString, int> m_probeCache;       // 1 = QtTheme, 2 = KIconLoader, 0 = no
    QHash<QString, QString> m_pathCache;    // tema|nombre|tamaño -> ruta del SVG/PNG (vacío = no existe)

    QString m_theme = QStringLiteral("none");
    bool m_hasBreeze = false;
    bool m_hasBreezeDark = false;
    QString m_envTheme;
    bool m_envNone = false;
};
