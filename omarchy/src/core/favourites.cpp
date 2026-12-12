// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/favourites.h"

#include "core/collapse.h"

#include <QSet>

#include <algorithm>

namespace malachi {

bool FavouriteState::has(const FolderKey &key) const {
    return m_keys.count({key.account, key.folder}) > 0;
}

void FavouriteState::set(const FolderKey &key, bool on) {
    if (on)
        m_keys.insert({key.account, key.folder});
    else
        m_keys.erase({key.account, key.folder});
}

FavouriteState FavouriteState::load(const QStringList &entries) {
    FavouriteState out;
    for (const QString &entry : entries) {
        FolderKey key;
        if (decodeFolderKey(entry, &key))
            out.set(key, true);
    }
    return out;
}

QStringList FavouriteState::save(const QList<Account> &accounts) const {
    QSet<QString> known;
    for (const Account &a : accounts)
        known.insert(a.id);
    const bool prune = !accounts.isEmpty();
    QStringList out;
    for (const auto &key : m_keys) {
        if (prune && !known.contains(key.first))
            continue;
        out.append(encodeFolderKey(FolderKey{key.first, key.second}));
    }
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) { return a.toUtf8() < b.toUtf8(); });
    return out;
}

} // namespace malachi
