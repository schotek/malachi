// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package board

import (
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/zonename"
)

// A deadline the assistant found in a case (its annotation's Due), put into
// the calendar on the user's request: Add to Calendar… opens the New Event
// window filled by DeadlineEvent; saving it creates the event
// (event.create) and the client links it to the case (board.linkEvent).
// Nothing is ever created without that window being saved
// (docs/plans/board-deadline-calendar.md).

// DeadlineEventMinutes is how long the event of a deadline with a time
// is: it ends at the deadline.
const DeadlineEventMinutes = 30

// DeadlineStartEventMinutes is how long the event of a time something
// begins at (DueStarts) is: it starts then.
const DeadlineStartEventMinutes = 60

// DeadlineOffered says whether a case offers Add to Calendar… for its
// deadline: its annotation counts and has one, the event made of it is
// not linked yet, and the case is not done. A deadline in the past is
// offered too.
func DeadlineOffered(c Case, annotated bool) bool {
	a := AnnotationOf(c, annotated)
	return a != nil && a.Due != nil && a.DueEvent == "" && !c.Visibility.IsDone()
}

// DeadlineLinked is the event made of the case's deadline, "" when none
// (or the notes do not count).
func DeadlineLinked(c Case, annotated bool) api.EventID {
	if a := AnnotationOf(c, annotated); a != nil && a.Due != nil {
		return a.DueEvent
	}
	return ""
}

// DeadlineEvent is the New Event window's content for the case's
// deadline (false when it has none that counts): the case's title; a day
// is an all-day event on it, a time an event of DeadlineEventMinutes
// ending at it in env's zone, the time an event begins (DueStarts) one of
// DeadlineStartEventMinutes starting at it; the calendar's default alert;
// no attendees.
// The notes, plain text, say where it comes from: the board, the quoted
// sentence, the person and the date of the message.
func DeadlineEvent(c Case, annotated bool, env Env) (api.EventInput, bool) {
	a := AnnotationOf(c, annotated)
	if a == nil || a.Due == nil {
		return api.EventInput{}, false
	}
	ctx := newViewContext(Snapshot{Annotated: annotated}, time.Time{}, env)
	ev := api.EventInput{Title: CleanLine(ctx.titled(c).text, api.MaxEventTitleBytes)}
	if a.DueAllDay {
		day := a.Due.UTC()
		start := time.Date(day.Year(), day.Month(), day.Day(), 0, 0, 0, 0, time.UTC)
		ev.AllDay = true
		ev.StartDate = api.Date(start.Format(time.DateOnly))
		ev.EndDate = api.Date(start.AddDate(0, 0, 1).Format(time.DateOnly))
	} else {
		const layout = "2006-01-02T15:04:05"
		at := a.Due.In(ctx.loc)
		start, end := at.Add(-DeadlineEventMinutes*time.Minute), at
		if a.DueStarts {
			start, end = at, at.Add(DeadlineStartEventMinutes*time.Minute)
		}
		ev.Start = api.LocalDateTime(start.Format(layout))
		ev.End = api.LocalDateTime(end.Format(layout))
		ev.TimeZone = api.TimeZone(zonename.Of(ctx.loc))
	}
	ev.Notes = deadlineNotes(c, a, ctx) // a few capped lines, far under api.MaxEventNotesBytes
	return ev, true
}

// deadlineNotes are the event's notes: DeadlineNotesHeading, the quote,
// and the message's person and date (the case's person when the
// conversation is not loaded).
func deadlineNotes(c Case, a *Annotation, ctx viewContext) string {
	lines := []string{DeadlineNotesHeading(ctx.tr)}
	if q := CleanLine(a.DueQuote, capQuote); q != "" {
		lines = append(lines, Quoted(q, ctx.tr))
	}
	person, when := CleanLine(c.Person, capPerson), ""
	for _, m := range c.Messages {
		if m.ID != "" && m.ID == a.DueMessage {
			person, when = CleanLine(m.From, capPerson), ctx.dates.DateTime(m.Date)
			break
		}
	}
	if line := PersonAndTime(person, when, ctx.tr); line != "" {
		lines = append(lines, line)
	}
	return strings.Join(lines, "\n")
}

// DeadlineCalendar is the calendar a deadline's event goes to: the first
// of writable (the clients' list of writable calendars of the enabled
// accounts, each account's default first) that belongs to the case's
// account, else "" (the window's own choice: the first writable).
func DeadlineCalendar(writable []api.Calendar, account api.AccountID) api.CalendarID {
	for _, c := range writable {
		if c.AccountID == account {
			return c.ID
		}
	}
	return ""
}

// AddToCalendar is the link at a case's deadline and the deadline row's
// button; AddDeadlineToCalendar the case's context menu item.
func AddToCalendar(tr Translator) string { return tr.T("Add to Calendar…") }

// AddDeadlineToCalendar: see AddToCalendar.
func AddDeadlineToCalendar(tr Translator) string {
	// TRANSLATORS: an item of a board case's context menu: opens New Event
	// filled with the deadline the assistant found in the case.
	return tr.T("Add Deadline to Calendar…")
}

// InCalendar marks a deadline the user made an event of.
func InCalendar(tr Translator) string {
	// TRANSLATORS: next to a deadline on the board: the user added it to
	// the calendar.
	return tr.T("In Calendar")
}

// DeadlineNotesHeading is the first line of the notes of an event made
// of a deadline.
func DeadlineNotesHeading(tr Translator) string {
	// TRANSLATORS: the first line of the notes of a calendar event made of
	// a deadline the assistant found on the board; the quoted sentence
	// follows.
	return tr.T("Deadline from the Malachi Mail board:")
}
