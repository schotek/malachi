// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The outbox's rules: a port of the pure parts of
// ui/internal/window/outbox.go (outboxBannerText, the counting of
// trackOutbox, the optimistic state of retryOutbox).
#pragma once

#include "core/apimessages.h"
#include "core/catalog.h"

#include <QHash>
#include <QString>

#include <optional>

namespace malachi::outbox {

// What the reading view says about a queued message: the banner's title,
// the label of its only button ("Retry" for a failed send, "" otherwise),
// and whether there is a banner at all (outboxBannerText).
struct Banner {
    QString title;
    QString button;
    bool shown = false;
};
Banner bannerText(const std::optional<OutboxInfo> &outbox, const Catalog &tr);

// The state Retry shows at once, ahead of the daemon: queued, no error
// (retryOutbox).
OutboxInfo requeued(const OutboxInfo &outbox);

// Counts what left an account's outbox between two readings of its
// folders: what the user cancelled is not "sent" (trackOutbox).
class Tracker {
public:
    // The outbox of the account holds `total` messages now. The number of
    // messages that were sent since the last reading; 0 at the first one.
    int track(const QString &account, int total);
    // n sends of the account were cancelled here; uncancelled: the daemon
    // refused, they are still queued.
    void cancelled(const QString &account, int n);
    void uncancelled(const QString &account, int n);
    int pendingCancelled(const QString &account) const { return m_cancelled.value(account); }

private:
    QHash<QString, int> m_seen;
    QHash<QString, int> m_cancelled;
};

// The toast of track's result: "%d message sent".
QString sentText(int n, const Catalog &tr);

} // namespace malachi::outbox
