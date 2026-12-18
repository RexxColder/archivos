#pragma once

#include <QHash>
#include <QMainWindow>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QVector>

#include "devices.h"
#include "contextmenu.h"
#include "folderview.h"
#include "transferengine.h"

class QStackedWidget;
class QScrollArea;
class Sidebar;
class StorageTree;
class DockBar;
class Stage;
class OptionsPanel;
class MountManager;
class IsoManager;
class ContextMenu;
class QMenu;
class TransferMonitor;
class TrashManager;
class TrashView;
class QPoint;
namespace KIO { class ListJob; }

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    void openInitialPath(const QString &path);
    void openIsoPath(const QString &isoPath);
    // Abre URLs/rutas (CLI, xdg-open, D-Bus FileManager1). select=true selecciona
    // los archivos/carpetas indicados dentro de su carpeta padre.
    void openUris(const QStringList &args, bool select);
    void showPropertiesForUris(const QStringList &uris);
    void openOptions(int tab = -1);
    void openPage(const QString &key);

protected:
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    struct Location {
        enum Type { Root, Folder } type = Root;
        QString path;
        QString title;
        QString sub;
        QString crumb;
        QString sidebarKey;
        bool specialEmpty = false;
        bool trashPage = false;
        bool remote = false;
        QUrl url;
        QString emptyIcon, emptyTitle, emptySub;
    };

    void setupUi();
    void refreshDevices();
    void updateSidebarMountedUnits();
    void updateVirtualMedia();
    void applyLocation();
    void navigate(const Location &loc, bool push = true);
    Location rootLocation() const;
    Location folderLocation(const QString &path, const QString &sidebarKey = QString(),
                            const QString &titleOverride = QString(), const QString &subOverride = QString()) const;
    Location quickLocation(const QString &key) const;
    void goQuick(const QString &key);
    void startListing(const QUrl &url);
    void cancelListing();
    void goUp();
    void openMountPath(const QString &path);
    // Lanza la transferencia en un proceso/ventana independiente (archivos-transfer).
    bool spawnTransfer(const QList<QUrl> &sources, const QUrl &destDir, bool move, bool clearClipboard);
    // Lanza eliminación permanente o envío a papelera en archivos-transfer (otro proceso).
    bool spawnDeleteOp(bool trash, const QStringList &paths);
    void unmountIsoInteractive(const QString &isoPath);
    QMenu *createIsoMediaMenu(const QString &isoPath, const QString &mountPoint);
    void showIsoMediaMenu(const QPoint &globalPos, const QString &isoPath, const QString &mountPoint);
    void setWindowPalette();
    void applyStyle(int index);
    void applyWindowEffects();
    void reloadCurrentFolder();
    void refreshCurrent();
    void createNewFolder();
    void toggleHidden();
    void updateDirectoryWatch();
    void applyPendingSelection();
    void showContextMenu(const QPoint &globalPos, bool onItem, const QString &itemPath, bool itemIsDir);
    void handleFileAction(FileAction action, bool onItem, const QString &itemPath);
    void openBatchRenameDialog(const QStringList &paths);
    void openWithDialog(const QStringList &paths);
    QString currentFolderPath() const;
    Location urlLocation(const QUrl &url, const QString &titleOverride = QString(), const QString &subOverride = QString()) const;
    void openTreeUrl(const QString &url, const QString &title);

    Stage *m_stage = nullptr;
    Sidebar *m_sidebar = nullptr;
    StorageTree *m_tree = nullptr;
    QScrollArea *m_rootScroll = nullptr;
    FolderView *m_folder = nullptr;
    QScrollArea *m_folderScroll = nullptr;
    QStackedWidget *m_stack = nullptr;
    DockBar *m_dock = nullptr;
    OptionsPanel *m_options = nullptr;
    MountManager *m_mounts = nullptr;
    IsoManager *m_isos = nullptr;
    ContextMenu *m_contextMenu = nullptr;
    TransferEngine *m_transfer = nullptr;
    TransferMonitor *m_transferMonitor = nullptr;
    QHash<int, TransferInfo> m_transferInfos;
    TrashManager *m_trashManager = nullptr;
    TrashView *m_trashView = nullptr;
    QScrollArea *m_trashScroll = nullptr;
    int m_trashPage = -1;

    DeviceSnapshot m_snap;
    QVector<Location> m_history;
    int m_histIndex = 0;
    Location m_lastFolder;
    bool m_hasLastFolder = false;

    QPointer<KIO::ListJob> m_listJob;
    QVector<FileItemData> m_pendingItems;
    QSet<QString> m_hiddenPartitions;
    bool m_showHiddenPartitions = false;
    QTimer m_refreshTimer;
    QTimer m_mtpTimer;
    QTimer m_watchTimer;
    QString m_watchedPath;
    QStringList m_pendingSelectPaths;

    friend class MediosVirtualesTest;
};
