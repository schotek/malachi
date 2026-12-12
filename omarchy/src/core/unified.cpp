// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/unified/unified.go and text.go.

#include "core/unified.h"

namespace malachi {
namespace unified {

FolderKey key() {
    return FolderKey{QString(), QLatin1String(KeyFolder)};
}

bool isKey(const QString &account, const QString &folder) {
    return account.isEmpty() && folder == QLatin1String(KeyFolder);
}

bool isUnified(const FolderKey &k) {
    return isKey(k.account, k.folder);
}

bool isMailAccount(const Account &account) {
    return account.config.kind == AccountKind::Imap || account.config.kind == AccountKind::Graph;
}

QStringList accounts(const QList<Account> &accounts) {
    QStringList out;
    for (const Account &a : accounts) {
        if (a.enabled && isMailAccount(a))
            out.append(a.id);
    }
    return out;
}

bool shown(const QList<Account> &list, bool setting) {
    return setting && accounts(list).size() >= MinAccounts;
}

bool isInbox(const Folder &folder) {
    return folder.role == Role && folder.synced && folder.virtualFolder == VirtualFolder::None
           && folder.virtualName.isEmpty();
}

QList<Folder> inboxes(const QList<Account> &list, const QHash<QString, QList<Folder>> &folders) {
    QList<Folder> out;
    const QStringList ids = accounts(list);
    for (const QString &id : ids) {
        const auto it = folders.constFind(id);
        if (it == folders.constEnd())
            continue;
        for (const Folder &f : *it) {
            if (isInbox(f))
                out.append(f);
        }
    }
    return out;
}

int unread(const QList<Folder> &inboxes) {
    int n = 0;
    for (const Folder &f : inboxes)
        n += f.unread;
    return n;
}

int total(const QList<Folder> &inboxes) {
    int n = 0;
    for (const Folder &f : inboxes)
        n += f.total;
    return n;
}

bool covers(bool listIsUnified, const QString &accountId, const QString &folderId, const QList<Folder> &inboxes) {
    if (!listIsUnified)
        return false;
    for (const Folder &f : inboxes) {
        if (f.accountId == accountId && f.id == folderId)
            return true;
    }
    return false;
}

bool coversAny(bool listIsUnified, const QString &accountId, const QStringList &folderIds,
               const QList<Folder> &inboxes) {
    if (!listIsUnified)
        return false;
    if (folderIds.isEmpty()) {
        for (const Folder &f : inboxes) {
            if (f.accountId == accountId)
                return true;
        }
        return false;
    }
    for (const QString &id : folderIds) {
        if (covers(true, accountId, id, inboxes))
            return true;
    }
    return false;
}

QJsonObject messageParams(const QString &filter, const QString &cursor) {
    return unifiedListParams(QLatin1String(RoleName), cursor, DefaultPageLimit, filter,
                             QLatin1String(sortorder::DateDesc));
}

QJsonObject threadParams(const QString &filter, const QString &cursor) {
    return unifiedListParams(QLatin1String(RoleName), cursor, DefaultPageLimit, filter,
                             QLatin1String(sortorder::DateDesc));
}

QString title(const Catalog &tr) {
    // TRANSLATORS: The sidebar item and the list of the inboxes of every mail account together.
    return tr.t(QStringLiteral("All Inboxes"));
}

QString preferenceTitle(const Catalog &tr) {
    // TRANSLATORS: A switch in Preferences; "All Inboxes" is the sidebar item's name.
    return tr.t(QStringLiteral("Show All Inboxes"));
}

QString preferenceSubtitle(const Catalog &tr) {
    // TRANSLATORS: The subtitle of the "Show All Inboxes" switch in Preferences.
    return tr.t(QStringLiteral("In the sidebar when you have more than one mail account"));
}

} // namespace unified
} // namespace malachi
