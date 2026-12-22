// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/jira"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/toolbar"
)

// Part 3 of the Board: Reply (or Comment) on a case, the samples'
// suggested reply, and a case's deadline put into the calendar.
//
// Reply is the GTK window's win.board-reply (board_actions.go boardReply):
// on a case whose suggested reply is a draft it links, the draft's editor
// (the GTK client's inline pane, boardreply: board_panes.go; without the
// panes the draft opens in the compose window); else a reply, or a
// comment on an issue tracker's account, to the message the case answers,
// in the compose window (Window.openReply). The window makes it: the
// event "board.reply" hands it over (BoardReply).
//
// The samples show their suggested reply as the GTK detail's static block
// (board_suggest_reply.go renderSuggestReply: Suggested Reply, its text,
// the note, Discard).
//
// A deadline (board_deadline.go): Add to Calendar… at the detail's
// deadline, on a deadline of the Today page and in the case's menu opens
// the Calendar's New Event filled by board.DeadlineEvent, in the first
// writable calendar of the case's account; once that window is saved the
// case links the event (board.linkEvent) and the deadline shows In
// Calendar with Show in Calendar. Nothing is created before Save; the
// samples only say it is not in this preview. The Calendar's bridge, in
// the same archive, opens the window and shows the event (editor.go
// openProposedEvent, invitation.go revealInCalendar).

// eventBoardReply is a reply for the window to open (BoardReply).
const eventBoardReply = "board.reply"

// BoardReply is what Reply opens in the compose window: Draft the draft
// the case links (edited as it is), else a reply to Message of Account,
// Comment on an issue tracker's account (a comment on the issue); Person
// names the sender for the quote's line ("%s wrote:").
type BoardReply struct {
	Account string `json:"account"`
	Message string `json:"message"`
	Draft   string `json:"draft"`
	Comment bool   `json:"comment"`
	Person  string `json:"person"`
}

// BoardSuggested is the samples' suggested reply (board_suggest_reply.go's
// static block): Shown with Heading, Text, Note and Discard (its button).
type BoardSuggested struct {
	Shown   bool   `json:"shown"`
	Heading string `json:"heading"`
	Text    string `json:"text"`
	Note    string `json:"note"`
	Discard string `json:"discard"`
}

// BoardDeadline is the line after the detail's deadline
// (deadlineDetailRow): Add to Calendar… while Offered, else In Calendar
// with Show in Calendar once the event exists (InCalendar).
type BoardDeadline struct {
	Offered        bool   `json:"offered"`
	InCalendar     bool   `json:"inCalendar"`
	Add            string `json:"add"`
	InCalendarText string `json:"inCalendarText"`
	Show           string `json:"show"`
	// ToTasks: To Tasks… is offered (AddTask its text); InTasks the mark
	// of the task made of the deadline ("" none; board_tasks.go), Task
	// and TaskDone that task (the mark's click, showCaseTask).
	ToTasks  bool   `json:"toTasks"`
	AddTask  string `json:"addTask"`
	InTasks  string `json:"inTasks"`
	Task     string `json:"task"`
	TaskDone bool   `json:"taskDone"`
}

// caseComments reports whether a reply on d's account is a comment on an
// issue (jira.ReplyLabel's choice; the GTK window reads the account's
// comment capability, the board's accounts carry their kind: an issue
// tracker's is the one that comments).
func (b *BoardBridge) caseComments(d board.Detail) bool {
	for _, a := range b.ctl.Source().Snapshot().Accounts {
		if a.ID == d.AccountID {
			return a.Badge == jira.KindBadge
		}
	}
	return false
}

// replyLabel is Reply or Comment for d.
func (b *BoardBridge) replyLabel(d board.Detail) string {
	return jira.ReplyLabel(b.caseComments(d), b.tr())
}

