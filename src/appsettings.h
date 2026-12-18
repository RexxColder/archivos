#pragma once

#include <QStringList>
#include <QVector>

struct PinnedEntry {
    QString path;
    QString label;
    QString icon;
};

namespace appsettings {

bool showHidden();
void setShowHidden(bool on);

bool foldersFirst();
void setFoldersFirst(bool on);

bool confirmDelete();
void setConfirmDelete(bool on);

bool confirmEmptyTrash();
void setConfirmEmptyTrash(bool on);

int iconSizeIndex(); // 0 chico, 1 mediano, 2 grande
void setIconSizeIndex(int index);
int iconSizePx(); // 36 / 44 / 56

int sortKey(); // 0 nombre, 1 tamaño, 2 fecha
void setSortKey(int key);
bool sortAsc();
void setSortAsc(bool asc);

QStringList hiddenPartitions();
void setHiddenPartitions(const QStringList &keys);

bool sidebarQuickExpanded();
void setSidebarQuickExpanded(bool expanded);

bool sidebarPinnedExpanded();
void setSidebarPinnedExpanded(bool expanded);

bool sidebarTeamExpanded();
void setSidebarTeamExpanded(bool expanded);

// Sección "Medios virtuales" del sidebar (ISOs montados en solo lectura).
bool sidebarVirtualExpanded();
void setSidebarVirtualExpanded(bool expanded);

QVector<PinnedEntry> pinnedEntries();
void setPinnedEntries(const QVector<PinnedEntry> &entries);
bool isPinned(const QString &path);
void addPinnedEntry(const QString &path, const QString &label, const QString &icon = QString());
void removePinnedEntry(const QString &path);
void updatePinnedEntry(int index, const PinnedEntry &entry);
void movePinnedEntry(int from, int to);

} // namespace appsettings
