// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"fmt"
	"net/url"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// The task detail (W3, left), shown like an event's detail: the check box
// with the title, the rows List, Due, Remind, Repeat and Importance, the
// notes as plain text with their http(s) links as buttons (each opened
// through "Open this link?"), the message the task was made from and the
// board case, and why the task cannot be changed when it cannot.

// FieldLabel is a field of the detail and the editor.
type FieldLabel int

// The fields.
const (
	FieldTitle FieldLabel = iota
	FieldList
	FieldDue
	FieldRemind
	FieldRepeat
	FieldImportance
	FieldNotes
	FieldMessage
	FieldCase
)

// LabelText is a field's label.
func LabelText(f FieldLabel, tr Translator) string {
	switch f {
	case FieldTitle:
		// TRANSLATORS: a field of the task editor: the task's title.
		return tr.C("task field", "Title")
	case FieldList:
		// TRANSLATORS: a field of a task: the task list it is in.
		return tr.C("task field", "List")
	case FieldDue:
		// TRANSLATORS: a field of a task: its due date.
		return tr.C("task field", "Due")
	case FieldRemind:
		// TRANSLATORS: a field of a task: when to remind the user.
		return tr.C("task field", "Remind")
	case FieldRepeat:
		// TRANSLATORS: a field of a task: how it repeats.
		return tr.C("task field", "Repeat")
	case FieldImportance:
		// TRANSLATORS: a field of a task: low, normal or high.
		return tr.C("task field", "Importance")
	case FieldNotes:
		// TRANSLATORS: a field of a task: its notes, plain text.
		return tr.C("task field", "Notes")
	case FieldMessage:
		// TRANSLATORS: a field of a task: the message it was made from.
		return tr.C("task field", "From Message")
	}
	// TRANSLATORS: a field of a task: the board case it was made from.
	return tr.C("task field", "Board Case")
}

// ImportanceTitle is an importance's name.
func ImportanceTitle(i api.TaskImportance, tr Translator) string {
	switch i {
	case api.TaskImportanceLow:
		// TRANSLATORS: a task's importance.
		return tr.C("importance", "Low")
	case api.TaskImportanceHigh:
		// TRANSLATORS: a task's importance.
		return tr.C("importance", "High")
	}
	// TRANSLATORS: a task's importance.
	return tr.C("importance", "Normal")
}

// Importances are the editor's choices in their order.
var Importances = []api.TaskImportance{api.TaskImportanceLow, api.TaskImportanceNormal, api.TaskImportanceHigh}

// NoRepeat is the Repeat row of a task that does not repeat.
func NoRepeat(tr Translator) string {
	// TRANSLATORS: a task's Repeat field: it does not repeat.
	return tr.T("Does not repeat")
}

// RepeatText is the Repeat row: NoRepeat, or the rule's sentence from
// the due day (else the day it was made, else today).
func RepeatText(t api.Task, now time.Time, env Env) string {
	if t.Recurrence == nil {
		return NoRepeat(env.Tr)
	}
	start := Today(now, env)
	if d, ok := ResolveDue(t.Due, loc(env)); ok {
		start = d.Day
	} else if t.Created != nil {
		start = calendar.StartOfDay(*t.Created, loc(env))
	}
	return calendar.RecurrenceText(t.Recurrence, start, env)
}

// NoReminder is the Remind row and choice without a reminder.
func NoReminder(tr Translator) string {
	// TRANSLATORS: a task's Remind field: no reminder.
	return tr.C("reminder", "None")
}

// ReminderText is when a reminder at at fires, seen from the due date:
// "On the due day at 9:00", "The day before at 9:00", else the short
// date with the time.
func ReminderText(at *time.Time, due *api.TaskDue, now time.Time, env Env) string {
	if at == nil {
		return NoReminder(env.Tr)
	}
	z := loc(env)
	clock := calendar.TimeText(*at, env)
	if d, ok := ResolveDue(due, z); ok {
		day := calendar.StartOfDay(*at, z)
		switch {
		case day.Equal(d.Day):
			// TRANSLATORS: a task's reminder; %s is a time, e.g. "9:00".
			return fmt.Sprintf(env.Tr.T("On the due day at %s"), clock)
		case day.Equal(calendar.AddDays(d.Day, -1)):
			// TRANSLATORS: a task's reminder; %s is a time, e.g. "9:00".
			return fmt.Sprintf(env.Tr.T("The day before at %s"), clock)
		}
	}
	// TRANSLATORS: a task's reminder: a date and a time, e.g. "Fri 11 Dec at
	// 9:00".
	return fmt.Sprintf(env.Tr.T("%s at %s"), ShortDateText(*at, now, env), clock)
}

// DetailRow is a labelled row of the detail.
type DetailRow struct {
	Field FieldLabel
	Label string
	Value string
	// Warn: shown as a warning (an overdue due date).
	Warn bool
	// Color is the list's colour (the List row's dot).
	Color string
}

// MessageLink is the message a task was made from.
type MessageLink struct {
	Label string
	// Subject is cleaned; Line the sender, "Jana Nováková".
	Subject, Line string
	AccountID     api.AccountID
	// MessageID is a stored copy; CanShow is false without one (Show in
	// Mail then says nothing can be shown).
	MessageID api.MessageID
	CanShow   bool
	// Note says why Show in Mail is not offered ("" when it is):
	// MessageNotStored.
	Note string
}

