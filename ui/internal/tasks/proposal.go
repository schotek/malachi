// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"fmt"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// The card of tasks the assistant proposed (U17, W4; docs/api.md §4.18):
// what the assistant panel shows for a propose_task result, from the
// daemon's proposal (assistant.taskProposalGet), never from the model's
// words. It lists every task with its due date and the quote the date
// comes from, lets the user choose the list, and says per task whether it
// was added. Nothing is created before Add (or Save in the editor that
// Edit… opens). The card of events the assistant proposed
// (calendar.ProposalCardOf) is its model.

// ProposalCard is the whole card.
type ProposalCard struct {
	// Title heads the card.
	Title string
	// Note is the assistant's sentence of what this is ("" none).
	Note string
	// ListLabel heads the list popup ("List:").
	ListLabel string
	Items     []ProposalItemView
	// Add is the primary button's title ("Add to Tasks", "Add 2 Tasks");
	// CanAdd: an open item and nothing being added.
	Add    string
	CanAdd bool
	// Dismiss is the other button; CanDismiss as CanAdd.
	Dismiss    string
	CanDismiss bool
	// Busy: tasks are being added.
	Busy bool
	// Status is the line of a card with nothing open, "" while something
	// is open.
	Status string
	// ShowInTasks is the button of a card with an added task ("" none).
	ShowInTasks string
}

// ProposalItemView is one task of the card.
type ProposalItemView struct {
	// Index is the item's index in the proposal (Edit…).
	Index int
	Title string
	// Due is the due date ("Fri 18 Dec"), "" none; Quote the sentence of
	// the message it comes from, quoted ("" none), shown with the date.
	Due   string
	Quote string
	// Importance is "High importance" for an important task, "" otherwise.
	Importance string
	// State is the item's line after the user acted, "" while pending;
	// Failed: State is an error.
	State  string
	Failed bool
	// CanEdit: Edit… is offered (the item is open and nothing is being
	// added).
	CanEdit bool
	// TaskID is the added task.
	TaskID api.TaskID
}

// ProposalEdit is an item's Edit… (the event card's msgid).
func ProposalEdit(tr Translator) string { return calendar.ProposalEdit(tr) }

// ProposalExpired is the card of a proposal the daemon no longer has
// (the event card's sentence).
func ProposalExpired(tr Translator) string { return calendar.ProposalExpired(tr) }

// ShowInTasks is the card's button to the first task added: the Tasks
// view with it selected.
func ShowInTasks(tr Translator) string {
	// TRANSLATORS: a button on the card of tasks the assistant proposed,
	// once one was added: shows it in the Calendar's Tasks view.
	return tr.T("Show in Tasks")
}

// ProposalCardOf is the card of p; now and env give the due dates.
func ProposalCardOf(p api.TaskProposal, now time.Time, env Env) ProposalCard {
	tr := env.Tr
	c := ProposalCard{
		// TRANSLATORS: the title of a card in the assistant panel: tasks the
		// assistant proposes; the user adds them with the button below.
		Title: tr.T("The assistant suggests adding to your tasks:"),
		Note:  board.CleanLine(p.Note, api.MaxTaskProposalNote*4),
		// TRANSLATORS: the label of the task list popup on the card of tasks
		// the assistant proposed.
		ListLabel: tr.T("List:"),
		Dismiss:   tr.T("Dismiss"),
	}
	open, busy, added, edited := 0, false, 0, 0
	for i, it := range p.Items {
		switch it.State {
		case api.ProposalItemPending, api.ProposalItemFailed:
			open++
		case api.ProposalItemCreating:
			busy = true
		case api.ProposalItemCreated:
			added++
		case api.ProposalItemEdited:
			edited++
		}
		c.Items = append(c.Items, proposalItem(i, it, now, env))
	}
	for i := range c.Items {
		c.Items[i].CanEdit = c.Items[i].CanEdit && !busy
	}
	c.Busy = busy
	c.CanAdd, c.CanDismiss = open > 0 && !busy, open > 0 && !busy
	if open <= 1 {
		// TRANSLATORS: the button of the card of tasks the assistant
		// proposed, when one task is left to add.
		c.Add = tr.T("Add to Tasks")
	} else {
		// TRANSLATORS: the button of the card of tasks the assistant
		// proposed: %d tasks are left to add.
		c.Add = fmt.Sprintf(tr.N("Add %d Task", "Add %d Tasks", open), open)
	}
	if open == 0 && !busy {
		switch {
		case added > 0:
			// TRANSLATORS: the card of tasks the assistant proposed, when the
			// user added them.
			c.Status = tr.T("Added to your tasks.")
		case edited > 0:
			// TRANSLATORS: the card of tasks the assistant proposed, when the
			// user created them in the New Task window instead.
			c.Status = tr.T("Created in the task editor.")
		default:
			c.Status = tr.T("Dismissed.")
		}
	}
	if added > 0 {
		c.ShowInTasks = ShowInTasks(tr)
	}
	return c
}

