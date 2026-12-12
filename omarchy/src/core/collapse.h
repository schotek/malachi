// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the pure part of ui/internal/window/collapse.go: which parts of
// the folder sidebar the user folded away. This is presentation only: it
// changes nothing about the mail and no other client cares, so it lives in
// the client's own preferences (collapsed-folders, collapsed-accounts) and
// not in the daemon.
//
// Nothing here knows the preferences store: load() takes the two stored
// lists and save() gives them back, and the caller wires them to
// core/settings.h.
#pragma once

#include "core/apitypes.h"
#include "core/foldertree.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <set>
#include <utility>

namespace malachi {

// collapseSep: joins an account id and a folder id into one stored entry.
// The ids are generated tokens ("acc_" / "f_" plus 32 hex characters), so
// the separator cannot occur inside one.
inline constexpr char CollapseSeparator[] = "/";

// collapseFavourites: the entry of collapsed-accounts that stands for the
// Favourites section, which folds like an account heading. An account id is
// "acc_" plus hex, so the sentinel cannot be one, and save() never prunes
// it as an account that is gone. The same entry in every client.
inline constexpr char CollapseFavourites[] = "@favourites";

// encodeFolderKey: a key as one stored entry.
QString encodeFolderKey(const FolderKey &key);
// decodeFolderKey: parses one stored entry, cut at its first separator.
// False for anything that is not two non-empty halves.
bool decodeFolderKey(const QString &entry, FolderKey *out);

// collapseState: the set of collapsed nodes. A missing entry means
// expanded, which is what a fresh profile gets.
class CollapseState {
public:
    // Whether the folder hides its children.
    bool folderCollapsed(const FolderKey &key) const;
    // Whether the account hides its folders.
    bool accountCollapsed(const QString &accountId) const;
    // Whether the Favourites section hides its rows (CollapseFavourites).
    bool favouritesCollapsed() const;

    // Folds a folder away or unfolds it; unfolding removes the entry.
    void setFolder(const FolderKey &key, bool collapsed);
    // Folds an account's whole tree away or unfolds it.
    void setAccount(const QString &accountId, bool collapsed);
    void setFavourites(bool collapsed);

    int folderCount() const { return static_cast<int>(m_folders.size()); }
    int accountCount() const { return static_cast<int>(m_accounts.size()); }

    bool operator==(const CollapseState &o) const { return m_folders == o.m_folders && m_accounts == o.m_accounts; }
    bool operator!=(const CollapseState &o) const { return !(*this == o); }

    // loadCollapse: the stored state. Entries that do not parse are
    // dropped (the lists are data from disk, possibly written by another
    // version); an account entry is trimmed of white space.
    static CollapseState load(const QStringList &folders, const QStringList &accounts);

    // save: the state as the two lists to store, without the entries of
    // accounts that are gone. An empty account list means "not loaded
    // yet", not "no accounts", and prunes nothing. Folders are kept even
    // when their account has no folder list at the moment. Both lists are
    // sorted (by their bytes in UTF-8, as Go's sort.Strings), so that a
    // save that changes nothing stores the same value.
    void save(const QList<Account> &accounts, QStringList *folders, QStringList *accountIds) const;

private:
    // FolderKey has no hash and no order of its own: (account, folder).
    std::set<std::pair<QString, QString>> m_folders;
    std::set<QString> m_accounts;
};

} // namespace malachi
