// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/conversation/conversation.go (IsConversationRow,
// ItemKind, Item, Model with Index, Build, Merge, MergeSent, Remove,
// CardActions, the truncated row, mine, sender) and invitation.go
// (IsInvitationReply, InvitationReplyLine, invitationReplyItem). The
// names are Go's. Swift: macos/Sources/MalachiCore/Model/Conversation.swift.
//
// Selecting a folded conversation row of the grouped list shows every
// member the folder holds, and the user's replies the folder lacks,
// stacked oldest first with full bodies. The model turns the answer of a
// folder-scoped thread.get with withSent into the items the pane stacks
// and keeps them in step when a member arrives or goes.
//
// Every string of a member is a sender's or a site's: plain text only.
#pragma once

#include "core/apimessages.h"
#include "core/apitypes.h"
#include "core/capabilities.h"
#include "core/catalog.h"
#include "core/conversationissuecard.h"

#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace malachi {
namespace conversation {

// What an item of the stack is.
enum class ItemKind {
    // A message card: a mail message, or the description or a comment of
    // an issue.
    Message,
    // A compact row of an issue's status or assignee changes, or of an
    // answer to an invitation.
    Event,
    // The row on top that says how many older members are left out.
    Truncated,
};

// One entry of the stack.
struct Item {
    ItemKind kind = ItemKind::Message;
    // The member (Message and Event); default for Truncated.
    MessageSummary message;
    // The name the card's compact header shows: the display name (else
    // the address) of the first sender that has one, cleaned for one line;
    // empty when there is none.
    QString sender;
    // An unread message card or answer to an invitation; an issue's event
    // and a sent card are never unread.
    bool unread = false;
    // A card of the user's reply in a sent folder that the folder lacks.
    bool sent = false;
    // A member the account's own user wrote (isMine).
    bool mine = false;
    // An internal comment of a service-desk issue and its badge; who
    // relayed a comment; the badge of an edited comment. Empty for mail.
    bool internal = false;
    QString internalLabel;
    QString via;
    QString edited;
    // The sentences of an event, and them on one line.
    QStringList eventLines;
    QString eventText;
    // The sentence of Truncated.
    QString text;
};

// What the reading pane shows of one conversation.
struct Model {
    // The conversation.
    QString thread;
    // The stack, oldest first by (date, id).
    QList<Item> items;
    // How many older members are not in items.
    int earlier = 0;
    // The members opening the conversation marks read, in the order of
    // items.
    QStringList markRead;
    // The index into items the pane scrolls to when it opens the
    // conversation; -1 when items is empty. (Go's zero Model has 0 here;
    // every model a function makes sets it.)
    int scrollTo = -1;
    // The issue card shown once above the stack of a Jira conversation
    // (issueCard without an item: no badges); none for mail and for an
    // empty model.
    std::optional<IssueCard> issue;

    // The position in items of the member id; -1 when it is not shown.
    int index(const QString &id) const;
};

// Whether a listed conversation's selection shows the whole conversation:
// two or more messages, the members in the folder, the user's replies in
// Sent it lacks (sentCount) and the user's unsent replies (draftCount)
// together.
bool isConversationRow(const ThreadSummary &t);

// Build makes the model of a conversation from a folder-scoped thread.get:
// thread is its summary, members its folder members, sent the user's
// replies in Sent the folder lacks, account the account they belong to.
// Members are ordered oldest first by (date, id); a member without an id
// and a repeated id (the first kept) are dropped; beyond MaxThreadMessages
// only the newest are kept. An event whose changes this client does not
// know at all is left out. earlier counts the members of
// thread.messageCount that are not among the members. The sent ones are
// put among the members by (date, id) as sent cards under the same rules,
// without an id that is a member's or an event; when older members are
// left out, a sent one older than the oldest member shown is left out
// too. The issue card is the thread's issue, else the newest member's. No
// member to show makes an empty model with earlier 0.
Model build(const ThreadSummary &thread, const QList<MessageSummary> &members, const QList<MessageSummary> &sent,
            const Account &account, const Catalog &tr);

// Merge puts a member that arrived while the conversation is shown in its
// place by (date, id), or replaces the shown member with the same id. A
// message without an id, or of another conversation, leaves the model as
// it is. A member with an issue refreshes the issue card. A sent card with
// the member's id gives way to it.
Model merge(const Model &m, const MessageSummary &arrived, const Account &account, const Catalog &tr);

// Merge for a sent card: put in its place as a sent card, or replacing the
// sent card with its id. No id, another conversation, a member's id, an
// event, or an empty model leave the model as it is; when older members
// are left out, one older than the oldest member shown is dropped.
Model mergeSent(const Model &m, const MessageSummary &arrived, const Account &account, const Catalog &tr);

// Drops the member or sent card id. When the last shown member goes, the
// model becomes empty and keeps earlier, whatever sent cards are left.
Model remove(const Model &m, const QString &id);

// invitation.go InvitationReplyLine: the sentence of an answer to an
// invitation (api.EventResponse: "accepted", "tentative", "declined", any
// other the generic sentence).
QString invitationReplyLine(const QString &response, const Catalog &tr);

// invitation.go IsInvitationReply: an answer to an invitation (an iTIP
// REPLY): a message with an empty body that only carries the answer.
bool isInvitationReply(const MessageSummary &s);

// The buttons a card offers: Reply (labelled Comment when comment is
// set), Reply All and Forward, as the message toolbar would offer them
// for this member alone. composeAccount: some enabled account can
// compose. An event offers none; move, trash, archive and junk are never
// set here.
capabilities::Actions cardActions(const Account &account, const MessageSummary &m, bool composeAccount);

// Whether the user of account wrote member s (Item::mine): an item of an
// issue says so itself, and a comment an integration relayed (via) never
// is; a mail message is the user's when the address of its first sender
// is the account's, compared without case and surrounding space.
bool mine(const MessageSummary &s, const Account &account);

// The cleaned display name (else address) of the first address that has
// one.
QString sender(const QList<Address> &from);

// Whether two summaries are the same in every member, nested ones too (Go's
// reflect.DeepEqual of two api.MessageSummary values, which the
// controller uses to tell a member that changed).
bool sameSummary(const MessageSummary &a, const MessageSummary &b);
// Whether two models are the same in every member (reflect.DeepEqual of two
// Model values).
bool sameModel(const Model &a, const Model &b);

} // namespace conversation
} // namespace malachi
