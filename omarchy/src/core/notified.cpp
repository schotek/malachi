// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/notified.h"

namespace malachi {

QStringList NotifiedSet::add(const QString &id, const FolderKey &key) {
    drop([&](const NotifiedEntry &e) { return e.id == id; });
    m_entries.append(NotifiedEntry{id, key});
    QStringList evicted;
    const int over = int(m_entries.size()) - Max;
    if (over > 0) {
        for (int i = 0; i < over; i++)
            evicted.append(m_entries.at(i).id);
        m_entries.remove(0, over);
    }
    return evicted;
}

QStringList NotifiedSet::remove(const QStringList &ids) {
    if (m_entries.isEmpty())
        return {};
    const QSet<QString> want(ids.begin(), ids.end());
    return drop([&](const NotifiedEntry &e) { return want.contains(e.id); });
}

QStringList NotifiedSet::removeFolder(const FolderKey &key) {
    return drop([&](const NotifiedEntry &e) { return e.key == key; });
}

QStringList NotifiedSet::removeAccountsExcept(const QSet<QString> &keep) {
    return drop([&](const NotifiedEntry &e) { return !keep.contains(e.key.account); });
}

QList<NotifiedEntry> NotifiedSet::ofAccount(const QString &accountId) const {
    QList<NotifiedEntry> out;
    for (const NotifiedEntry &e : m_entries) {
        if (e.key.account == accountId)
            out.append(e);
    }
    return out;
}

QStringList NotifiedSet::drop(const std::function<bool(const NotifiedEntry &)> &match) {
    QStringList removed;
    QList<NotifiedEntry> kept;
    kept.reserve(m_entries.size());
    for (const NotifiedEntry &e : m_entries) {
        if (match(e))
            removed.append(e.id);
        else
            kept.append(e);
    }
    m_entries = kept;
    return removed;
}

NotifiedVerdict notificationOutdated(const NotifiedEntry &entry, const MessageSummary &summary,
                                     const CallError &error) {
    if (error.kind == CallError::Kind::None) {
        const bool moved = !summary.folderId.isEmpty() && summary.folderId != entry.key.folder;
        return {moved || summary.isSeen(), true};
    }
    if (error.kind == CallError::Kind::Daemon &&
        (error.error.code == ErrorCode::MessageNotFound || error.error.code == ErrorCode::AccountNotFound))
        return {true, true};
    return {false, false};
}

} // namespace malachi
