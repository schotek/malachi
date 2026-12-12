// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/conversation/reply.go. Swift:
// macos/Sources/MalachiCore/Model/ConversationReply.swift.
//
// The quick-reply bar of the reading pane: a fixed row with a button for
// the mode (Reply, Reply All, and Forward…, which opens the compose
// window straight away), a field for plain text, a button that opens the
// compose window with what was typed, and Send.
//
// The reply goes to the newest message of someone else in the
// conversation (the newest message when the user wrote all of them;
// quickReplyTarget), in a mode the account offers for it
// (quickReplyModes); an issue's conversation offers only a public comment.
// Send takes the daemon's usual way, as the compose window does:
// draft.create on the target, one draft.save whose body is the typed text
// above the original draft.create quoted (quickReplyBody: what the window
// saves with "Include" checked), message.send. The text is the user's
// own, never mail: it becomes HTML here, paragraphs and line breaks with
// everything escaped (quickReplyHtml), no Markdown. Nothing is cut: a text
// over MaxDraftBodyBytes is refused by the daemon's draft.save, and the
// client keeps it in the bar.
#pragma once

#include "core/apicompose.h"
#include "core/catalog.h"
#include "core/conversation.h"

namespace malachi {
namespace conversation {

// The message a quick reply answers: the newest message card (items are
// oldest first) that is neither the user's own nor a sent card; when
// every message is the user's, the newest message card. Events and the
// row of older messages never are. False when m has no message card.
bool quickReplyTarget(const Model &m, Item *out);

// What the bar's mode button chose.
enum class QuickReplyMode {
    // Answers the sender (on an issue: a public comment).
    Reply,
    // Answers everyone.
    ReplyAll,
    // The menu's Forward…: it never sends from the bar but opens the
    // compose window with a forward of the target.
    Forward,
};

// The draft.create mode of m.
ComposeMode composeMode(QuickReplyMode m);

// The modes the bar offers for actions a, the target's card actions
// (cardActions), in the menu's order: Reply, Reply All, Forward, each when
// a has it. An account that comments offers Reply only: the comment.
// Empty when a offers none of them (the bar is hidden then).
QList<QuickReplyMode> quickReplyModes(const capabilities::Actions &a);

// The HTML of the user's own text typed in the bar: line ends normalised
// (CRLF and CR to LF), paragraphs split on one or more blank lines (a
// line of spaces only is blank), each paragraph a <p> with its lines
// joined by <br>, every line escaped as Go's html.EscapeString does;
// blank lines before the first and after the last paragraph are dropped.
// Empty for text with no line that is not blank. It never cuts.
QString quickReplyHtml(const QString &text);

// A text with nothing to send: spaces, control and format (Cf) characters
// only. Send is disabled then.
bool quickReplyBlank(const QString &text);

// The body draft.save gets for a quick reply in mode with the user's own
// text own on draft d (draft.create's result): what the compose window
// saves with "Include" checked, the own HTML, a line break and the
// original draft.create quoted; a comment draft (and a draft without a
// body) is the own HTML alone.
QString quickReplyBody(ComposeMode mode, const QString &own, const Draft &d);

// The placeholder and accessible name of the bar's field.
QString quickReplyPlaceholder(bool comment, const Catalog &tr);

// The tooltip of the bar's mode button, which names the target's sender
// (Item::sender, already cleaned for one line). Empty for Forward and when
// the target has no sender.
QString quickReplyTargetTooltip(QuickReplyMode mode, const QString &sender, const Catalog &tr);

// The tooltip and accessible name of the bar's button that opens the
// compose window with what was typed.
QString quickReplyOpenWindowLabel(const Catalog &tr);

// The item of the mode button's menu that opens the compose window with a
// forward of the target.
QString quickReplyForwardLabel(const Catalog &tr);

// The model of one message for the quick-reply bar under the reading
// pane's page of a single message: the bar answers that message, whoever
// wrote it. The model's thread is the message's; its one item is a
// Message with the cleaned sender and mine as the caller says. An event
// of an issue is an Event, so that the bar finds no target and hides; a
// message without an id makes an empty model. For the bar only.
Model singleModel(const MessageSummary &s, bool mine);

// Whether the user of account wrote message s, by the rule of Item::mine:
// the window's mine for singleModel.
bool isMine(const MessageSummary &s, const Account &account);

} // namespace conversation
} // namespace malachi
