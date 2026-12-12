// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the pure part of ui/internal/window/favourites.go: the set of
// pinned folders, which the sidebar repeats in its Favourites section. Like
// folding it is presentation only and lives in the client's own preferences
// (favourite-folders), in the entries of core/collapse.h
// (encodeFolderKey). The section lists the pins in tree order, so the set
// carries no order of its own.
#pragma once

#include "core/apitypes.h"
#include "core/foldertree.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <set>
#include <utility>

namespace malachi {

class FavouriteState {
public:
    bool has(const FolderKey &key) const;
    // Pins the folder or unpins it.
    void set(const FolderKey &key, bool on);
    int count() const { return static_cast<int>(m_keys.size()); }

    bool operator==(const FavouriteState &o) const { return m_keys == o.m_keys; }
    bool operator!=(const FavouriteState &o) const { return !(*this == o); }

    // loadFavourites: the stored set; entries that do not parse are dropped.
    static FavouriteState load(const QStringList &entries);
    // save: the set as the list to store, sorted (by bytes of UTF-8), and
    // without the entries of accounts that are gone. An empty account list
    // means "not loaded yet" and prunes nothing. A folder that no longer
    // resolves is kept: the pin is worth more than the stale entry costs.
    QStringList save(const QList<Account> &accounts) const;

private:
    std::set<std::pair<QString, QString>> m_keys;
};

} // namespace malachi
