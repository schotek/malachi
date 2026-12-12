// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/capabilities/capabilities.go. Swift:
// macos/Sources/MalachiCore/Model/Capabilities.swift.
//
// Which message actions a client offers for an account
// (Account.capabilities, docs/api.md): a mail account (imap, graph) can do
// everything, an issue-tracker account (jira) only what its capabilities
// list, for example comment instead of reply, and forward into a mail
// account. Seen and flagged work on every account and are not decided
// here. Which accounts write mail at all (the From list, New Message) is
// composeAccounts and canComposeNew.
//
// Archive and junk need the account's role folder, and a queued message in
// the outbox keeps reply, forward and trash (which cancels the send). Pure,
// and holds no text.
#pragma once

#include "core/apitypes.h"

#include <QList>
#include <QString>

namespace malachi {
namespace capabilities {

// Whether the account has the capability (Go Can; it is Account::can:
// absent capabilities, from a daemon before them, mean the mail ones, an
// empty list means none).
inline bool can(const Account &account, const char *capability) { return account.can(capability); }

// What the rules look at.
struct Situation {
    // The selected row's account; with nothing selected, the account of
    // the listed folder. A default-constructed one (no folder listed) has
    // no capabilities sent, the mail default.
    Account account;
    // A row is selected and the actions are on at all.
    bool selected = false;
    // The row is a queued message in the account's outbox (with nothing
    // selected: the listed folder is the outbox).
    bool outbox = false;
    // The account has such a role folder and the row is not in it already.
    bool archive = false;
    bool junk = false;
    // Some enabled account can compose (forwardAccounts is not empty): the
    // forward of an issue goes out from a mail account.
    bool composeAccount = false;
};

// The message actions, each true when offered.
struct Actions {
    bool reply = false;
    bool replyAll = false;
    bool forward = false;
    bool move = false;
    bool trash = false;
    bool archive = false;
    bool junk = false;
    // Reply writes a comment on the issue: a client labels it "Comment".
    bool comment = false;

    bool operator==(const Actions &o) const {
        return reply == o.reply && replyAll == o.replyAll && forward == o.forward && move == o.move
            && trash == o.trash && archive == o.archive && junk == o.junk && comment == o.comment;
    }
    bool operator!=(const Actions &o) const { return !(*this == o); }
};

// The actions the account offers at all, whatever is selected: a client
// hides the others (or disables them where it cannot hide), and labels
// Reply by comment. Reply needs reply or comment, Forward needs forward
// and an account to send from (the account itself, or another enabled one
// that composes), Trash needs delete except in the outbox (cancelling a
// queued message), Move, Archive and Junk need move.
Actions supported(const Situation &s);

// The actions enabled now: the supported ones while a row is selected,
// archive and junk only with the role folder, and for a queued message
// only reply, reply all, forward and trash (the daemon refuses moves in
// the outbox). comment is supported's, selected or not.
Actions available(const Situation &s);

// The accounts a message can be forwarded from: the enabled ones that
// compose, in the given order.
QList<Account> forwardAccounts(const QList<Account> &accounts);

// Picks the account a message of account `from` is forwarded from: `from`
// itself when it is enabled and composes, else the first of
// forwardAccounts. False (and *out untouched) when there is none. When
// the result is not `from`, draft.create names `from` as messageAccountId.
bool forwardFrom(const QList<Account> &accounts, const QString &from, Account *out);

// The accounts a message is written from (the compose window's From
// list): those that compose, in the given order, paused ones included. An
// account that only comments (an issue tracker) writes in the comment mode
// of the window instead, pinned to itself.
QList<Account> composeAccounts(const QList<Account> &accounts);

// The account a new message is written from: the account of the folder
// the main window shows, else the account of its selected message (the
// unified inbox is of no account), when that account composes; empty
// leaves the compose window its first identity.
QString newMessageFrom(const QList<Account> &accounts, const QString &folder, const QString &message);

// Whether New Message is offered: while no account is known or when some
// account composes; never for issue-tracker accounts alone.
bool canComposeNew(const QList<Account> &accounts);

// Whether Mail shows the account once it is enabled: every kind but a
// calendar-only one (caldav), a CRM one (eway) and an AI provider one
// (ai). It is Account::showsInMail.
bool inMail(const Account &account);

} // namespace capabilities
} // namespace malachi
