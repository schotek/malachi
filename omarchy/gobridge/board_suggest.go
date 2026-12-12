// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/board"
)

// Suggest Reply in the detail (board_suggest_reply.go renderSuggestReply):
// in the place of the suggested reply, while the case links none, the
// control that asks the assistant for one: an instruction field, Suggest
// Reply (Suggest Follow-up on a case waiting for them), while it runs its
// progress and Stop, and a note under it (why it is off, or how the last
// request for this case failed). Its rules and texts are
// boardreply.Controller's View (board.SuggestReplyViewOf); a request
// that succeeded links the draft it wrote to the case, which then opens
// in the inline editor (board_panes.go) instead of this control. The
// samples keep their static suggested reply (board_reply.go suggestedOf).

// BoardSuggest is the Suggest Reply control of the detail (board.
// SuggestReplyView): Shown at all; Enabled: the field and the button take
// input; Running: the request runs for this case (Progress and Stop
// instead of the button); Note the line under it, NoteIsFailure when it
// says how the last request failed.
type BoardSuggest struct {
	Shown         bool   `json:"shown"`
	Enabled       bool   `json:"enabled"`
	Running       bool   `json:"running"`
	Note          string `json:"note"`
	NoteIsFailure bool   `json:"noteIsFailure"`
	Title         string `json:"title"`
	Placeholder   string `json:"placeholder"`
	Progress      string `json:"progress"`
	Stop          string `json:"stop"`
}

// suggestOf is d's Suggest Reply control (suggestReplyView); nothing for
// the samples or without the assistant.
func (b *BoardBridge) suggestOf(d board.Detail) BoardSuggest {
	a := b.assistant
	if a == nil || b.samples || b.ctl == nil {
		return BoardSuggest{}
	}
	snapshot := b.ctl.Source().Snapshot()
	k, ok := snapshot.Case(d.ID)
	if !ok {
		return BoardSuggest{}
	}
	tr := b.tr()
	panel := assistant.PanelTexts(tr)
	v := a.reply.View(k, snapshot, false, board.PanelWords{
		Stop: panel.Stop, NotFound: panel.NotFound, SignInHint: assistant.SignInTexts(tr).Hint,
	}, tr)
	if !v.Shown {
		return BoardSuggest{}
	}
	return BoardSuggest{Shown: true, Enabled: v.Enabled, Running: v.Running, Note: v.Note,
		NoteIsFailure: v.NoteIsFailure, Title: v.Title, Placeholder: v.Placeholder, Progress: v.Progress, Stop: v.Stop}
}

// suggestReply is Suggest Reply (or its field's Enter) on case id with the
// user's instruction (suggestBoardReply): only for the case shown, and only
// while its control takes input now (a refresh may have changed the case).
func (b *BoardBridge) suggestReply(id, instruction string) bool {
	a := b.assistant
	d := b.ctl.View().Detail
	if a == nil || d == nil || (id != "" && board.CaseID(id) != d.ID) {
		return false
	}
	if v := b.suggestOf(*d); !v.Shown || !v.Enabled || v.Running {
		return false
	}
	k, ok := b.ctl.Source().Snapshot().Case(d.ID)
	if !ok {
		return false
	}
	return a.reply.Start(k, instruction)
}

// stopSuggestReply is Stop of the request under way for the case shown.
func (b *BoardBridge) stopSuggestReply() bool {
	a := b.assistant
	d := b.ctl.View().Detail
	if a == nil || d == nil || !b.suggestOf(*d).Running {
		return false
	}
	a.reply.Cancel()
	return true
}
