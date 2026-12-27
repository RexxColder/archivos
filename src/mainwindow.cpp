#include "mainwindow.h"

#include <QApplication>
#include <QCoreApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QGuiApplication>
#include <QResizeEvent>
#include <QShowEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QProcess>
#include <QMimeDatabase>
#include <QMimeType>
#include <QShortcut>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QToolTip>
#include <QUrl>

#include <algorithm>

#include <KFileItem>
#include <KIO/Job>
#include <KApplicationTrader>
#include <KIO/ApplicationLauncherJob>
#include <KIO/OpenUrlJob>
#include <KIO/ListJob>
#include <KService>
#include <KRecentDocument>
#include <KDirWatch>
#include <KWindowEffects>
#include <Solid/DeviceNotifier>

#include "appsettings.h"
#include "batchrenamedialog.h"
#include "fstabmountdialog.h"
#include "formatdialog.h"
#include "propertiesdialog.h"
#include "roundedmenu.h"
#include "transfermonitor.h"
#include "trashmanager.h"
#include "trashview.h"
#include "dockbar.h"
#include "isomanager.h"
#include "mountmanager.h"
#include "optionspanel.h"
#include "sidebar.h"
#include "storagetree.h"
#include "theme.h"

using namespace theme;

class Stage : public QWidget
{
public:
    explicit Stage(QWidget *parent = nullptr)
        : QWidget(parent)
    {
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        if (stack)
            stack->setGeometry(0, 0, width(), height());
        if (dock) {
            dock->setGeometry(24, height() - 14 - 52, qMax(200, width() - 48), 52);
            dock->raise();
        }
    }

    DockBar *dock = nullptr;
    QStackedWidget *stack = nullptr;
};

namespace {
QString normalizeForSort(const QString &s)
{
    return s.toLower();
}

bool isRemoteUrl(const QString &s)
{
    if (s.isEmpty() || s.startsWith(QLatin1Char('/')))
        return false;
    const QUrl u(s);
    return u.isValid() && !u.scheme().isEmpty() && u.scheme() != QLatin1String("file");
}

QUrl urlForPath(const QString &s)
{
    return isRemoteUrl(s) ? QUrl(s) : QUrl::fromLocalFile(s);
}


QStringList hiddenKeys(const QSet<QString> &set)
{
    QStringList out;
    out.reserve(set.size());
    for (const QString &k : set)
        out.append(k);
    return out;
}
} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setAttribute(Qt::WA_TranslucentBackground, true);
    setWindowTitle(QStringLiteral("Archivos"));
    setMinimumSize(1180, 700);
    {
        QSettings qs;
        const QByteArray geom = qs.value(QStringLiteral("window/geometry")).toByteArray();
        if (!geom.isEmpty() && restoreGeometry(geom))
            ;
        else
            resize(1366, 900);
    }
    for (const QString &k : appsettings::hiddenPartitions())
        m_hiddenPartitions.insert(k);
    setupUi();

    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(450);
    connect(&m_refreshTimer, &QTimer::timeout, this, &MainWindow::refreshDevices);

    m_watchTimer.setSingleShot(true);
    m_watchTimer.setInterval(220);
    connect(&m_watchTimer, &QTimer::timeout, this, &MainWindow::reloadCurrentFolder);
    connect(KDirWatch::self(), &KDirWatch::dirty, this, [this](const QString &path) {
        if (!m_watchedPath.isEmpty() && path == m_watchedPath)
            m_watchTimer.start();
    });
    connect(KDirWatch::self(), &KDirWatch::created, this, [this](const QString &path) {
        if (!m_watchedPath.isEmpty() && path == m_watchedPath)
            m_watchTimer.start();
    });
    connect(KDirWatch::self(), &KDirWatch::deleted, this, [this](const QString &path) {
        if (!m_watchedPath.isEmpty() && path == m_watchedPath)
            m_watchTimer.start();
    });

    auto shortcut = [this](const QKeySequence &seq, auto fn) {
        auto *sc = new QShortcut(seq, this);
        sc->setContext(Qt::WindowShortcut);
        connect(sc, &QShortcut::activated, this, fn);
    };
    shortcut(QKeySequence(QStringLiteral("Alt+Left")), [this]() {
        if (m_histIndex > 0) {
            --m_histIndex;
            applyLocation();
        }
    });
    shortcut(QKeySequence(QStringLiteral("Alt+Right")), [this]() {
        if (m_histIndex < m_history.size() - 1) {
            ++m_histIndex;
            applyLocation();
        }
    });
    shortcut(QKeySequence(QStringLiteral("Alt+Up")), [this]() { goUp(); });
    shortcut(QKeySequence(QStringLiteral("F5")), [this]() { refreshCurrent(); });
    shortcut(QKeySequence(QStringLiteral("Ctrl+F")), [this]() { m_dock->focusSearch(); });
    shortcut(QKeySequence(QStringLiteral("Ctrl+L")), [this]() { m_dock->startEditing(); });
    shortcut(QKeySequence(QStringLiteral("Ctrl+H")), [this]() { toggleHidden(); });
    shortcut(QKeySequence(QStringLiteral("Ctrl+Shift+N")), [this]() { createNewFolder(); });
    shortcut(QKeySequence(Qt::Key_F2), [this]() {
        if (!m_folder)
            return;
        const QStringList sel = m_folder->selectedPaths();
        if (!sel.isEmpty())
            handleFileAction(sel.size() == 1 ? FileAction::Rename : FileAction::BatchRename, true, sel.first());
    });
    shortcut(QKeySequence(QStringLiteral("Alt+Return")), [this]() {
        if (m_folder && m_folder->hasSelection())
            handleFileAction(FileAction::Properties, true, QString());
    });
    if (auto *notifier = Solid::DeviceNotifier::instance()) {
        connect(notifier, &Solid::DeviceNotifier::deviceAdded, this, [this](const QString &) { m_refreshTimer.start(); });
        connect(notifier, &Solid::DeviceNotifier::deviceRemoved, this, [this](const QString &) { m_refreshTimer.start(); });
    }
    // Respaldo para MTP: algunos teléfonos cambian de modo USB→MTP sin que el
    // notificador de Solid avise; chequeamos cada 2,5 s sólo la lista MTP.
    m_mtpTimer.setInterval(2500);
    connect(&m_mtpTimer, &QTimer::timeout, this, [this]() {
        auto signature = [](const QVector<MtpDevice> &v) {
            QStringList s;
            for (const auto &m : v)
                s << (m.udi + QLatin1Char('|') + m.name);
            return s;
        };
        if (signature(queryMtpDevices()) != signature(m_snap.externalMtp))
            refreshDevices();
    });
    m_mtpTimer.start();

    refreshDevices();
    m_history = {rootLocation()};
    m_histIndex = 0;
    applyLocation();
}

