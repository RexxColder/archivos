#include "appsettings.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QUrl>

namespace appsettings {
namespace {
QSettings store()
{
    return QSettings(QStringLiteral("rexx"), QStringLiteral("archivos"));
}
} // namespace

bool showHidden()
{
    return store().value(QStringLiteral("settings/show_hidden"), false).toBool();
}

void setShowHidden(bool on)
{
    store().setValue(QStringLiteral("settings/show_hidden"), on);
}

bool foldersFirst()
{
    return store().value(QStringLiteral("settings/folders_first"), true).toBool();
}

void setFoldersFirst(bool on)
{
    store().setValue(QStringLiteral("settings/folders_first"), on);
}

bool confirmDelete()
{
    return store().value(QStringLiteral("settings/confirm_delete"), true).toBool();
}

void setConfirmDelete(bool on)
{
    store().setValue(QStringLiteral("settings/confirm_delete"), on);
}

bool confirmEmptyTrash()
{
    return store().value(QStringLiteral("settings/confirm_empty_trash"), true).toBool();
}

void setConfirmEmptyTrash(bool on)
{
    store().setValue(QStringLiteral("settings/confirm_empty_trash"), on);
}

int iconSizeIndex()
{
    const int v = store().value(QStringLiteral("settings/icon_size"), 1).toInt();
    return qBound(0, v, 2);
}

void setIconSizeIndex(int index)
{
    store().setValue(QStringLiteral("settings/icon_size"), qBound(0, index, 2));
}

int iconSizePx()
{
    static const int sizes[] = {36, 44, 56};
    return sizes[iconSizeIndex()];
}

int sortKey()
{
    return qBound(0, store().value(QStringLiteral("settings/sort_key"), 0).toInt(), 2);
}

void setSortKey(int key)
{
    store().setValue(QStringLiteral("settings/sort_key"), qBound(0, key, 2));
}

bool sortAsc()
{
    return store().value(QStringLiteral("settings/sort_asc"), true).toBool();
}

void setSortAsc(bool asc)
{
    store().setValue(QStringLiteral("settings/sort_asc"), asc);
}

QStringList hiddenPartitions()
{
    return store().value(QStringLiteral("settings/hidden_partitions"), QStringList()).toStringList();
}

void setHiddenPartitions(const QStringList &keys)
{
    store().setValue(QStringLiteral("settings/hidden_partitions"), keys);
}

bool sidebarQuickExpanded()
{
    return store().value(QStringLiteral("settings/sidebar_quick_expanded"), true).toBool();
}

void setSidebarQuickExpanded(bool expanded)
{
    store().setValue(QStringLiteral("settings/sidebar_quick_expanded"), expanded);
}

bool sidebarPinnedExpanded()
{
    return store().value(QStringLiteral("settings/sidebar_pinned_expanded"), true).toBool();
}

void setSidebarPinnedExpanded(bool expanded)
{
    store().setValue(QStringLiteral("settings/sidebar_pinned_expanded"), expanded);
}

bool sidebarTeamExpanded()
{
    return store().value(QStringLiteral("settings/sidebar_team_expanded"), true).toBool();
}

void setSidebarTeamExpanded(bool expanded)
{
    store().setValue(QStringLiteral("settings/sidebar_team_expanded"), expanded);
}

bool sidebarVirtualExpanded()
{
    return store().value(QStringLiteral("settings/sidebar_virtual_expanded"), true).toBool();
}

void setSidebarVirtualExpanded(bool expanded)
{
    store().setValue(QStringLiteral("settings/sidebar_virtual_expanded"), expanded);
}

QVector<PinnedEntry> pinnedEntries()
{
    QVector<PinnedEntry> out;
    const QString json = store().value(QStringLiteral("settings/pinned_entries")).toString();
    if (json.isEmpty())
        return out;
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isArray())
        return out;
    for (const QJsonValue &v : doc.array()) {
        const QJsonObject o = v.toObject();
        PinnedEntry e;
        e.path = o.value(QStringLiteral("path")).toString();
        e.label = o.value(QStringLiteral("label")).toString();
        e.icon = o.value(QStringLiteral("icon")).toString();
        if (e.path.isEmpty())
            continue;
        if (e.label.isEmpty())
            e.label = QFileInfo(e.path).fileName().isEmpty() ? e.path : QFileInfo(e.path).fileName();
        if (e.icon.isEmpty())
            e.icon = QStringLiteral("i-folder");
        out.append(e);
    }
    return out;
}

void setPinnedEntries(const QVector<PinnedEntry> &entries)
{
    QJsonArray arr;
    for (const PinnedEntry &e : entries) {
        if (e.path.isEmpty())
            continue;
        QJsonObject o;
        o.insert(QStringLiteral("path"), e.path);
        o.insert(QStringLiteral("label"), e.label);
        o.insert(QStringLiteral("icon"), e.icon.isEmpty() ? QStringLiteral("i-folder") : e.icon);
        arr.append(o);
    }
    store().setValue(QStringLiteral("settings/pinned_entries"), QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
}

static QString normalizedPinPath(const QString &path)
{
    if (path.isEmpty())
        return QString();
    QString p = path;
    if (p.startsWith(QLatin1String("file://")))
        p = QUrl(p).toLocalFile();
    return QDir::cleanPath(p);
}

bool isPinned(const QString &path)
{
    const QString norm = normalizedPinPath(path);
    for (const PinnedEntry &e : pinnedEntries()) {
        if (normalizedPinPath(e.path) == norm)
            return true;
    }
    return false;
}

void addPinnedEntry(const QString &path, const QString &label, const QString &icon)
{
    const QString norm = normalizedPinPath(path);
    if (norm.isEmpty())
        return;
    QVector<PinnedEntry> list = pinnedEntries();
    for (const PinnedEntry &e : list) {
        if (normalizedPinPath(e.path) == norm)
            return;
    }
    PinnedEntry e;
    e.path = norm;
    e.label = label.trimmed();
    if (e.label.isEmpty())
        e.label = QFileInfo(norm).fileName().isEmpty() ? norm : QFileInfo(norm).fileName();
    e.icon = icon.isEmpty() ? QStringLiteral("i-folder") : icon;
    list.append(e);
    setPinnedEntries(list);
}

void removePinnedEntry(const QString &path)
{
    const QString norm = normalizedPinPath(path);
    QVector<PinnedEntry> list = pinnedEntries();
    for (int i = list.size() - 1; i >= 0; --i) {
        if (normalizedPinPath(list.at(i).path) == norm)
            list.removeAt(i);
    }
    setPinnedEntries(list);
}

void updatePinnedEntry(int index, const PinnedEntry &entry)
{
    QVector<PinnedEntry> list = pinnedEntries();
    if (index < 0 || index >= list.size())
        return;
    PinnedEntry e = entry;
    e.path = normalizedPinPath(e.path.isEmpty() ? list.at(index).path : e.path);
    if (e.label.trimmed().isEmpty())
        e.label = QFileInfo(e.path).fileName();
    if (e.icon.isEmpty())
        e.icon = QStringLiteral("i-folder");
    list[index] = e;
    setPinnedEntries(list);
}

void movePinnedEntry(int from, int to)
{
    QVector<PinnedEntry> list = pinnedEntries();
    if (from < 0 || from >= list.size())
        return;
    to = qBound(0, to, int(list.size()) - 1);
    if (from == to)
        return;
    const PinnedEntry e = list.takeAt(from);
    list.insert(to, e);
    setPinnedEntries(list);
}

} // namespace appsettings
