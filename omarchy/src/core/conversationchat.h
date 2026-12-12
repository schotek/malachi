// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/conversation/chat.go (ChatSide, ChatRowKind,
// ChatRow, ChatRows, ChatScrollTo, BubbleText, BubbleRendersHTML,
// ChatPreviewLines, BubbleShortened, Expanded and the texts). Swift:
// macos/Sources/MalachiCore/Model/ConversationChat.swift.
//
// The conversation shows in one of two layouts, which a toggle above it
// switches for every conversation (conversation-chat-layout): the timeline
// and the chat. The chat reads like a messaging app: the others' messages
// as bubbles on the left, the user's on the right, oldest first from the
// top, open at the end. A bubble is plain text only (or, with
// conversation-chat-html, the sanitised HTML in the locked web view);
// events and the row of older messages are centred rows; the drafts come
// last. The model does not change: the chat is a second layout over the
// same conversation controller and its cache of bodies.
#pragma once

#include "core/catalog.h"
#include "core/conversation.h"
#include "core/conversationdrafts.h"

#include <QList>
#include <QSet>
#include <QString>

namespace malachi {
namespace conversation {

// Where a row of the chat stands.
enum class ChatSide {
    Left,   // a message of someone else
    Right,  // the user's own message, sent reply or draft
    Center, // a row without a bubble (an issue event, the row of older messages)
};

// What a row of the chat is.
enum class ChatRowKind {
    Bubble,    // a message: a mail message, a sent reply, a description or comment
    Draft,     // an unsent reply or comment (a DraftCard)
    Event,     // an issue's status or assignee changes, an answer to an invitation
    Truncated, // the row that says how many older messages are left out
};

// One row of the chat.
struct ChatRow {
    ChatRowKind kind = ChatRowKind::Bubble;
    ChatSide side = ChatSide::Left;
    // The model's item of a Bubble, Event or Truncated (whose text is the
    // row's sentence); default for a Draft.
    Item item;
    // The draft card of a Draft; default otherwise.
    DraftCard draft;
};

// The rows of the chat of m, top to bottom: the row of older messages
// first when there is one, then the items of m in the model's order, a
// message as a bubble and an event centred, then the drafts at the end, on
// the right, the oldest saved first (equal updatedAt in the order given).
// A bubble stands on the right when the user wrote it (mine) or it is the
// user's reply in Sent (sent).
QList<ChatRow> chatRows(const Model &m, const QList<DraftCard> &drafts);

// The index into rows the chat scrolls to when it opens a conversation:
// the last row; -1 when there are no rows.
int chatScrollTo(const QList<ChatRow> &rows);

// The text of a message bubble from the plain text of its loaded body:
// cleaned as a draft card's text is (cleanBlock, at most DraftTextBytes),
// without rules (lines of separator characters only); empty for an empty
// text.
QString bubbleText(const QString &text);

// The label of the toggle above the conversation; it names the layout a
// click shows (on: the chat is shown).
QString chatToggleLabel(bool on, const Catalog &tr);
// The tooltip of the toggle, which follows its state as the label does.
QString chatToggleTooltip(bool on, const Catalog &tr);

// Whether a bubble shows the message's sanitised HTML in the locked web
// view instead of its plain text: the preference is on, the loaded body
// has HTML and it is not withheld.
bool bubbleRendersHtml(bool setting, bool hasHtml, bool withheld);

// The title and subtitle of the preference's row (conversation-chat-html).
QString chatHtmlRowTitle(const Catalog &tr);
QString chatHtmlRowSubtitle(const Catalog &tr);

// How many lines of a message a shortened bubble shows. A draft bubble is
// always shortened to these lines and a click on it opens the draft.
inline constexpr int ChatPreviewLines = 3;

// Whether a message bubble shows the shortened preview: the preference of
// the bubble's side is on (mine: conversation-chat-truncate-mine; else
// conversation-chat-truncate-others) and the user has not expanded it.
bool bubbleShortened(bool mineOn, bool othersOn, bool mine, bool expanded);

// The set of messages the user expanded in the conversation shown;
// forgotten when another conversation is selected, never persisted.
class Expanded {
public:
    // Records that the user expanded the bubble of message id; an empty
    // id is ignored.
    void expand(const QString &id);
    // Whether the user expanded the bubble of message id.
    bool is(const QString &id) const;
    // Forgets every expanded bubble.
    void reset();

private:
    QSet<QString> m_messages;
};

// The hint under a shortened message bubble (never under a draft bubble).
QString chatShowMore(const Catalog &tr);
// The title of the group of the conversation switches in Preferences.
QString chatPreferencesGroupTitle(const Catalog &tr);
// The rows of conversation-chat-truncate-mine and -others, and their
// shared subtitle.
QString chatTruncateMineRowTitle(const Catalog &tr);
QString chatTruncateOthersRowTitle(const Catalog &tr);
QString chatTruncateRowSubtitle(const Catalog &tr);

} // namespace conversation
} // namespace malachi
