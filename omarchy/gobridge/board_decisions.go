// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"encoding/json"
	"errors"
	"strconv"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/tasks"
)

// What the user decides about a case (part 2 of the Board): the GTK
// window's win.board-* actions (board_actions.go: Move To, Mark as Done,
// Move Back to Board, Archive, Delete with its question, Unstar, Show in
// Mail), the Remind… popover and the case's context menu, the promises'
// ticks (board_detail.go, board_columns.go), the samples' Discard of the
// suggested reply, and Undo of the board's Archive and Delete (undo.go
// recordBoardUndo, runUndo). The controller and the source do the work;
// these only gate them as the GTK actions' enabled states do
// (boardGatesFor) and hand the window what it shows: a menu, a question,
// the outcome of Archive and Delete for its Undo toast, the message Show
// in Mail reveals.

// What the decisions hand the window (Host.Emit); boardbridge.h lists
// them.
const (
	// eventBoardArchived is what Archive or Delete did (BoardArchived),
	// for the toast with Undo of the window's undo stack.
	eventBoardArchived = "board.archived"
	// eventBoardQuestion is Delete's question (BoardQuestion).
	eventBoardQuestion = "board.question"
	// eventBoardMenu is a menu to pick from (BoardMenu).
	eventBoardMenu = "board.menu"
	// eventBoardShowInMail is the message Show in Mail reveals
	// (BoardReveal).
	eventBoardShowInMail = "board.showInMail"
)

// Delete on the board follows the mail's Confirm Before Deleting
// (keyConfirmDelete, bridge.go; boardPage.trash).

// showInMailTimeout is message.get's budget for Show in Mail (the GTK
// window's rpcTimeout).
const showInMailTimeout = 5 * time.Second

// BoardGates are the actions a case allows, the GTK win.board-* actions'
// enabled states (boardActionGates).
type BoardGates struct {
	MarkDone   bool `json:"markDone"`
	Reopen     bool `json:"reopen"`
	Archive    bool `json:"archive"`
	Trash      bool `json:"trash"`
	Unstar     bool `json:"unstar"`
	ShowInMail bool `json:"showInMail"`
	MoveTo     bool `json:"moveTo"`
	// Remind: Remind… (a case is selected).
	Remind bool `json:"remind"`
	// DiscardDraft: the samples' suggested reply can be discarded.
	DiscardDraft bool `json:"discardDraft"`
	// Reply: Reply (or Comment) has a message to answer or a linked
	// draft to edit.
	Reply bool `json:"reply"`
}

// boardGatesFor is boardGatesFor of the GTK window: Archive while the case
// is not done or the source can still archive it; Delete while its account
// can delete; Reply with a message to answer or a linked draft to edit;
// Show in Mail with a message to show, or on the samples (which only say
// they cannot).
func boardGatesFor(d board.Detail, samples bool) BoardGates {
	return BoardGates{
		MarkDone:     !d.IsDone,
		Reopen:       d.IsDone,
		Archive:      d.CanArchive || !d.IsDone,
		Trash:        d.CanDelete,
		Unstar:       d.CanUnstar,
		ShowInMail:   samples || d.Reply != nil || d.LatestMessage != "",
		MoveTo:       !d.IsDone,
		Remind:       true,
		DiscardDraft: samples && d.Draft != "",
		Reply:        d.Reply != nil || d.DraftID != "",
	}
}

// BoardArchived is what Archive (Trash false) or Delete did
// (board.ArchiveOutcome): Text for the toast, UndoLabel its button
// ("" none), Moved what Undo moves back (undoArchive).
type BoardArchived struct {
	Case      string           `json:"case"`
	Account   string           `json:"account"`
	Moved     []api.BoardMoved `json:"moved"`
	Text      string           `json:"text"`
	UndoLabel string           `json:"undoLabel"`
	Trash     bool             `json:"trash"`
}

// BoardQuestion is the question before Delete (board.TrashQuestion): the
// case's subject is the body; Confirm keeps its mnemonic ("Move to
// _Trash"). Its yes is the action trash {id, confirmed: true}.
type BoardQuestion struct {
	ID      string `json:"id"`
	Heading string `json:"heading"`
	Body    string `json:"body"`
	Confirm string `json:"confirm"`
}

// BoardMenu is a menu of a case for the window's picker: Kind "case" (the
// context menu), "state" (Move To) or "remind" (Remind…); ID the case.
type BoardMenu struct {
	Kind  string          `json:"kind"`
	ID    string          `json:"id"`
	Title string          `json:"title"`
	Items []BoardMenuItem `json:"items"`
}