void MainWindow::setupUi()
{
    auto *central = new QWidget(this);
    auto *layout = new QHBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_sidebar = new Sidebar(central);
    layout->addWidget(m_sidebar);

    m_stage = new Stage(central);
    layout->addWidget(m_stage, 1);
    setCentralWidget(central);

    m_stack = new QStackedWidget(m_stage);
    m_stage->stack = m_stack;
    m_stack->setGeometry(0, 0, 1134, 900);

    auto prepareScroll = [](QScrollArea *sa) {
        sa->setFrameShape(QFrame::NoFrame);
        sa->setWidgetResizable(true);
        sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sa->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        sa->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: 0; }"));
        sa->viewport()->setStyleSheet(QStringLiteral("background: transparent;"));
    };

    m_rootScroll = new QScrollArea(m_stack);
    prepareScroll(m_rootScroll);
    m_tree = new StorageTree(m_rootScroll);
    m_tree->setHiddenPartitions(m_hiddenPartitions);
    m_tree->setShowHiddenPartitions(m_showHiddenPartitions);
    m_rootScroll->setWidget(m_tree);
    m_stack->addWidget(m_rootScroll);

    m_folderScroll = new QScrollArea(m_stack);
    prepareScroll(m_folderScroll);
    m_folder = new FolderView(m_folderScroll);
    m_folder->setIconSizePx(appsettings::iconSizePx());
    m_folderScroll->setWidget(m_folder);
    m_stack->addWidget(m_folderScroll);

    m_trashManager = new TrashManager(this);
    m_trashScroll = new QScrollArea(m_stack);
    prepareScroll(m_trashScroll);
    m_trashView = new TrashView(m_trashManager, m_trashScroll);
    m_trashView->setConfirmDelete(appsettings::confirmDelete());
    m_trashView->setConfirmEmpty(appsettings::confirmEmptyTrash());
    m_trashScroll->setWidget(m_trashView);
    m_trashPage = m_stack->addWidget(m_trashScroll);

    m_dock = new DockBar(m_stage);
    m_stage->dock = m_dock;

    m_transfer = new TransferEngine(this);
    m_transfer->setParentWidget(this);
    m_transferMonitor = new TransferMonitor(m_transfer, m_stage);

    m_contextMenu = new ContextMenu(this);
    m_isos = new IsoManager(this);
    connect(m_isos, &IsoManager::mountsChanged, this, [this]() { updateVirtualMedia(); });

    connect(m_sidebar, &Sidebar::locationClicked, this, &MainWindow::goQuick);
    connect(m_sidebar, &Sidebar::mountClicked, this, [this](const QString &path) { openMountPath(path); });
    connect(m_sidebar, &Sidebar::isoContextMenuRequested, this,
            [this](const QPoint &globalPos, const QString &isoPath, const QString &mountPoint) {
                showIsoMediaMenu(globalPos, isoPath, mountPoint);
            });
    connect(m_sidebar, &Sidebar::optionsClicked, this, [this]() { openOptions(); });

    connect(m_tree, &StorageTree::openMount, this, &MainWindow::openMountPath);
    connect(m_tree, &StorageTree::openUrl, this, &MainWindow::openTreeUrl);
    connect(m_tree, &StorageTree::isoContextMenuRequested, this,
            [this](const QPoint &globalPos, const QString &isoPath, const QString &mountPoint) {
                showIsoMediaMenu(globalPos, isoPath, mountPoint);
            });
    m_mounts = new MountManager(this);
    connect(m_mounts, &MountManager::busyChanged, this, [this](const QString &udi, bool busy) {
        if (!m_tree)
            return;
        if (!busy) {
            m_tree->setBusyState(udi, QString());
            return;
        }
        const QString text = (m_mounts && m_mounts->state(udi) == MountManager::State::Unmounting)
            ? QStringLiteral("Desmontando…")
            : QStringLiteral("Montando…");
        m_tree->setBusyState(udi, text);
    });
    connect(m_mounts, &MountManager::mountFinished, this,
            [this](const QString &udi, bool ok, const QString &mountPath, const QString &errorString) {
                if (m_tree)
                    m_tree->setBusyState(udi, QString());
                if (ok) {
                    refreshDevices();
                    if (!mountPath.isEmpty()) {
                        openMountPath(mountPath);
                        QToolTip::showText(QCursor::pos(), QStringLiteral("Montado en %1").arg(mountPath), this, QRect(), 4000);
                    }
                } else {
                    QToolTip::showText(QCursor::pos(),
                                       QStringLiteral("No se pudo montar: %1").arg(errorString.isEmpty() ? QStringLiteral("error desconocido") : errorString),
                                       this, QRect(), 8000);
                }
            });
    connect(m_mounts, &MountManager::unmountFinished, this,
            [this](const QString &udi, bool ok, const QString &errorString) {
                if (m_tree)
                    m_tree->setBusyState(udi, QString());
                refreshDevices();
                if (ok) {
                    QToolTip::showText(QCursor::pos(), QStringLiteral("Unidad desmontada. Ya podés expulsarla."), this, QRect(), 4000);
                } else {
                    QToolTip::showText(QCursor::pos(),
                                       QStringLiteral("No se pudo desmontar: %1").arg(errorString.isEmpty() ? QStringLiteral("error desconocido") : errorString),
                                       this, QRect(), 8000);
                }
            });
    connect(m_tree, &StorageTree::unmountedClicked, this, [this](const QString &dev, const QString &label, const QString &udi) {
        if (!m_mounts)
            return;
        if (udi.isEmpty()) {
            const QString text = label.isEmpty() ? QStringLiteral("%1 — sin montar").arg(dev)
                                                 : QStringLiteral("%1 · %2 — sin montar").arg(dev, label);
            QToolTip::showText(QCursor::pos(), text);
            return;
        }
        if (m_mounts->mount(udi)) {
            const QString name = label.isEmpty() ? dev : label;
            QToolTip::showText(QCursor::pos(), QStringLiteral("Montando %1…").arg(name), this, QRect(), 4000);
        }
    });

    connect(m_tree, &StorageTree::partitionContextMenuRequested, this,
            [this](const QPoint &globalPos, const QString &dev, const QString &label, const QString &udi,
                   bool mounted, const QString &mountPath, bool hidden) {
                RoundedMenu menu(this);
                const QString title = label.isEmpty() ? dev : QStringLiteral("%1 · %2").arg(dev, label);
                if (mounted && !mountPath.isEmpty()) {
                    QAction *open = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-folder"), pal().fileFolder, 16)),
                                                   QStringLiteral("Abrir"));
                    connect(open, &QAction::triggered, this, [this, mountPath]() { openMountPath(mountPath); });
                } else if (!mounted && !udi.isEmpty()) {
                    QAction *mount = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-drive"), pal().dim, 16)),
                                                    QStringLiteral("Montar"));
                    connect(mount, &QAction::triggered, this, [this, udi]() {
                        if (m_mounts)
                            m_mounts->mount(udi);
                    });
                }
                const QString devPath = dev.startsWith(QStringLiteral("/dev/")) ? dev : QStringLiteral("/dev/") + dev;
                if (!mounted && !dev.isEmpty()) {
                    QAction *automount = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-drive"), pal().accent, 16)),
                                                        QStringLiteral("Agregar auto montaje…"));
                    connect(automount, &QAction::triggered, this, [this, devPath, label]() {
                        FstabMountDialog dlg(devPath, label, this);
                        if (dlg.exec() == QDialog::Accepted) {
                            QToolTip::showText(QCursor::pos(),
                                               QStringLiteral("Auto-montaje guardado en /etc/fstab · %1").arg(dlg.entry().mountPoint),
                                               this, QRect(), 5000);
                        }
                    });
                }

                // Acciones NTFS (reparación / hibernación de Windows).
                bool isNtfs = false;
                if (!dev.isEmpty()) {
                    QProcess p;
                    p.start(QStringLiteral("lsblk"), {QStringLiteral("-no"), QStringLiteral("FSTYPE"), QStringLiteral("--"), devPath});
                    if (p.waitForFinished(1500) && p.exitCode() == 0)
                        isNtfs = QString::fromUtf8(p.readAllStandardOutput()).trimmed().toLower().contains(QStringLiteral("ntfs"));
                }
                if (isNtfs) {
                    menu.addSeparator();
                    QAction *ntfsFix = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-drive"), pal().dim, 16)),
                                                      QStringLiteral("NTFS: reparar (ntfsfix)"));
                    connect(ntfsFix, &QAction::triggered, this, [this, devPath, mounted, udi]() {
                        if (mounted) {
                            QMessageBox::warning(this, QStringLiteral("Reparar NTFS"),
                                                 QStringLiteral("Desmontá %1 antes de ejecutar ntfsfix.").arg(devPath));
                            return;
                        }
                        const auto reply = QMessageBox::question(this, QStringLiteral("Reparar NTFS"),
                            QStringLiteral("¿Ejecutar ntfsfix sobre %1?\n\nLimpia marcas de “dirty” y programa un chequeo en Windows. No borra datos, pero es una operación de reparación.").arg(devPath),
                            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
                        if (reply != QMessageBox::Yes)
                            return;

                        auto runPriv = [](const QString &script, QString *out) -> int {
                            QStringList argv;
                            QProcess probe;
                            probe.start(QStringLiteral("sudo"), {QStringLiteral("-n"), QStringLiteral("true")});
                            const bool passwordless = probe.waitForFinished(1500) && probe.exitCode() == 0;
                            if (passwordless)
                                argv << QStringLiteral("sudo") << QStringLiteral("-n") << QStringLiteral("/bin/sh") << QStringLiteral("-c") << script;
                            else
                                argv << QStringLiteral("pkexec") << QStringLiteral("/bin/sh") << QStringLiteral("-c") << script;
                            QProcess proc;
                            proc.start(argv.first(), argv.mid(1));
                            proc.waitForFinished(120000);
                            if (out)
                                *out = QString::fromUtf8(proc.readAllStandardOutput()) + QString::fromUtf8(proc.readAllStandardError());
                            return proc.exitCode();
                        };

                        // Asegurar ntfsfix (paquete ntfsprogs en Arch; ntfs-3g en Debian).
                        QProcess which;
                        which.start(QStringLiteral("sh"), {QStringLiteral("-c"), QStringLiteral("command -v ntfsfix")});
                        which.waitForFinished(1500);
                        if (which.exitCode() != 0) {
                            const auto install = QMessageBox::question(this, QStringLiteral("ntfsfix no encontrado"),
                                QStringLiteral("No se encontró ntfsfix.\n\n¿Instalar el paquete necesario (ntfsprogs/ntfs-3g) ahora?"),
                                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);
                            if (install != QMessageBox::Yes)
                                return;
                            QString installCmd;
                            if (QFileInfo::exists(QStringLiteral("/usr/bin/pacman")))
                                installCmd = QStringLiteral("pacman -S --needed --noconfirm ntfsprogs || pacman -S --needed --noconfirm ntfs-3g");
                            else if (QFileInfo::exists(QStringLiteral("/usr/bin/apt-get")))
                                installCmd = QStringLiteral("apt-get update && apt-get install -y ntfs-3g");
                            else if (QFileInfo::exists(QStringLiteral("/usr/bin/dnf")))
                                installCmd = QStringLiteral("dnf install -y ntfsprogs ntfs-3g");
                            else
                                installCmd = QString();
                            if (installCmd.isEmpty()) {
                                QMessageBox::warning(this, QStringLiteral("Reparar NTFS"), QStringLiteral("No se detectó gestor de paquetes compatible."));
                                return;
                            }
                            QString out;
                            if (runPriv(QStringLiteral("set -e\n%1").arg(installCmd), &out) != 0) {
                                QMessageBox::warning(this, QStringLiteral("Reparar NTFS"), QStringLiteral("No se pudo instalar ntfsfix:\n%1").arg(out.left(500)));
                                return;
                            }
                        }

                        QString out;
                        const int rc = runPriv(QStringLiteral("ntfsfix -- %1").arg(QString(devPath).replace(QLatin1Char('\''), QStringLiteral("'\\''"))), &out);
                        if (rc == 0)
                            QMessageBox::information(this, QStringLiteral("Reparar NTFS"), QStringLiteral("ntfsfix terminó OK sobre %1.\n\n%2").arg(devPath, out.left(600)));
                        else
                            QMessageBox::warning(this, QStringLiteral("Reparar NTFS"), QStringLiteral("ntfsfix falló sobre %1:\n%2").arg(devPath, out.left(600)));
                        Q_UNUSED(udi);
                    });

                    QAction *removeHiber = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-drive"), pal().danger, 16)),
                                                          QStringLiteral("NTFS: quitar hibernación de Windows…"));
                    connect(removeHiber, &QAction::triggered, this, [this, devPath, mounted, udi, mountPath]() {
                        const auto reply = QMessageBox::warning(this, QStringLiteral("Quitar hibernación NTFS"),
                            QStringLiteral("Esto va a borrar el archivo de hibernación de Windows en %1 (remove_hiberfile).\n\n"
                                           "⚠️ Si Windows está realmente hibernado (no solo “Inicio rápido”), vas a perder la sesión guardada.\n"
                                           "Lo seguro es apagar Windows completamente.\n\n¿Continuar?").arg(devPath),
                            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
                        if (reply != QMessageBox::Yes)
                            return;

                        auto runPriv = [](const QString &script, QString *out) -> int {
                            QStringList argv;
                            QProcess probe;
                            probe.start(QStringLiteral("sudo"), {QStringLiteral("-n"), QStringLiteral("true")});
                            const bool passwordless = probe.waitForFinished(1500) && probe.exitCode() == 0;
                            if (passwordless)
                                argv << QStringLiteral("sudo") << QStringLiteral("-n") << QStringLiteral("/bin/sh") << QStringLiteral("-c") << script;
                            else
                                argv << QStringLiteral("pkexec") << QStringLiteral("/bin/sh") << QStringLiteral("-c") << script;
                            QProcess proc;
                            proc.start(argv.first(), argv.mid(1));
                            proc.waitForFinished(120000);
                            if (out)
                                *out = QString::fromUtf8(proc.readAllStandardOutput()) + QString::fromUtf8(proc.readAllStandardError());
                            return proc.exitCode();
                        };

                        QString out;
                        const QString safeDev = QString(devPath).replace(QLatin1Char('\''), QStringLiteral("'\\''"));
                        const QString safeOrig = QString(mountPath).replace(QLatin1Char('\''), QStringLiteral("'\\''"));
                        const QString tmpMp = QStringLiteral("/tmp/archivos-ntfs-hiber");
                        QString script;
                        if (mounted && !mountPath.isEmpty()) {
                            script = QStringLiteral(
                                         "set -e\n"
                                         "umount -- '%1'\n"
                                         "mkdir -p -- '%2'\n"
                                         "ntfs-3g -o remove_hiberfile -- '%3' '%2'\n"
                                         "umount -- '%2'\n"
                                         "mkdir -p -- '%1'\n"
                                         "mount -- '%1' 2>/dev/null || mount -- '%3' '%1' 2>/dev/null || true\n")
                                         .arg(safeOrig, tmpMp, safeDev);
                        } else {
                            script = QStringLiteral(
                                         "set -e\n"
                                         "mkdir -p -- '%1'\n"
                                         "ntfs-3g -o remove_hiberfile -- '%2' '%1'\n"
                                         "umount -- '%1'\n")
                                         .arg(tmpMp, safeDev);
                        }
                        const int rc = runPriv(script, &out);
                        if (rc == 0)
                            QMessageBox::information(this, QStringLiteral("Hibernación NTFS"),
                                                     QStringLiteral("Se quitó el archivo de hibernación de %1.\nAhora debería montar en lectura/escritura.").arg(devPath));
                        else
                            QMessageBox::warning(this, QStringLiteral("Hibernación NTFS"),
                                                 QStringLiteral("No se pudo quitar la hibernación de %1:\n%2").arg(devPath, out.left(700)));
                        Q_UNUSED(udi);
                    });
                }
                if (!dev.isEmpty()) {
                    QAction *formatAct = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-drive"), pal().danger, 16)),
                                                        QStringLiteral("Formatear partición…"));
                    connect(formatAct, &QAction::triggered, this, [this, devPath, label, mounted]() {
                        QString curFs;
                        QProcess p;
                        p.start(QStringLiteral("lsblk"), {QStringLiteral("-no"), QStringLiteral("FSTYPE"), QStringLiteral("--"), devPath});
                        if (p.waitForFinished(1500) && p.exitCode() == 0)
                            curFs = QString::fromUtf8(p.readAllStandardOutput()).trimmed();
                        FormatDialog dlg(devPath, label, curFs, mounted, this);
                        dlg.exec();
                    });
                }
                if (!udi.isEmpty()) {
                    menu.addSeparator();
                    QAction *unmount = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-drive"), pal().dim, 16)),
                                                      mounted ? QStringLiteral("Desmontar / expulsar") : QStringLiteral("Desmontar"));
                    unmount->setEnabled(mounted);
                    connect(unmount, &QAction::triggered, this, [this, udi]() {
                        if (m_mounts)
                            m_mounts->unmount(udi);
                    });
                }
                if (mounted && !mountPath.isEmpty()) {
                    QAction *copy = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-file"), pal().dim, 16)),
                                                   QStringLiteral("Copiar ubicación"));
                    connect(copy, &QAction::triggered, this, [mountPath]() {
                        QApplication::clipboard()->setText(mountPath);
                    });
                }
                const QString key = udi.isEmpty() ? dev : udi;
                menu.addSeparator();
                if (hidden) {
                    QAction *show = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-monitor"), pal().accent, 16)),
                                                   QStringLiteral("Desocultar partición"));
                    connect(show, &QAction::triggered, this, [this, key]() {
                        m_hiddenPartitions.remove(key);
                        appsettings::setHiddenPartitions(hiddenKeys(m_hiddenPartitions));
                        m_tree->setHiddenPartitions(m_hiddenPartitions);
                        if (m_hiddenPartitions.isEmpty()) {
                            m_showHiddenPartitions = false;
                            m_tree->setShowHiddenPartitions(false);
                        }
                        updateSidebarMountedUnits();
                        QToolTip::showText(QCursor::pos(), QStringLiteral("Partición desocultada"), this, QRect(), 2500);
                    });
                } else {
                    QAction *hide = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-x"), pal().dim, 16)),
                                                   QStringLiteral("Ocultar partición"));
                    connect(hide, &QAction::triggered, this, [this, key]() {
                        m_hiddenPartitions.insert(key);
                        appsettings::setHiddenPartitions(hiddenKeys(m_hiddenPartitions));
                        m_tree->setHiddenPartitions(m_hiddenPartitions);
                        updateSidebarMountedUnits();
                        QToolTip::showText(QCursor::pos(), QStringLiteral("Partición oculta · clic derecho en la vista o el disco para mostrarla"), this, QRect(), 3500);
                    });
                }
                if (!menu.isEmpty()) {
                    menu.setTitle(title);
                    menu.exec(globalPos);
                }
            });

    connect(m_tree, &StorageTree::backgroundContextMenuRequested, this,
            [this](const QPoint &globalPos, const QString &, int, int totalHiddenCount) {
                RoundedMenu menu(this);
                if (totalHiddenCount > 0 || m_showHiddenPartitions) {
                    QAction *peek = menu.addAction(
                        QIcon(iconPixmap(QStringLiteral("i-monitor"), pal().dim, 16)),
                        m_showHiddenPartitions ? QStringLiteral("Dejar de mostrar las ocultas")
                                               : QStringLiteral("Mostrar particiones ocultas (%1)").arg(totalHiddenCount));
                    peek->setCheckable(true);
                    peek->setChecked(m_showHiddenPartitions);
                    connect(peek, &QAction::triggered, this, [this](bool checked) {
                        m_showHiddenPartitions = checked;
                        m_tree->setShowHiddenPartitions(checked);
                    });
                    if (totalHiddenCount > 0) {
                        QAction *unhideAll = menu.addAction(
                            QIcon(iconPixmap(QStringLiteral("i-monitor"), pal().accent, 16)), QStringLiteral("Desocultar todas (%1)").arg(totalHiddenCount));
                        connect(unhideAll, &QAction::triggered, this, [this]() {
                            m_hiddenPartitions.clear();
                            appsettings::setHiddenPartitions(QStringList());
                            m_showHiddenPartitions = false;
                            m_tree->setShowHiddenPartitions(false);
                            m_tree->setHiddenPartitions(m_hiddenPartitions);
                            updateSidebarMountedUnits();
                            QToolTip::showText(QCursor::pos(), QStringLiteral("Todas las particiones están visibles"), this, QRect(), 2500);
                        });
                    }
                    menu.addSeparator();
                }
                QAction *refresh = menu.addAction(QIcon(iconPixmap(QStringLiteral("i-sort"), pal().dim, 16)), QStringLiteral("Actualizar"));
                connect(refresh, &QAction::triggered, this, [this]() { refreshDevices(); });
                menu.exec(globalPos);
            });

    connect(m_dock, &DockBar::backClicked, this, [this]() {
        if (m_histIndex > 0) {
            --m_histIndex;
            applyLocation();
        }
    });
    connect(m_dock, &DockBar::forwardClicked, this, [this]() {
        if (m_histIndex < m_history.size() - 1) {
            ++m_histIndex;
            applyLocation();
        }
    });
    connect(m_dock, &DockBar::upClicked, this, &MainWindow::goUp);
    connect(m_dock, &DockBar::rootClicked, this, [this]() { navigate(rootLocation()); });
    connect(m_dock, &DockBar::treeClicked, this, [this]() {
        const auto &cur = m_history[m_histIndex];
        if (cur.type != Location::Root)
            navigate(rootLocation());
    });
    connect(m_dock, &DockBar::gridClicked, this, [this]() {
        const auto &cur = m_history[m_histIndex];
        if (cur.type == Location::Root && m_hasLastFolder)
            navigate(m_lastFolder);
        else if (cur.type == Location::Root)
            goQuick(QStringLiteral("inicio"));
    });
    connect(m_dock, &DockBar::pathEntered, this, [this](const QString &text) {
        QString path = text.trimmed();
        if (isRemoteUrl(path)) {
            const QUrl u(path);
            if (u.isValid()) {
                navigate(urlLocation(u));
                return;
            }
        }
        if (path.startsWith(QLatin1String("~/")))
            path = QDir::homePath() + path.mid(1);
        else if (path == QLatin1String("~"))
            path = QDir::homePath();
        if (path.startsWith(QLatin1String("file://")))
            path = QUrl(path).toLocalFile();
        path = QDir::cleanPath(path);
        if (!QDir(path).exists()) {
            QToolTip::showText(QCursor::pos(), QStringLiteral("No existe la carpeta: %1").arg(path));
            return;
        }
        navigate(folderLocation(path));
    });
    connect(m_dock, &DockBar::searchChanged, this, [this](const QString &text) {
        const auto &cur = m_history[m_histIndex];
        if (cur.type == Location::Folder && !cur.trashPage)
            m_folder->setFilter(text);
    });

    connect(m_folder, &FolderView::folderActivated, this, [this](const QString &path) {
        if (isRemoteUrl(path))
            navigate(urlLocation(QUrl(path)));
        else
            navigate(folderLocation(path));
    });
    connect(m_folder, &FolderView::fileActivated, this, [this](const QString &path) {
        if (isRemoteUrl(path)) {
            auto *job = new KIO::OpenUrlJob(QUrl(path), this);
            job->start();
            return;
        }
        if (IsoManager::isIsoPath(path)) {
            openIsoPath(path);
            return;
        }
        const QUrl url = QUrl::fromLocalFile(path);
        KRecentDocument::add(url);
        QDesktopServices::openUrl(url);
    });
    connect(m_folder, &FolderView::contextMenuRequested, this, &MainWindow::showContextMenu);
    connect(m_folder, &FolderView::dropRequested, this, [this](const QList<QUrl> &urls, const QString &destPath, bool move) {
        if (urls.isEmpty() || destPath.isEmpty())
            return;
        spawnTransfer(urls, QUrl::fromLocalFile(destPath), move, false);
    });
    connect(m_transfer, &TransferEngine::transferStarted, this, [this](const TransferInfo &info) {
        m_transferInfos.insert(info.id, info);
        if (m_transferMonitor)
            m_transferMonitor->raise();
    });
    connect(m_transfer, &TransferEngine::transferFinished, this, [this](int id, bool ok, const QString &) {
        const TransferInfo info = m_transferInfos.take(id);
        if (!ok || m_history.isEmpty())
            return;
        const Location &cur = m_history[m_histIndex];
        if (cur.type != Location::Folder || cur.specialEmpty || cur.path.isEmpty())
            return;
        const QString currentPath = QDir::cleanPath(cur.path);
        const QString destPath = info.destination.isLocalFile() ? QDir::cleanPath(info.destination.toLocalFile()) : QString();
        if (info.type == TransferInfo::Type::Move || info.type == TransferInfo::Type::Duplicate
            || info.type == TransferInfo::Type::Delete || info.type == TransferInfo::Type::Trash || destPath == currentPath)
            reloadCurrentFolder();
    });

    m_options = new OptionsPanel(central);
    m_options->setGeometry(central->rect());
    connect(m_options, &OptionsPanel::styleSelected, this, &MainWindow::applyStyle);
    connect(m_options, &OptionsPanel::opacityChanged, this, [this](int percent) {
        setOpacityPercentForStyle(currentStyle(), percent);
        saveSettings();
        setWindowPalette();
        applyWindowEffects();
        if (m_options)
            m_options->update();
    });
    connect(m_options, &OptionsPanel::accentSelected, this, [this](const QColor &color) {
        setCustomAccent(color);
        saveSettings();
        setWindowPalette();
        applyWindowEffects();
        if (m_options)
            m_options->update();
    });
    connect(m_options, &OptionsPanel::systemAccentRequested, this, [this]() {
        useSystemAccent();
        saveSettings();
        setWindowPalette();
        applyWindowEffects();
        if (m_options)
            m_options->update();
    });
    connect(m_options, &OptionsPanel::viewSettingsChanged, this, [this]() {
        if (m_folder)
            m_folder->setIconSizePx(appsettings::iconSizePx());
        const auto &cur = m_history[m_histIndex];
        if (cur.type == Location::Folder && !cur.specialEmpty && !cur.trashPage && !cur.path.isEmpty())
            startListing(QUrl::fromLocalFile(cur.path));
    });
    connect(m_options, &OptionsPanel::generalSettingsChanged, this, [this]() {
        if (m_trashView) {
            m_trashView->setConfirmDelete(appsettings::confirmDelete());
            m_trashView->setConfirmEmpty(appsettings::confirmEmptyTrash());
        }
    });
}