func proposalItem(i int, it api.TaskProposalItem, now time.Time, env Env) ProposalItemView {
	tr := env.Tr
	t := it.Task
	v := ProposalItemView{Index: i, TaskID: it.TaskID}
	if t.Title != nil {
		v.Title = board.CleanLine(*t.Title, api.MaxTaskTitleBytes)
	}
	v.Due = DueText(t.Due, now, env)
	if q := board.CleanLine(it.Quote, 1024); q != "" && v.Due != "" {
		v.Quote = board.Quoted(q, tr)
	}
	if t.Importance != nil && *t.Importance == api.TaskImportanceHigh {
		v.Importance = ImportanceTitle(api.TaskImportanceHigh, tr)
	}
	switch it.State {
	case api.ProposalItemPending:
		v.CanEdit = true
	case api.ProposalItemCreating:
		v.State = tr.T("Adding…")
	case api.ProposalItemCreated:
		v.State = tr.T("Added")
	case api.ProposalItemEdited:
		// TRANSLATORS: a task the assistant proposed, after the user created
		// it in the New Task window.
		v.State = tr.T("Created in the task editor")
	case api.ProposalItemDismissed:
		v.State = tr.T("Dismissed")
	case api.ProposalItemFailed:
		v.CanEdit, v.Failed = true, true
		v.State = fmt.Sprintf(tr.T("Not added: %s"), proposalError(it.Error, tr))
	}
	return v
}

// proposalError is why an item was not added, in the user's words.
func proposalError(e *api.EventProposalError, tr Translator) string {
	if e != nil {
		if s, ok := ErrorText(&api.Error{Code: e.Code}, tr); ok {
			return s
		}
	}
	// TRANSLATORS: why a task the assistant proposed was not added, when
	// there is no more specific reason.
	return tr.T("The task list refused it.")
}

// ProposalListsOf are the lists the card's popup offers: the writable
// lists, with chosen kept first when it is not among them (yet).
func ProposalListsOf(lists []api.TaskList, chosen api.TaskListID) []api.TaskList {
	out := WritableLists(lists)
	if chosen == "" {
		return out
	}
	for _, l := range out {
		if l.ID == chosen {
			return out
		}
	}
	return append([]api.TaskList{{ID: chosen, Name: string(chosen)}}, out...)
}

// FromProposalItem is New Task for item index of p (the card's Edit…):
// its title, notes, due date, reminder and importance, in list (the
// card's choice), linked to the message the assistant named. False when
// p has no such item.
func FromProposalItem(p api.TaskProposal, index int, list api.TaskListID, now time.Time, env Env) (Form, bool) {
	if index < 0 || index >= len(p.Items) {
		return Form{}, false
	}
	it := p.Items[index]
	t := api.Task{ListID: list}
	if it.Task.Title != nil {
		t.Title = *it.Task.Title
	}
	if it.Task.Notes != nil {
		t.Notes = *it.Task.Notes
	}
	if it.Task.Due != nil && it.Task.Due.Date != "" {
		d := *it.Task.Due
		t.Due = &d
	}
	if it.Task.Reminder != nil && it.Task.Reminder.At != nil {
		at := *it.Task.Reminder.At
		t.RemindAt = &at
	}
	if it.Task.Importance != nil {
		t.Importance = *it.Task.Importance
	}
	f := FormOf(t, now, env)
	f.ListID = list
	if it.Message != nil && it.Message.MessageID != "" {
		m := *it.Message
		f.Message = &m
		// The message's subject is not in the proposal: the quote names
		// it, else the chip's word.
		if q := board.CleanLine(it.Quote, api.MaxTaskLinkSubjectBytes); q != "" {
			f.MessageSubject = board.Quoted(q, env.Tr)
		} else {
			f.MessageSubject = ChipText(ChipMessage, env.Tr)
		}
	}
	return f, true
}
