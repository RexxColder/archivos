#include "filemanager1.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QUrl>

namespace {
constexpr const char *kServiceName = "org.freedesktop.FileManager1";
constexpr const char *kObjectPath = "/org/freedesktop/FileManager1";
} // namespace

FileManager1Service::FileManager1Service(QObject *parent)
    : QObject(parent)
{
}

void FileManager1Service::setShowFoldersHandler(std::function<void(const QStringList &)> handler)
{
    m_showFolders = std::move(handler);
}

void FileManager1Service::setShowItemsHandler(std::function<void(const QStringList &)> handler)
{
    m_showItems = std::move(handler);
}

void FileManager1Service::setShowItemPropertiesHandler(std::function<void(const QStringList &)> handler)
{
    m_showProperties = std::move(handler);
}

void FileManager1Service::setSortOrderProvider(std::function<QPair<QString, QString>(const QString &)> provider)
{
    m_sortOrder = std::move(provider);
}

bool FileManager1Service::registerOnSessionBus()
{
    m_lastError.clear();
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        m_lastError = QStringLiteral("No hay conexión con la sesión D-Bus");
        return false;
    }
    QDBusConnectionInterface *iface = bus.interface();
    if (!iface) {
        m_lastError = QStringLiteral("La conexión D-Bus no tiene interfaz de servicios");
        return false;
    }
    if (iface->isServiceRegistered(QLatin1String(kServiceName))) {
        m_lastError = QStringLiteral("El servicio %1 ya está registrado por otro proceso").arg(QLatin1String(kServiceName));
        return false;
    }
    if (!bus.registerObject(QLatin1String(kObjectPath), this, QDBusConnection::ExportScriptableContents)) {
        m_lastError = QStringLiteral("No se pudo registrar el objeto %1").arg(QLatin1String(kObjectPath));
        return false;
    }
    if (!iface->registerService(QLatin1String(kServiceName), QDBusConnectionInterface::DontQueueService)) {
        bus.unregisterObject(QLatin1String(kObjectPath));
        m_lastError = QStringLiteral("No se pudo tomar el nombre %1").arg(QLatin1String(kServiceName));
        return false;
    }
    m_registered = true;
    return true;
}

void FileManager1Service::ShowFolders(const QStringList &uriList, const QString &)
{
    if (m_showFolders)
        m_showFolders(uriList);
}

void FileManager1Service::ShowItems(const QStringList &uriList, const QString &)
{
    if (m_showItems)
        m_showItems(uriList);
}

void FileManager1Service::ShowItemProperties(const QStringList &uriList, const QString &)
{
    if (m_showProperties)
        m_showProperties(uriList);
}

void FileManager1Service::SortOrderForUrl(const QString &url, QString &role, QString &order)
{
    Q_UNUSED(url);
    if (m_sortOrder) {
        const auto r = m_sortOrder(url);
        role = r.first;
        order = r.second;
        return;
    }
    role = QStringLiteral("name");
    order = QStringLiteral("ascending");
}
