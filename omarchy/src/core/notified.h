// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/notified.go (notifiedSet, notifiedEntry,
// notificationOutdated).
//
// The messages the client sent a desktop notification for that may still
// show, oldest first, each with the folder it was notified in. Only
// messages in the set are ever withdrawn, so nothing is withdrawn blindly.
#pragma once

#include "core/apimessages.h"
#include "core/foldertree.h"
#include "core/rpcclient.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

namespace malachi {

// One notified message and the folder it arrived in.
struct NotifiedEntry {
    QString id;
    FolderKey key;
};

class NotifiedSet {
public:
    // notifiedMax: the notifications remembered at most. The oldest one is
    // withdrawn when a newer one pushes it out: once forgotten it could
    // never be withdrawn again.
    static constexpr int Max = 50;

    // Records the notification of a message in a folder as the newest; a
    // message notified twice keeps one entry. Returns the messages pushed
    // out beyond Max, oldest first, for the caller to withdraw.
    QStringList add(const QString &id, const FolderKey &key);
    // Forgets the given messages and returns those the set held.
    QStringList remove(const QStringList &ids);
    // Forgets the messages notified in a folder and returns them.
    QStringList removeFolder(const FolderKey &key);
    // Forgets the messages of every account not in `keep` and returns them.
    QStringList removeAccountsExcept(const QSet<QString> &keep);
    // A copy of the entries of an account, oldest first.
    QList<NotifiedEntry> ofAccount(const QString &accountId) const;

    const QList<NotifiedEntry> &entries() const { return m_entries; }
    int size() const { return int(m_entries.size()); }

private:
    QStringList drop(const std::function<bool(const NotifiedEntry &)> &match);

    QList<NotifiedEntry> m_entries;
};

// What message.get told about a notified message.
struct NotifiedVerdict {
    bool outdated = false;
    // False when the answer tells nothing (no connection, a timeout, a
    // storage error); the notification then stays.
    bool ok = false;
};

// notificationOutdated: the notification is outdated when the message was
// read or has left the folder it was notified in (`summary`, with `error`
// of kind None), or when the daemon no longer has the message or its
// account.
NotifiedVerdict notificationOutdated(const NotifiedEntry &entry, const MessageSummary &summary,
                                     const CallError &error);

} // namespace malachi
