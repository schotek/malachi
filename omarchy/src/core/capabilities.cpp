// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/capabilities/capabilities.go.

#include "core/capabilities.h"

namespace malachi {
namespace capabilities {

Actions supported(const Situation &s) {
    const Account &a = s.account;
    const bool move = can(a, capability::Move);
    Actions out;
    out.reply = can(a, capability::Reply) || can(a, capability::Comment);
    out.replyAll = can(a, capability::ReplyAll);
    out.forward = can(a, capability::Forward) && (can(a, capability::Compose) || s.composeAccount);
    out.move = move;
    out.trash = can(a, capability::Delete) || s.outbox;
    out.archive = move;
    out.junk = move;
    out.comment = can(a, capability::Comment);
    return out;
}

Actions available(const Situation &s) {
    const Actions sup = supported(s);
    const bool on = s.selected;
    Actions out;
    out.reply = on && sup.reply;
    out.replyAll = on && sup.replyAll;
    out.forward = on && sup.forward;
    out.move = on && sup.move && !s.outbox;
    out.trash = on && sup.trash;
    out.archive = on && sup.archive && !s.outbox && s.archive;
    out.junk = on && sup.junk && !s.outbox && s.junk;
    out.comment = sup.comment;
    return out;
}

QList<Account> forwardAccounts(const QList<Account> &accounts) {
    QList<Account> out;
    for (const Account &a : accounts) {
        if (a.enabled && can(a, capability::Compose))
            out.append(a);
    }
    return out;
}

bool forwardFrom(const QList<Account> &accounts, const QString &from, Account *out) {
    const QList<Account> list = forwardAccounts(accounts);
    for (const Account &a : list) {
        if (a.id == from) {
            if (out)
                *out = a;
            return true;
        }
    }
    if (list.isEmpty())
        return false;
    if (out)
        *out = list.first();
    return true;
}

QList<Account> composeAccounts(const QList<Account> &accounts) {
    QList<Account> out;
    for (const Account &a : accounts) {
        if (can(a, capability::Compose))
            out.append(a);
    }
    return out;
}

QString newMessageFrom(const QList<Account> &accounts, const QString &folder, const QString &message) {
    const QList<Account> list = composeAccounts(accounts);
    for (const QString &id : {folder, message}) {
        if (id.isEmpty())
            continue;
        for (const Account &a : list) {
            if (a.id == id)
                return id;
        }
    }
    return QString();
}

bool canComposeNew(const QList<Account> &accounts) {
    return accounts.isEmpty() || !composeAccounts(accounts).isEmpty();
}

bool inMail(const Account &account) {
    return account.showsInMail();
}

} // namespace capabilities
} // namespace malachi
