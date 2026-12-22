// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"fmt"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// The New Task / Edit Task window's model (W3, right): the form, its
// choices, its validation and what it sends (task.create's full input,
// task.update's patch of the changed fields only). The title is required;
// the due date is a day, with a time only on a list that keeps one (not
// Microsoft To Do); repetition is read only in this version; a task never
// moves between lists. Nothing is stored before Save.

// ReminderHour is the hour of the day-based reminders ("at 9:00").
const ReminderHour = 9

// ReminderChoice is a choice of the Remind field.
type ReminderChoice int

// The choices.
const (
	ReminderNone ReminderChoice = iota
	// ReminderDueDay: on the due day at ReminderHour.
	ReminderDueDay
	// ReminderDayBefore: the day before the due day at ReminderHour.
	ReminderDayBefore
	// ReminderAtDueTime: at the due time (a due date with a time).
	ReminderAtDueTime
	// ReminderTomorrow: tomorrow at ReminderHour (a task without a due
	// date).
	ReminderTomorrow
	// ReminderKept: the task's own reminder, which is none of the others,
	// kept as it is.
	ReminderKept
)

// Form is what the editor holds.
type Form struct {
	ListID api.TaskListID
	// Title as typed; Input trims it.
	Title string
	// DueDate "" = none; DueTime "HH:MM" or "" for the day; DueZone the
	// task's own zone of the time (kept when editing; "" = floating).
	DueDate api.Date
	DueTime string
	DueZone api.TimeZone
	// Reminder is the choice; KeptReminder the instant of ReminderKept.
	Reminder     ReminderChoice
	KeptReminder *time.Time
	Importance   api.TaskImportance
	Notes        string
	// Message is the message a new task is made from (removable, W3's
	// "From message: … ✕"); MessageSubject its subject for display.
	Message        *api.MessageRef
	MessageSubject string
	// Case is the board case a new task is made from: board.linkTask's
	// parameters without TaskID, sent after task.create (nil none).
	Case *api.BoardLinkTaskParams
	// SelectTitle: the editor opens with the whole title selected (a
	// title proposed from someone else's text, U15).
	SelectTitle bool
}

// NewForm is an empty new task in list.
func NewForm(list api.TaskListID) Form {
	return Form{ListID: list, Importance: api.TaskImportanceNormal}
}

// FormOf is the form of an existing task, its reminder matched to a
// choice when it is one (else kept).
func FormOf(t api.Task, now time.Time, env Env) Form {
	f := Form{ListID: t.ListID, Title: board.CleanLine(t.Title, api.MaxTaskTitleBytes), Notes: CleanNotes(t.Notes),
		Importance: t.Importance}
	if f.Importance == "" {
		f.Importance = api.TaskImportanceNormal
	}
	if t.Due != nil && t.Due.Date != "" {
		f.DueDate, f.DueTime, f.DueZone = t.Due.Date, t.Due.Time, t.Due.TimeZone
	}
	if t.RemindAt != nil {
		f.Reminder, f.KeptReminder = ReminderKept, t.RemindAt
		for _, c := range ReminderChoices(f) {
			if c == ReminderKept || c == ReminderNone {
				continue
			}
			if at := f.reminderOf(c, now, env); at != nil && at.Equal(*t.RemindAt) {
				f.Reminder, f.KeptReminder = c, nil
				break
			}
		}
	}
	return f
}

// Due is the form's due date as the API takes it; nil without one.
func (f Form) Due() *api.TaskDue {
	if f.DueDate == "" {
		return nil
	}
	d := &api.TaskDue{Date: f.DueDate, Time: f.DueTime}
	if f.DueTime != "" {
		d.TimeZone = f.DueZone
	}
	return d
}

// ReminderChoices are the Remind field's choices for the form's due date:
// None, then on the due day, the day before and at the due time (with a
// time) — or tomorrow without a due date — and the kept reminder.
func ReminderChoices(f Form) []ReminderChoice {
	out := []ReminderChoice{ReminderNone}
	if f.DueDate != "" {
		out = append(out, ReminderDueDay, ReminderDayBefore)
		if f.DueTime != "" {
			out = append(out, ReminderAtDueTime)
		}
	} else {
		out = append(out, ReminderTomorrow)
	}
	if f.KeptReminder != nil {
		out = append(out, ReminderKept)
	}
	return out
}

// reminderOf is choice c's instant for the form; nil for none or a
// choice the form's due date does not allow.
func (f Form) reminderOf(c ReminderChoice, now time.Time, env Env) *time.Time {
	z := loc(env)
	at := func(day time.Time) *time.Time {
		t := time.Date(day.Year(), day.Month(), day.Day(), ReminderHour, 0, 0, 0, z)
		return &t
	}
	d, hasDue := ResolveDue(f.Due(), z)
	switch c {
	case ReminderDueDay:
		if hasDue {
			return at(d.Day)
		}
	case ReminderDayBefore:
		if hasDue {
			return at(calendar.AddDays(d.Day, -1))
		}
	case ReminderAtDueTime:
		if hasDue && d.At != nil {
			t := *d.At
			return &t
		}
	case ReminderTomorrow:
		return at(calendar.AddDays(Today(now, env), 1))
	case ReminderKept:
		return f.KeptReminder
	}
	return nil
}

