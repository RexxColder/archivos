#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QStyleFactory>
#include <QTextStream>
#include <QTimer>

#include <KConfigGroup>
#include <KSharedConfig>

#include "appsettings.h"
#include "devices.h"
#include "filemanager1.h"
#include "iconprovider.h"
#include "isomanager.h"
#include "mainwindow.h"
#include "theme.h"

namespace {

// Ícono de la app: reutiliza el mismo ícono que KDE le asigna a Dolphin en el
// tema activo (org.kde.dolphin), así muta con los temas de íconos igual que
// Dolphin. Si no se encuentra, prueba system-file-manager y por último el SVG propio.
QIcon themedAppIcon()
{
    QStringList paths = QIcon::themeSearchPaths();
    const QString home = QDir::homePath();
    const QStringList extra = {
        home + QStringLiteral("/.icons"),
        home + QStringLiteral("/.local/share/icons"),
        QStringLiteral("/usr/share/icons"),
        QStringLiteral("/usr/local/share/icons"),
    };
    for (const QString &d : extra) {
        if (!paths.contains(d))
            paths << d;
    }
    QIcon::setThemeSearchPaths(paths);
    const QString kdeTheme = KSharedConfig::openConfig(QStringLiteral("kdeglobals"))
                                 ->group(QStringLiteral("Icons"))
                                 .readEntry(QStringLiteral("Theme"), QString());
    if (!kdeTheme.isEmpty() && QIcon::themeName() != kdeTheme)
        QIcon::setThemeName(kdeTheme);

    auto tryTheme = [](const QString &name) -> QIcon {
        const QIcon ic = QIcon::fromTheme(name);
        if (!ic.isNull() && !ic.pixmap(64).isNull())
            return ic;
        return QIcon();
    };
    QIcon icon = tryTheme(QStringLiteral("org.kde.dolphin"));
    if (icon.isNull())
        icon = tryTheme(QStringLiteral("system-file-manager"));
    if (icon.isNull())
        icon = QIcon(QStringLiteral(":/icons/app.svg"));
    return icon;
}

void dumpFuseIsoMounts()
{
    QFile f(QStringLiteral("/proc/self/mountinfo"));
    QTextStream out(stdout);
    int count = 0;
    if (f.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> lines = f.readAll().split('\n');
        for (const QByteArray &raw : lines) {
            if (raw.isEmpty())
                continue;
            const QStringList fields = QString::fromUtf8(raw).split(QLatin1Char(' '));
            const int sep = int(fields.indexOf(QStringLiteral("-")));
            if (sep < 0 || sep + 3 >= fields.size())
                continue;
            const QString fsType = fields.at(sep + 1);
            const QString source = fields.at(sep + 2);
            if (!fsType.contains(QLatin1String("fuseiso"), Qt::CaseInsensitive) && source != QLatin1String("fuseiso"))
                continue;
            const bool ro = fields.at(5).split(QLatin1Char(',')).contains(QStringLiteral("ro"))
                || fields.at(sep + 3).split(QLatin1Char(',')).contains(QStringLiteral("ro"));
            out << fields.at(4) << " | " << fsType << " | " << (ro ? "ro" : "rw") << "\n";
            ++count;
        }
    }
    out << "TOTAL: " << count << "\n";
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("archivos"));
    QApplication::setApplicationDisplayName(QStringLiteral("Archivos"));
    QApplication::setApplicationVersion(QStringLiteral("1.0.0"));
    QApplication::setOrganizationName(QStringLiteral("rexx"));
    QApplication::setDesktopFileName(QStringLiteral("org.rexx.archivos"));
    QApplication::setWindowIcon(themedAppIcon());
    if (auto *fusion = QStyleFactory::create(QStringLiteral("Fusion")))
        QApplication::setStyle(fusion);
    QFont af(QStringLiteral("Noto Sans"));
    af.setPixelSize(13);
    QApplication::setFont(af);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Archivos — explorador de archivos"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption optTheme(QStringLiteral("theme"), QStringLiteral("Estilo: claro, oscuro, translucido o blur (por defecto blur)"), QStringLiteral("estilo"));
    QCommandLineOption optShot(QStringLiteral("screenshot"), QStringLiteral("Guarda una captura y sale"), QStringLiteral("archivo"));
    QCommandLineOption optDump(QStringLiteral("dump-devices"), QStringLiteral("Imprime los dispositivos detectados y sale"));
    QCommandLineOption optOptions(QStringLiteral("options"), QStringLiteral("Abre el panel de Opciones al iniciar"));
    QCommandLineOption optOptionsTab(QStringLiteral("options-tab"), QStringLiteral("Pestaña de Opciones: apariencia, general o vistas"), QStringLiteral("tab"));
    QCommandLineOption optPage(QStringLiteral("page"), QStringLiteral("Página inicial: root, inicio, recientes, papelera, etc."), QStringLiteral("pagina"));
    QCommandLineOption optMountIso(QStringLiteral("mount-iso"), QStringLiteral("Monta un ISO al iniciar y navega a su contenido (pruebas; repetible)"), QStringLiteral("ruta"));
    QCommandLineOption optDumpIsos(QStringLiteral("dump-isos"), QStringLiteral("Imprime los montajes ISO activos (fuseiso) y sale"));
    QCommandLineOption optDaemon(QStringLiteral("daemon"), QStringLiteral("Inicia el servicio D-Bus org.freedesktop.FileManager1 (sin ventana hasta que se solicite)"));
    QCommandLineOption optSelect(QStringLiteral("select"), QStringLiteral("Selecciona los archivos/carpetas pasados como argumentos en su carpeta"));
    parser.addOption(optTheme);
    parser.addOption(optShot);
    parser.addOption(optDump);
    parser.addOption(optOptions);
    parser.addOption(optOptionsTab);
    parser.addOption(optPage);
    parser.addOption(optMountIso);
    parser.addOption(optDumpIsos);
    parser.addOption(optDaemon);
    parser.addOption(optSelect);
    parser.addPositionalArgument(QStringLiteral("ruta"), QStringLiteral("Carpeta o URL inicial (se pueden pasar varias)"));
    parser.process(app);