void MainWindow::updateSidebarMountedUnits()
{
    if (!m_sidebar)
        return;
    // Unidades montadas (sistema + externas USB) con espacio usado/restante para la sidebar.
    // Respeta las particiones ocultas: si el usuario ocultó una, desaparece también de acá.
    QVector<MountedUnit> units;
    auto addDiskUnits = [&](const QVector<DiskInfo> &disks, const QString &unitIcon) {
        for (const DiskInfo &d : disks) {
            for (const PartitionInfo &p : d.parts) {
                if (m_hiddenPartitions.contains(partitionKey(p)))
                    continue;
                if (p.mounts.isEmpty())
                    continue;
                const QString mountPath = p.mounts.contains(QStringLiteral("/")) ? QStringLiteral("/") : p.mounts.first();
                bool dup = false;
                for (const MountedUnit &u : units) {
                    if (u.mountPath == mountPath) {
                        dup = true;
                        break;
                    }
                }
                if (dup)
                    continue;
                const QStorageInfo si(mountPath);
                if (!si.isValid() || !si.isReady() || si.bytesTotal() <= 0)
                    continue;
                MountedUnit u;
                u.mountPath = mountPath;
                u.fs = p.fs;
                u.dev = p.dev;
                u.iconName = unitIcon;
                u.label = partitionDisplayLabel(p);
                if (u.label.isEmpty())
                    u.label = p.dev;
                u.totalBytes = qulonglong(si.bytesTotal());
                u.freeBytes = qulonglong(si.bytesAvailable());
                units.append(u);
            }
        }
    };
    addDiskUnits(m_snap.internal, QStringLiteral("i-drive"));
    addDiskUnits(m_snap.externalUsb, QStringLiteral("i-usb"));
    m_sidebar->setMountedUnits(units);
}

