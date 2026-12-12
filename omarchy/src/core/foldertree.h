// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the sidebar's part of ui/internal/window/model.go (sidebarEntries,
// folderTree, sortSiblings, roleRank, visibleFolders, accountLabel,
// accountHeaderBadge, mailSidebarAccounts, initialFolder, adjustCounts), of
// listedInMail of folders.go, and of what they use of ui/internal/signin
// (Provider). What they use of ui/internal/jira (AccountLabel, KindBadge,
// VirtualRank) is core/jiratexts.h. Swift: macos/Sources/MalachiCore/Model/FolderTree.swift.
//
// Pure functions over what account.list and folder.list returned: which
// accounts Mail lists, and the rows of its sidebar in order. Nothing here
// decides anything about mail and nothing holds a text for the user: the
// names of role folders and of the fixed views of a Jira account are the
// window's (they are translated), the capsules are brand and protocol
// names.
//
// The Favourites section, the All Inboxes item and folding (sidebarEntries
// with a Layout) are favouriteSection, unifiedEntryOf, folderTree and
// badgeFor of the same file and of unified.go; the sets behind them are
// CollapseState (core/collapse.h) and FavouriteState (core/favourites.h).
#pragma once

#include "core/apitypes.h"

#include <QHash>
#include <QList>
#include <QString>

namespace malachi {

class CollapseState;
class FavouriteState;

// Identifies a folder across accounts (model.go folderKey).
struct FolderKey {
    QString account;
    QString folder;

    bool isNull() const { return account.isEmpty() && folder.isEmpty(); }
    bool operator==(const FolderKey &o) const { return account == o.account && folder == o.folder; }
    bool operator!=(const FolderKey &o) const { return !(*this == o); }
};

// One row of the sidebar (model.go folderEntry): an account heading (header
// set, folder empty), the Favourites heading (header and favourite set, no
// account), the All Inboxes item (unified and favourite set, a pseudo
// folder, no account) or a folder at the given tree depth.
struct FolderEntry {
    bool header = false;
    Account account;
    Folder folder;
    int depth = 0;
    // A row of the Favourites section: its heading, the All Inboxes item
    // and one row per pinned folder, each at depth 0. The same folder has a
    // second row in its account's tree, so a key alone does not name a row.
    bool favourite = false;
    // The folder is pinned, on the row of the section and of the tree.
    bool starred = false;
    // The row can be folded (a folder with children, an account heading,
    // the Favourites heading), and whether it is.
    bool hasChildren = false;
    bool collapsed = false;
    // Set on every row of an account whose tree has at least one parent.
    bool nested = false;
    // The number the row shows: the folder's own unread count, plus every
    // hidden descendant's while it is collapsed.
    int badge = 0;
    // The All Inboxes item.
    bool unified = false;

    FolderKey key() const { return FolderKey{account.id, folder.id}; }
};

namespace foldertree {

// The folders of every account, by account id.
using FolderMap = QHash<QString, QList<Folder>>;

// Bounds the sidebar tree; deeper (or cyclic) chains fall back to a depth
// derived from the display path.
inline constexpr int MaxFolderDepth = 32;

// The capsules of account headings: brand and protocol names, never
// translated.
inline constexpr char EwayBadge[] = "EWAY";
inline constexpr char GoogleBadge[] = "GOOGLE";
inline constexpr char MicrosoftBadge[] = "M365";
inline constexpr char ImapBadge[] = "IMAP";

// The sidebar heading of an account (model.go accountLabel): its
// configured name, falling back to the address; a Jira account's is
// jira::accountLabel, which falls back to its site's host first. Both are
// user-entered and shown as plain text.
QString accountLabel(const Account &account);

// The capsule after an account's heading, which says what kind of account
// it is: JIRA (jira::KindBadge), EWAY, the provider a mail account signs in with (GOOGLE,
// M365), IMAP for a mail account with a password.
QString accountHeaderBadge(const Account &account);

// The sidebar order of special-use folders; ordinary folders sort last.
int roleRank(FolderRole role);
// Orders folders at one tree level: roles first, then the fixed views of a
// Jira account, then by path without regard to case. Stable.
void sortSiblings(QList<Folder> *list);

// Drops the folders the sidebar does not list: an empty outbox.
QList<Folder> visibleFolders(const QList<Folder> &list);

// Whether Mail lists the account by its capabilities: not one whose only
// capability is the calendar.
bool listedInMail(const Account &account);
// The enabled accounts Mail lists (listedInMail), in order.
QList<Account> enabledAccounts(const QList<Account> &accounts);
// The accounts the sidebar shows: the enabled ones with mail
// (Account::showsInMail), in order.
QList<Account> mailSidebarAccounts(const QList<Account> &accounts);
// Whether account.list named an account Mail shows, switched off or not.
bool hasMailAccount(const QList<Account> &accounts);

// One account's folders as a tree: roots ordered by sortSiblings, the
// children of a folder after it, ordered the same way. Depth comes from
// parentId; folders whose parent chain is cyclic or deeper than
// MaxFolderDepth follow the tree with a depth counted from their display
// path, MaxFolderDepth at most (the Go client does not cap this one; a
// path is the server's and may hold any number of separators). Containers
// that cannot be selected are kept, so that their children have somewhere
// to hang.
QList<FolderEntry> folderTree(const Account &account, const QList<Folder> &list);
// The same without everything below a collapsed folder, whose badge then
// adds its hidden descendants' unread counts; pinned folders are starred.
QList<FolderEntry> folderTree(const Account &account, const QList<Folder> &list, const CollapseState &collapsed,
                              const FavouriteState &favourites);

// The sidebar: the accounts of mailSidebarAccounts in list order, each
// preceded by a heading when there are at least two of them, then its
// folderTree. Folders of accounts that are not listed are ignored.
QList<FolderEntry> sidebarEntries(const QList<Account> &accounts, const FolderMap &folders);
// The sidebar with the Favourites section and folding (model.go
// sidebarEntries, favouriteSection): the section when the All Inboxes item
// is shown (`unified`, decided by the caller: unified::shown) or anything
// pinned resolves — its heading, the item, one row per pinned folder in
// tree order —, then the accounts, each under a heading when there are two
// or a section above them, without the folders of a folded account. The
// item's folder has the id unified::KeyFolder, the role inbox, no name (the
// window's text) and the inboxes' counts.
QList<FolderEntry> sidebarEntries(const QList<Account> &accounts, const FolderMap &folders,
                                  const CollapseState &collapsed, const FavouriteState &favourites, bool unified);
// The unread count a row shows (model.go badgeFor).
int badgeFor(const QList<Folder> &list, const Folder &folder, bool collapsed);

// The folder to select when none is: the inbox of the first account, in the
// sidebar's order, that shows one, in its tree or (the account folded) in
// the Favourites section; otherwise the first folder that can be selected,
// the trees before the section. A folded account is not passed over for a
// later one's inbox (Omarchy's own: GTK and macOS take the first inbox
// their trees show). Never the All Inboxes item. False when there is none.
bool initialFolder(const QList<FolderEntry> &entries, FolderKey *out);

// Whether the sidebar lists the folder: its account is enabled and the
// folder is among its visible ones.
bool folderListed(const QList<Account> &accounts, const FolderMap &folders, const FolderKey &key);

// Changes the unread and total counts of a folder by dUnread and dTotal,
// neither below zero nor beyond what an int holds. False when the folder
// is not known.
bool adjustCounts(FolderMap *folders, const FolderKey &key, int dUnread, int dTotal);

} // namespace foldertree
} // namespace malachi
