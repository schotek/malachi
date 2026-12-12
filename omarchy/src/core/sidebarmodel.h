// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The window's sidebar as one flat list: the entries foldertree lays out, a
// row per account heading and per folder. The window draws only what this
// model holds, and the model holds only what it is given (Mailbox, from
// account.list and folder.list, or sample data).
//
// Names come from a server and are plain text; the window shows a role
// folder (inbox, sent, ...) and a fixed view of a Jira account under its
// translated name and every other folder under the server's.
//
// The selection is a folder, kept by its key (account and folder id), so it
// survives a new layout as long as the folder is still listed. A pinned
// folder has two rows, one in the Favourites section and one in its
// account's tree: the selection remembers which of them was chosen and
// falls back to the other when that one goes (the section folded, the
// folder unpinned). The All Inboxes item is a row like a folder's, with the
// key unified::key().
#pragma once

#include "core/foldertree.h"

#include <QAbstractListModel>
#include <QList>
#include <QString>
#include <QStringList>

namespace malachi {

class SidebarModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int currentRow READ currentRow NOTIFY currentChanged)
    Q_PROPERTY(QString currentAccountId READ currentAccountId NOTIFY currentChanged)
    Q_PROPERTY(QString currentFolderId READ currentFolderId NOTIFY currentChanged)
    Q_PROPERTY(QString currentAccountName READ currentAccountName NOTIFY currentChanged)
    Q_PROPERTY(QString currentFolderName READ currentFolderName NOTIFY currentChanged)
    Q_PROPERTY(QString currentFolderRole READ currentFolderRole NOTIFY currentChanged)
    Q_PROPERTY(QString currentFolderView READ currentFolderView NOTIFY currentChanged)
    // The selected row is the All Inboxes item.
    Q_PROPERTY(bool currentUnified READ currentUnified NOTIFY currentChanged)
    // The counts of the selected folder; they change without the selection.
    Q_PROPERTY(int currentFolderUnread READ currentFolderUnread NOTIFY currentCountsChanged)
    Q_PROPERTY(int currentFolderTotal READ currentFolderTotal NOTIFY currentCountsChanged)

public:
    enum Roles {
        KindRole = Qt::UserRole + 1, // "account", "favourites" (the section's heading) or "folder"
        AccountIdRole,
        AccountKindRole, // "imap", "graph", "jira"
        BadgeRole,       // the capsule of the account's kind: "IMAP", "GOOGLE", "M365", "JIRA"
        FolderIdRole,
        NameRole,       // a heading: the account's label; a folder: the server's name
        FolderRoleRole, // "inbox", "drafts", "sent", "trash", "junk", "archive", "all", "outbox", "none"
        ViewRole,       // a Jira account's fixed view: "assignedToMe", "watching", "open", or empty
        UnreadRole,
        TotalRole,
        DepthRole,      // the folder's level in its account's tree
        SelectableRole, // a folder that can be opened; false for a container and a heading
        CurrentRole,
        FirstRole, // the heading of the first account, or a folder of it
        FavouriteRole,   // a row of the Favourites section (its heading, the item, a pinned folder)
        StarredRole,     // the folder is pinned
        FoldableRole,    // the row can be folded: a heading, a folder with children
        CollapsedRole,   // and it is
        NestedRole,      // the folder's account has a tree, so its rows keep room for the arrow
        UnifiedRole,     // the All Inboxes item
        AccountNameRole, // the label of the row's account; empty for the section's heading and the item
    };

    explicit SidebarModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // Replaces everything. The selected folder stays selected while it is
    // still listed; otherwise the first inbox, or the first folder that can
    // be selected, is. Rows that are the same folders and headings in the
    // same order are updated in place, so a count that moved rebuilds
    // nothing in the window.
    void setEntries(const QList<FolderEntry> &entries);
    const QList<FolderEntry> &entries() const { return m_entries; }

    // Selects a folder row; a heading, a container that cannot be opened or
    // a row out of range changes nothing.
    Q_INVOKABLE void select(int row);
    // Selects the folder with this key, the row of the tree before the one
    // of the Favourites section; false when it is not listed or cannot be
    // selected.
    bool select(const FolderKey &key);
    // The entry of a row; null when out of range.
    const FolderEntry *entryAt(int row) const;
    // The next and the previous folder that can be selected, across
    // accounts; nothing at either end.
    Q_INVOKABLE void selectNext();
    Q_INVOKABLE void selectPrevious();

    int currentRow() const { return m_current; }
    FolderKey currentKey() const { return m_key; }
    QString currentAccountId() const { return m_key.account; }
    QString currentFolderId() const { return m_key.folder; }
    QString currentAccountName() const;
    QString currentFolderName() const;
    QString currentFolderRole() const;
    QString currentFolderView() const;
    bool currentUnified() const;
    int currentFolderUnread() const;
    int currentFolderTotal() const;

    // One line per row, for a log or a debug dump: "# label [BADGE]" for a
    // heading, "name (role) unread/total" indented by depth for a folder,
    // "> " before the selected one.
    QStringList describe() const;

signals:
    void currentChanged();
    void currentCountsChanged();

private:
    const FolderEntry *currentEntry() const;
    bool selectable(int row) const;
    int rowOf(const FolderKey &key, bool favourite) const;
    void step(int direction);

    QList<FolderEntry> m_entries;
    int m_current = -1;
    FolderKey m_key;
    // The selected row is the one of the Favourites section.
    bool m_favourite = false;
};

} // namespace malachi