void MainWindow::updateVirtualMedia()
{
    const QVector<IsoMount> mounts = m_isos ? m_isos->mounts() : QVector<IsoMount>();
    if (m_sidebar)
        m_sidebar->setVirtualMedia(mounts);
    if (m_tree)
        m_tree->setVirtualMedia(mounts);
}

void MainWindow::refreshDevices()
{
    m_snap = queryDevices();
    m_tree->setSnapshot(m_snap);
    m_sidebar->setSnapshot(m_snap);

    updateSidebarMountedUnits();
    updateVirtualMedia();

    if (m_trashManager && m_stack && m_trashPage >= 0 && m_stack->currentIndex() == m_trashPage)
        m_trashManager->sync();
}

void MainWindow::setWindowPalette()
{
    applyAppPalette();
    if (m_dock)
        m_dock->refreshTheme();
    if (m_sidebar)
        m_sidebar->update();
    if (m_tree)
        m_tree->update();
    if (m_folder)
        m_folder->update();
    if (m_transferMonitor)
        m_transferMonitor->update();
    if (m_trashView)
        m_trashView->update();
}

void MainWindow::applyStyle(int index)
{
    Style s = Style::Blur;
    switch (index) {
    case 0:
        s = Style::Light;
        break;
    case 1:
        s = Style::Dark;
        break;
    case 2:
        s = Style::Translucent;
        break;
    default:
        s = Style::Blur;
        break;
    }
    theme::setCurrentStyle(s);
    theme::saveSettings();
    setWindowPalette();
    applyWindowEffects();
    if (m_options)
        m_options->update();
}

void MainWindow::applyWindowEffects()
{
    if (!windowHandle())
        return;
    const QString platform = QGuiApplication::platformName();
    if (platform == QLatin1String("offscreen") || platform == QLatin1String("minimal"))
        return;
    const bool blur = currentStyle() == Style::Blur;
    KWindowEffects::enableBlurBehind(windowHandle(), blur);
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    applyWindowEffects();
    QTimer::singleShot(0, this, &MainWindow::applyWindowEffects);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    if (m_options && centralWidget()) {
        const QRect r = centralWidget()->rect();
        if (m_options->geometry() != r)
            m_options->setGeometry(r);
    }
    if (m_transferMonitor)
        m_transferMonitor->reposition();
}

MainWindow::Location MainWindow::rootLocation() const
{
    Location loc;
    loc.type = Location::Root;
    loc.title = QStringLiteral("Este Equipo");
    loc.crumb = QStringLiteral("Este Equipo");
    loc.sidebarKey = QStringLiteral("root");
    return loc;
}

MainWindow::Location MainWindow::folderLocation(const QString &rawPath, const QString &sidebarKey,
                                                const QString &titleOverride, const QString &subOverride) const
{
    Location loc;
    loc.type = Location::Folder;
    QString path = rawPath;
    if (path.startsWith(QLatin1String("file://")))
        path = QUrl(path).toLocalFile();
    path = QDir::cleanPath(path);
    if (path.size() > 1 && path.endsWith(QLatin1Char('/')))
        path.chop(1);
    loc.path = path;
    const QFileInfo fi(path);
    const QString base = fi.fileName().isEmpty() ? path : fi.fileName();
    loc.title = titleOverride.isEmpty() ? base : titleOverride;
    loc.crumb = loc.title;
    loc.sub = subOverride.isEmpty() ? QStringLiteral("Carpeta") : subOverride;
    loc.sidebarKey = sidebarKey;
    return loc;
}

MainWindow::Location MainWindow::quickLocation(const QString &key) const
{
    if (key == QLatin1String("root"))
        return rootLocation();
    if (key == QLatin1String("recientes")) {
        Location loc;
        loc.type = Location::Folder;
        loc.title = QStringLiteral("Recientes");
        loc.crumb = loc.title;
        loc.sub = QStringLiteral("Últimos archivos abiertos");
        loc.sidebarKey = key;
        return loc;
    }
    if (key == QLatin1String("papelera")) {
        Location loc;
        loc.type = Location::Folder;
        loc.title = QStringLiteral("Papelera");
        loc.crumb = loc.title;
        loc.sub = QStringLiteral("Sistema y discos externos");
        loc.sidebarKey = key;
        loc.trashPage = true;
        return loc;
    }

    const QString home = QDir::homePath();
    // Resuelve una carpeta XDG; si user-dirs.dirs apunta a $HOME (config rota) o no
    // existe, cae a las carpetas localizadas existentes (Descargas, Documentos, ...).
    auto resolveDir = [&](QStandardPaths::StandardLocation loc, const QStringList &fallbacks) {
        const QString stdPath = QStandardPaths::writableLocation(loc);
        const bool pointsHome = stdPath.isEmpty() || QDir::cleanPath(stdPath) == QDir::cleanPath(home);
        if (!pointsHome && QFileInfo(stdPath).isDir())
            return stdPath;
        for (const QString &name : fallbacks) {
            const QString cand = QDir(home).filePath(name);
            if (QFileInfo(cand).isDir())
                return cand;
        }
        if (!pointsHome && !stdPath.isEmpty())
            return stdPath;
        return home;
    };

    struct QuickDef {
        const char *key;
        const char *title;
    };
    static const QuickDef defs[] = {
        {"inicio", "Inicio"},
        {"documentos", "Documentos"},
        {"descargas", "Descargas"},
        {"imagenes", "Imágenes"},
        {"musica", "Música"},
        {"videos", "Videos"},
    };
    for (const auto &d : defs) {
        if (key != QLatin1String(d.key))
            continue;
        const QString k = QString::fromLatin1(d.key);
        QString path;
        if (k == QLatin1String("inicio"))
            path = home;
        else if (k == QLatin1String("documentos"))
            path = resolveDir(QStandardPaths::DocumentsLocation, {QStringLiteral("Documentos"), QStringLiteral("Documents")});
        else if (k == QLatin1String("descargas"))
            path = resolveDir(QStandardPaths::DownloadLocation, {QStringLiteral("Descargas"), QStringLiteral("Downloads")});
        else if (k == QLatin1String("imagenes"))
            path = resolveDir(QStandardPaths::PicturesLocation, {QStringLiteral("Imágenes"), QStringLiteral("Imagenes"), QStringLiteral("Pictures")});
        else if (k == QLatin1String("musica"))
            path = resolveDir(QStandardPaths::MusicLocation, {QStringLiteral("Música"), QStringLiteral("Musica"), QStringLiteral("Music")});
        else if (k == QLatin1String("videos"))
            path = resolveDir(QStandardPaths::MoviesLocation, {QStringLiteral("Vídeos"), QStringLiteral("Videos"), QStringLiteral("Movies")});
        return folderLocation(path, key, QString::fromUtf8(d.title), QStringLiteral("Carpeta"));
    }
    return rootLocation();
}