// BoardMenuItem is a row of a menu. Its id: in the case menu the action
// it runs with {id} (stateMenu and remindMenu open the next menu); in the
// state menu a state's nick (setState); in the remind menu "at:<unix
// seconds>" or "none" (remind). Section: a group starts here; Checked: the
// state the case is in.
type BoardMenuItem struct {
	ID      string `json:"id"`
	Label   string `json:"label"`
	Detail  string `json:"detail,omitempty"`
	Enabled bool   `json:"enabled"`
	Section bool   `json:"section"`
	Checked bool   `json:"checked"`
}

// BoardReveal is the message Show in Mail reveals: its account, its
// folder as the daemon has it now, its conversation.
type BoardReveal struct {
	AccountID string `json:"accountId"`
	MessageID string `json:"messageId"`
	FolderID  string `json:"folderId"`
	ThreadID  string `json:"threadId"`
}

// onArchived is the controller's OnArchived: the outcome to the window,
// whose undo stack and toast take it (undo.go recordBoardUndo).
func (b *BoardBridge) onArchived(o board.ArchiveOutcome) {
	moved := o.Moved
	if moved == nil {
		moved = []api.BoardMoved{}
	}
	b.emit(eventBoardArchived, BoardArchived{Case: string(o.Case), Account: string(o.Account), Moved: moved,
		Text: o.Text, UndoLabel: o.UndoLabel, Trash: o.Trash})
}

// readBool is a boolean key of the settings, fallback when it cannot be
// read.
func (b *BoardBridge) readBool(key string, fallback bool) bool {
	var v bool
	if raw := b.host.Setting(key, nil); raw != nil && json.Unmarshal(raw, &v) == nil {
		return v
	}
	return fallback
}

// target is the case an action acts on: id, selected first when it is
// not the selection (a context menu acts on the case it was opened on, as
// showCaseContextMenu selects before it shows), else the selection; with
// its detail and gates. False without such a case.
func (b *BoardBridge) target(id string) (board.Detail, BoardGates, bool) {
	if id != "" && board.CaseID(id) != b.ctl.State().Selection {
		if _, ok := b.ctl.Source().Snapshot().Case(board.CaseID(id)); !ok {
			return board.Detail{}, BoardGates{}, false
		}
		b.ctl.Select(board.CaseID(id))
	}
	d := b.ctl.View().Detail
	if d == nil || (id != "" && d.ID != board.CaseID(id)) {
		return board.Detail{}, BoardGates{}, false
	}
	return *d, boardGatesFor(*d, b.samples), true
}

// decide runs a decision action; handled is false for a name that is not
// one.
func (b *BoardBridge) decide(name string, a BoardArgs) (handled, ok bool) {
	c := b.ctl
	switch name {
	case "undoArchive":
		// The toast's Undo and Ctrl+Z of the window's stack (runUndo):
		// the messages back to their folders, the case on the board.
		if a.ID == "" || a.Account == "" {
			return true, false
		}
		c.UndoArchive(board.ArchiveOutcome{Case: board.CaseID(a.ID), Account: api.AccountID(a.Account),
			Moved: a.Moved, Trash: a.Trash})
		return true, true
	case "setCommitmentDone":
		// A promise's tick (board_detail.go, board_columns.go).
		if a.Commitment == "" {
			return true, false
		}
		if a.Done && !b.hasCommitment(api.BoardCommitmentID(a.Commitment)) {
			return true, false
		}
		c.SetCommitmentDone(api.BoardCommitmentID(a.Commitment), a.Done)
		return true, true
	case "setState", "markDone", "reopen", "toggleDone", "remind", "archive", "trash", "unflag",
		"discardDraft", "showInMail", "menu", "stateMenu", "remindMenu", "reply":
	default:
		return false, false
	}
	d, g, found := b.target(a.ID)
	if !found {
		return true, false
	}
	switch name {
	case "setState":
		// win.board-move-to: the state's menu and the context menu's
		// Move To.
		st, valid := boardStateOf(a.State)
		if !valid || !g.MoveTo {
			return true, false
		}
		c.SetState(d.ID, st)
	case "markDone":
		if !g.MarkDone {
			return true, false
		}
		c.MarkDone(d.ID)
	case "reopen":
		if !g.Reopen {
			return true, false
		}
		c.Reopen(d.ID)
	case "toggleDone":
		// D (board.KeyDone) and the detail's Done / Move Back to Board.
		if d.IsDone {
			c.Reopen(d.ID)
		} else {
			c.MarkDone(d.ID)
		}
	case "remind":
		return true, b.remind(d, a)
	case "archive":
		if !g.Archive {
			return true, false
		}
		c.Archive(d.ID)
	case "trash":
		if !g.Trash {
			return true, false
		}
		b.trash(d, a.Confirmed)
	case "unflag":
		if !g.Unstar {
			return true, false
		}
		c.Unflag(d.ID)
	case "discardDraft":
		// The samples' suggested reply (board_suggest_reply.go's
		// Discard); the daemon's drafts are the reply editor's.
		if !g.DiscardDraft {
			return true, false
		}
		c.DiscardDraft(d.ID)
	case "showInMail":
		if !g.ShowInMail {
			return true, false
		}
		return true, b.showInMail(d)
	case "reply":
		// win.board-reply (board_reply.go).
		if !g.Reply {
			return true, false
		}
		return true, b.reply(d)
	case "menu":
		b.emit(eventBoardMenu, b.caseMenu(d, g))
	case "stateMenu":
		if !g.MoveTo {
			return true, false
		}
		b.emit(eventBoardMenu, b.stateMenu(d))
	case "remindMenu":
		b.emit(eventBoardMenu, b.remindMenu(d))
	}
	return true, true
}