    theme::loadSettings();
    if (parser.isSet(optTheme))
        theme::setCurrentStyle(theme::styleFromString(parser.value(optTheme), theme::currentStyle()));
    theme::applyAppPalette();

    if (parser.isSet(optDump)) {
        const DeviceSnapshot snap = queryDevices();
        QTextStream out(stdout);
        out << "INTERNOS: " << snap.internal.size() << " · total " << theme::bytesToTotal(snap.internalTotalBytes) << "\n";
        for (const auto &d : snap.internal) {
            out << " " << d.dev << " | " << d.model << " | " << d.bus << " | " << theme::formatSize(d.sizeBytes) << "\n";
            for (const auto &p : d.parts) {
                out << "    " << p.dev << " | label=" << p.label << " | fs=" << p.fs << " | " << theme::formatSize(p.sizeBytes)
                    << " | mounts=" << p.mounts.join(QStringLiteral(",")) << " | udi=" << p.udi << "\n";
            }
        }
        out << "EXTERNOS USB: " << snap.externalUsb.size() << "\n";
        for (const auto &d : snap.externalUsb) {
            out << " " << d.dev << " | " << d.model << " | " << d.bus << " | " << theme::formatSize(d.sizeBytes) << "\n";
            for (const auto &p : d.parts) {
                out << "    " << p.dev << " | label=" << p.label << " | fs=" << p.fs << " | " << theme::formatSize(p.sizeBytes)
                    << " | mounts=" << p.mounts.join(QStringLiteral(",")) << "\n";
            }
        }
        out << "MTP: " << snap.externalMtp.size() << "\n";
        for (const auto &m : snap.externalMtp)
            out << " " << m.name << " | vendor=" << m.vendor << " | url=" << m.url << " | udi=" << m.udi << "\n";
        return 0;
    }