void MainWindow::goQuick(const QString &key)
{
    if (key == QLatin1String("root")) {
        navigate(rootLocation());
        return;
    }
    if (key.startsWith(QLatin1String("pin:"))) {
        const QString path = key.mid(4);
        QString label;
        for (const PinnedEntry &e : appsettings::pinnedEntries()) {
            if (QDir::cleanPath(e.path) == QDir::cleanPath(path)) {
                label = e.label;
                break;
            }
        }
        if (QFileInfo(path).isDir()) {
            navigate(folderLocation(path, key, label));
        } else if (QFileInfo(path).exists()) {
            const QUrl url = QUrl::fromLocalFile(path);
            KRecentDocument::add(url);
            QDesktopServices::openUrl(url);
        } else {
            QToolTip::showText(QCursor::pos(), QStringLiteral("No existe: %1").arg(path));
        }
        return;
    }
    navigate(quickLocation(key));
}

MainWindow::Location MainWindow::urlLocation(const QUrl &url, const QString &titleOverride, const QString &subOverride) const
{
    Location loc;
    loc.type = Location::Folder;
    loc.remote = true;
    loc.url = url;
    QString title = titleOverride;
    if (title.isEmpty()) {
        title = url.fileName();
        if (title.isEmpty())
            title = url.scheme().toUpper();
    }
    loc.title = title;
    loc.crumb = title;
    loc.sub = subOverride.isEmpty() ? QStringLiteral("Ubicación remota") : subOverride;
    return loc;
}

void MainWindow::openTreeUrl(const QString &url, const QString &title)
{
    const QUrl u(url);
    if (!u.isValid())
        return;
    navigate(urlLocation(u, title, QStringLiteral("Dispositivo MTP")));
}

bool MainWindow::spawnTransfer(const QList<QUrl> &sources, const QUrl &destDir, bool move, bool clearClipboard)
{
    if (sources.isEmpty() || !destDir.isValid() || destDir.isEmpty()) {
        QToolTip::showText(QCursor::pos(), QStringLiteral("No hay archivos para transferir"));
        return false;
    }
    QString exe = QCoreApplication::applicationDirPath() + QStringLiteral("/archivos-transfer");
    if (!QFileInfo(exe).isExecutable())
        exe = QStandardPaths::findExecutable(QStringLiteral("archivos-transfer"));
    if (exe.isEmpty()) {
        QToolTip::showText(QCursor::pos(), QStringLiteral("No se encontró el ejecutable archivos-transfer"), this, QRect(), 6000);
        return false;
    }
    QStringList args;
    args << QStringLiteral("--op") << (move ? QStringLiteral("move") : QStringLiteral("copy"))
         << QStringLiteral("--dest") << destDir.toString(QUrl::FullyEncoded);
    if (clearClipboard)
        args << QStringLiteral("--clear-clipboard");
    args << QStringLiteral("--");
    for (const QUrl &u : sources)
        args << u.toString(QUrl::FullyEncoded);
    if (!QProcess::startDetached(exe, args)) {
        QToolTip::showText(QCursor::pos(), QStringLiteral("No se pudo iniciar la ventana de transferencia"), this, QRect(), 6000);
        return false;
    }
    return true;
}

bool MainWindow::spawnDeleteOp(bool trash, const QStringList &paths)
{
    if (paths.isEmpty())
        return false;
    QString exe = QCoreApplication::applicationDirPath() + QStringLiteral("/archivos-transfer");
    if (!QFileInfo(exe).isExecutable())
        exe = QStandardPaths::findExecutable(QStringLiteral("archivos-transfer"));
    if (exe.isEmpty())
        return false;
    QStringList args;
    args << QStringLiteral("--op") << (trash ? QStringLiteral("trash") : QStringLiteral("delete")) << QStringLiteral("--");
    for (const QString &p : paths) {
        if (p.isEmpty() || isRemoteUrl(p))
            continue;
        args << QUrl::fromLocalFile(p).toString(QUrl::FullyEncoded);
    }
    if (args.size() <= 3)
        return false;
    return QProcess::startDetached(exe, args);
}

void MainWindow::openMountPath(const QString &path)
{
    if (m_isos) {
        for (const IsoMount &im : m_isos->mounts()) {
            if (im.mountPoint == path) {
                Location loc = folderLocation(path, QString(), im.name, QStringLiteral("ISO montado en solo lectura · %1").arg(path));
                loc.crumb = loc.title;
                navigate(loc);
                return;
            }
        }
    }
    QString title, sub;
    for (const auto &disk : m_snap.internal) {
        for (const auto &p : disk.parts) {
            if (p.mounts.contains(path)) {
                title = partitionDisplayLabel(p);
                if (title.isEmpty())
                    title = p.dev;
                sub = QStringLiteral("Montado en %1 · %2 · %3").arg(p.mounts.join(QStringLiteral(", ")), p.fs, formatSize(p.sizeBytes));
                break;
            }
        }
    }
    for (const auto &disk : m_snap.externalUsb) {
        for (const auto &p : disk.parts) {
            if (p.mounts.contains(path)) {
                title = partitionDisplayLabel(p);
                if (title.isEmpty())
                    title = p.dev;
                sub = QStringLiteral("Montado en %1 · %2 · %3").arg(p.mounts.join(QStringLiteral(", ")), p.fs, formatSize(p.sizeBytes));
                break;
            }
        }
    }
    Location loc = folderLocation(path, QString(), title.isEmpty() ? QFileInfo(path).fileName() : title, sub);
    loc.crumb = loc.title;
    navigate(loc);
}

void MainWindow::openIsoPath(const QString &isoPath)
{
    if (!m_isos || isoPath.isEmpty())
        return;
    const bool wasMounted = m_isos->isMounted(isoPath);
    QString err;
    const QString mountPoint = m_isos->mountIso(isoPath, &err);
    if (mountPoint.isEmpty()) {
        const QString detail = err.isEmpty() ? QStringLiteral("error desconocido") : err;
        QToolTip::showText(QCursor::pos(), QStringLiteral("No se pudo montar el ISO: %1").arg(detail), this, QRect(), 8000);
        return;
    }
    QString name;
    for (const IsoMount &im : m_isos->mounts()) {
        if (im.mountPoint == mountPoint) {
            name = im.name;
            break;
        }
    }
    if (name.isEmpty()) {
        const QFileInfo fi(isoPath);
        name = (fi.suffix().compare(QLatin1String("iso"), Qt::CaseInsensitive) == 0 && !fi.completeBaseName().isEmpty())
            ? fi.completeBaseName()
            : fi.fileName();
    }
    Location loc = folderLocation(mountPoint, QString(), name, QStringLiteral("ISO montado en solo lectura · %1").arg(mountPoint));
    loc.crumb = name;
    navigate(loc);
    if (!wasMounted)
        QToolTip::showText(QCursor::pos(), QStringLiteral("ISO montado en solo lectura · %1").arg(mountPoint), this, QRect(), 3500);
}

void MainWindow::unmountIsoInteractive(const QString &isoPath)
{
    if (!m_isos || isoPath.isEmpty())
        return;
    const QString mountPoint = m_isos->mountPointFor(isoPath);
    QString err;
    if (!m_isos->unmountIso(isoPath, &err)) {
        const QString detail = err.isEmpty() ? QStringLiteral("error desconocido") : err;
        QToolTip::showText(QCursor::pos(), QStringLiteral("No se pudo desmontar el ISO: %1").arg(detail), this, QRect(), 8000);
        return;
    }
    bool wasInside = false;
    if (!mountPoint.isEmpty() && !m_history.isEmpty() && m_histIndex >= 0 && m_histIndex < m_history.size()) {
        const Location &cur = m_history[m_histIndex];
        if (cur.type == Location::Folder && !cur.remote && !cur.specialEmpty
            && (cur.path == mountPoint || cur.path.startsWith(mountPoint + QLatin1Char('/'))))
            wasInside = true;
    }
    if (wasInside) {
        const QString isoDir = QFileInfo(isoPath).absolutePath();
        if (QFileInfo(isoDir).isDir())
            navigate(folderLocation(isoDir));
        else
            navigate(rootLocation());
    }
    updateVirtualMedia();
    QToolTip::showText(QCursor::pos(),
                       wasInside ? QStringLiteral("ISO desmontado · volviste a la carpeta del ISO")
                                 : QStringLiteral("ISO desmontado"),
                       this, QRect(), 3500);
}

QMenu *MainWindow::createIsoMediaMenu(const QString &isoPath, const QString &mountPoint)
{
    auto *menu = new RoundedMenu(this);
    ContextMenu::applyMenuStyle(*menu);
    QAction *open = menu->addAction(QIcon(iconPixmap(QStringLiteral("i-folder"), pal().fileFolder, 16)),
                                    QStringLiteral("Abrir"));
    connect(open, &QAction::triggered, this, [this, mountPoint]() { openMountPath(mountPoint); });
    QAction *unmount = menu->addAction(QIcon(iconPixmap(QStringLiteral("i-dvd"), pal().dim, 16)),
                                       QStringLiteral("Desmontar"));
    connect(unmount, &QAction::triggered, this, [this, isoPath]() { unmountIsoInteractive(isoPath); });
    menu->addSeparator();
    QAction *copy = menu->addAction(QIcon(iconPixmap(QStringLiteral("i-file"), pal().dim, 16)),
                                    QStringLiteral("Copiar ubicación"));
    connect(copy, &QAction::triggered, this, [mountPoint]() {
        QApplication::clipboard()->setText(mountPoint);
    });
    return menu;
}

void MainWindow::showIsoMediaMenu(const QPoint &globalPos, const QString &isoPath, const QString &mountPoint)
{
    QMenu *menu = createIsoMediaMenu(isoPath, mountPoint);
    menu->exec(globalPos);
    menu->deleteLater();
}