// hasCommitment reports an open promise of the board with id.
func (b *BoardBridge) hasCommitment(id api.BoardCommitmentID) bool {
	for _, k := range b.ctl.View().Commitments {
		if k.ID == id {
			return true
		}
	}
	return false
}

// remind is a pick of Remind…: a preset's time (At, unix seconds, after
// now), or None (Back on the Board Now) on a snoozed case.
func (b *BoardBridge) remind(d board.Detail, a BoardArgs) bool {
	if a.None {
		if !d.IsSnoozed {
			return false
		}
		b.ctl.Remind(d.ID, nil)
		return true
	}
	if a.At <= 0 {
		return false
	}
	at := time.Unix(a.At, 0).In(b.loc)
	if !at.After(b.now()) {
		return false
	}
	b.ctl.Remind(d.ID, &at)
	return true
}

// trash is Delete (boardPage.trash): asked first while the mail's Move to
// Trash asks (the question's yes comes back with confirmed), then
// Controller.Trash, whose outcome offers Undo.
func (b *BoardBridge) trash(d board.Detail, confirmed bool) {
	if confirmed || !b.readBool(keyConfirmDelete, true) {
		b.ctl.Trash(d.ID)
		return
	}
	// The subject (plain text); the title when the case has none.
	subject := d.Subject
	if subject == "" {
		subject = d.Title
	}
	heading, label := board.TrashQuestion(b.tr())
	b.emit(eventBoardQuestion, BoardQuestion{ID: string(d.ID), Heading: heading, Body: subject, Confirm: label})
}

// caseMenu is the case's context menu (showCaseContextMenu): Move To,
// Mark as Done or Move Back to Board, Remind Me, Archive and Delete where
// the case allows them, Unstar on a starred one; then Reply (or Comment)
// and Show in Mail; then the deadline's: Add Deadline to Calendar… while
// it offers that, Show in Calendar once its event exists (deadlineMenu).
func (b *BoardBridge) caseMenu(d board.Detail, g BoardGates) BoardMenu {
	tr := b.tr()
	m := BoardMenu{Kind: "case", ID: string(d.ID), Title: marked(d.Title, d.TitleIsAssistant)}
	add := func(id, label string, enabled bool) {
		m.Items = append(m.Items, BoardMenuItem{ID: id, Label: label, Enabled: enabled})
	}
	add("stateMenu", board.MoveTo(tr), g.MoveTo)
	if d.IsDone {
		add("reopen", board.NotDone(tr), g.Reopen)
	} else {
		add("markDone", board.MarkAsDone(tr), g.MarkDone)
	}
	add("remindMenu", board.RemindMe(tr), g.Remind)
	if g.Archive {
		add("archive", board.Archive(tr), true)
	}
	if g.Trash {
		add("trash", plainLabel(board.Delete(tr)), true)
	}
	if d.CanUnstar {
		add("unflag", board.Unstar(tr), true)
	}
	m.Items = append(m.Items,
		BoardMenuItem{ID: "reply", Label: b.replyLabel(d), Enabled: g.Reply, Section: true},
		BoardMenuItem{ID: "showInMail", Label: board.ShowInMail(tr), Enabled: g.ShowInMail})
	switch {
	case d.DueOffered && b.canAddToCalendar(d.ID):
		m.Items = append(m.Items, BoardMenuItem{ID: "addToCalendar", Label: board.AddDeadlineToCalendar(tr),
			Enabled: true, Section: true})
	case d.DueEvent != "":
		m.Items = append(m.Items, BoardMenuItem{ID: "showDeadlineEvent", Label: calendar.ShowInCalendar(tr),
			Enabled: true, Section: true})
	}
	// Add Deadline to Tasks… beside the calendar's (board_tasks.go).
	if b.canAddDueTask(d.ID) {
		m.Items = append(m.Items, BoardMenuItem{ID: "addTaskFromDue", Label: tasks.DeadlineToTasksMenu(tr), Enabled: true})
	}
	return m
}

