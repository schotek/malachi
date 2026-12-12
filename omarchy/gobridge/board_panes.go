// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/boardreply"
	"github.com/schotek/malachi/ui/internal/toolbar"
)

// The suggested reply's inline editor (the GTK window's
// board_reply_editor.go): a draft the case links opens in the detail, in
// the List's and in the panel of Columns and Today, as an editor with
// Send and Discard. What happens to a pane (made when its draft loaded,
// parked and saved when its case is no longer shown, taken back, kept
// after a failed send, closed) is boardreply.Panes' over
// boardreply.Editor, the GTK client's own; here a pane is qtPane, the
// window's editor (src/app/boardreplies.h) seen from Go: Panes tells it
// what to do through the event "board.pane" (BoardPaneOp), and it tells
// Panes what it holds and how it ended through the actions paneState,
// paneSettled, paneEnded, paneSendFailed and paneDiscard. The editor
// itself (its draft, the saves, Send) is the window's draft controller
// owned by the board (ComposeDraftController::Owner::Board): it never
// deletes the draft on close and asks before Discard.
//
// A live pane keeps its case selected across a style switch and a
// narrowing (board.Controller.SetPaneLive). The samples link no drafts:
// none of this exists for them.

// The events of the inline editor (boardbridge.h).
const (
	// eventBoardPane is what a pane is to do (BoardPaneOp).
	eventBoardPane = "board.pane"
	// eventBoardReplyFocus: pane takes the keyboard once shown
	// (Reply on a case whose draft opens inline).
	eventBoardReplyFocus = "board.replyFocus"
)

// The ops of BoardPaneOp.
const (
	paneOpOpen          = "open"
	paneOpSettle        = "settle"
	paneOpClose         = "close"
	paneOpAbandon       = "abandon"
	paneOpDiscarded     = "discarded"
	paneOpDiscardFailed = "discardFailed"
)

// BoardPaneOp is one thing a pane is to do: open (made: Case, Account and
// the Draft as draft.get returned it), settle (save what was typed and
// answer paneSettled), close (nothing at stake: end it), abandon (forget it
// without saving), discarded (Discard's draft.delete went through: end as
// discarded), discardFailed (it did not: Failure is the failed call, as
// FailureJSON writes it; the pane stays).
type BoardPaneOp struct {
	Op      string          `json:"op"`
	Pane    int             `json:"pane"`
	Case    string          `json:"case,omitempty"`
	Account string          `json:"account,omitempty"`
	Draft   *api.Draft      `json:"draft,omitempty"`
	Failure json.RawMessage `json:"failure,omitempty"`
}

// paneEvent is eventBoardReplyFocus's payload.
type paneEvent struct {
	Pane int `json:"pane"`
}

// BoardReplySlot is the detail's reply slot (renderDetailReplySlot): Kind
// "none" (Suggest Reply instead, or the samples' block), "loading",
// "failed" (Retry: Try Again offered) or "pane" (Pane, the window's pane
// id; Unsaved: what was typed could not be saved yet), with its texts.
type BoardReplySlot struct {
	Kind     string `json:"kind"`
	Pane     int    `json:"pane"`
	Retry    bool   `json:"retry"`
	Unsaved  bool   `json:"unsaved"`
	Heading  string `json:"heading"`
	Loading  string `json:"loading"`
	Failed   string `json:"failed"`
	TryAgain string `json:"tryAgain"`
	Note     string `json:"note"`
	NotSaved string `json:"notSaved"`
	// Send and Discard are the pane's buttons (the compose pane's).
	Send    string `json:"send"`
	Discard string `json:"discard"`
}

// qtPane is one inline pane of the window, as Panes sees it: what the
// window last reported of it (paneState), the settles waiting for its
// answer, and whether it was told to end (gone).
type qtPane struct {
	b     *BoardBridge
	id    int
	key   boardreply.Key
	title string
	// unsaved, sending, lost: the window's last paneState.
	unsaved, sending, lost bool
	// settles wait for paneSettled.
	settles []func(bool)
	// gone: told to close or abandon; nothing more is sent to it.
	gone bool
}

// Settle asks the window to save what was typed; done runs with its
// answer (once per Settle). A pane already gone answers with what it last
// said.
func (p *qtPane) Settle(done func(ok bool)) {
	if p.gone {
		ok := !p.unsaved
		p.b.loop.Post(func() { done(ok) })
		return
	}
	p.settles = append(p.settles, done)
	if len(p.settles) == 1 {
		p.b.emit(eventBoardPane, BoardPaneOp{Op: paneOpSettle, Pane: p.id})
	}
}

// settled is the window's answer to Settle.
func (p *qtPane) settled(ok bool) {
	settles := p.settles
	p.settles = nil
	if ok {
		p.unsaved = false
	}
	for _, done := range settles {
		done(ok)
	}
}

