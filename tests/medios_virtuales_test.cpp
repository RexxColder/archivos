#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMenu>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>

#include <cstdlib>

#include "appsettings.h"
#include "isomanager.h"
#include "miniiso.h"
#include "mainwindow.h"
#include "sidebar.h"
#include "storagetree.h"
#include "theme.h"

namespace {

// ISOs sintéticas generadas en main() (ver tests/miniiso.h)
QString kIsoIII;
QString kIsoTH;
QString kIsoIIITitle;
QString kIsoTHTitle;

int g_pass = 0;
int g_fail = 0;

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

void check(bool cond, const QString &label)
{
    if (cond) {
        ++g_pass;
        out() << "  [OK]   " << label << "\n";
    } else {
        ++g_fail;
        out() << "  [FAIL] " << label << "\n";
    }
    out().flush();
}

void section(const QString &title)
{
    out() << "\n== " << title << " ==\n";
    out().flush();
}

int fuseIsoMountCount()
{
    QFile f(QStringLiteral("/proc/self/mountinfo"));
    if (!f.open(QIODevice::ReadOnly))
        return -1;
    int count = 0;
    const QList<QByteArray> lines = f.readAll().split('\n');
    for (const QByteArray &raw : lines) {
        if (raw.contains("fuse.fuseiso") || raw.contains(" fuseiso "))
            ++count;
    }
    return count;
}

void clickWidget(QWidget *w, const QPointF &localPos)
{
    const QPointF global = w->mapToGlobal(localPos.toPoint());
    QMouseEvent press(QEvent::MouseButtonPress, localPos, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(w, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, localPos, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(w, &release);
    QApplication::processEvents();
}

QStringList menuActionTexts(QMenu *menu, bool skipSeparators = true)
{
    QStringList labels;
    const QList<QAction *> actions = menu->actions();
    for (QAction *a : actions) {
        if (skipSeparators && a->isSeparator())
            continue;
        labels.append(a->text());
    }
    return labels;
}

QAction *findMenuAction(QMenu *menu, const QString &text)
{
    const QList<QAction *> actions = menu->actions();
    for (QAction *a : actions) {
        if (!a->isSeparator() && a->text() == text)
            return a;
    }
    return nullptr;
}

// Cuando el menú contextual real (QMenu::exec) esté abierto, dispara la acción
// con el texto pedido y cierra el menú. Evita que el test quede bloqueado.
void schedulePopupAction(const QString &text)
{
    auto *timer = new QTimer;
    timer->setInterval(20);
    QObject::connect(timer, &QTimer::timeout, timer, [timer, text]() {
        QMenu *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (!menu) {
            const auto top = QApplication::topLevelWidgets();
            for (QWidget *w : top) {
                if (auto *m = qobject_cast<QMenu *>(w); m && m->isVisible()) {
                    menu = m;
                    break;
                }
            }
        }
        if (!menu)
            return;
        timer->stop();
        timer->deleteLater();
        for (QAction *a : menu->actions()) {
            if (!a->isSeparator() && a->text() == text) {
                a->trigger();
                break;
            }
        }
        menu->close();
    });
    timer->start();
    QTimer::singleShot(2500, timer, [timer]() {
        timer->stop();
        if (QWidget *p = QApplication::activePopupWidget())
            p->close();
        timer->deleteLater();
    });
}

void sendRightClick(QWidget *w, const QPointF &localPos)
{
    const QPoint local = localPos.toPoint();
    QContextMenuEvent ev(QContextMenuEvent::Mouse, local, w->mapToGlobal(local));
    QApplication::sendEvent(w, &ev);
    QApplication::processEvents();
}

struct SettingsGuard {
    bool virtualExpanded = true;
    bool teamExpanded = true;
    bool quickExpanded = true;
    bool pinnedExpanded = true;

    SettingsGuard()
    {
        virtualExpanded = appsettings::sidebarVirtualExpanded();
        teamExpanded = appsettings::sidebarTeamExpanded();
        quickExpanded = appsettings::sidebarQuickExpanded();
        pinnedExpanded = appsettings::sidebarPinnedExpanded();
        appsettings::setSidebarVirtualExpanded(true);
        appsettings::setSidebarTeamExpanded(true);
        appsettings::setSidebarQuickExpanded(true);
        appsettings::setSidebarPinnedExpanded(true);
    }
    ~SettingsGuard()
    {
        appsettings::setSidebarVirtualExpanded(virtualExpanded);
        appsettings::setSidebarTeamExpanded(teamExpanded);
        appsettings::setSidebarQuickExpanded(quickExpanded);
        appsettings::setSidebarPinnedExpanded(pinnedExpanded);
    }
};

} // namespace

// Clase amiga de MainWindow/Sidebar/StorageTree para inspeccionar la UI sin
// agrandar la API pública (sólo se declara acá como amiga).
class MediosVirtualesTest
{
public:
    static bool unitsContainIso(const QVector<MountedUnit> &units, const QString &mountPoint)
    {
        for (const MountedUnit &u : units) {
            if (u.mountPath == mountPoint)
                return true;
        }
        return false;
    }

    static void ensureVisibleInSidebar(Sidebar *sb, int index)
    {
        if (index < 0 || index >= sb->m_virtualRects.size())
            return;
        sb->relayout();
        const qreal footer = sb->m_footerTop;
        const qreal top = sb->m_virtualRects.at(index).rect.top();
        const qreal bottom = sb->m_virtualRects.at(index).rect.bottom();
        if (bottom > footer - 4 || top < 8) {
            const qreal delta = bottom - (footer - 8);
            sb->m_scroll = qBound<qreal>(0, sb->m_scroll + delta, sb->m_scrollMax);
            sb->relayout();
        }
    }

    static int runAll()
    {
        SettingsGuard settingsGuard;

        section(QStringLiteral("Recursos y preparación"));
        check(QFile::exists(QStringLiteral(":/icons/i-dvd.svg")), QStringLiteral("recurso :/icons/i-dvd.svg disponible"));
        const QFileInfo fiIII(kIsoIII);
        const QFileInfo fiTH(kIsoTH);
        check(fiIII.isFile(), QStringLiteral("ISO de prueba 1 existe: %1").arg(kIsoIII));
        check(fiTH.isFile(), QStringLiteral("ISO de prueba 2 existe: %1").arg(kIsoTH));
        if (!fiIII.isFile() || !fiTH.isFile()) {
            out() << "  No están los ISOs de prueba; abortando.\n";
            out() << "\nRESUMEN: " << g_pass << " OK, " << g_fail << " fallos\n";
            out().flush();
            return 1;
        }
        const QString canonIII = fiIII.canonicalFilePath();
        const QString canonTH = fiTH.canonicalFilePath();
        check(fuseIsoMountCount() == 0, QStringLiteral("no hay montajes fuseiso previos en /proc/self/mountinfo"));

        MainWindow w;
        w.resize(1366, 900);
        w.show();
        for (int i = 0; i < 5; ++i)
            QApplication::processEvents();
        Sidebar *sb = w.m_sidebar;
        StorageTree *tree = w.m_tree;
        check(sb != nullptr && tree != nullptr && w.m_isos != nullptr, QStringLiteral("MainWindow creó Sidebar, StorageTree e IsoManager"));
        if (!sb || !tree || !w.m_isos)
            return 1;

        sb->relayout();
        tree->rebuildLayout();
        const qreal baseSidebarHeight = sb->m_contentHeight;
        const qreal baseTreeHeight = tree->m_contentHeight;

        section(QStringLiteral("Secciones ocultas sin ISOs montadas"));
        check(sb->m_groups.size() >= 4 && sb->m_groups[3].label == QStringLiteral("Medios virtuales"),
              QStringLiteral("sidebar tiene sección \"Medios virtuales\" (grupo 3)"));
        check(sb->m_virtualMedia.isEmpty() && sb->m_virtualRects.isEmpty(), QStringLiteral("sidebar sin filas de medios virtuales"));
        check(sb->m_groups[3].headerRect.isEmpty(), QStringLiteral("sidebar oculta la sección de medios virtuales cuando no hay ISOs"));
        check(tree->m_virtualMedia.isEmpty() && tree->m_virtualRows.isEmpty() && tree->m_virtualHeadingTop == 0.0,
              QStringLiteral("StorageTree sin filas ni encabezado de medios virtuales"));
        out() << "  Alturas base: sidebar=" << baseSidebarHeight << " tree=" << baseTreeHeight << "\n";
        out().flush();

        section(QStringLiteral("Montaje ISO 1 y aparición en Medios virtuales (no en Este equipo)"));
        w.openIsoPath(kIsoIII);
        QApplication::processEvents();
        const QString mp1 = w.m_isos->mountPointFor(kIsoIII);
        check(!mp1.isEmpty() && w.m_isos->isMounted(kIsoIII), QStringLiteral("ISO 1 montado en %1").arg(mp1));
        if (mp1.isEmpty()) {
            out() << "\nRESUMEN: " << g_pass << " OK, " << g_fail << " fallos\n";
            out().flush();
            return 1;
        }
        check(w.m_history[w.m_histIndex].title == kIsoIIITitle
                  && w.m_history[w.m_histIndex].sub == QStringLiteral("ISO montado en solo lectura · %1").arg(mp1),
              QStringLiteral("Location del ISO: título y subtítulo correctos"));

        // Sidebar: ISO en Medios virtuales y NO en las unidades de "Este equipo".
        check(sb->m_virtualMedia.size() == 1 && sb->m_virtualMedia.first().name == kIsoIIITitle,
              QStringLiteral("sidebar Medios virtuales contiene \"%1\"").arg(sb->m_virtualMedia.isEmpty() ? QStringLiteral("(vacío)") : sb->m_virtualMedia.first().name));
        check(sb->m_virtualMedia.size() == 1 && sb->m_virtualMedia.first().mountPoint == mp1
                  && sb->m_virtualMedia.first().isoPath == canonIII && sb->m_virtualMedia.first().readOnly,
              QStringLiteral("sidebar: mountPoint, isoPath canónico y readOnly correctos"));
        check(!unitsContainIso(sb->m_units, mp1), QStringLiteral("sidebar: el ISO NO está mezclado en \"Este equipo\" (m_units)"));
        check(sb->m_virtualRects.size() == 1, QStringLiteral("sidebar: 1 fila visible en Medios virtuales"));
        check(!sb->m_groups[3].headerRect.isEmpty() && sb->m_groups[3].headerRect.top() >= sb->m_groups[2].headerRect.bottom(),
              QStringLiteral("sidebar: sección Medios virtuales debajo de Este equipo"));
        if (!sb->m_unitRects.isEmpty()) {
            qreal lastUnitBottom = 0;
            for (const auto &ug : sb->m_unitRects)
                lastUnitBottom = qMax(lastUnitBottom, ug.rect.bottom());
            check(sb->m_groups[3].headerRect.top() >= lastUnitBottom,
                  QStringLiteral("sidebar: Medios virtuales queda debajo de las unidades montadas de Este equipo"));
        }
        check(sb->m_contentHeight > baseSidebarHeight, QStringLiteral("sidebar: la sección ocupa espacio nuevo"));

        // StorageTree: ISO en MEDIOS VIRTUALES debajo de UNIDADES EXTERNAS.
        check(tree->m_virtualMedia.size() == 1 && tree->m_virtualMedia.first().name == kIsoIIITitle
                  && tree->m_virtualMedia.first().mountPoint == mp1,
              QStringLiteral("StorageTree Medios virtuales contiene el ISO 1"));
        check(tree->m_virtualRows.size() == 1, QStringLiteral("StorageTree: 1 fila/card de medio virtual"));
        bool belowExt = !tree->m_virtualRows.isEmpty() && tree->m_virtualHeadingTop > 0;
        for (const auto &eg : tree->m_extGroups) {
            if (!belowExt || eg.rect.bottom() >= tree->m_virtualHeadingTop || eg.rect.bottom() >= tree->m_virtualRows.first().rect.top())
                belowExt = false;
        }
        check(belowExt, QStringLiteral("StorageTree: sección MEDIOS VIRTUALES debajo de USB/MTP/Red"));
        check(tree->m_contentHeight > baseTreeHeight, QStringLiteral("StorageTree: la sección ocupa espacio nuevo"));
        out() << "  tree ext bottom=" << (tree->m_extGroups.isEmpty() ? 0.0 : tree->m_extGroups.first().rect.bottom())
              << " virtual heading=" << tree->m_virtualHeadingTop
              << " row top=" << (tree->m_virtualRows.isEmpty() ? 0.0 : tree->m_virtualRows.first().rect.top()) << "\n";
        out().flush();

        section(QStringLiteral("Clic en las filas abre la ISO montada"));
        // Clic en sidebar (hace falta scrollear la sección para que quede visible).
        w.navigate(w.rootLocation());
        QApplication::processEvents();
        ensureVisibleInSidebar(sb, 0);
        const QPointF sidebarClick = sb->m_virtualRects.first().rect.center();
        clickWidget(sb, sidebarClick);
        check(w.currentFolderPath() == mp1, QStringLiteral("clic en fila de sidebar navega a %1 (path actual %2)")
                                               .arg(mp1, w.currentFolderPath()));
        // Clic en StorageTree.
        w.navigate(w.rootLocation());
        QApplication::processEvents();
        const QPointF treeClick = tree->m_virtualRows.first().rect.center();
        clickWidget(tree, treeClick);
        check(w.currentFolderPath() == mp1, QStringLiteral("clic en fila de StorageTree navega a %1 (path actual %2)")
                                               .arg(mp1, w.currentFolderPath()));

        section(QStringLiteral("Segundo ISO y menú contextual (Abrir / Desmontar / Copiar ubicación)"));
        w.openIsoPath(kIsoTH);
        QApplication::processEvents();
        const QString mp2 = w.m_isos->mountPointFor(kIsoTH);
        check(!mp2.isEmpty() && w.m_isos->isMounted(kIsoTH), QStringLiteral("ISO 2 montado en %1").arg(mp2));
        check(sb->m_virtualMedia.size() == 2 && tree->m_virtualMedia.size() == 2
                  && sb->m_virtualRects.size() == 2 && tree->m_virtualRows.size() == 2,
              QStringLiteral("ambos ISOs aparecen en Medios virtuales de sidebar y StorageTree"));
        check(!unitsContainIso(sb->m_units, mp1) && !unitsContainIso(sb->m_units, mp2),
              QStringLiteral("ningún ISO aparece en las unidades normales de Este equipo"));
        check(sb->m_virtualMedia.at(1).name == kIsoTHTitle
                  && sb->m_virtualMedia.at(1).isoPath == canonTH,
              QStringLiteral("segundo ISO listado con nombre/ruta canónica correctos"));
        check(tree->m_virtualRows.at(1).name == kIsoTHTitle
                  && tree->m_virtualRows.at(1).mountPoint == mp2,
              QStringLiteral("StorageTree lista el segundo ISO con su mountPoint"));

        // Menú de la sección: labels exactos y acciones conectadas.
        QMenu *menu2 = w.createIsoMediaMenu(canonTH, mp2);
        const QStringList labels = menuActionTexts(menu2);
        check(labels == QStringList({QStringLiteral("Abrir"), QStringLiteral("Desmontar"), QStringLiteral("Copiar ubicación")}),
              QStringLiteral("menú de medios virtuales: %1").arg(labels.join(QStringLiteral(" / "))));
        QAction *openAct = findMenuAction(menu2, QStringLiteral("Abrir"));
        QAction *copyAct = findMenuAction(menu2, QStringLiteral("Copiar ubicación"));
        QAction *unmountAct = findMenuAction(menu2, QStringLiteral("Desmontar"));
        check(openAct && copyAct && unmountAct, QStringLiteral("acciones Abrir, Copiar ubicación y Desmontar presentes"));
        if (copyAct) {
            copyAct->trigger();
            QApplication::processEvents();
            check(QApplication::clipboard()->text() == mp2, QStringLiteral("Copiar ubicación copia el mountPoint (%1)")
                                                                   .arg(QApplication::clipboard()->text()));
        }
        w.navigate(w.rootLocation());
        QApplication::processEvents();
        if (openAct) {
            openAct->trigger();
            QApplication::processEvents();
            check(w.currentFolderPath() == mp2, QStringLiteral("acción Abrir navega a %1").arg(mp2));
        }
        delete menu2;

        // Desmontar ISO 1 desde el menú (sin estar viéndolo): desaparece su fila, queda ISO 2.
        QMenu *menu1 = w.createIsoMediaMenu(canonIII, mp1);
        QAction *unmountAct1 = findMenuAction(menu1, QStringLiteral("Desmontar"));
        if (unmountAct1) {
            unmountAct1->trigger();
            QApplication::processEvents();
        }
        delete menu1;
        check(!w.m_isos->isMounted(kIsoIII), QStringLiteral("menú Desmontar desmonto ISO 1"));
        check(sb->m_virtualMedia.size() == 1 && sb->m_virtualMedia.first().mountPoint == mp2
                  && tree->m_virtualMedia.size() == 1 && tree->m_virtualMedia.first().mountPoint == mp2
                  && sb->m_virtualRects.size() == 1 && tree->m_virtualRows.size() == 1,
              QStringLiteral("al desmontar ISO 1 se quitó su fila y queda sólo ISO 2 en Medios virtuales"));
        check(!unitsContainIso(sb->m_units, mp1), QStringLiteral("ISO 1 desmontado sigue sin aparecer en Este equipo"));
        check(w.currentFolderPath() == mp2, QStringLiteral("desmontar ISO 1 no cambió la carpeta actual (ISO 2)"));

        // Desmontar ISO 2 estando dentro de su carpeta montada: vuelve a la carpeta del ISO.
        QMenu *menuTH = w.createIsoMediaMenu(canonTH, mp2);
        QAction *unmountAct2 = findMenuAction(menuTH, QStringLiteral("Desmontar"));
        if (unmountAct2) {
            unmountAct2->trigger();
            QApplication::processEvents();
        }
        delete menuTH;
        check(!w.m_isos->isMounted(kIsoTH) && w.m_isos->mounts().isEmpty(), QStringLiteral("menú Desmontar desmontó el último ISO"));
        check(sb->m_virtualMedia.isEmpty() && tree->m_virtualMedia.isEmpty()
                  && sb->m_virtualRects.isEmpty() && tree->m_virtualRows.isEmpty(),
              QStringLiteral("al desmontar el último ISO desaparecen las filas de Medios virtuales"));
        check(sb->m_groups[3].headerRect.isEmpty() && tree->m_virtualHeadingTop == 0.0,
              QStringLiteral("las secciones Medios virtuales quedan ocultas sin ISOs montadas"));
        check(qFuzzyCompare(sb->m_contentHeight, baseSidebarHeight) && qFuzzyCompare(tree->m_contentHeight, baseTreeHeight),
              QStringLiteral("las alturas vuelven al layout base sin ISOs (sidebar=%1/%2 tree=%3/%4)")
                  .arg(sb->m_contentHeight).arg(baseSidebarHeight).arg(tree->m_contentHeight).arg(baseTreeHeight));
        const QString isoDir = fiTH.absolutePath();
        check(w.currentFolderPath() == QDir::cleanPath(isoDir),
              QStringLiteral("al desmontar estando dentro del ISO volvió a la carpeta del ISO (%1)").arg(w.currentFolderPath()));
        check(fuseIsoMountCount() == 0, QStringLiteral("sin montajes fuseiso tras desmontar ambos ISOs"));

        section(QStringLiteral("Sección colapsable con estado persistido en appsettings"));
        {
            QString e;
            const QString mpAgain = w.m_isos->mountIso(kIsoIII, &e);
            QApplication::processEvents();
            check(!mpAgain.isEmpty() && sb->m_virtualMedia.size() == 1 && sb->m_virtualRects.size() == 1,
                  QStringLiteral("ISO 1 re-montado aparece en Medios virtuales"));
            check(sb->sectionExpanded(3), QStringLiteral("sección Medios virtuales arranca expandida"));
            sb->toggleSection(3);
            QApplication::processEvents();
            check(!appsettings::sidebarVirtualExpanded() && !sb->sectionExpanded(3),
                  QStringLiteral("colapsar persiste sidebarVirtualExpanded=false"));
            check(sb->m_virtualRects.isEmpty() && !sb->m_groups[3].headerRect.isEmpty(),
                  QStringLiteral("sección colapsada oculta filas pero mantiene el encabezado"));
            Sidebar fresh;
            check(!fresh.sectionExpanded(3), QStringLiteral("un Sidebar nuevo lee el estado colapsado persistido"));
            sb->toggleSection(3);
            QApplication::processEvents();
            check(appsettings::sidebarVirtualExpanded() && sb->sectionExpanded(3) && sb->m_virtualRects.size() == 1,
                  QStringLiteral("expandir restaura filas y persiste sidebarVirtualExpanded=true"));
        }

        section(QStringLiteral("Clic derecho real en las filas: Abrir / Desmontar / Copiar ubicación"));
        {
            // Sidebar: clic derecho real -> menú contextual -> Desmontar (ISO 1 re-montado arriba).
            ensureVisibleInSidebar(sb, 0);
            const QPointF sbPoint = sb->m_virtualRects.first().rect.center();
            schedulePopupAction(QStringLiteral("Desmontar"));
            sendRightClick(sb, sbPoint);
            check(!w.m_isos->isMounted(kIsoIII) && sb->m_virtualMedia.isEmpty() && tree->m_virtualMedia.isEmpty(),
                  QStringLiteral("clic derecho en fila de sidebar -> Desmontar desmonta y quita la fila"));
            check(sb->m_groups[3].headerRect.isEmpty() && tree->m_virtualHeadingTop == 0.0,
                  QStringLiteral("tras el desmontaje desde sidebar la sección queda oculta"));

            // StorageTree: montar de nuevo y clic derecho real -> Desmontar.
            QString e;
            const QString mpNew = w.m_isos->mountIso(kIsoIII, &e);
            QApplication::processEvents();
            check(!mpNew.isEmpty() && tree->m_virtualRows.size() == 1 && sb->m_virtualMedia.size() == 1,
                  QStringLiteral("ISO re-montado para probar clic derecho en StorageTree"));
            if (!tree->m_virtualRows.isEmpty()) {
                const QPointF treePoint = tree->m_virtualRows.first().rect.center();
                schedulePopupAction(QStringLiteral("Desmontar"));
                sendRightClick(tree, treePoint);
                check(!w.m_isos->isMounted(kIsoIII) && tree->m_virtualMedia.isEmpty() && sb->m_virtualMedia.isEmpty(),
                      QStringLiteral("clic derecho en fila de StorageTree -> Desmontar desmonta y quita la fila"));
            }
        }

        // Captura opcional de evidencia con ventana alta (secciones expandidas visibles).
        const QString shotDir = qEnvironmentVariable("MEDIOS_TEST_SHOT_DIR");
        if (!shotDir.isEmpty()) {
            QString e;
            const QString mpShot = w.m_isos->mountIso(kIsoIII, &e);
            const QString mpShot2 = w.m_isos->mountIso(kIsoTH, &e);
            QApplication::processEvents();
            if (!mpShot.isEmpty() && !mpShot2.isEmpty()) {
                QDir().mkpath(shotDir);
                w.navigate(w.rootLocation());
                w.resize(1366, 1140);
                for (int i = 0; i < 4; ++i)
                    QApplication::processEvents();
                sb->relayout();
                tree->rebuildLayout();
                w.grab().save(QDir(shotDir).filePath(QStringLiteral("medios-virtuales-root-completo.png")));
                w.close();
                QApplication::processEvents();
                w.show();
                for (int i = 0; i < 3; ++i)
                    QApplication::processEvents();
            }
        }

        section(QStringLiteral("Cierre de la app desmonta todo"));
        // Dejar un ISO montado para verificar que closeEvent desmonta todo.
        {
            QString e;
            w.m_isos->mountIso(kIsoIII, &e);
            QApplication::processEvents();
            check(!w.m_isos->mounts().isEmpty() && sb->m_virtualMedia.size() == 1,
                  QStringLiteral("ISO montado antes de cerrar la ventana"));
        }
        w.close();
        QApplication::processEvents();
        check(w.m_isos->mounts().isEmpty(), QStringLiteral("closeEvent desmontó las ISOs restantes"));
        check(sb->m_virtualMedia.isEmpty() && tree->m_virtualMedia.isEmpty(),
              QStringLiteral("la UI quedó sin medios virtuales tras cerrar"));
        check(fuseIsoMountCount() == 0, QStringLiteral("no quedan montajes fuseiso en /proc/self/mountinfo"));
        w.hide();

        out() << "\nRESUMEN: " << g_pass << " OK, " << g_fail << " fallos\n";
        out().flush();
        return g_fail == 0 ? 0 : 1;
    }
};

int main(int argc, char **argv)
{
    // Aislar QSettings del usuario si no lo hizo el entorno.
    if (qEnvironmentVariableIsEmpty("XDG_CONFIG_HOME"))
        qputenv("XDG_CONFIG_HOME", (QDir::tempPath() + QStringLiteral("/archivos-medios-test-config")).toLocal8Bit());
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("archivos-medios-test"));
    QApplication::setOrganizationName(QStringLiteral("rexx"));
    theme::setCurrentStyle(theme::Style::Dark);
    theme::applyAppPalette();

    QTemporaryDir isoDir;
    if (!isoDir.isValid()) {
        QTextStream(stderr) << "No se pudo crear el directorio temporal para las ISOs de prueba\n";
        return 1;
    }
    kIsoIII = isoDir.filePath(QStringLiteral("iso-1.iso"));
    kIsoTH = isoDir.filePath(QStringLiteral("Mi ISO 'Demo' [1].iso"));
    if (!miniiso::writeMiniIso(kIsoIII) || !miniiso::writeMiniIso(kIsoTH)) {
        QTextStream(stderr) << "No se pudieron generar las ISOs de prueba\n";
        return 1;
    }
    kIsoIIITitle = QFileInfo(kIsoIII).completeBaseName();
    kIsoTHTitle = QFileInfo(kIsoTH).completeBaseName();

    return MediosVirtualesTest::runAll();
}
