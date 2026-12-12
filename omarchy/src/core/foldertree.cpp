// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/foldertree.h"

#include "core/collapse.h"
#include "core/favourites.h"
#include "core/jiratexts.h"
#include "core/listjira.h"
#include "core/unified.h"

#include <QSet>

#include <algorithm>
#include <functional>
#include <limits>

namespace malachi {
namespace foldertree {

namespace {

QString trimmed(const QString &text) {
    return text.trimmed();
}

// signin.Provider: "microsoft365", "google" or empty.
enum class Provider { None, Google, Microsoft365 };

Provider provider(const Account &account) {
    if (account.config.kind == AccountKind::Graph)
        return Provider::Microsoft365;
    const QJsonValue oauth2 = account.config.raw.value(QLatin1String("oauth2"));
    if (oauth2.isObject()) {
        const QString name = oauth2.toObject().value(QLatin1String("provider")).toString();
        if (name == QLatin1String("google"))
            return Provider::Google;
        if (name == QLatin1String("office365"))
            return Provider::Microsoft365;
    }
    return Provider::None;
}

// A count after a change: never below zero and never beyond an int.
int clampCount(qint64 count) {
    return int(std::clamp<qint64>(count, 0, std::numeric_limits<int>::max()));
}

} // namespace

QString accountLabel(const Account &account) {
    if (listjira::isJira(account))
        return jira::accountLabel(account.config);
    const QString name = trimmed(account.config.name);
    if (!name.isEmpty())
        return name;
    return trimmed(account.config.email);
}

QString accountHeaderBadge(const Account &account) {
    if (listjira::isJira(account))
        return QLatin1String(jira::KindBadge);
    if (account.config.kind == AccountKind::Eway)
        return QLatin1String(EwayBadge);
    switch (provider(account)) {
    case Provider::Google: return QLatin1String(GoogleBadge);
    case Provider::Microsoft365: return QLatin1String(MicrosoftBadge);
    case Provider::None: break;
    }
    return QLatin1String(ImapBadge);
}

int roleRank(FolderRole role) {
    switch (role) {
    case FolderRole::Inbox: return 0;
    case FolderRole::Drafts: return 1;
    case FolderRole::Sent: return 2;
    case FolderRole::Archive: return 3;
    case FolderRole::Junk: return 4;
    case FolderRole::Trash: return 5;
    case FolderRole::Outbox: return 6;
    case FolderRole::All: return 7;
    case FolderRole::None:
    case FolderRole::Unknown: break;
    }
    return 100;
}

void sortSiblings(QList<Folder> *list) {
    std::stable_sort(list->begin(), list->end(), [](const Folder &a, const Folder &b) {
        const int ra = roleRank(a.role), rb = roleRank(b.role);
        if (ra != rb)
            return ra < rb;
        const int va = jira::virtualRank(a.virtualFolder), vb = jira::virtualRank(b.virtualFolder);
        if (va != vb)
            return va < vb;
        // By bytes of UTF-8, as the Go client compares strings.
        return a.path.toLower().toUtf8() < b.path.toLower().toUtf8();
    });
}

QList<Folder> visibleFolders(const QList<Folder> &list) {
    QList<Folder> out;
    out.reserve(list.size());
    for (const Folder &folder : list) {
        if (folder.role == FolderRole::Outbox && folder.total == 0)
            continue;
        out.append(folder);
    }
    return out;
}

bool listedInMail(const Account &account) {
    return !(account.capabilities.size() == 1 && account.capabilities.constFirst() == QLatin1String(capability::Calendar));
}

QList<Account> enabledAccounts(const QList<Account> &accounts) {
    QList<Account> out;
    for (const Account &account : accounts)
        if (account.enabled && listedInMail(account))
            out.append(account);
    return out;
}

QList<Account> mailSidebarAccounts(const QList<Account> &accounts) {
    QList<Account> out;
    const QList<Account> enabled = enabledAccounts(accounts);
    for (const Account &account : enabled)
        if (account.showsInMail())
            out.append(account);
    return out;
}

bool hasMailAccount(const QList<Account> &accounts) {
    for (const Account &account : accounts)
        if (account.showsInMail())
            return true;
    return false;
}

QList<FolderEntry> folderTree(const Account &account, const QList<Folder> &all) {
    return folderTree(account, all, CollapseState(), FavouriteState());
}

namespace {

void markSubtree(const QHash<QString, QList<Folder>> &children, const Folder &folder, QSet<QString> *visited) {
    if (visited->contains(folder.id))
        return;
    visited->insert(folder.id);
    for (const Folder &kid : children.value(folder.id))
        markSubtree(children, kid, visited);
}

} // namespace

int badgeFor(const QList<Folder> &list, const Folder &folder, bool collapsed) {
    if (!collapsed)
        return folder.unread;
    QHash<QString, QList<Folder>> children;
    for (const Folder &c : list)
        if (!c.parentId.isEmpty() && c.parentId != c.id)
            children[c.parentId].append(c);
    qint64 total = folder.unread;
    QSet<QString> seen{folder.id};
    const std::function<void(const QString &)> sum = [&](const QString &id) {
        for (const Folder &c : children.value(id)) {
            if (seen.contains(c.id))
                continue;
            seen.insert(c.id);
            total += c.unread;
            sum(c.id);
        }
    };
    sum(folder.id);
    return clampCount(total);
}

QList<FolderEntry> folderTree(const Account &account, const QList<Folder> &all, const CollapseState &collapsed,
                              const FavouriteState &favourites) {
    const QList<Folder> list = visibleFolders(all);
    QSet<QString> known;
    for (const Folder &folder : list)
        known.insert(folder.id);
    QHash<QString, QList<Folder>> children;
    QList<Folder> roots;
    for (const Folder &folder : list) {
        if (folder.parentId.isEmpty() || folder.parentId == folder.id || !known.contains(folder.parentId)) {
            roots.append(folder);
            continue;
        }
        children[folder.parentId].append(folder);
    }
    sortSiblings(&roots);
    for (auto it = children.begin(); it != children.end(); ++it)
        sortSiblings(&it.value());
    const bool nested = !children.isEmpty();

    QList<FolderEntry> out;
    out.reserve(list.size());
    QSet<QString> visited;
    const std::function<void(const Folder &, int)> walk = [&](const Folder &folder, int depth) {
        if (visited.contains(folder.id) || depth > MaxFolderDepth)
            return;
        visited.insert(folder.id);
        const QList<Folder> kids = children.value(folder.id);
        const FolderKey key{account.id, folder.id};
        const bool fold = !kids.isEmpty() && collapsed.folderCollapsed(key);
        FolderEntry entry;
        entry.account = account;
        entry.folder = folder;
        entry.depth = depth;
        entry.hasChildren = !kids.isEmpty();
        entry.collapsed = fold;
        entry.nested = nested;
        entry.badge = badgeFor(list, folder, fold);
        entry.starred = favourites.has(key);
        out.append(entry);
        if (fold) {
            // The whole subtree counts as seen, or the sweep below would
            // list every hidden descendant flat.
            for (const Folder &kid : kids)
                markSubtree(children, kid, &visited);
            return;
        }
        for (const Folder &kid : kids)
            walk(kid, depth + 1);
    };
    for (const Folder &root : std::as_const(roots))
        walk(root, 0);

    // Whatever the walk did not reach sits in a parent cycle or below the
    // depth cap: listed flat, ordered like roots, indented by its path.
    QList<Folder> orphans;
    for (const Folder &folder : list)
        if (!visited.contains(folder.id))
            orphans.append(folder);
    sortSiblings(&orphans);
    for (const Folder &folder : std::as_const(orphans)) {
        FolderEntry entry;
        entry.account = account;
        entry.folder = folder;
        // Capped as the tree is: the path is the server's, and a row is
        // indented by its depth.
        entry.depth = int(std::min<qsizetype>(folder.path.count(QLatin1Char('/')), MaxFolderDepth));
        entry.nested = nested;
        entry.badge = folder.unread;
        entry.starred = favourites.has(FolderKey{account.id, folder.id});
        out.append(entry);
    }
    return out;
}

QList<FolderEntry> sidebarEntries(const QList<Account> &accounts, const FolderMap &folders) {
    return sidebarEntries(accounts, folders, CollapseState(), FavouriteState(), false);
}

namespace {

// unified.go unifiedEntryOf, without the name (the window's text).
FolderEntry unifiedEntry(const QList<Account> &accounts, const FolderMap &folders) {
    const QList<Folder> in = unified::inboxes(accounts, folders);
    FolderEntry entry;
    entry.unified = true;
    entry.favourite = true;
    entry.folder.id = QLatin1String(unified::KeyFolder);
    entry.folder.role = FolderRole::Inbox;
    entry.folder.roleName = QLatin1String(unified::RoleName);
    entry.folder.selectable = true;
    entry.folder.synced = true;
    entry.folder.unread = unified::unread(in);
    entry.folder.total = unified::total(in);
    entry.badge = entry.folder.unread;
    return entry;
}

// model.go favouriteSection.
QList<FolderEntry> favouriteSection(const QList<Account> &enabled, const FolderMap &folders,
                                    const FavouriteState &favourites, const CollapseState &collapsed,
                                    const FolderEntry *item) {
    QList<FolderEntry> rows;
    if (item)
        rows.append(*item);
    for (const Account &account : enabled) {
        QList<Folder> pinned;
        for (const Folder &f : visibleFolders(folders.value(account.id)))
            if (f.selectable && favourites.has(FolderKey{account.id, f.id}))
                pinned.append(f);
        sortSiblings(&pinned);
        for (const Folder &f : std::as_const(pinned)) {
            FolderEntry entry;
            entry.favourite = true;
            entry.starred = true;
            entry.account = account;
            entry.folder = f;
            entry.badge = f.unread;
            rows.append(entry);
        }
    }
    if (rows.isEmpty())
        return rows;
    FolderEntry heading;
    heading.header = true;
    heading.favourite = true;
    heading.hasChildren = true;
    heading.collapsed = collapsed.favouritesCollapsed();
    if (heading.collapsed)
        return {heading};
    rows.prepend(heading);
    return rows;
}

} // namespace

QList<FolderEntry> sidebarEntries(const QList<Account> &accounts, const FolderMap &folders,
                                  const CollapseState &collapsed, const FavouriteState &favourites, bool unified) {
    const QList<Account> enabled = mailSidebarAccounts(accounts);
    FolderEntry item;
    if (unified)
        item = unifiedEntry(accounts, folders);
    QList<FolderEntry> out = favouriteSection(enabled, folders, favourites, collapsed, unified ? &item : nullptr);
    // A single account needs no heading of its own, unless a Favourites
    // section sits above its folders.
    const bool headers = enabled.size() >= 2 || !out.isEmpty();
    for (const Account &account : enabled) {
        const bool folded = headers && collapsed.accountCollapsed(account.id);
        if (headers) {
            FolderEntry heading;
            heading.header = true;
            heading.account = account;
            heading.hasChildren = true;
            heading.collapsed = folded;
            out.append(heading);
        }
        if (folded)
            continue;
        out.append(folderTree(account, folders.value(account.id), collapsed, favourites));
    }
    return out;
}

namespace {

bool firstFolder(const QList<FolderEntry> &entries, bool favourite, FolderKey *out) {
    FolderKey first;
    bool found = false;
    for (const FolderEntry &entry : entries) {
        if (entry.header || entry.unified || entry.favourite != favourite || !entry.folder.selectable)
            continue;
        if (entry.folder.role == FolderRole::Inbox) {
            *out = entry.key();
            return true;
        }
        if (!found) {
            first = entry.key();
            found = true;
        }
    }
    if (found)
        *out = first;
    return found;
}

} // namespace

bool initialFolder(const QList<FolderEntry> &entries, FolderKey *out) {
    // The accounts in the sidebar's order: their headings, then any other
    // account a row names (one account has no heading).
    QStringList order;
    for (const FolderEntry &entry : entries) {
        if (entry.header && !entry.unified && !entry.account.id.isEmpty() && !order.contains(entry.account.id))
            order.append(entry.account.id);
    }
    for (const FolderEntry &entry : entries) {
        if (!entry.header && !entry.unified && !entry.account.id.isEmpty() && !order.contains(entry.account.id))
            order.append(entry.account.id);
    }
    // The first account's inbox wins, from its tree or, folded, from
    // Favourites: a folded account is not passed over for a later one.
    for (const QString &account : std::as_const(order)) {
        for (const bool favourite : {false, true}) {
            for (const FolderEntry &entry : entries) {
                if (entry.header || entry.unified || entry.favourite != favourite || !entry.folder.selectable
                    || entry.account.id != account || entry.folder.role != FolderRole::Inbox)
                    continue;
                *out = entry.key();
                return true;
            }
        }
    }
    return firstFolder(entries, false, out) || firstFolder(entries, true, out);
}

bool folderListed(const QList<Account> &accounts, const FolderMap &folders, const FolderKey &key) {
    if (key.isNull())
        return false;
    const auto account = std::find_if(accounts.begin(), accounts.end(), [&](const Account &a) { return a.id == key.account; });
    if (account == accounts.end() || !account->enabled)
        return false;
    const QList<Folder> visible = visibleFolders(folders.value(key.account));
    return std::any_of(visible.begin(), visible.end(), [&](const Folder &f) { return f.id == key.folder; });
}

bool adjustCounts(FolderMap *folders, const FolderKey &key, int dUnread, int dTotal) {
    const auto list = folders->find(key.account);
    if (list == folders->end())
        return false;
    for (Folder &folder : list.value()) {
        if (folder.id != key.folder)
            continue;
        folder.unread = clampCount(qint64(folder.unread) + dUnread);
        folder.total = clampCount(qint64(folder.total) + dTotal);
        return true;
    }
    return false;
}

} // namespace foldertree
} // namespace malachi