// Close ends the pane for good (idempotent).
func (p *qtPane) Close() { p.end(paneOpClose) }

// Abandon forgets the pane without saving (idempotent).
func (p *qtPane) Abandon() { p.end(paneOpAbandon) }

func (p *qtPane) end(op string) {
	if p.gone {
		return
	}
	p.gone = true
	p.b.emit(eventBoardPane, BoardPaneOp{Op: op, Pane: p.id})
	// A settle the window will not answer any more.
	if len(p.settles) > 0 {
		ok := !p.unsaved
		settles := p.settles
		p.settles = nil
		p.b.loop.Post(func() {
			for _, done := range settles {
				done(ok)
			}
		})
	}
}

// HasUnsavedText reports edits not saved yet, as the window last said.
func (p *qtPane) HasUnsavedText() bool { return p.unsaved || len(p.settles) > 0 }

// IsSending reports Send pressed and not answered, as the window last said.
func (p *qtPane) IsSending() bool { return p.sending }

// IsLost reports the draft deleted elsewhere, as the window last said.
func (p *qtPane) IsLost() bool { return p.lost }

// ReplyTitle is the reply's subject.
func (p *qtPane) ReplyTitle() string { return p.title }

// initReplies makes the draft's loader and the panes (initBoardReplies);
// nothing for the samples or without a daemon.
func (b *BoardBridge) initReplies() {
	if b.samples || b.rpc == nil || b.replyPanes != nil {
		return
	}
	b.replyEditor = boardreply.NewEditor(b.rpc, b.loop, nil)
	panes := boardreply.NewPanes[*qtPane](b.replyEditor, boardreply.Timing{}, b.loop, b.tr())
	b.replyPanes = panes
	panes.Make = b.makePane
	panes.Detach = func(p *qtPane) { delete(b.panes, p.id) }
	panes.OnToast = func(text string) { b.emit(eventBoardToast, textEvent{Text: text}) }
	panes.OnChange = b.changed
	panes.OnAdopt = func(p *qtPane) {
		id := b.replyFocus
		if id == "" || panes.Slot(id).Pane != p {
			return
		}
		b.replyFocus = ""
		b.emit(eventBoardReplyFocus, paneEvent{Pane: p.id})
	}
	// A live inline reply keeps its case selected across a style switch
	// or a narrowing (keepsSelection).
	b.ctl.SetPaneLive(func(id board.CaseID) bool {
		if b.stopped {
			return false
		}
		key, ok := panes.LiveKey()
		return ok && key.CaseID == id
	})
	if !b.entered {
		b.suspendReplies()
	}
}

// makePane is a new pane for the draft the loader has ready
// (makeBoardReply): the window opens it.
func (b *BoardBridge) makePane(key boardreply.Key, params boardreply.Params) (*qtPane, bool) {
	b.nextPane++
	p := &qtPane{b: b, id: b.nextPane, key: key, title: params.Draft.Subject}
	b.panes[p.id] = p
	draft := params.Draft
	b.emit(eventBoardPane, BoardPaneOp{Op: paneOpOpen, Pane: p.id, Case: string(key.CaseID),
		Account: string(params.Account), Draft: &draft})
	return p, true
}

// updateReplies follows the board's selection (updateBoardReplies).
func (b *BoardBridge) updateReplies() {
	if b.replyPanes == nil || b.replySuspended || b.stopped {
		return
	}
	var selected *board.Case
	if d := b.ctl.View().Detail; d != nil {
		if c, ok := b.ctl.Source().Snapshot().Case(d.ID); ok {
			selected = &c
		}
	}
	if selected == nil || b.replyFocus != selected.ID {
		b.replyFocus = ""
	}
	b.replyPanes.Show(selected)
}

// suspendReplies: the Board left the window; the live pane is parked and
// saved (suspendBoardReplies).
func (b *BoardBridge) suspendReplies() {
	b.replySuspended, b.replyFocus = true, ""
	if b.replyPanes != nil {
		b.replyPanes.Suspend()
	}
}

// resumeReplies: the Board shows again (ResumeBoardReplies).
func (b *BoardBridge) resumeReplies() {
	if b.stopped {
		return
	}
	b.replySuspended = false
	if b.replyPanes != nil {
		b.replyPanes.Resume()
		b.updateReplies()
	}
}

// closeReplies ends every pane (CloseBoardReplies): the application is
// going away; what was not saved by now is not.
func (b *BoardBridge) closeReplies() {
	b.replySuspended = true
	panes := b.replyPanes
	if panes == nil {
		return
	}
	panes.OnChange, panes.OnToast, panes.OnAdopt = nil, nil, nil
	panes.Close()
	for _, p := range panes.All() {
		p.Abandon()
		panes.Ended(p, boardreply.End{Kind: boardreply.EndLost})
	}
}