// CaseLink is the board case a task was made from.
type CaseLink struct {
	Label  string
	CaseID api.BoardCaseID
	// State is the case's state ("Waiting for You", with "Done" when it is
	// done); Subject the linked message's subject when known.
	State, Subject string
	Done           bool
}

// Detail is the detail's content.
type Detail struct {
	Task  api.Task
	Title string
	// Checked and Cancelled as the row; CanToggle the check box.
	Checked, Cancelled, CanToggle bool
	// ReadOnly explains why the task cannot be changed ("" it can).
	ReadOnly string
	Rows     []DetailRow
	// NotesLabel heads Notes (plain text, "" none); Links are its http(s)
	// links.
	NotesLabel string
	Notes      string
	Links      []string
	// Subtasks is "3 subtasks" ("" none): kept, only counted.
	Subtasks string
	Message  *MessageLink
	Case     *CaseLink
	// What the detail offers.
	CanEdit, CanDelete, CanShowInMail bool
}

// DetailOf is a task's detail (as task.get returns it, with notes and
// link).
func DetailOf(t api.Task, lists []api.TaskList, now time.Time, env Env) Detail {
	tr := env.Tr
	d := Detail{Task: t, Title: cleanTitle(t.Title, tr), Checked: IsClosed(t), Cancelled: t.Status == api.TaskCancelled,
		CanToggle: CanToggle(t), CanEdit: CanEdit(t), CanDelete: CanDelete(t)}
	if !CanEdit(t) {
		d.ReadOnly = ReadOnlyText(readOnlyReason(t), tr)
	}
	list := LabelText(FieldList, tr)
	if l, ok := ListOf(lists, t.ListID); ok {
		d.Rows = append(d.Rows, DetailRow{Field: FieldList, Label: list, Value: ListWithCapsule(l, tr), Color: l.Color})
	}
	d.Rows = append(d.Rows,
		DetailRow{Field: FieldDue, Label: LabelText(FieldDue, tr), Value: DueDetailText(t, now, env), Warn: IsOverdue(t, now, env)},
		DetailRow{Field: FieldRemind, Label: LabelText(FieldRemind, tr), Value: ReminderText(t.RemindAt, t.Due, now, env)},
		DetailRow{Field: FieldRepeat, Label: LabelText(FieldRepeat, tr), Value: RepeatText(t, now, env)},
		DetailRow{Field: FieldImportance, Label: LabelText(FieldImportance, tr), Value: ImportanceTitle(t.Importance, tr)},
	)
	if t.SubtaskCount > 0 {
		d.Subtasks = SubtaskText(t.SubtaskCount, tr)
	}
	if n := CleanNotes(t.Notes); n != "" {
		d.NotesLabel, d.Notes = LabelText(FieldNotes, tr), n
		d.Links = SafeLinks(t.Links)
	}
	if l := t.Link; l != nil {
		if l.RFCMessageID != "" {
			m := &MessageLink{Label: LabelText(FieldMessage, tr), Subject: board.CleanLine(l.Subject, api.MaxTaskLinkSubjectBytes),
				AccountID: l.AccountID, MessageID: l.MessageID, CanShow: l.MessageID != ""}
			if l.From != nil {
				m.Line = board.CleanLine(l.From.Name, api.MaxTaskLinkSubjectBytes)
				if m.Line == "" {
					m.Line = board.CleanLine(l.From.Address, api.MaxTaskLinkSubjectBytes)
				}
			}
			if !m.CanShow {
				m.Note = MessageNotStored(tr)
			}
			d.Message = m
			d.CanShowInMail = m.CanShow
		}
		if l.CaseID != "" {
			c := &CaseLink{Label: LabelText(FieldCase, tr), CaseID: l.CaseID, Done: l.CaseDone,
				Subject: board.CleanLine(l.Subject, api.MaxTaskLinkSubjectBytes)}
			if s, ok := board.StateFromAPI(l.CaseState); ok {
				c.State = board.StateName(s, tr)
			}
			if l.CaseDone {
				if c.State == "" {
					c.State = board.Done(tr)
				} else {
					c.State = calendar.Dot(c.State, board.Done(tr), tr)
				}
			}
			d.Case = c
		}
	}
	return d
}

// maxLinks bounds the links shown under the notes.
const maxLinks = 20

// SafeLinks are the http(s) links of links (the daemon's, found in the
// notes), cleaned, without duplicates, at most maxLinks; anything else
// is dropped.
func SafeLinks(links []string) []string {
	var out []string
	seen := map[string]bool{}
	for _, raw := range links {
		s := board.CleanLine(raw, 2048)
		if s == "" || strings.ContainsAny(s, " <>\"") || seen[s] {
			continue
		}
		u, err := url.Parse(s)
		if err != nil || (u.Scheme != "http" && u.Scheme != "https") || u.Host == "" {
			continue
		}
		seen[s] = true
		out = append(out, s)
		if len(out) == maxLinks {
			break
		}
	}
	return out
}
