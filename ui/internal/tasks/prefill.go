// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"regexp"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/zonename"
)

// Where a new task comes from besides New Task: a message (Create Task…,
// U15) and a board case (Add to Tasks… at a to-do the assistant noted,
// To Tasks… at its deadline, U16). Each only fills the New Task window;
// nothing is created before Save. A message's subject is someone else's
// text (rule 3): it is only proposed, wholly selected, never read for a
// date, and the message's text never goes into the notes.

// subjectPrefix is one reply or forward prefix: the English ones every
// client writes, the German, Czech and Nordic ones Outlook writes, with
// Outlook's counter ("Re[2]:").
var subjectPrefix = regexp.MustCompile(`(?i)^\s*(re|fwd?|aw|wg|odp|sv|vs)\s*(\[\d+\])?\s*:\s*`)

// StripSubject is a subject without any number of Re:/Fwd: prefixes,
// cleaned to one line.
func StripSubject(s string) string {
	s = board.CleanLine(s, api.MaxTaskTitleBytes)
	for {
		loc := subjectPrefix.FindStringIndex(s)
		if loc == nil || loc[1] == 0 {
			return strings.TrimSpace(s)
		}
		s = s[loc[1]:]
	}
}

// ListForAccount is the list a task made from something of account goes
// to: the account's Microsoft To Do Tasks list, else its first writable
// list, else the default list when it can be written, else the first
// writable list; "" when no list can be written.
func ListForAccount(lists []api.TaskList, account api.AccountID) api.TaskListID {
	writable := WritableLists(lists)
	if account != "" {
		for _, l := range writable {
			if l.AccountID == account && l.WellKnown == api.TaskListWellKnownDefault {
				return l.ID
			}
		}
		for _, l := range writable {
			if l.AccountID == account {
				return l.ID
			}
		}
	}
	def := DefaultList(lists)
	for _, l := range writable {
		if l.ID == def {
			return l.ID
		}
	}
	if len(writable) > 0 {
		return writable[0].ID
	}
	return ""
}

// FromMessage is New Task for a message (or a collapsed conversation's
// newest message): the subject without its prefixes as the title, wholly
// selected; no due date; the list of the message's account, else the
// default; linked to the message (the ✕ in the window removes the link).
func FromMessage(subject string, ref api.MessageRef, lists []api.TaskList) Form {
	f := NewForm(ListForAccount(lists, ref.AccountID))
	f.Title = StripSubject(subject)
	f.SelectTitle = true
	r := ref
	f.Message = &r
	f.MessageSubject = board.CleanLine(subject, api.MaxTaskLinkSubjectBytes)
	return f
}

// caseTitle is a case's title for a task: the assistant's own title,
// else the subject without its prefixes.
func caseTitle(c board.Case, a *board.Annotation) string {
	if a != nil {
		if t := board.CleanLine(a.Title, api.MaxTaskTitleBytes); t != "" {
			return t
		}
	}
	return StripSubject(c.Subject)
}

// FromCaseItem is New Task for the to-do number item the assistant noted
// on the case: its text as the title, selected; the list of the case's
// account; Case set for board.linkTask after Save. False when the notes
// do not count or have no such item.
func FromCaseItem(c board.Case, annotated bool, item int, lists []api.TaskList) (Form, bool) {
	a := board.AnnotationOf(c, annotated)
	if a == nil || item < 0 || item >= len(a.Tasks) {
		return Form{}, false
	}
	title := board.CleanLine(a.Tasks[item], api.MaxTaskTitleBytes)
	if title == "" {
		return Form{}, false
	}
	f := NewForm(ListForAccount(lists, c.Account))
	f.Title, f.SelectTitle = title, true
	f.Case = &api.BoardLinkTaskParams{CaseID: api.BoardCaseID(c.ID), Source: api.BoardTaskFromTask, Item: item}
	return f, true
}

// FromCaseDue is New Task for the case's deadline: the case's title, the
// deadline's day (with its time where the list keeps one), and notes
// that say where it comes from — the board, the quoted sentence, the
// person and the date of the message — like the event of Add to
// Calendar…. False when the notes do not count or have no deadline.
func FromCaseDue(c board.Case, annotated bool, lists []api.TaskList, env Env) (Form, bool) {
	a := board.AnnotationOf(c, annotated)
	if a == nil || a.Due == nil {
		return Form{}, false
	}
	z := loc(env)
	f := NewForm(ListForAccount(lists, c.Account))
	f.Title, f.SelectTitle = caseTitle(c, a), true
	if a.DueAllDay {
		day := a.Due.UTC()
		f.DueDate = api.Date(time.Date(day.Year(), day.Month(), day.Day(), 0, 0, 0, 0, time.UTC).Format(time.DateOnly))
	} else {
		at := a.Due.In(z)
		f.DueDate = calendar.DateOf(at, z)
		if l, ok := ListOf(lists, f.ListID); !ok || KeepsTime(l) {
			f.DueTime = at.Format("15:04")
			f.DueZone = api.TimeZone(zonename.Of(z))
		}
	}
	lines := []string{board.DeadlineNotesHeading(env.Tr)}
	if q := board.CleanLine(a.DueQuote, 1024); q != "" {
		lines = append(lines, board.Quoted(q, env.Tr))
	}
	person, when := board.CleanLine(c.Person, 256), ""
	for _, m := range c.Messages {
		if m.ID != "" && m.ID == a.DueMessage {
			person = board.CleanLine(m.From, 256)
			if !m.Date.IsZero() {
				when = calendar.DateTimeText(m.Date, env)
			}
			break
		}
	}
	if line := board.PersonAndTime(person, when, env.Tr); line != "" {
		lines = append(lines, line)
	}
	f.Notes = strings.Join(lines, "\n")
	f.Case = &api.BoardLinkTaskParams{CaseID: api.BoardCaseID(c.ID), Source: api.BoardTaskFromDue}
	return f, true
}