// replySlotOf is d's reply slot.
func (b *BoardBridge) replySlotOf(d board.Detail) BoardReplySlot {
	slot := BoardReplySlot{Kind: "none"}
	if b.replyPanes == nil || b.replySuspended {
		return slot
	}
	s := b.replyPanes.Slot(d.ID)
	tr := b.tr()
	slot.Heading = board.DraftHeading(tr)
	switch s.Kind {
	case boardreply.SlotLoading:
		slot.Kind, slot.Loading = "loading", board.ReplyLoading(tr)
	case boardreply.SlotFailed:
		slot.Kind, slot.Failed, slot.Retry = "failed", board.ReplyLoadFailed(tr), s.Retry
		slot.TryAgain = board.TryAgain(tr)
	case boardreply.SlotPane:
		slot.Kind, slot.Pane, slot.Unsaved = "pane", s.Pane.id, s.Unsaved
		slot.Note, slot.NotSaved = board.DraftNote(tr), board.ReplyNotSaved(tr)
		slot.Send, slot.Discard = toolbar.StripMnemonic(tr.T("_Send")), toolbar.StripMnemonic(board.Discard(tr))
	default:
		return BoardReplySlot{Kind: "none"}
	}
	return slot
}

// focusReply is Reply on case id whose draft opens inline
// (focusBoardReply): the case selected, its pane takes the keyboard now
// or once it is made. False without the panes.
func (b *BoardBridge) focusReply(id board.CaseID) bool {
	if b.replyPanes == nil || b.stopped {
		return false
	}
	if b.ctl.State().Selection != id {
		b.ctl.Select(id)
	}
	if slot := b.replyPanes.Slot(id); slot.Kind == boardreply.SlotPane {
		b.emit(eventBoardReplyFocus, paneEvent{Pane: slot.Pane.id})
		return true
	}
	b.replyFocus = id
	return true
}

// retryReply is Try Again of a draft that could not be opened.
func (b *BoardBridge) retryReply() bool {
	if b.replyEditor == nil {
		return false
	}
	b.replyEditor.Retry()
	return true
}

// The window's reports of its panes.

// paneOf is the pane of id the panes still hold.
func (b *BoardBridge) paneOf(id int) *qtPane {
	if b.replyPanes == nil {
		return nil
	}
	return b.panes[id]
}

// paneState is what pane holds now.
func (b *BoardBridge) paneState(id int, unsaved, sending, lost bool) bool {
	p := b.paneOf(id)
	if p == nil {
		return false
	}
	p.unsaved, p.sending, p.lost = unsaved, sending, lost
	return true
}

// paneSettled is the answer to a settle.
func (b *BoardBridge) paneSettled(id int, ok bool) bool {
	p := b.paneOf(id)
	if p == nil {
		return false
	}
	p.settled(ok)
	return true
}

// paneEnded: the pane ended: sent (text the confirmation), discarded,
// closed, or lost (its draft deleted elsewhere).
func (b *BoardBridge) paneEnded(id int, kind, text string) bool {
	p := b.paneOf(id)
	if p == nil {
		return false
	}
	end := boardreply.End{Kind: boardreply.EndClosed}
	switch kind {
	case "sent":
		end = boardreply.End{Kind: boardreply.EndSent, Text: text}
	case "discarded":
		end.Kind = boardreply.EndDiscarded
	case "lost":
		end.Kind = boardreply.EndLost
		p.lost = true
	}
	// The window ended it itself: nothing more is sent to it.
	p.gone = true
	p.sending = false
	b.replyPanes.Ended(p, end)
	return true
}

// paneSendFailed: Send failed (the window said why).
func (b *BoardBridge) paneSendFailed(id int) bool {
	p := b.paneOf(id)
	if p == nil {
		return false
	}
	p.sending = false
	b.replyPanes.SendFailed(p)
	return true
}

// paneDiscard is Discard confirmed in pane: the board drops the link and
// deletes the draft (Controller.DiscardStoredDraft); the window hears
// whether it went through (discarded, or discardFailed with the reason).
func (b *BoardBridge) paneDiscard(id int) bool {
	p := b.paneOf(id)
	if p == nil || b.ctl == nil {
		return false
	}
	panes := b.replyPanes
	panes.Discarding(p, true)
	b.ctl.DiscardStoredDraft(p.key.CaseID, p.key.Draft, p.key.Account, func(err error) {
		if err != nil {
			panes.Discarding(p, false)
			b.emit(eventBoardPane, BoardPaneOp{Op: paneOpDiscardFailed, Pane: p.id, Failure: FailureJSON(err)})
			return
		}
		b.emit(eventBoardPane, BoardPaneOp{Op: paneOpDiscarded, Pane: p.id})
	})
	return true
}
