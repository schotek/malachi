// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/sidebarmodel.h"

#include "core/unified.h"

namespace malachi {

namespace {

// The same row in two layouts: the same heading, or the same folder at the
// same depth. What a row shows beyond that is data that may change in place.
// Whether b belongs to the section a opens: the Favourites section, or the
// same account's.
bool sameSection(const FolderEntry &a, const FolderEntry &b) {
    return a.favourite == b.favourite && a.account.id == b.account.id;
}

bool sameRow(const FolderEntry &a, const FolderEntry &b) {
    return a.header == b.header && a.favourite == b.favourite && a.account.id == b.account.id
           && a.folder.id == b.folder.id && a.depth == b.depth;
}

} // namespace

SidebarModel::SidebarModel(QObject *parent) : QAbstractListModel(parent) {}

int SidebarModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : int(m_entries.size());
}

QVariant SidebarModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size())
        return {};
    const FolderEntry &entry = m_entries.at(index.row());
    const bool folder = !entry.header;
    switch (role) {
    case KindRole:
        return folder ? QStringLiteral("folder")
                      : entry.favourite ? QStringLiteral("favourites") : QStringLiteral("account");
    case AccountIdRole: return entry.account.id;
    case AccountKindRole: return entry.account.config.kindName;
    case BadgeRole: return entry.account.id.isEmpty() ? QString() : foldertree::accountHeaderBadge(entry.account);
    case FolderIdRole: return folder ? entry.folder.id : QString();
    case NameRole:
        return folder ? entry.folder.name
                      : entry.account.id.isEmpty() ? QString() : foldertree::accountLabel(entry.account);
    case FolderRoleRole: return folder ? entry.folder.roleName : QString();
    case ViewRole: return folder ? entry.folder.virtualName : QString();
    case UnreadRole: return folder ? entry.badge : 0;
    case TotalRole: return folder ? entry.folder.total : 0;
    case DepthRole: return entry.depth;
    case SelectableRole: return folder && entry.folder.selectable;
    case CurrentRole: return index.row() == m_current;
    case FirstRole: return index.row() == 0 || (!entry.favourite && sameSection(m_entries.constFirst(), entry));
    case FavouriteRole: return entry.favourite;
    case StarredRole: return entry.starred;
    case FoldableRole: return entry.hasChildren;
    case CollapsedRole: return entry.collapsed;
    case NestedRole: return entry.nested;
    case UnifiedRole: return entry.unified;
    case AccountNameRole: return entry.account.id.isEmpty() ? QString() : foldertree::accountLabel(entry.account);
    default: return {};
    }
}

QHash<int, QByteArray> SidebarModel::roleNames() const {
    return {
        {KindRole, "kind"},           {AccountIdRole, "accountId"},   {AccountKindRole, "accountKind"},
        {BadgeRole, "badge"},         {FolderIdRole, "folderId"},     {NameRole, "name"},
        {FolderRoleRole, "folderRole"}, {ViewRole, "view"},           {UnreadRole, "unread"},
        {TotalRole, "total"},         {DepthRole, "depth"},           {SelectableRole, "selectable"},
        {CurrentRole, "current"},     {FirstRole, "first"},           {FavouriteRole, "favourite"},
        {StarredRole, "starred"},     {FoldableRole, "foldable"},     {CollapsedRole, "collapsed"},
        {NestedRole, "nested"},       {UnifiedRole, "unified"},       {AccountNameRole, "accountName"},
    };
}

void SidebarModel::setEntries(const QList<FolderEntry> &entries) {
    bool same = entries.size() == m_entries.size();
    for (qsizetype i = 0; same && i < entries.size(); ++i)
        same = sameRow(entries.at(i), m_entries.at(i));

    const int unread = currentFolderUnread(), total = currentFolderTotal();
    const QString accountName = currentAccountName(), folderName = currentFolderName();
    const QString role = currentFolderRole(), view = currentFolderView();
    const FolderKey before = m_key;
    const int rowBefore = m_current;

    if (!same)
        beginResetModel();
    m_entries = entries;
    // The selection: the folder that was selected while it can still be,
    // otherwise the initial one, otherwise none.
    m_current = rowOf(m_key, m_favourite);
    if (m_current < 0 || !selectable(m_current)) {
        FolderKey initial;
        m_key = foldertree::initialFolder(m_entries, &initial) ? initial : FolderKey();
        m_current = rowOf(m_key, false);
    }
    m_favourite = m_current >= 0 && m_entries.at(m_current).favourite;
    if (!same)
        endResetModel();
    else if (!m_entries.isEmpty())
        emit dataChanged(index(0), index(int(m_entries.size()) - 1));

    if (m_key != before || m_current != rowBefore || accountName != currentAccountName()
        || folderName != currentFolderName() || role != currentFolderRole() || view != currentFolderView())
        emit currentChanged();
    if (unread != currentFolderUnread() || total != currentFolderTotal())
        emit currentCountsChanged();
}

