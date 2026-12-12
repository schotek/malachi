// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/selection/selection.go and text.go.

#include "core/selection.h"

namespace malachi {
namespace selection {

bool Flags::operator==(const Flags &o) const {
    return count == o.count && on == o.on && outbox == o.outbox && flagged == o.flagged && reply == o.reply
           && replyAll == o.replyAll && forward == o.forward && star == o.star && toggleFlag == o.toggleFlag
           && trash == o.trash && archive == o.archive && junk == o.junk && move == o.move && markRead == o.markRead
           && markUnread == o.markUnread && loadImages == o.loadImages && trustSender == o.trustSender
           && changeStatus == o.changeStatus && open == o.open && comment == o.comment && crm == o.crm
           && crmSaved == o.crmSaved && mixedAccounts == o.mixedAccounts;
}

Flags combine(const QList<Flags> &rows) {
    if (rows.isEmpty())
        return Flags();
    if (rows.size() == 1) {
        Flags f = rows[0];
        f.count = 1;
        f.open = f.on;
        return f;
    }
    const qsizetype n = rows.size();
    Flags out;
    out.count = int(n);
    out.on = true;
    out.outbox = true;
    out.flagged = true;
    out.comment = rows[0].comment;
    out.forward = n <= MaxForward;
    out.star = true;
    out.toggleFlag = true;
    out.trash = true;
    out.move = true;
    out.open = n <= MaxOpen;
    out.crm = n <= MaxCrmMessages;
    for (const Flags &r : rows) {
        out.outbox = out.outbox && r.outbox;
        out.flagged = out.flagged && r.flagged;
        out.forward = out.forward && r.forward;
        out.star = out.star && r.star;
        out.toggleFlag = out.toggleFlag && r.toggleFlag;
        out.trash = out.trash && r.trash;
        out.move = out.move && r.move;
        out.crm = out.crm && r.crm;
        out.archive = out.archive || r.archive;
        out.junk = out.junk || r.junk;
        out.markRead = out.markRead || r.markRead;
        out.markUnread = out.markUnread || r.markUnread;
    }
    if (out.outbox) {
        out.forward = out.star = out.toggleFlag = out.move = false;
        out.archive = out.junk = out.markRead = out.markUnread = false;
        out.crm = false;
    }
    return out;
}

bool mixedAccounts(const QStringList &accounts) {
    for (qsizetype i = 1; i < accounts.size(); i++) {
        if (accounts[i] != accounts[0])
            return true;
    }
    return false;
}

Flags combineAccounts(const QList<Flags> &rows, const QStringList &accounts) {
    Flags out = combine(rows);
    if (rows.size() < 2 || !mixedAccounts(accounts))
        return out;
    out.mixedAccounts = true;
    out.forward = out.move = out.crm = false;
    return out;
}

QString selectedText(const Catalog &tr, int n) {
    // TRANSLATORS: The reading pane while several messages are selected in the list; %d is their number.
    return tr.n(QStringLiteral("%d message selected"), QStringLiteral("%d messages selected"), n);
}

QString cancelSendingQuestion(const Catalog &tr, int n) {
    // TRANSLATORS: The question before the sending of several queued messages is cancelled; %d is their number.
    return tr.n(QStringLiteral("Cancel sending %d message?"), QStringLiteral("Cancel sending %d messages?"), n);
}

} // namespace selection
} // namespace malachi