// stateMenu is Move To (boardStateMenu): the four states, the case's own
// checked.
func (b *BoardBridge) stateMenu(d board.Detail) BoardMenu {
	tr := b.tr()
	m := BoardMenu{Kind: "state", ID: string(d.ID), Title: board.MoveTo(tr)}
	for _, st := range board.States {
		m.Items = append(m.Items, BoardMenuItem{ID: boardStateNick(st), Label: board.StateName(st, tr), Enabled: true,
			Checked: st == d.State})
	}
	return m
}

// remindMenu is Remind… (remindPopoverFor): the presets for now, each its
// name with when it comes back, then Back on the Board Now on a snoozed
// case. There is no other time to pick in the GTK client.
func (b *BoardBridge) remindMenu(d board.Detail) BoardMenu {
	tr := b.tr()
	m := BoardMenu{Kind: "remind", ID: string(d.ID), Title: board.RemindMe(tr)}
	for _, p := range b.ctl.RemindPresets() {
		m.Items = append(m.Items, BoardMenuItem{ID: "at:" + strconv.FormatInt(p.Date.Unix(), 10), Label: p.Title,
			Detail: p.When, Enabled: true})
	}
	if d.IsSnoozed {
		m.Items = append(m.Items, BoardMenuItem{ID: "none", Label: board.RemindNoMore(tr), Enabled: true,
			Section: len(m.Items) > 0})
	}
	return m
}

// showInMail is Show in Mail (board_show_in_mail.go showInMail): the
// samples say it is not in this preview; else the message a reply would
// answer, or the case's newest, is asked for its folder now (the case's
// may be stale), and the window reveals it in Mail. A message the daemon
// no longer has, or a call that failed, is a toast.
func (b *BoardBridge) showInMail(d board.Detail) bool {
	if b.samples {
		b.emit(eventBoardToast, textEvent{Text: board.Later(b.tr())})
		return true
	}
	msg, fallback, ok := boardRevealTarget(d)
	if !ok || b.caller == nil {
		return false
	}
	caller, acc, thread := b.caller, d.AccountID, d.Thread
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), showInMailTimeout)
		defer cancel()
		var res api.MessageGetResult
		err := caller.Call(ctx, api.MethodMessageGet, api.MessageGetParams{AccountID: acc, MessageID: msg}, &res)
		b.loop.Post(func() {
			if b.stopped {
				return
			}
			if err != nil {
				text := board.ShowInMailFailed(b.tr())
				if revealGone(err) {
					text = board.ShowInMailGone(b.tr())
				}
				b.emit(eventBoardToast, textEvent{Text: text})
				return
			}
			folder := res.Message.FolderID
			if folder == "" {
				folder = fallback
			}
			b.emit(eventBoardShowInMail, BoardReveal{AccountID: string(acc), MessageID: string(msg),
				FolderID: string(folder), ThreadID: string(thread)})
		})
	}()
	return true
}

// boardRevealTarget is the message Show in Mail looks for in d: the reply
// target with its folder, else the newest message (its folder comes from
// message.get alone); false for neither.
func boardRevealTarget(d board.Detail) (api.MessageID, api.FolderID, bool) {
	if d.Reply != nil && d.Reply.Message != "" {
		return d.Reply.Message, d.Reply.Folder, true
	}
	if d.LatestMessage != "" {
		return d.LatestMessage, "", true
	}
	return "", "", false
}

// revealGone reports message.get saying the message is gone outright.
func revealGone(err error) bool {
	var e *api.Error
	return errors.As(err, &e) && (e.Code == api.CodeMessageNotFound || e.Code == api.CodeMessageGone)
}