bool SidebarModel::selectable(int row) const {
    return row >= 0 && row < m_entries.size() && !m_entries.at(row).header && m_entries.at(row).folder.selectable;
}

int SidebarModel::rowOf(const FolderKey &key, bool favourite) const {
    if (key.isNull())
        return -1;
    int other = -1;
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        const FolderEntry &entry = m_entries.at(i);
        if (entry.header || entry.key() != key)
            continue;
        if (entry.favourite == favourite)
            return int(i);
        if (other < 0)
            other = int(i);
    }
    return other;
}

const FolderEntry *SidebarModel::entryAt(int row) const {
    return row >= 0 && row < m_entries.size() ? &m_entries.at(row) : nullptr;
}

bool SidebarModel::currentUnified() const {
    return unified::isUnified(m_key) && m_current >= 0;
}

void SidebarModel::select(int row) {
    if (!selectable(row) || row == m_current)
        return;
    const int before = m_current;
    m_current = row;
    m_key = m_entries.at(row).key();
    m_favourite = m_entries.at(row).favourite;
    if (before >= 0)
        emit dataChanged(index(before), index(before), {CurrentRole});
    emit dataChanged(index(row), index(row), {CurrentRole});
    emit currentChanged();
    emit currentCountsChanged();
}

bool SidebarModel::select(const FolderKey &key) {
    const int row = rowOf(key, false);
    if (!selectable(row))
        return false;
    select(row);
    return true;
}

void SidebarModel::step(int direction) {
    // Without a selection, the first folder downwards and the last upwards.
    int row = m_current >= 0 ? m_current + direction : direction > 0 ? 0 : int(m_entries.size()) - 1;
    for (; row >= 0 && row < m_entries.size(); row += direction) {
        if (selectable(row)) {
            select(row);
            return;
        }
    }
}

void SidebarModel::selectNext() {
    step(1);
}

void SidebarModel::selectPrevious() {
    step(-1);
}

const FolderEntry *SidebarModel::currentEntry() const {
    return m_current >= 0 && m_current < m_entries.size() ? &m_entries.at(m_current) : nullptr;
}

QString SidebarModel::currentAccountName() const {
    const FolderEntry *entry = currentEntry();
    return entry && !entry->account.id.isEmpty() ? foldertree::accountLabel(entry->account) : QString();
}

QString SidebarModel::currentFolderName() const {
    const FolderEntry *entry = currentEntry();
    return entry ? entry->folder.name : QString();
}

QString SidebarModel::currentFolderRole() const {
    const FolderEntry *entry = currentEntry();
    return entry ? entry->folder.roleName : QString();
}

QString SidebarModel::currentFolderView() const {
    const FolderEntry *entry = currentEntry();
    return entry ? entry->folder.virtualName : QString();
}

int SidebarModel::currentFolderUnread() const {
    const FolderEntry *entry = currentEntry();
    return entry ? entry->folder.unread : 0;
}

int SidebarModel::currentFolderTotal() const {
    const FolderEntry *entry = currentEntry();
    return entry ? entry->folder.total : 0;
}

QStringList SidebarModel::describe() const {
    QStringList lines;
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        const FolderEntry &entry = m_entries.at(i);
        if (entry.header && entry.favourite) {
            lines << QStringLiteral("# favourites") + (entry.collapsed ? QStringLiteral(" (folded)") : QString());
            continue;
        }
        if (entry.header) {
            lines << QStringLiteral("# ") + foldertree::accountLabel(entry.account) + QStringLiteral(" [")
                         + foldertree::accountHeaderBadge(entry.account) + QLatin1Char(']')
                         + (entry.collapsed ? QStringLiteral(" (folded)") : QString());
            continue;
        }
        if (entry.unified) {
            lines << (i == m_current ? QStringLiteral("> ") : QStringLiteral("  ")) + QStringLiteral("* all inboxes ")
                         + QString::number(entry.folder.unread) + QLatin1Char('/') + QString::number(entry.folder.total);
            continue;
        }
        QString kind = entry.folder.virtualName.isEmpty() ? entry.folder.roleName : entry.folder.virtualName;
        if (!entry.folder.selectable)
            kind += QStringLiteral(", container");
        // Joined, not formatted: a name is the server's and may hold
        // anything, a place marker of QString::arg() included.
        lines << (i == m_current ? QStringLiteral("> ") : QStringLiteral("  "))
                     + QString(qMax(entry.depth, 0) * 2, QLatin1Char(' ')) + (entry.favourite ? QStringLiteral("* ") : QString())
                     + entry.folder.name + QStringLiteral(" (") + kind
                     + QStringLiteral(") ") + QString::number(entry.folder.unread) + QLatin1Char('/')
                     + QString::number(entry.folder.total);
    }
    return lines;
}

} // namespace malachi
