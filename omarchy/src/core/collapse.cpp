// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/collapse.h"

#include <QByteArray>
#include <QSet>

#include <algorithm>

namespace malachi {

namespace {

// sort.Strings: Go orders strings by their bytes, which differs from the
// order of UTF-16 units for characters outside the BMP.
void sortAsGo(QStringList *list) {
    QList<std::pair<QByteArray, QString>> keyed;
    keyed.reserve(list->size());
    for (const QString &s : std::as_const(*list))
        keyed.append({s.toUtf8(), s});
    std::sort(keyed.begin(), keyed.end(),
              [](const std::pair<QByteArray, QString> &a, const std::pair<QByteArray, QString> &b) {
                  return a.first < b.first;
              });
    list->clear();
    for (const auto &item : std::as_const(keyed))
        list->append(item.second);
}

} // namespace

QString encodeFolderKey(const FolderKey &key) {
    return key.account + QLatin1String(CollapseSeparator) + key.folder;
}

bool decodeFolderKey(const QString &entry, FolderKey *out) {
    const qsizetype cut = entry.indexOf(QLatin1String(CollapseSeparator));
    if (cut <= 0 || cut == entry.size() - 1)
        return false;
    if (out)
        *out = FolderKey{entry.left(cut), entry.mid(cut + 1)};
    return true;
}

bool CollapseState::folderCollapsed(const FolderKey &key) const {
    return m_folders.find({key.account, key.folder}) != m_folders.end();
}

bool CollapseState::accountCollapsed(const QString &accountId) const {
    return m_accounts.find(accountId) != m_accounts.end();
}

bool CollapseState::favouritesCollapsed() const {
    return accountCollapsed(QString::fromLatin1(CollapseFavourites));
}

void CollapseState::setFolder(const FolderKey &key, bool collapsed) {
    if (collapsed)
        m_folders.insert({key.account, key.folder});
    else
        m_folders.erase({key.account, key.folder});
}

void CollapseState::setAccount(const QString &accountId, bool collapsed) {
    if (collapsed)
        m_accounts.insert(accountId);
    else
        m_accounts.erase(accountId);
}

void CollapseState::setFavourites(bool collapsed) {
    setAccount(QString::fromLatin1(CollapseFavourites), collapsed);
}

CollapseState CollapseState::load(const QStringList &folders, const QStringList &accounts) {
    CollapseState state;
    for (const QString &entry : folders) {
        FolderKey key;
        if (decodeFolderKey(entry, &key))
            state.m_folders.insert({key.account, key.folder});
    }
    for (const QString &entry : accounts) {
        const QString id = entry.trimmed();
        if (!id.isEmpty())
            state.m_accounts.insert(id);
    }
    return state;
}

void CollapseState::save(const QList<Account> &accounts, QStringList *folders, QStringList *accountIds) const {
    QSet<QString> known;
    known.reserve(accounts.size());
    for (const Account &account : accounts)
        known.insert(account.id);
    const bool prune = !accounts.isEmpty();

    if (folders) {
        folders->clear();
        for (const auto &key : m_folders) {
            if (prune && !known.contains(key.first))
                continue;
            folders->append(encodeFolderKey(FolderKey{key.first, key.second}));
        }
        sortAsGo(folders);
    }
    if (accountIds) {
        accountIds->clear();
        for (const QString &id : m_accounts) {
            if (prune && !known.contains(id) && id != QLatin1String(CollapseFavourites))
                continue;
            accountIds->append(id);
        }
        sortAsGo(accountIds);
    }
}

} // namespace malachi
