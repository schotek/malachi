// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/unified/unified.go and text.go. Swift:
// macos/Sources/MalachiCore/Model/Unified.swift; C#:
// Malachi.Core/Model/Unified.cs.
//
// The "All Inboxes" item of the sidebar: the inboxes of every enabled mail
// account in one message list (docs/api.md §4.3 and §4.4, "Unified
// listing"). It says when the item is shown (shown), which folders it
// covers (inboxes, covers, coversAny) and its badge (unread, total), builds
// the listing's parameters (messageParams, threadParams), names its sidebar
// key (key) and splits an action on rows of several accounts into one call
// per account (groupByAccount).
//
// The scope is the daemon's: folders of role inbox that are synced and not
// virtual, of the enabled accounts of kind imap or graph, never jira,
// caldav or eway. The client mirrors it only to know which notifications
// and counts belong to the list; the rows come from the daemon.
//
// The sidebar's key type is malachi::FolderKey (core/foldertree.h); Go's
// FolderKey.IsUnified is isUnified(key).
#pragma once

#include "core/apimessages.h"
#include "core/apitypes.h"
#include "core/catalog.h"
#include "core/foldertree.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace malachi {
namespace unified {

// The folder role the item lists (api.UnifiedRoles); the API takes its
// name, RoleName, as `unified`.
inline constexpr FolderRole Role = FolderRole::Inbox;
inline constexpr char RoleName[] = "inbox";

// How many mail accounts the item needs to be shown: with one, its inbox
// is the same list.
inline constexpr int MinAccounts = 2;

// The folder of the item's sidebar key; its account is "". A real folder
// id never starts with "@" and no real key has an empty account, so the
// key cannot collide. It is never stored among favourite or collapsed
// folders and cannot be pinned.
inline constexpr char KeyFolder[] = "@unified:inbox";

// The sidebar key of the All Inboxes item (Go: the variable Key).
FolderKey key();
// Whether the pair is the All Inboxes item's key.
bool isKey(const QString &account, const QString &folder);
// Whether k is the All Inboxes item's key.
bool isUnified(const FolderKey &k);

// An account the item covers when enabled: of kind imap or graph (an empty
// kind is imap).
bool isMailAccount(const Account &account);
// The ids of the accounts the item covers, the enabled mail accounts, in
// the order given (account.list's, which is the sidebar's).
QStringList accounts(const QList<Account> &accounts);
// Whether the sidebar has the item: at least MinAccounts accounts it
// covers and the preference unified-inbox (setting) on.
bool shown(const QList<Account> &accounts, bool setting);

// Whether f is a folder the item lists: role inbox, synced and not a view
// of an issue tracker.
bool isInbox(const Folder &folder);
// The folders the item lists: those isInbox of each account accounts()
// covers, in the accounts' order and then the order of folders
// (folder.list's of each account, keyed by account).
QList<Folder> inboxes(const QList<Account> &accounts, const QHash<QString, QList<Folder>> &folders);
// The item's badge: the unread count of the inboxes.
int unread(const QList<Folder> &inboxes);
// The number of messages of the inboxes, for the list's subtitle.
int total(const QList<Folder> &inboxes);

// Whether a change of folderId of accountId (notify.newMessage, a folder's
// sync finishing, an undone move into it) belongs to the list shown: the
// list is the item (listIsUnified) and the folder is one of inboxes.
bool covers(bool listIsUnified, const QString &accountId, const QString &folderId, const QList<Folder> &inboxes);
// covers for a notification naming several folders of one account
// (notify.messagesChanged): any of them is covered; no folder at all means
// any folder of the account, covered when the account has an inbox among
// inboxes.
bool coversAny(bool listIsUnified, const QString &accountId, const QStringList &folderIds,
               const QList<Folder> &inboxes);

// The params of message.list of the item: newest first, the default page
// size, the filter of the list (a name of messagefilter, or empty) and the
// cursor of the next page (empty for the first). The cursor must be one a
// unified listing returned.
QJsonObject messageParams(const QString &filter, const QString &cursor);
// The params of thread.list of the item, as messageParams. A row's
// conversation is then read with thread.get of the row's account
// (ThreadSummary::accountId) and folder (latest.folderId).
QJsonObject threadParams(const QString &filter, const QString &cursor);

// The items of one account, in their order.
template <typename T>
struct Group {
    QString account;
    QList<T> items;
};

// Splits items (selected rows, message ids with their account) by account,
// the accounts in the order they first appear and the items of each in
// their order: an action on a selection of the item runs one call per
// group (every message method takes one account). `account` is called with
// an item and returns its account id.
template <typename T, typename AccountOf>
QList<Group<T>> groupByAccount(const QList<T> &items, AccountOf account) {
    QList<Group<T>> out;
    QHash<QString, qsizetype> index;
    for (const T &item : items) {
        const QString a = account(item);
        auto it = index.constFind(a);
        qsizetype i;
        if (it == index.constEnd()) {
            i = out.size();
            index.insert(a, i);
            out.append(Group<T>{a, {}});
        } else {
            i = *it;
        }
        out[i].items.append(item);
    }
    return out;
}

// Whether items belong to more than one account (a selection of the item
// across accounts).
template <typename T, typename AccountOf>
bool mixed(const QList<T> &items, AccountOf account) {
    for (qsizetype i = 1; i < items.size(); i++) {
        if (QString(account(items[i])) != QString(account(items[0])))
            return true;
    }
    return false;
}

// The item's name in the sidebar and the title of its list.
QString title(const Catalog &tr);
// The title of the preference row (key unified-inbox).
QString preferenceTitle(const Catalog &tr);
// The subtitle of the preference row.
QString preferenceSubtitle(const Catalog &tr);

} // namespace unified
} // namespace malachi
