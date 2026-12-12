// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/selection/selection.go and text.go. Swift:
// macos/Sources/MalachiCore/Selection; C#: Malachi.Core/Selections.
//
// The message list's selection of several rows: what the window's actions
// allow for it (combine), that it stays within one account (restrict)
// except in the All Inboxes list (restrictIn, combineAccounts), what it
// becomes when the list changes under it (reconcile), and its texts. One
// row is the row's own flags, unchanged: everything here is about two or
// more. A row stands for one message or, folded, for a conversation's
// members in the folder. Pure logic, no widgets.
#pragma once

#include "core/apimessages.h"
#include "core/catalog.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>

namespace malachi {
namespace selection {

// The most rows Open opens in windows of their own at once.
inline constexpr int MaxOpen = 10;
// The most rows Forward takes into one message (api.MaxForwardMessages).
inline constexpr int MaxForward = MaxForwardMessages;
// api.MaxCrmMessages (backend/pkg/api/crm.go): the most messages of one
// save to eWay-CRM. The CRM types are not typed in this client yet, so the
// limit lives here until they are.
inline constexpr int MaxCrmMessages = 20;

// What the window's actions allow: for one row the action rules' own, for
// several combine's. count is how many rows (0: none).
struct Flags {
    int count = 0;
    // on: something is selected. outbox: queued messages. flagged: the
    // star shows it (several: every row is starred).
    bool on = false;
    bool outbox = false;
    bool flagged = false;

    bool reply = false;
    bool replyAll = false;
    bool forward = false;
    bool star = false;
    bool toggleFlag = false;
    bool trash = false;
    bool archive = false;
    bool junk = false;
    bool move = false;
    bool markRead = false;
    bool markUnread = false;
    bool loadImages = false;
    bool trustSender = false;
    bool changeStatus = false;
    // Open in New Window (several: at most MaxOpen rows).
    bool open = false;
    // Reply writes a comment (the account's capability).
    bool comment = false;
    // crm: Save to eWay-CRM can run (several: every row, at most
    // MaxCrmMessages). crmSaved: the one row is saved there (the
    // saved-state items replace Save); never for several.
    bool crm = false;
    bool crmSaved = false;
    // The rows belong to more than one account, which only the All Inboxes
    // list allows. Its actions run one call per account; Forward, Move To
    // and Save to eWay-CRM need one account and are off (combineAccounts).
    // Never for one row.
    bool mixedAccounts = false;

    bool operator==(const Flags &o) const;
    bool operator!=(const Flags &o) const { return !(*this == o); }
};

// What the window's actions allow for rows, the flags of each selected row
// (one account; the All Inboxes list, which may hold several, uses
// combineAccounts). One row is that row's flags; several:
//   - Mark as Read when any row is unread, Mark as Unread when any is
//     read; the star stars them all unless every row is starred, which
//     unstars them all (flagged: every row starred);
//   - Archive and Junk when any row can go there (those already there
//     stay); Trash, Move To and the star only when every row allows them;
//   - Forward forwards them all in one message, up to MaxForward rows;
//     Open opens up to MaxOpen windows;
//   - Save to eWay-CRM when every row can be saved, up to MaxCrmMessages
//     rows, as one save (never the saved-state items);
//   - Reply, Reply All, Change Status, Load Images and Trust Sender are
//     for one message, and off;
//   - in the outbox Trash cancels the sending of them all, and nothing
//     else goes.
Flags combine(const QList<Flags> &rows);

// combine for the rows of a list that may hold several accounts (the All
// Inboxes list), accounts being the account of each row, index for index.
// When they are of more than one account the selection stays and the
// actions that run one call per account (read, star, Archive, Junk, Trash,
// Open, the Assistant) keep combine's verdict, while those that need one
// account are off: Forward, Move To and Save to eWay-CRM; mixedAccounts
// says so. Rows of one account are combine's.
Flags combineAccounts(const QList<Flags> &rows, const QStringList &accounts);

// More than one distinct account (selection.go mixed).
bool mixedAccounts(const QStringList &accounts);

// What the star does to the selected rows: true stars them, false unstars
// them (Flags::flagged of combine: every row starred).
inline bool flagTarget(const Flags &f) {
    return !f.flagged;
}

// A selected row's key and the account of what it stands for. K needs
// only operator==.
template <typename K>
struct Row {
    K key;
    QString account;
};

// Whether the selected rows belong to more than one account.
template <typename K>
bool mixed(const QList<Row<K>> &rows) {
    for (qsizetype i = 1; i < rows.size(); i++) {
        if (rows[i].account != rows[0].account)
            return true;
    }
    return false;
}

// Keeps the selection within one account, latest's (the row the user added
// last): the rows of another account leave it. rows are the selected rows
// in list order; the result keeps that order. latest not among rows:
// nothing changes.
template <typename K>
QList<K> restrict(const QList<Row<K>> &rows, const K &latest) {
    QString account;
    bool found = false;
    for (const Row<K> &r : rows) {
        if (r.key == latest) {
            account = r.account;
            found = true;
            break;
        }
    }
    QList<K> out;
    out.reserve(rows.size());
    for (const Row<K> &r : rows) {
        if (!found || r.account == account)
            out.append(r.key);
    }
    return out;
}

// restrict in a list that may or may not span accounts: in the All Inboxes
// list (crossAccount) the selection may hold rows of every account and
// nothing leaves it; in any other list it is restrict.
template <typename K>
QList<K> restrictIn(const QList<Row<K>> &rows, const K &latest, bool crossAccount) {
    if (!crossAccount)
        return restrict(rows, latest);
    QList<K> out;
    out.reserve(rows.size());
    for (const Row<K> &r : rows)
        out.append(r.key);
    return out;
}

// The selection after the list changed under it (a reload, a page, a
// conversation folded, rows removed): each previous key in order resolved
// to what the list shows it as now (itself; a member row folded away as
// its conversation row) or gone (nothing), without duplicates. When
// nothing is left and neighbour is given, the row it names (the one now
// where the first selected row was) is selected instead; it may say none.
//
// K needs only operator==, so duplicates are found by comparing with what
// was kept: quadratic in the rows that stay, which a selection bears.
template <typename K>
QList<K> reconcile(const QList<K> &prev, const std::function<std::optional<K>(const K &)> &resolve,
                   const std::function<std::optional<K>()> &neighbour = nullptr) {
    QList<K> out;
    for (const K &k : prev) {
        const std::optional<K> now = resolve(k);
        if (!now)
            continue;
        bool seen = false;
        for (const K &kept : out) {
            if (kept == *now) {
                seen = true;
                break;
            }
        }
        if (!seen)
            out.append(*now);
    }
    if (out.isEmpty() && !prev.isEmpty() && neighbour) {
        if (const std::optional<K> k = neighbour())
            out.append(*k);
    }
    return out;
}

// The reading pane's page while n rows are selected.
QString selectedText(const Catalog &tr, int n);
// Asks before Trash cancels the sending of n queued messages at once.
QString cancelSendingQuestion(const Catalog &tr, int n);

} // namespace selection
} // namespace malachi
