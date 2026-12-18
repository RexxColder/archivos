#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

// Implementación de la interfaz D-Bus estándar org.freedesktop.FileManager1
// (la misma que expone Dolphin en /org/freedesktop/FileManager1). La usan
// navegadores, el portal OpenURI y apps KDE para "Mostrar en la carpeta",
// "Mostrar propiedades", etc.
class FileManager1Service : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.FileManager1")
public:
    explicit FileManager1Service(QObject *parent = nullptr);

    void setShowFoldersHandler(std::function<void(const QStringList &)> handler);
    void setShowItemsHandler(std::function<void(const QStringList &)> handler);
    void setShowItemPropertiesHandler(std::function<void(const QStringList &)> handler);
    void setSortOrderProvider(std::function<QPair<QString, QString>(const QString &)> provider);

    // Registra el objeto y toma el nombre org.freedesktop.FileManager1 en la
    // sesión D-Bus. Devuelve false si ya hay otro dueño (p. ej. Dolphin daemon)
    // o si falla la conexión.
    bool registerOnSessionBus();
    QString lastError() const { return m_lastError; }
    bool isRegistered() const { return m_registered; }

public:
    Q_SCRIPTABLE void ShowFolders(const QStringList &uriList, const QString &startUpId);
    Q_SCRIPTABLE void ShowItems(const QStringList &uriList, const QString &startUpId);
    Q_SCRIPTABLE void ShowItemProperties(const QStringList &uriList, const QString &startUpId);
    // role: "name"/"size"/"modified"; order: "ascending"/"descending"
    Q_SCRIPTABLE void SortOrderForUrl(const QString &url, QString &role, QString &order);

private:
    std::function<void(const QStringList &)> m_showFolders;
    std::function<void(const QStringList &)> m_showItems;
    std::function<void(const QStringList &)> m_showProperties;
    std::function<QPair<QString, QString>(const QString &)> m_sortOrder;
    bool m_registered = false;
    QString m_lastError;
};