// ReminderAt is the reminder the form sends; nil = none.
func (f Form) ReminderAt(now time.Time, env Env) *time.Time {
	at := f.reminderOf(f.Reminder, now, env)
	if at == nil {
		return nil
	}
	u := at.UTC()
	return &u
}

// ReminderChoiceTitle is a choice's text in the Remind field.
func ReminderChoiceTitle(c ReminderChoice, f Form, now time.Time, env Env) string {
	tr := env.Tr
	nine := calendar.TimeText(time.Date(2000, 1, 1, ReminderHour, 0, 0, 0, loc(env)), env)
	switch c {
	case ReminderDueDay:
		return fmt.Sprintf(tr.T("On the due day at %s"), nine)
	case ReminderDayBefore:
		return fmt.Sprintf(tr.T("The day before at %s"), nine)
	case ReminderAtDueTime:
		// TRANSLATORS: a choice of a task's Remind field: at its due time.
		return tr.T("At the due time")
	case ReminderTomorrow:
		// TRANSLATORS: a choice of a task's Remind field; %s is a time.
		return fmt.Sprintf(tr.T("Tomorrow at %s"), nine)
	case ReminderKept:
		return ReminderText(f.KeptReminder, f.Due(), now, env)
	}
	return NoReminder(tr)
}

// DueFieldText is the Due field's text, "Fri 18 Dec 2026", with the time;
// NoDueDate without one.
func DueFieldText(f Form, env Env) string {
	r, ok := ResolveDue(f.Due(), loc(env))
	if !ok {
		return NoDueDate(env.Tr)
	}
	return withTime(YearDateText(r.Day, env), r, env)
}

// SetDueDate changes the due date ("" removes it with its time) and keeps
// the reminder valid: a choice the new date does not allow falls back to
// the nearest one that is (at the due time → on the due day; a day-based
// one without a date → none).
func (f *Form) SetDueDate(d api.Date) {
	f.DueDate = d
	if d == "" {
		f.DueTime = ""
	}
	f.fitReminder()
}

// SetDueTime changes the due time ("" = the day).
func (f *Form) SetDueTime(t string) {
	if f.DueDate == "" {
		t = ""
	}
	f.DueTime = t
	f.fitReminder()
}

func (f *Form) fitReminder() {
	ok := false
	for _, c := range ReminderChoices(*f) {
		ok = ok || c == f.Reminder
	}
	if ok {
		return
	}
	switch {
	case f.Reminder == ReminderAtDueTime && f.DueDate != "":
		f.Reminder = ReminderDueDay
	default:
		f.Reminder = ReminderNone
	}
}

// RemoveMessage is the ✕ of "From message": the task is made without the
// link.
func (f *Form) RemoveMessage() {
	f.Message, f.MessageSubject = nil, ""
}

// Problem is something Save refuses.
type Problem int

// The problems.
const (
	ProblemTitleRequired Problem = iota
	ProblemTitleTooLong
	ProblemNotesTooLong
	ProblemBadDate
	ProblemBadTime
	// ProblemTimeNotKept: a time on a list that keeps the day only.
	ProblemTimeNotKept
	// ProblemNoList: no list, or one that cannot be written.
	ProblemNoList
)

// ProblemText is a problem's line under the form.
func ProblemText(p Problem, tr Translator) string {
	switch p {
	case ProblemTitleTooLong:
		return tr.T("The title is too long.")
	case ProblemNotesTooLong:
		return tr.T("The notes are too long.")
	case ProblemBadDate:
		return tr.T("The due date is not valid.")
	case ProblemBadTime:
		return tr.T("The due time is not valid.")
	case ProblemTimeNotKept:
		return tr.T("This list keeps only the due day, not a time.")
	case ProblemNoList:
		return tr.T("Choose a task list that can be changed.")
	}
	return tr.T("Enter a title.")
}

// Validate is what Save would refuse for f in lists, in the order of the
// form's fields.
func Validate(f Form, lists []api.TaskList) []Problem {
	var out []Problem
	title := strings.TrimSpace(f.Title)
	switch {
	case title == "":
		out = append(out, ProblemTitleRequired)
	case len(title) > api.MaxTaskTitleBytes:
		out = append(out, ProblemTitleTooLong)
	}
	l, lok := ListOf(lists, f.ListID)
	if !lok || l.ReadOnly || l.WellKnown == api.TaskListWellKnownFlaggedEmails {
		out = append(out, ProblemNoList)
	}
	if f.DueDate != "" {
		if _, ok := calendar.ParseDate(f.DueDate, time.UTC); !ok {
			out = append(out, ProblemBadDate)
		}
	}
	if f.DueTime != "" {
		if _, _, ok := ParseClock(f.DueTime); !ok {
			out = append(out, ProblemBadTime)
		} else if lok && !KeepsTime(l) {
			out = append(out, ProblemTimeNotKept)
		}
	}
	if len(f.Notes) > api.MaxTaskNotesBytes {
		out = append(out, ProblemNotesTooLong)
	}
	return out
}