// reply is Reply on d (boardReply): the linked draft, else a reply or a
// comment to the message the case answers; false with neither.
func (b *BoardBridge) reply(d board.Detail) bool {
	if b.samples && (d.DraftID != "" || d.Reply != nil) {
		// The samples' messages are no daemon's: as Show in Mail, they
		// only say so.
		b.emit(eventBoardToast, textEvent{Text: board.Later(b.tr())})
		return true
	}
	if d.DraftID != "" && b.replyPanes != nil {
		// The draft's inline editor takes the keyboard (focusBoardReply).
		return b.focusReply(d.ID)
	}
	if d.DraftID != "" {
		b.emit(eventBoardReply, BoardReply{Account: string(d.AccountID), Draft: string(d.DraftID)})
		return true
	}
	if d.Reply == nil || d.Reply.Message == "" {
		return false
	}
	b.emit(eventBoardReply, BoardReply{Account: string(d.AccountID), Message: string(d.Reply.Message),
		Comment: b.caseComments(d), Person: d.Person})
	return true
}

// suggestedOf is d's static suggested reply: the samples' only (the
// daemon's is a draft the reply's editor opens).
func (b *BoardBridge) suggestedOf(d board.Detail) BoardSuggested {
	if !b.samples || d.Draft == "" {
		return BoardSuggested{}
	}
	tr := b.tr()
	return BoardSuggested{Shown: true, Heading: board.DraftHeading(tr), Text: d.Draft, Note: board.DraftNote(tr),
		Discard: toolbar.StripMnemonic(board.Discard(tr))}
}

// deadlineOf is the line after d's deadline.
func (b *BoardBridge) deadlineOf(d board.Detail) BoardDeadline {
	tr := b.tr()
	m := b.caseDueMark(d.ID)
	return BoardDeadline{
		Offered: d.DueEvent == "" && d.DueOffered && b.canAddToCalendar(d.ID), InCalendar: d.DueEvent != "",
		Add: board.AddToCalendar(tr), InCalendarText: board.InCalendar(tr), Show: calendar.ShowInCalendar(tr),
		ToTasks: b.canAddDueTask(d.ID), AddTask: tasks.DeadlineToTasks(tr), InTasks: tasks.MarkText(m, tr),
		Task: string(m.Task), TaskDone: m.Done,
	}
}

// deadlineCase is case id as the source has it.
func (b *BoardBridge) deadlineCase(id board.CaseID) (board.Case, bool) {
	return b.ctl.Source().Snapshot().Case(id)
}

// canAddToCalendar: the case's deadline offers Add to Calendar… (one that
// counts, no event of it yet, not done).
func (b *BoardBridge) canAddToCalendar(id board.CaseID) bool {
	c, ok := b.deadlineCase(id)
	return ok && board.DeadlineOffered(c, b.ctl.Source().Snapshot().Annotated)
}

// addToCalendar is Add to Calendar… of case id (board_deadline.go
// addToCalendar): New Event filled from the deadline, in the first
// writable calendar of the case's account; once saved, the case links
// the event. The samples only say it is for later. False when the case
// offers nothing or there is no Calendar to open it.
func (b *BoardBridge) addToCalendar(id board.CaseID) bool {
	if !b.canAddToCalendar(id) {
		return false
	}
	if b.samples {
		b.emit(eventBoardToast, textEvent{Text: board.Later(b.tr())})
		return true
	}
	cal := bridge
	if cal == nil || cal.stopped {
		return false
	}
	c, _ := b.deadlineCase(id)
	ev, ok := board.DeadlineEvent(c, b.ctl.Source().Snapshot().Annotated, b.env())
	if !ok {
		return false
	}
	target := board.DeadlineCalendar(cal.Source().Snapshot().WritableCalendars(), c.Account)
	ctl := b.ctl
	cal.openProposedEvent(ev, target, func(e api.Event) {
		if e.EventID != "" && !b.stopped && b.ctl == ctl {
			ctl.LinkEvent(id, e.EventID)
		}
	})
	return true
}

// showDeadlineEvent is Show in Calendar of the event made of case id's
// deadline, on the deadline's day.
func (b *BoardBridge) showDeadlineEvent(id board.CaseID) bool {
	c, ok := b.deadlineCase(id)
	if !ok {
		return false
	}
	event := board.DeadlineLinked(c, b.ctl.Source().Snapshot().Annotated)
	cal := bridge
	if event == "" || cal == nil || cal.stopped {
		return false
	}
	var day *time.Time
	if c.Annotation != nil && c.Annotation.Due != nil {
		d := c.Annotation.Due.In(b.loc)
		day = &d
	}
	cal.revealInCalendar(event, "", day)
	return true
}
