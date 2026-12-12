// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/conversation"
)

// The conversation's chat layout and the cards' signature badges (part 3
// of the Board; board_conversation_chat.go and
// board_conversation_signature.go of the GTK client).
//
// The chat: the toggle in the conversation's heading row shares Mail's
// setting conversation-chat-layout (it writes it, and the layout follows
// it, so a switch in Mail switches the board too). The bubbles are
// board.ChatRows of the case's messages: the user's own on the right,
// every other on the left, each the text board.get carries
// (conversation.BubbleText), shortened to its first lines as Mail's chat
// is (conversation-chat-truncate-mine and -others, BubbleShortened) until
// the user opens it (expandBubble). No body is fetched and no web view
// made: the GTK chat shows the text too unless Render HTML in Chat is on,
// and the board's cards show text only (BoardCard).
//
// A card's badge is the message's signature verdict as Mail shows it
// (signature.BadgeFor, signatures.go badgeFor), folded too; never in a
// bubble. A click opens the same details as Mail's.

// The settings of the board's chat: its layout its own (Omarchy's: the
// Board is a part apart from Mail; GTK shares Mail's
// conversation-chat-layout), the shortening of the bubbles Mail's (the
// gschema's names).
const (
	keyChatLayout         = "board-conversation-chat-layout"
	keyChatTruncateMine   = "conversation-chat-truncate-mine"
	keyChatTruncateOthers = "conversation-chat-truncate-others"
)

// boardChatKey reports a key of the settings the board's chat follows.
func boardChatKey(key string) bool {
	return key == keyChatLayout || key == keyChatTruncateMine || key == keyChatTruncateOthers
}

// BoardChat is the chat layout of the conversation: On while it shows
// (the cards do not), Label and ToolTip the toggle's (board.ChatToggleLabel,
// ChatToggleTooltip: what a click shows), Bubbles oldest first, ShowMore a
// shortened bubble's link.
type BoardChat struct {
	On       bool          `json:"on"`
	Label    string        `json:"label"`
	ToolTip  string        `json:"toolTip"`
	ShowMore string        `json:"showMore"`
	Bubbles  []BoardBubble `json:"bubbles"`
}

// BoardBubble is a row of the chat: Index the message's card, Right the
// user's own; Sender and When over it (When the short date, Date the full
// one for the tooltip); Text the bubble's; Shortened: its first lines
// until expandBubble.
type BoardBubble struct {
	Index     int    `json:"index"`
	Right     bool   `json:"right"`
	Sender    string `json:"sender"`
	When      string `json:"when"`
	Date      string `json:"date"`
	Text      string `json:"text"`
	Shortened bool   `json:"shortened"`
}

// chatOn is the setting conversation-chat-layout.
func (b *BoardBridge) chatOn() bool { return b.readBool(keyChatLayout, false) }

// toggleChat is the toggle and the key c: the setting written, the layout
// following it.
func (b *BoardBridge) toggleChat() {
	b.writeBool(keyChatLayout, !b.chatOn())
	b.changed()
}

// SettingsChanged is a key of the settings changed elsewhere (Mail's
// toggle, Preferences): the chat follows its keys.
func (b *BoardBridge) SettingsChanged(key string) {
	if boardChatKey(key) && !b.stopped {
		b.changed()
	}
	// The assistant's keys (board_assistant.go).
	b.assistantSettingChanged(key)
}

// expandBubble opens the shortened bubble of the card at index until
// another case shows (chatExpandRow; conversation.Expanded is forgotten
// with the case).
func (b *BoardBridge) expandBubble(index int) bool {
	d := b.ctl.View().Detail
	if d == nil || index < 0 || index >= len(d.Messages) {
		return false
	}
	if b.expandedCase != d.ID {
		b.expandedCase, b.expanded = d.ID, map[int]bool{}
	}
	if !b.expanded[index] {
		b.expanded[index] = true
		b.changed()
	}
	return true
}

// chatOf is the chat of d's messages.
func (b *BoardBridge) chatOf(d board.Detail, shown bool) BoardChat {
	tr := b.tr()
	on := b.chatOn()
	out := BoardChat{On: on, Label: board.ChatToggleLabel(on, tr), ToolTip: board.ChatToggleTooltip(on, tr),
		ShowMore: conversation.ChatShowMore(tr), Bubbles: []BoardBubble{}}
	if b.expandedCase != d.ID {
		b.expandedCase, b.expanded = d.ID, map[int]bool{}
	}
	if !on || !shown {
		return out
	}
	mineOn, othersOn := b.readBool(keyChatTruncateMine, false), b.readBool(keyChatTruncateOthers, false)
	dates := boardDates{host: b.host, loc: b.loc}
	for _, row := range board.ChatRows(d.Messages) {
		m := d.Messages[row.Index]
		bubble := BoardBubble{Index: row.Index, Right: row.Right, Sender: m.From, When: m.When,
			Text:      conversation.BubbleText(m.Text),
			Shortened: conversation.BubbleShortened(mineOn, othersOn, m.Mine, b.expanded[row.Index])}
		if !m.Date.IsZero() {
			bubble.Date = dates.DateTime(m.Date)
		}
		out.Bubbles = append(out.Bubbles, bubble)
	}
	return out
}

// badgeOf is m's signature badge (showSignature), with what opens its
// details (openSignature: the member's id, its sender's address, the
// verdict; a sample's card has no id and shows only the verdict).
func (b *BoardBridge) badgeOf(m board.MessageCard) BoardBadge {
	out := badgeFor(m.Signature, b.tr())
	if !out.Shown {
		return BoardBadge{}
	}
	out.MessageID, out.From, out.Summary = string(m.ID), m.Address, m.Signature
	return out
}
