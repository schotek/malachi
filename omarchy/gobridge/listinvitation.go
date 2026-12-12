// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/conversation"
)

// What a row of the message list shows of a message's invitation (the
// newest member's, for a conversation row): the pill next to the subject,
// the subject struck through for a cancellation, and the preview line.
// The GTK row: widget/message_row.go applyInvitation (calendar.PillKind,
// PillTitle, StrikesSubject) and window/model.go invitationPreview, which
// summaryMessage and thread_model.go summaryThread put in the row's
// snippet. A pure function of its arguments: it needs no calendar source
// (omcalInit's Calendar need not have shown) and never touches the loop.

// ListLook is ListInvitation's answer, the JSON of omcalListInvitation.
type ListLook struct {
	// Pill is "none", "invitation", "update", "cancelled" or "reply"
	// (pillName), the colour of the pill; Title its text, "" for none.
	Pill  string `json:"pill"`
	Title string `json:"title"`
	// Strike: the subject is struck through (a cancellation).
	Strike bool `json:"strike"`
	// Preview is the row's preview line: the event's time, a reply's
	// answer, else snippet unchanged.
	Preview string `json:"preview"`
}

// ListInvitation is the look of a row whose message carries summary (the
// JSON of api.InvitationSummary; empty, null or unreadable: none) and
// whose own preview is snippet.
func ListInvitation(summary []byte, snippet string, env calendar.Env) ListLook {
	var s *api.InvitationSummary
	if len(summary) > 0 && json.Unmarshal(summary, &s) != nil {
		s = nil
	}
	p := calendar.PillKind(s)
	return ListLook{
		Pill:    pillName(p),
		Title:   calendar.PillTitle(p, env.Tr),
		Strike:  calendar.StrikesSubject(p),
		Preview: invitationPreview(s, p, snippet, env),
	}
}

// invitationPreview is window/model.go invitationPreview (the window
// package is GTK's and cannot be linked here): the event's time for an
// invitation, an update or a cancellation (calendar.SummaryTimeLine), the
// answer for a reply (conversation.InvitationReplyLine), instead of the
// body's first words, which a meeting invitation fills with boilerplate;
// snippet otherwise, and when the summary has no time.
func invitationPreview(s *api.InvitationSummary, p calendar.InvitationPill, snippet string, env calendar.Env) string {
	switch p {
	case calendar.PillNone:
		return snippet
	case calendar.PillReply:
		return conversation.InvitationReplyLine(s.ReplyResponse, env.Tr)
	}
	if line := calendar.SummaryTimeLine(*s, env); line != "" {
		return line
	}
	return snippet
}
