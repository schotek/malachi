// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/action_rules.go. Swift:
// macos/Sources/MalachiCore (ActionRules.swift).
//
// The pure rules of the per-message actions: which actions the selected
// row allows, as far as its account offers them (core/capabilities.h: a
// Jira account has no Reply, Forward or Trash of its own, comments instead
// of replying and forwards from a mail account). A controller applies
// them to the toolbar, the menus and the keys; several selected rows
// combine their states with selection::combine / combineAccounts over
// flags() and come back through with().
//
// Not ported: the inputs of Save to eWay-CRM, Print and the assistant
// (the fields crm and crmSaved of selection::Flags stay false).
#pragma once

#include "core/capabilities.h"
#include "core/liststate.h"
#include "core/selection.h"

namespace malachi {

// What the per-message buttons and actions allow for the selected row.
struct ActionState {
    // How many rows are selected (several combine the rows' states);
    // open: Open in New Window can open them.
    int count = 0;
    bool open = false;
    // The selected rows are of more than one account (the All Inboxes
    // list).
    bool mixed = false;
    // on: a row is selected; outbox: it is a queued message; flagged: the
    // star shows it (a conversation row: any member is flagged).
    bool on = false;
    bool outbox = false;
    bool flagged = false;

    bool reply = false;
    bool replyAll = false;
    bool forward = false;
    bool star = false;
    bool trash = false;
    bool archive = false;
    bool junk = false;
    // The row can go to another folder of its account (Move To).
    bool move = false;
    bool markRead = false;
    bool markUnread = false;
    bool toggleFlag = false;
    bool loadImages = false;
    bool trustSender = false;
    // The row's account changes the status of the row's issue
    // (jira::canTransition, a message of an issue).
    bool changeStatus = false;
    // Reply writes a comment on the issue (the account has the comment
    // capability), labelled "Comment".
    bool comment = false;
    // The actions the account offers at all, whatever is selected; with
    // nothing selected, those of the listed folder's account. A client
    // hides the others where it can.
    capabilities::Actions supported;

    bool operator==(const ActionState &o) const;
    bool operator!=(const ActionState &o) const { return !(*this == o); }

    // The state as the selection rules take it.
    selection::Flags flags() const;
    // This state with the selection's flags f; the account's offers
    // (supported, comment) stay this one's.
    ActionState with(const selection::Flags &f) const;
};

// The state for `row` (`on` false: nothing selected, idleActionState).
// Archive and junk need the account's role folder and the row not in it
// already; mark read and unread follow the seen flag, a conversation row
// being read when every member is and flagged when any is. A queued
// message of the outbox keeps only reply, forward and trash (which cancels
// the send; the daemon refuses flags and moves). Reply, Reply All,
// Forward, Trash, Archive and Junk need the account's capabilities as
// well (capabilities::available).
ActionState messageActionState(const ListState &m, const ListRow &row, bool on);

// messageActionState with nothing selected: everything is off, and
// supported and comment are those of the listed folder's account (none
// listed: the mail default), so that the toolbar of a Jira folder does not
// show Reply before a row is chosen.
ActionState idleActionState(const ListState &m);

} // namespace malachi