    if (parser.isSet(optDumpIsos)) {
        dumpFuseIsoMounts();
        return 0;
    }

    const bool daemonMode = parser.isSet(optDaemon);
    const bool selectMode = parser.isSet(optSelect);
    const QStringList positional = parser.positionalArguments();

    MainWindow *w = nullptr;
    auto ensureWindow = [&]() -> MainWindow * {
        if (!w)
            w = new MainWindow;
        return w;
    };

    // Servicio org.freedesktop.FileManager1 (equivalente al de Dolphin).
    FileManager1Service fmService(&app);
    fmService.setShowFoldersHandler([&](const QStringList &uris) {
        MainWindow *win = ensureWindow();
        win->openUris(uris, false);
        win->show();
        win->raise();
        win->activateWindow();
    });
    fmService.setShowItemsHandler([&](const QStringList &uris) {
        MainWindow *win = ensureWindow();
        win->openUris(uris, true);
        win->show();
        win->raise();
        win->activateWindow();
    });
    fmService.setShowItemPropertiesHandler([&](const QStringList &uris) {
        MainWindow *win = ensureWindow();
        win->show();
        win->raise();
        win->activateWindow();
        win->showPropertiesForUris(uris);
    });
    fmService.setSortOrderProvider([](const QString &) -> QPair<QString, QString> {
        static const char *roles[] = {"name", "size", "modified"};
        const int key = qBound(0, appsettings::sortKey(), 2);
        return {QString::fromLatin1(roles[key]),
                appsettings::sortAsc() ? QStringLiteral("ascending") : QStringLiteral("descending")};
    });

    if (daemonMode) {
        // Daemon D-Bus: sin ventana hasta que alguien llame ShowFolders/ShowItems.
        QApplication::setQuitOnLastWindowClosed(false);
        fmService.registerOnSessionBus();
        if (!fmService.isRegistered())
            return 0; // otro proceso ya expone org.freedesktop.FileManager1
        return app.exec();
    }

    MainWindow *win = ensureWindow();
    fmService.registerOnSessionBus(); // si ya hay dueño (p. ej. daemon), no es fatal
    if (parser.isSet(optMountIso)) {
        const QStringList isoPaths = parser.values(optMountIso);
        for (const QString &isoPath : isoPaths)
            win->openIsoPath(isoPath);
    }
    if (!positional.isEmpty())
        win->openUris(positional, selectMode);
    win->show();
    if (parser.isSet(optPage))
        win->openPage(parser.value(optPage));
    if (parser.isSet(optOptions) || parser.isSet(optOptionsTab)) {
        int tab = 0;
        const QString t = parser.value(optOptionsTab).toLower();
        if (t == QLatin1String("general"))
            tab = 1;
        else if (t == QLatin1String("vistas") || t == QLatin1String("view"))
            tab = 2;
        win->openOptions(tab);
    }

    if (parser.isSet(optShot)) {
        const QString path = parser.value(optShot);
        auto *timer = new QTimer(&app);
        auto *clock = new QElapsedTimer;
        clock->start();
        timer->setInterval(100);
        QObject::connect(timer, &QTimer::timeout, &app, [&app, win, path, timer, clock]() {
            const qint64 elapsed = clock->elapsed();
            // Esperar a que terminen las previews asíncronas de KIO (carpetas/.exe),
            // con un mínimo para el primer pintado y un tope de seguridad.
            if (elapsed < 700 || (IconProvider::instance().hasPendingPreviews() && elapsed < 6000))
                return;
            timer->stop();
            QTimer::singleShot(150, &app, [win, path, clock]() {
                win->grab().save(path);
                delete clock;
                QCoreApplication::quit();
            });
        });
        timer->start();
    }
    return app.exec();
}