void MainWindow::openPage(const QString &key)
{
    if (!key.isEmpty())
        goQuick(key);
}

void MainWindow::openOptions(int tab)
{
    if (m_options && centralWidget()) {
        m_options->setGeometry(centralWidget()->rect());
        if (tab >= 0)
            m_options->setTabIndex(tab);
        m_options->openPanel();
    }
}

void MainWindow::openInitialPath(const QString &path)
{
    openUris(QStringList{path}, false);
}

void MainWindow::openUris(const QStringList &args, bool select)
{
    if (args.isEmpty())
        return;
    QStringList selectPaths;
    QString selectParent;
    QString dirToOpen;
    bool pageOpened = false;
    bool remoteOpened = false;

    for (const QString &raw : args) {
        if (raw.isEmpty())
            continue;
        QUrl u;
        if (raw.startsWith(QLatin1Char('/')))
            u = QUrl::fromLocalFile(raw);
        else if (raw.contains(QLatin1String(":/")))
            u = QUrl(raw);
        else
            u = QUrl::fromLocalFile(raw);
        const QString scheme = u.scheme().toLower();
        if (scheme == QLatin1String("trash")) {
            if (!pageOpened && selectPaths.isEmpty() && dirToOpen.isEmpty()) {
                openPage(QStringLiteral("papelera"));
                pageOpened = true;
            }
            continue;
        }
        if (scheme == QLatin1String("recentlyused")) {
            if (!pageOpened && selectPaths.isEmpty() && dirToOpen.isEmpty()) {
                openPage(QStringLiteral("recientes"));
                pageOpened = true;
            }
            continue;
        }
        if (u.isLocalFile()) {
            const QString p = QDir::cleanPath(u.toLocalFile());
            if (p.isEmpty())
                continue;
            const QFileInfo fi(p);
            if (select) {
                const QString parent = QDir::cleanPath(fi.absolutePath());
                if (selectParent.isEmpty())
                    selectParent = parent;
                if (parent == selectParent)
                    selectPaths << p;
            } else if (fi.isDir()) {
                if (dirToOpen.isEmpty() && !pageOpened)
                    dirToOpen = p;
            } else {
                // Archivo suelto: abrir su carpeta y seleccionarlo.
                const QString parent = QDir::cleanPath(fi.absolutePath());
                if (selectParent.isEmpty())
                    selectParent = parent;
                if (parent == selectParent)
                    selectPaths << p;
            }
            continue;
        }
        if (u.isValid() && !scheme.isEmpty()) {
            if (!remoteOpened && !pageOpened && selectPaths.isEmpty() && dirToOpen.isEmpty()) {
                navigate(urlLocation(u));
                remoteOpened = true;
            }
        }
    }

    if (!selectPaths.isEmpty()) {
        m_pendingSelectPaths = selectPaths;
        const bool alreadyThere = !m_history.isEmpty() && m_histIndex >= 0 && m_histIndex < m_history.size()
            && m_history.at(m_histIndex).type == Location::Folder && !m_history.at(m_histIndex).specialEmpty
            && !m_history.at(m_histIndex).remote && !m_history.at(m_histIndex).trashPage
            && QDir::cleanPath(m_history.at(m_histIndex).path) == selectParent;
        if (alreadyThere)
            applyLocation();
        else
            navigate(folderLocation(selectParent));
        return;
    }
    if (!dirToOpen.isEmpty())
        navigate(folderLocation(dirToOpen));
}

void MainWindow::showPropertiesForUris(const QStringList &uris)
{
    QStringList paths;
    for (const QString &raw : uris) {
        if (raw.isEmpty())
            continue;
        QUrl u = raw.startsWith(QLatin1Char('/')) ? QUrl::fromLocalFile(raw)
                                                   : (raw.contains(QLatin1String(":/")) ? QUrl(raw) : QUrl::fromLocalFile(raw));
        if (u.isLocalFile()) {
            const QString p = QDir::cleanPath(u.toLocalFile());
            if (QFileInfo::exists(p))
                paths << p;
        }
    }
    if (paths.isEmpty())
        return;
    const QString first = paths.first();
    const QString parent = QDir::cleanPath(QFileInfo(first).absolutePath());
    if (m_folder)
        m_folder->selectPaths(paths);
    const bool alreadyThere = !m_history.isEmpty() && m_histIndex >= 0 && m_histIndex < m_history.size()
        && m_history.at(m_histIndex).type == Location::Folder && !m_history.at(m_histIndex).specialEmpty
        && !m_history.at(m_histIndex).remote && !m_history.at(m_histIndex).trashPage
        && QDir::cleanPath(m_history.at(m_histIndex).path) == parent;
    if (!alreadyThere) {
        m_pendingSelectPaths = paths;
        navigate(folderLocation(parent));
    }
    PropertiesDialog::showFor(paths, this);
}

void MainWindow::applyPendingSelection()
{
    if (m_pendingSelectPaths.isEmpty())
        return;
    const QString folder = currentFolderPath();
    QStringList here;
    if (!folder.isEmpty()) {
        const QString cleanFolder = QDir::cleanPath(folder);
        for (const QString &p : m_pendingSelectPaths) {
            if (QDir::cleanPath(QFileInfo(p).absolutePath()) == cleanFolder)
                here << p;
        }
    }
    m_pendingSelectPaths.clear();
    if (!here.isEmpty() && m_folder)
        m_folder->selectPaths(here);
}

void MainWindow::navigate(const Location &loc, bool push)
{
    if (push) {
        m_history = m_history.mid(0, m_histIndex + 1);
        m_history.append(loc);
        m_histIndex = int(m_history.size()) - 1;
    } else {
        m_history[m_histIndex] = loc;
    }
    applyLocation();
}

void MainWindow::goUp()
{
    const Location &cur = m_history[m_histIndex];
    if (cur.type == Location::Root)
        return;
    if (cur.remote && cur.url.isValid()) {
        QString p = cur.url.path();
        while (p.size() > 1 && p.endsWith(QLatin1Char('/')))
            p.chop(1);
        const int idx = p.lastIndexOf(QLatin1Char('/'));
        if (idx <= 0) {
            navigate(rootLocation());
            return;
        }
        QUrl parent = cur.url;
        parent.setPath(p.left(idx));
        const QString title = p.left(idx).section(QLatin1Char('/'), -1);
        navigate(urlLocation(parent, title, QStringLiteral("Dispositivo MTP")));
        return;
    }
    if (cur.specialEmpty || cur.path.isEmpty()) {
        navigate(rootLocation());
        return;
    }
    const QFileInfo fi(cur.path);
    const QString parent = fi.absolutePath();
    if (parent == cur.path || parent.isEmpty())
        navigate(rootLocation());
    else
        navigate(folderLocation(parent));
}

void MainWindow::cancelListing()
{
    if (m_listJob) {
        m_listJob->kill();
        m_listJob = nullptr;
    }
    m_pendingItems.clear();
}

void MainWindow::startListing(const QUrl &url)
{
    cancelListing();
    if (url.isLocalFile() && !QFileInfo(url.toLocalFile()).isDir()) {
        m_folder->setHeader(m_history[m_histIndex].title, m_history[m_histIndex].sub);
        m_folder->setEmpty(QStringLiteral("i-folder"), QStringLiteral("No se pudo abrir la carpeta"), url.toLocalFile());
        return;
    }
    m_folder->setEmpty(QStringLiteral("i-folder"), QStringLiteral("Cargando…"),
                       url.isLocalFile() ? QStringLiteral("Leyendo la carpeta") : QStringLiteral("Conectando con %1…").arg(url.scheme().toUpper()));

    KIO::ListJob *job = KIO::listDir(url, KIO::HideProgressInfo);
    m_listJob = job;
    connect(job, &KIO::ListJob::entries, this, [this, job, url](KIO::Job *, const KIO::UDSEntryList &list) {
        if (job != m_listJob)
            return;
        for (const KIO::UDSEntry &entry : list) {
            KFileItem item(entry, url, false, true);
            const QString name = item.text();
            if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String(".."))
                continue;
            if (item.isHidden() && !appsettings::showHidden())
                continue;
            FileItemData d;
            d.name = name;
            d.path = item.url().isLocalFile() ? item.url().toLocalFile() : item.url().toString();
            d.mime = item.mimetype();
            d.iconName = item.iconName();
            d.isDir = item.isDir();
            d.size = item.size();
            d.modified = item.time(KFileItem::ModificationTime);
            m_pendingItems.append(d);
        }
    });
    connect(job, &KJob::result, this, [this, job]() {
        if (job != m_listJob)
            return;
        m_listJob = nullptr;
        if (job->error() != 0) {
            m_folder->setEmpty(QStringLiteral("i-folder"), QStringLiteral("No se pudo abrir la carpeta"), job->errorString());
            m_pendingItems.clear();
            m_pendingSelectPaths.clear();
            return;
        }
        QVector<FileItemData> items = m_pendingItems;
        m_pendingItems.clear();
        std::sort(items.begin(), items.end(), [](const FileItemData &a, const FileItemData &b) {
            if (appsettings::foldersFirst() && a.isDir != b.isDir)
                return a.isDir;
            const int cmp = QString::localeAwareCompare(normalizeForSort(a.name), normalizeForSort(b.name));
            return cmp < 0;
        });
        m_folder->setItems(items);
        applyPendingSelection();
    });
}

void MainWindow::reloadCurrentFolder()
{
    const auto &cur = m_history[m_histIndex];
    if (cur.type != Location::Folder || cur.specialEmpty || cur.trashPage)
        return;
    if (cur.remote && cur.url.isValid()) {
        m_folder->setHeader(cur.title, cur.sub);
        startListing(cur.url);
        return;
    }
    if (cur.path.isEmpty())
        return;
    m_folder->setHeader(cur.title, cur.sub);
    startListing(QUrl::fromLocalFile(cur.path));
}

void MainWindow::refreshCurrent()
{
    refreshDevices();
    const auto &cur = m_history[m_histIndex];
    if (cur.type == Location::Root)
        m_tree->update();
    else
        reloadCurrentFolder();
}

