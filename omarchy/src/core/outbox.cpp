// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/outbox.h"

#include "core/readerformat.h"
#include "core/rpcclient.h"

namespace malachi::outbox {

namespace {

QString T(const char *msgid) {
    return QString::fromUtf8(msgid);
}

} // namespace

Banner bannerText(const std::optional<OutboxInfo> &outbox, const Catalog &tr) {
    if (!outbox)
        return Banner();
    switch (outbox->state) {
    case OutboxState::Queued:
        return Banner{tr.t(T("Queued for sending")), QString(), true};
    case OutboxState::Sending:
        return Banner{tr.t(T("Sending…")), QString(), true};
    case OutboxState::Failed: {
        // Without an error of the daemon the sentence is the one of an
        // unknown failure, as widget.RPCErrorText(what, nil) has it.
        CallError error;
        if (outbox->error) {
            error.kind = CallError::Kind::Daemon;
            error.error = *outbox->error;
        }
        return Banner{reading::rpcErrorText(tr.t(T("Sending the message")), error, tr), tr.t(T("Retry")), true};
    }
    case OutboxState::Unknown:
    case OutboxState::Sent:
        break;
    }
    return Banner();
}

OutboxInfo requeued(const OutboxInfo &outbox) {
    OutboxInfo o = outbox;
    o.state = OutboxState::Queued;
    o.stateName = QStringLiteral("queued");
    o.error.reset();
    return o;
}

int Tracker::track(const QString &account, int total) {
    const bool known = m_seen.contains(account);
    const int seen = m_seen.value(account);
    m_seen.insert(account, total);
    if (!known)
        return 0;
    const int shrink = qMax(seen - total, 0);
    const int cancelled = qMin(m_cancelled.value(account), shrink);
    if (cancelled > 0)
        m_cancelled[account] -= cancelled;
    return shrink - cancelled;
}

void Tracker::cancelled(const QString &account, int n) {
    if (n > 0)
        m_cancelled[account] += n;
}

void Tracker::uncancelled(const QString &account, int n) {
    if (m_cancelled.contains(account))
        m_cancelled[account] = qMax(0, m_cancelled.value(account) - n);
}

QString sentText(int n, const Catalog &tr) {
    return tr.n(T("%d message sent"), T("%d messages sent"), n, {n});
}

} // namespace malachi::outbox
