// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/conversation/drafts.go (DraftCard, Drafts,
// SameDrafts, DraftsFirst and the texts of a draft card). Swift:
// macos/Sources/MalachiCore/Model/ConversationDrafts.swift.
//
// The user's unsent replies to the conversation (thread.get's drafts with
// withDrafts), on an issue the unsent comments, are draft cards: the pane
// shows them right under what opened the conversation, newest first, with
// a Draft badge, when they were saved, their plain text and Edit and
// Discard. They are no members: never unread, never marked read, never
// folded, and not in Model::items.
#pragma once

#include "core/apicompose.h"
#include "core/apitypes.h"
#include "core/catalog.h"

#include <QJsonArray>
#include <QList>
#include <QString>

namespace malachi {
namespace conversation {

// The text a draft card shows at most, in bytes of UTF-8; Edit shows it
// whole.
inline constexpr int DraftTextBytes = 64 << 10;

// One draft card.
struct DraftCard {
    // The draft as thread.get returned it: what Edit opens.
    Draft draft;
    // The name of the card's avatar: the user's own (the account's display
    // name, else its address), cleaned for one line.
    QString sender;
    // The draft's plain text, cleaned (cleanBlock), at most
    // DraftTextBytes; empty for an empty draft.
    QString text;
    // A comment draft of an issue: Edit opens the comment window.
    bool comment = false;
    // A comment draft only the service-desk team will read, and its badge.
    bool internal = false;
    QString internalLabel;
};

// The draft cards of a conversation from thread.get's drafts: those of the
// account only, without an id or with a repeated one (the first kept),
// newest updatedAt first (ties by id, the greater first), at most
// MaxThreadDrafts.
QList<DraftCard> drafts(const QList<Draft> &drafts, const Account &account, const Catalog &tr);
// The drafts of thread.get (ThreadGetResult::drafts): every entry that
// reads as a draft; one that does not is dropped.
QList<Draft> draftsOf(const QJsonArray &drafts);

// Whether two lists of draft cards show the same: the same drafts in the
// same order at the same versions.
bool sameDrafts(const QList<DraftCard> &a, const QList<DraftCard> &b);

// Where the pane puts the draft cards among the items it shows: right
// after the card that opened the conversation when it is first (root 0),
// else first.
int draftsFirst(int root);

// The texts of a draft card.
QString draftBadge(const Catalog &tr);
QString draftEditLabel(const Catalog &tr);
QString draftDiscardLabel(const Catalog &tr);
QString discardQuestion(const Catalog &tr);
// The toast of an Edit whose draft is gone.
QString draftGone(const Catalog &tr);
// The line that says when the draft was saved; when is the client's own
// short date of updatedAt.
QString draftSaved(const QString &when, const Catalog &tr);

} // namespace conversation
} // namespace malachi