void MainWindow::updateDirectoryWatch()
{
    const auto &cur = m_history[m_histIndex];
    const QString desired = (cur.type == Location::Folder && !cur.specialEmpty && !cur.trashPage && !cur.remote && !cur.path.isEmpty()) ? cur.path : QString();
    if (desired == m_watchedPath)
        return;
    if (!m_watchedPath.isEmpty())
        KDirWatch::self()->removeDir(m_watchedPath);
    m_watchedPath = desired;
    if (!m_watchedPath.isEmpty())
        KDirWatch::self()->addDir(m_watchedPath, KDirWatch::WatchDirOnly);
}

void MainWindow::toggleHidden()
{
    appsettings::setShowHidden(!appsettings::showHidden());
    reloadCurrentFolder();
    if (m_options)
        m_options->update();
}

void MainWindow::createNewFolder()
{
    const auto &cur = m_history[m_histIndex];
    if (cur.type != Location::Folder || cur.specialEmpty || cur.path.isEmpty())
        return;
    const QDir dir(cur.path);
    if (!dir.exists())
        return;
    QString name = QStringLiteral("Nueva carpeta");
    int n = 2;
    while (dir.exists(name))
        name = QStringLiteral("Nueva carpeta %1").arg(n++);
    if (dir.mkdir(name)) {
        reloadCurrentFolder();
        QToolTip::showText(QCursor::pos(), QStringLiteral("Carpeta creada: %1").arg(name));
    }
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::ActivationChange && isActiveWindow())
        m_refreshTimer.start();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_isos)
        m_isos->unmountAll();
    QSettings().setValue(QStringLiteral("window/geometry"), saveGeometry());
    QMainWindow::closeEvent(event);
}

QString MainWindow::currentFolderPath() const
{
    if (m_history.isEmpty())
        return QString();
    const Location &cur = m_history[m_histIndex];
    if (cur.type == Location::Folder && !cur.specialEmpty && !cur.trashPage && cur.sidebarKey != QLatin1String("recientes"))
        return cur.path;
    return QString();
}

void MainWindow::showContextMenu(const QPoint &globalPos, bool onItem, const QString &itemPath, bool itemIsDir)
{
    if (!m_contextMenu || !m_folder)
        return;
    ContextMenu::State st;
    st.onItem = onItem;
    st.itemIsDir = itemIsDir;
    const QString folder = currentFolderPath();
    st.isVirtual = folder.isEmpty();
    if (onItem) {
        st.selectedPaths = m_folder->selectedPaths();
        if (st.selectedPaths.isEmpty() && !itemPath.isEmpty())
            st.selectedPaths = QStringList{itemPath};
        if (st.selectedPaths.size() == 1) {
            const QString only = st.selectedPaths.first();
            st.itemIsDir = (only == itemPath) ? itemIsDir : QFileInfo(only).isDir();
            if (!st.itemIsDir && !isRemoteUrl(only) && IsoManager::isIsoPath(only)) {
                st.isoSelected = true;
                st.isoMounted = m_isos && m_isos->isMounted(only);
            }
        }
        st.canPaste = m_transfer && m_transfer->canPaste();
        if (!st.isVirtual && st.itemIsDir && st.selectedPaths.size() == 1 && !isRemoteUrl(st.selectedPaths.first())) {
            st.canPin = true;
            st.pinned = appsettings::isPinned(st.selectedPaths.first());
        }
    } else {
        st.canPaste = m_transfer && m_transfer->canPaste() && !st.isVirtual;
        if (!st.isVirtual && !folder.isEmpty()) {
            st.canPin = true;
            st.pinned = appsettings::isPinned(folder);
        }
    }
    const std::optional<FileAction> action = m_contextMenu->execAt(this, st, globalPos);
    if (!action || *action == FileAction::None)
        return;
    if (*action == FileAction::Open && onItem && st.selectedPaths.size() == 1 && isRemoteUrl(st.selectedPaths.first())) {
        const QUrl u(st.selectedPaths.first());
        if (itemPath == st.selectedPaths.first() && itemIsDir)
            navigate(urlLocation(u));
        else {
            auto *job = new KIO::OpenUrlJob(u, this);
            job->start();
        }
        return;
    }
    handleFileAction(*action, onItem, itemPath);
}

void MainWindow::openBatchRenameDialog(const QStringList &paths)
{
    if (paths.isEmpty())
        return;
    if (std::any_of(paths.cbegin(), paths.cend(), [](const QString &p) { return isRemoteUrl(p); })) {
        QToolTip::showText(QCursor::pos(), QStringLiteral("Renombrar no está disponible en ubicaciones remotas"));
        return;
    }
    auto *dlg = new BatchRenameDialog(paths, this);
    connect(dlg, &QDialog::accepted, this, [this]() { reloadCurrentFolder(); });
    connect(dlg, &QDialog::finished, dlg, &QObject::deleteLater);
    dlg->open();
}

void MainWindow::openWithDialog(const QStringList &paths)
{
    if (paths.isEmpty())
        return;
    const QString path = paths.first();
    if (isRemoteUrl(path)) {
        QToolTip::showText(QCursor::pos(), QStringLiteral("Abrir con… no está disponible en ubicaciones remotas"));
        return;
    }
    const QString mime = QMimeDatabase().mimeTypeForFile(path).name();
    const KService::List services = KApplicationTrader::queryByMimeType(mime);
    RoundedMenu menu(this);
    ContextMenu::applyMenuStyle(menu);
    if (services.isEmpty()) {
        QAction *none = menu.addAction(QStringLiteral("No hay aplicaciones asociadas"));
        none->setEnabled(false);
    }
    for (const KService::Ptr &service : services) {
        QAction *act = menu.addAction(QIcon::fromTheme(service->icon()), service->name());
        connect(act, &QAction::triggered, this, [this, service, path]() {
            auto *job = new KIO::ApplicationLauncherJob(service, this);
            job->setUrls({QUrl::fromLocalFile(path)});
            job->start();
        });
    }
    menu.exec(QCursor::pos());
}