// Input is task.create's input: every field the form has.
func (f Form) Input(now time.Time, env Env) api.TaskInput {
	title := strings.TrimSpace(f.Title)
	in := api.TaskInput{Title: &title}
	if n := strings.TrimSpace(f.Notes); n != "" {
		in.Notes = &n
	}
	if d := f.Due(); d != nil {
		in.Due = d
	}
	if at := f.ReminderAt(now, env); at != nil {
		in.Reminder = &api.TaskReminder{At: at}
	}
	imp := f.Importance
	if imp == "" {
		imp = api.TaskImportanceNormal
	}
	in.Importance = &imp
	return in
}

// Patch is task.update's input: only what changed from orig (the form
// of the task as it was opened, or as the server has it after a
// conflict). Empty = nothing changed.
func (f Form) Patch(orig Form, now time.Time, env Env) api.TaskInput {
	var in api.TaskInput
	if t := strings.TrimSpace(f.Title); t != strings.TrimSpace(orig.Title) {
		in.Title = &t
	}
	if n := strings.TrimSpace(f.Notes); n != strings.TrimSpace(orig.Notes) {
		in.Notes = &n
	}
	if f.DueDate != orig.DueDate || f.DueTime != orig.DueTime || (f.DueTime != "" && f.DueZone != orig.DueZone) {
		if d := f.Due(); d != nil {
			in.Due = d
		} else {
			in.Due = &api.TaskDue{}
		}
	}
	a, b := f.ReminderAt(now, env), orig.ReminderAt(now, env)
	if (a == nil) != (b == nil) || a != nil && !a.Equal(*b) {
		in.Reminder = &api.TaskReminder{At: a}
	}
	if f.Importance != orig.Importance {
		imp := f.Importance
		in.Importance = &imp
	}
	return in
}

// EmptyPatch reports a patch that changes nothing.
func EmptyPatch(in api.TaskInput) bool {
	return in.Title == nil && in.Notes == nil && in.Due == nil && in.Reminder == nil && in.Importance == nil
}

// Field is one field of the form (what a conflict keeps).
type Field int

// The fields the user may change.
const (
	ChangedTitle Field = 1 << iota
	ChangedDue
	ChangedReminder
	ChangedImportance
	ChangedNotes
	ChangedMessage
)

// Merge is the form after a conflict: the server's task (server) with the
// fields the user changed (changed) taken from mine.
func Merge(server, mine Form, changed Field) Form {
	out := server
	if changed&ChangedTitle != 0 {
		out.Title = mine.Title
	}
	if changed&ChangedDue != 0 {
		out.DueDate, out.DueTime, out.DueZone = mine.DueDate, mine.DueTime, mine.DueZone
	}
	if changed&ChangedReminder != 0 {
		out.Reminder, out.KeptReminder = mine.Reminder, mine.KeptReminder
	}
	if changed&ChangedImportance != 0 {
		out.Importance = mine.Importance
	}
	if changed&ChangedNotes != 0 {
		out.Notes = mine.Notes
	}
	out.Message, out.MessageSubject, out.Case = mine.Message, mine.MessageSubject, mine.Case
	out.fitReminder()
	return out
}

// ListChoices are the List field's choices: a new task any writable list,
// an existing one only its own (tasks do not move between lists).
func ListChoices(f Form, lists []api.TaskList, editing bool) []api.TaskList {
	if editing {
		if l, ok := ListOf(lists, f.ListID); ok {
			return []api.TaskList{l}
		}
		return nil
	}
	return WritableLists(lists)
}

// RepeatFieldNote is the editor's line under a read-only Repeat field.
func RepeatFieldNote(tr Translator) string {
	return tr.T("Repetition can be set only where the task list lives.")
}

// CloseQuestion is what closing the editor with changes asks: Save,
// Discard or Cancel.
func CloseQuestion(editing bool, tr Translator) calendar.Question {
	h := tr.T("Save the New Task?")
	if editing {
		h = tr.T("Save the Changes to This Task?")
	}
	return calendar.Question{Heading: h, Body: tr.T("If you don’t save, your changes are lost."),
		Confirm: tr.T("Save"), Alternative: tr.T("Discard")}
}

// DeleteQuestion is what deleting t asks: from the local list it goes
// from this computer, from a server's list from there too.
func DeleteQuestion(t api.Task, lists []api.TaskList, tr Translator) calendar.Question {
	q := calendar.Question{
		// TRANSLATORS: the question before a task is deleted; %s is its title.
		Heading: fmt.Sprintf(tr.T("Delete “%s”?"), cleanTitle(t.Title, tr)),
		Confirm: tr.T("Delete"),
	}
	if l, ok := ListOf(lists, t.ListID); ok && l.Kind != api.TaskListKindLocal && l.ID != api.TaskListLocal {
		// TRANSLATORS: the question before a task is deleted; %s is its list,
		// e.g. "Tasks (M365)".
		q.Body = fmt.Sprintf(tr.T("The task will be deleted from %s for every app that shows it."), ListWithCapsule(l, tr))
	} else {
		q.Body = tr.T("The task will be deleted from this computer.")
	}
	return q
}