void MainWindow::handleFileAction(FileAction action, bool onItem, const QString &itemPath)
{
    if (!m_folder)
        return;
    QStringList selected;
    if (onItem) {
        selected = m_folder->selectedPaths();
        if (selected.isEmpty() && !itemPath.isEmpty())
            selected = QStringList{itemPath};
    }
    const QString folder = currentFolderPath();

    switch (action) {
    case FileAction::Open: {
        if (selected.isEmpty())
            break;
        if (selected.size() == 1) {
            const QFileInfo fi(selected.first());
            if (fi.isDir())
                navigate(folderLocation(fi.absoluteFilePath()));
            else if (IsoManager::isIsoPath(fi.absoluteFilePath()))
                openIsoPath(fi.absoluteFilePath());
            else {
                const QUrl url = QUrl::fromLocalFile(fi.absoluteFilePath());
                KRecentDocument::add(url);
                QDesktopServices::openUrl(url);
            }
        } else {
            for (const QString &p : selected) {
                const QFileInfo fi(p);
                if (!fi.isDir()) {
                    if (IsoManager::isIsoPath(fi.absoluteFilePath())) {
                        openIsoPath(fi.absoluteFilePath());
                        continue;
                    }
                    const QUrl url = QUrl::fromLocalFile(fi.absoluteFilePath());
                    KRecentDocument::add(url);
                    QDesktopServices::openUrl(url);
                }
            }
        }
        break;
    }
    case FileAction::OpenWith:
        openWithDialog(selected);
        break;
    case FileAction::Copy:
    case FileAction::Cut: {
        if (selected.isEmpty() || !m_transfer)
            break;
        QList<QUrl> urls;
        for (const QString &p : selected)
            urls.append(urlForPath(p));
        const bool cut = action == FileAction::Cut;
        m_transfer->setClipboardUrls(urls, cut);
        QToolTip::showText(QCursor::pos(), cut ? QStringLiteral("Cortado: %1 elemento(s)").arg(selected.size())
                                               : QStringLiteral("Copiado: %1 elemento(s)").arg(selected.size()));
        break;
    }
    case FileAction::Paste: {
        if (!m_transfer || !m_transfer->canPaste())
            break;
        QString dest = folder;
        if (onItem && !itemPath.isEmpty() && QFileInfo(itemPath).isDir())
            dest = QFileInfo(itemPath).absoluteFilePath();
        else if (onItem && selected.size() == 1 && QFileInfo(selected.first()).isDir())
            dest = QFileInfo(selected.first()).absoluteFilePath();
        if (dest.isEmpty())
            break;
        bool cut = false;
        const QList<QUrl> urls = m_transfer->resolvedClipboardUrls(&cut);
        if (urls.isEmpty())
            break;
        if (spawnTransfer(urls, QUrl::fromLocalFile(dest), cut, cut) && cut)
            m_transfer->forgetClipboardState();
        break;
    }
    case FileAction::Rename:
    case FileAction::BatchRename:
        if (!selected.isEmpty())
            openBatchRenameDialog(selected);
        break;
    case FileAction::CopyLocation: {
        QStringList targets = onItem ? selected : (folder.isEmpty() ? QStringList() : QStringList{folder});
        targets.removeAll(QString());
        if (targets.isEmpty())
            break;
        QApplication::clipboard()->setText(targets.join(QLatin1Char('\n')));
        QToolTip::showText(QCursor::pos(), QStringLiteral("Ruta copiada al portapapeles"));
        break;
    }
    case FileAction::MoveToTrash:
    case FileAction::Delete: {
        if (selected.isEmpty())
            break;
        if (std::any_of(selected.cbegin(), selected.cend(), [](const QString &p) { return isRemoteUrl(p); })) {
            QToolTip::showText(QCursor::pos(), QStringLiteral("Eliminar no está disponible en ubicaciones remotas"));
            break;
        }
        const bool permanent = action == FileAction::Delete;
        if (appsettings::confirmDelete()) {
            const QString text = permanent
                ? QStringLiteral("¿Eliminar permanentemente %1 elemento(s)?\nEsta acción no se puede deshacer.").arg(selected.size())
                : QStringLiteral("¿Mover %1 elemento(s) a la papelera?").arg(selected.size());
            const auto answer = QMessageBox::question(this, permanent ? QStringLiteral("Eliminar definitivamente") : QStringLiteral("Mover a la papelera"),
                                                      text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (answer != QMessageBox::Yes)
                break;
        }
        bool asyncOp = false;
        if (permanent) {
            if (spawnDeleteOp(false, selected)) {
                asyncOp = true;
            } else {
                QStringList failed;
                for (const QString &p : selected) {
                    const QFileInfo fi(p);
                    bool ok = false;
                    if (fi.isDir() && !fi.isSymLink())
                        ok = QDir(p).removeRecursively();
                    else
                        ok = QFile::remove(p);
                    if (!ok)
                        failed.append(p);
                }
                if (!failed.isEmpty())
                    QToolTip::showText(QCursor::pos(), QStringLiteral("No se pudo eliminar: %1").arg(QFileInfo(failed.first()).fileName()), this, QRect(), 6000);
                else
                    QToolTip::showText(QCursor::pos(), QStringLiteral("Eliminado(s) permanentemente"), this, QRect(), 3000);
            }
        } else {
            if (spawnDeleteOp(true, selected)) {
                asyncOp = true;
            } else {
                if (!m_trashManager)
                    break;
                QStringList errors;
                m_trashManager->moveToTrash(selected, &errors);
                if (!errors.isEmpty())
                    QToolTip::showText(QCursor::pos(), QStringLiteral("Papelera: %1").arg(errors.first()), this, QRect(), 6000);
                else
                    QToolTip::showText(QCursor::pos(), QStringLiteral("Movido a la papelera"), this, QRect(), 3000);
            }
        }
        if (!asyncOp) {
            reloadCurrentFolder();
            if (m_trashManager && m_stack && m_trashPage >= 0 && m_stack->currentIndex() == m_trashPage)
                m_trashManager->sync();
        }
        break;
    }
    case FileAction::Properties: {
        QStringList paths;
        if (onItem)
            paths = selected;
        else if (!folder.isEmpty())
            paths = QStringList{folder};
        const bool anyRemote = std::any_of(paths.cbegin(), paths.cend(), [](const QString &p) { return isRemoteUrl(p); });
        if (anyRemote)
            QToolTip::showText(QCursor::pos(), QStringLiteral("Propiedades no disponibles para ubicaciones remotas"));
        else if (!paths.isEmpty())
            PropertiesDialog::showFor(paths, this);
        break;
    }
    case FileAction::NewFolder:
        if (!folder.isEmpty())
            createNewFolder();
        break;
    case FileAction::SelectAll:
        m_folder->selectAll();
        break;
    case FileAction::Refresh:
        refreshCurrent();
        break;
    case FileAction::PinToPinned:
    case FileAction::UnpinFromPinned: {
        QString target;
        QString label;
        if (onItem) {
            if (selected.size() != 1)
                break;
            target = selected.first();
            if (isRemoteUrl(target) || !QFileInfo(target).isDir())
                break;
            label = QFileInfo(target).fileName();
        } else {
            if (folder.isEmpty())
                break;
            target = folder;
            if (!m_history.isEmpty())
                label = m_history[m_histIndex].title;
            if (label.isEmpty())
                label = QFileInfo(target).fileName();
            if (label.isEmpty())
                label = target;
        }
        if (action == FileAction::PinToPinned) {
            appsettings::addPinnedEntry(target, label, QStringLiteral("i-folder"));
            if (m_sidebar)
                m_sidebar->reloadPinned();
            QToolTip::showText(QCursor::pos(), QStringLiteral("Anclado en Pineados: %1").arg(label), this, QRect(), 2500);
        } else {
            appsettings::removePinnedEntry(target);
            if (m_sidebar)
                m_sidebar->reloadPinned();
            QToolTip::showText(QCursor::pos(), QStringLiteral("Quitado de Pineados"), this, QRect(), 2500);
        }
        break;
    }
    case FileAction::MountIso: {
        if (!onItem)
            break;
        QString target = !itemPath.isEmpty() ? itemPath : (selected.size() == 1 ? selected.first() : QString());
        if (target.isEmpty() && !selected.isEmpty())
            target = selected.first();
        if (!target.isEmpty() && !isRemoteUrl(target) && IsoManager::isIsoPath(target))
            openIsoPath(target);
        break;
    }
    case FileAction::UnmountIso: {
        if (!onItem)
            break;
        QString target = !itemPath.isEmpty() ? itemPath : (selected.size() == 1 ? selected.first() : QString());
        if (target.isEmpty() && !selected.isEmpty())
            target = selected.first();
        if (!target.isEmpty() && !isRemoteUrl(target))
            unmountIsoInteractive(target);
        break;
    }
    case FileAction::None:
        break;
    }
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Backspace && !qobject_cast<QLineEdit *>(QApplication::focusWidget())) {
        goUp();
        return;
    }
    if ((event->key() == Qt::Key_Delete) && !qobject_cast<QLineEdit *>(QApplication::focusWidget()) && m_folder && m_history[m_histIndex].type == Location::Folder) {
        const QStringList sel = m_folder->selectedPaths();
        if (!sel.isEmpty()) {
            const bool permanent = event->modifiers().testFlag(Qt::ShiftModifier);
            handleFileAction(permanent ? FileAction::Delete : FileAction::MoveToTrash, true, QString());
            return;
        }
    }
    if (event->matches(QKeySequence::SelectAll) && !qobject_cast<QLineEdit *>(QApplication::focusWidget()) && m_folder
        && m_history[m_histIndex].type == Location::Folder && !m_history[m_histIndex].trashPage) {
        m_folder->selectAll();
        return;
    }
    const bool copy = event->matches(QKeySequence::Copy);
    const bool cut = event->matches(QKeySequence::Cut);
    const bool paste = event->matches(QKeySequence::Paste);
    if ((copy || cut || paste) && m_transfer && m_folder && !m_history.isEmpty()) {
        const Location &cur = m_history[m_histIndex];
        const bool inFolder = cur.type == Location::Folder && !cur.specialEmpty && !cur.path.isEmpty();
        if (inFolder) {
            if (copy || cut) {
                const QStringList paths = m_folder->selectedPaths();
                if (!paths.isEmpty()) {
                    QList<QUrl> urls;
                    for (const QString &p : paths)
                        urls.append(QUrl::fromLocalFile(p));
                    m_transfer->setClipboardUrls(urls, cut);
                    return;
                }
            } else if (paste && m_transfer->canPaste()) {
                bool cut = false;
                const QList<QUrl> urls = m_transfer->resolvedClipboardUrls(&cut);
                if (urls.isEmpty())
                    return;
                if (spawnTransfer(urls, QUrl::fromLocalFile(cur.path), cut, cut) && cut)
                    m_transfer->forgetClipboardState();
                return;
            }
        }
    }
    QMainWindow::keyPressEvent(event);
}

void MainWindow::applyLocation()
{
    const Location loc = m_history[m_histIndex];
    const bool isRoot = loc.type == Location::Root;

    const int pageIndex = isRoot ? 0 : ((loc.trashPage && m_trashPage >= 0) ? m_trashPage : 1);
    m_stack->setCurrentIndex(pageIndex);
    m_sidebar->setActiveKey(isRoot ? QStringLiteral("root") : loc.sidebarKey);
    m_sidebar->setCurrentFolderPath((isRoot || loc.trashPage || loc.remote) ? QString() : loc.path);
    m_dock->setNavState(m_histIndex > 0, m_histIndex < m_history.size() - 1, !isRoot);
    m_dock->setCrumbs(isRoot, loc.crumb);
    m_dock->setCurrentPath(isRoot ? QString() : loc.path);
    m_dock->setViewMode(isRoot);
    m_dock->setSearchPlaceholder(isRoot ? QStringLiteral("Buscar en Este Equipo") : QStringLiteral("Buscar en %1").arg(loc.title));
    m_dock->clearSearch();

    if (isRoot) {
        cancelListing();
        updateDirectoryWatch();
        m_tree->update();
        return;
    }

    if (loc.trashPage && m_trashPage >= 0) {
        cancelListing();
        updateDirectoryWatch();
        if (m_trashView)
            m_trashView->refresh();
        if (m_trashScroll)
            m_trashScroll->verticalScrollBar()->setValue(0);
        return;
    }

    if (loc.remote && loc.url.isValid()) {
        m_lastFolder = loc;
        m_hasLastFolder = true;
        m_folder->setFilter(QString());
        m_folder->setHeader(loc.title, loc.sub);
        cancelListing();
        m_folder->setCurrentDirectory(QString());
        startListing(loc.url);
        updateDirectoryWatch();
        if (m_folderScroll)
            m_folderScroll->verticalScrollBar()->setValue(0);
        return;
    }

    if (!loc.specialEmpty && !loc.path.isEmpty()) {
        m_lastFolder = loc;
        m_hasLastFolder = true;
    }
    m_folder->setFilter(QString());
    m_folder->setHeader(loc.title, loc.sub);
    if (loc.sidebarKey == QLatin1String("recientes")) {
        cancelListing();
        m_folder->setCurrentDirectory(QString());
        QVector<FileItemData> items;
        QMimeDatabase mimeDb;
        const QList<QUrl> urls = KRecentDocument::recentUrls();
        for (const QUrl &url : urls) {
            if (!url.isLocalFile())
                continue;
            const QString path = url.toLocalFile();
            const QFileInfo fi(path);
            if (!fi.exists() || fi.isDir() || items.size() >= 60)
                continue;
            if (std::any_of(items.cbegin(), items.cend(), [&](const FileItemData &d) { return d.path == path; }))
                continue;
            FileItemData d;
            d.name = fi.fileName();
            d.path = path;
            const QMimeType recentMime = mimeDb.mimeTypeForFile(fi, QMimeDatabase::MatchExtension);
            d.mime = recentMime.name();
            d.iconName = recentMime.iconName();
            d.isDir = false;
            d.size = fi.size();
            d.modified = fi.lastModified();
            items.append(d);
        }
        if (items.isEmpty()) {
            m_folder->setEmpty(QStringLiteral("i-clock"), QStringLiteral("Sin archivos recientes"),
                               QStringLiteral("Los archivos que abras van a aparecer acá."));
        } else {
            m_folder->setItems(items);
        }
        updateDirectoryWatch();
        return;
    }
    if (loc.specialEmpty) {
        cancelListing();
        m_folder->setCurrentDirectory(QString());
        m_folder->setEmpty(loc.emptyIcon, loc.emptyTitle, loc.emptySub);
    } else {
        m_folder->setCurrentDirectory(loc.path);
        startListing(QUrl::fromLocalFile(loc.path));
    }
    if (m_folderScroll)
        m_folderScroll->verticalScrollBar()->setValue(0);
    if (m_rootScroll)
        m_rootScroll->verticalScrollBar()->setValue(0);
    updateDirectoryWatch();
}
