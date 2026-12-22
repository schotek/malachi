// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// A task's due date: a day, with a wall-clock time only where the source
// keeps one (api.TaskDue). The day decides the sections and whether a
// task is overdue (only a day before today is: a time later today is
// still today); the texts are relative where the wireframes show them
// ("today", "tomorrow"), else the short date with the weekday.

// loc is env's zone, time.Local when none.
func loc(env Env) *time.Location {
	if env.Loc == nil {
		return time.Local
	}
	return env.Loc
}

// Due is a due date resolved in a zone.
type Due struct {
	// Day is the due day's midnight in the zone.
	Day time.Time
	// At is the due instant when the due date has a time; nil for a day.
	At *time.Time
}

// ResolveDue is d in z: the day of its date, or the day of its instant
// (its time in its own zone, a floating time in z); false for nil or an
// unreadable date or time. A zone the system does not know counts as
// floating.
func ResolveDue(d *api.TaskDue, z *time.Location) (Due, bool) {
	if d == nil || d.Date == "" {
		return Due{}, false
	}
	day, ok := calendar.ParseDate(d.Date, z)
	if !ok {
		return Due{}, false
	}
	if d.Time == "" {
		return Due{Day: day}, true
	}
	h, m, ok := ParseClock(d.Time)
	if !ok {
		return Due{}, false
	}
	wall := z
	if d.TimeZone != "" {
		if l, err := time.LoadLocation(string(d.TimeZone)); err == nil {
			wall = l
		}
	}
	at := time.Date(day.Year(), day.Month(), day.Day(), h, m, 0, 0, wall)
	return Due{Day: calendar.StartOfDay(at, z), At: &at}, true
}

// ParseClock reads "HH:MM" (00:00–23:59).
func ParseClock(s string) (h, m int, ok bool) {
	if len(s) != 5 || s[2] != ':' {
		return 0, 0, false
	}
	digit := func(b byte) (int, bool) { return int(b - '0'), b >= '0' && b <= '9' }
	h1, ok1 := digit(s[0])
	h2, ok2 := digit(s[1])
	m1, ok3 := digit(s[3])
	m2, ok4 := digit(s[4])
	if !ok1 || !ok2 || !ok3 || !ok4 {
		return 0, 0, false
	}
	h, m = h1*10+h2, m1*10+m2
	if h > 23 || m > 59 {
		return 0, 0, false
	}
	return h, m, true
}

// Today is now's day in env's zone.
func Today(now time.Time, env Env) time.Time { return calendar.StartOfDay(now, loc(env)) }

// IsOverdue reports an open task due on a day before today.
func IsOverdue(t api.Task, now time.Time, env Env) bool {
	if IsClosed(t) {
		return false
	}
	d, ok := ResolveDue(t.Due, loc(env))
	return ok && d.Day.Before(Today(now, env))
}

// IsClosed reports a done or cancelled task (an unknown status is open).
func IsClosed(t api.Task) bool { return t.Status == api.TaskDone || t.Status == api.TaskCancelled }

// ShortDateText is a short date with the weekday, "Fri 11 Dec"; with the
// year when it is not now's.
func ShortDateText(day, now time.Time, env Env) string {
	if day.In(loc(env)).Year() != now.In(loc(env)).Year() {
		return YearDateText(day, env)
	}
	// TRANSLATORS: strftime format for a short date with the weekday and
	// without the year, e.g. "Fri 11 Dec" (a task's due date).
	// xgettext:no-c-format
	return env.Format(day.In(loc(env)), env.Tr.T("%a %-d %b"))
}

// YearDateText is a short date with the weekday and the year, "Fri 18 Dec
// 2026" (the editor's Due field).
func YearDateText(day time.Time, env Env) string {
	// TRANSLATORS: strftime format for a short date with the weekday and
	// the year, e.g. "Fri 18 Dec 2026" (a task's due date).
	// xgettext:no-c-format
	return env.Format(day.In(loc(env)), env.Tr.T("%a %-d %b %Y"))
}

// relativeDay is "today", "tomorrow" or "yesterday" for those days, ""
// otherwise.
func relativeDay(day, now time.Time, env Env) string {
	today := Today(now, env)
	switch {
	case calendar.SameDay(day, today, loc(env)):
		// TRANSLATORS: a task's due date: today.
		return env.Tr.C("due", "today")
	case calendar.SameDay(day, calendar.AddDays(today, 1), loc(env)):
		// TRANSLATORS: a task's due date: tomorrow.
		return env.Tr.C("due", "tomorrow")
	case calendar.SameDay(day, calendar.AddDays(today, -1), loc(env)):
		// TRANSLATORS: a task's due date: yesterday.
		return env.Tr.C("due", "yesterday")
	}
	return ""
}

// withTime adds the due time to a day's text, "today · 10:00".
func withTime(text string, d Due, env Env) string {
	if d.At == nil {
		return text
	}
	return calendar.Dot(text, calendar.TimeText(*d.At, env), env.Tr)
}

// DueText is a row's due date: "today", "tomorrow", "yesterday", else the
// short date, with the time when there is one; "" without a due date.
func DueText(d *api.TaskDue, now time.Time, env Env) string {
	r, ok := ResolveDue(d, loc(env))
	if !ok {
		return ""
	}
	text := relativeDay(r.Day, now, env)
	if text == "" {
		text = ShortDateText(r.Day, now, env)
	}
	return withTime(text, r, env)
}

// DueDetailText is the detail's Due row (W3): the short date with the
// time, and "overdue" or "today" when it is so, "Fri 11 Dec · overdue".
func DueDetailText(t api.Task, now time.Time, env Env) string {
	r, ok := ResolveDue(t.Due, loc(env))
	if !ok {
		return NoDueDate(env.Tr)
	}
	text := withTime(ShortDateText(r.Day, now, env), r, env)
	switch {
	case IsOverdue(t, now, env):
		// TRANSLATORS: after a task's due date in its detail: the date has
		// passed and the task is not done.
		return calendar.Dot(text, env.Tr.T("overdue"), env.Tr)
	case !IsClosed(t) && calendar.SameDay(r.Day, Today(now, env), loc(env)):
		return calendar.Dot(text, env.Tr.C("due", "today"), env.Tr)
	}
	return text
}

// NoDueDate is the Due row and field of a task without a due date.
func NoDueDate(tr Translator) string {
	// TRANSLATORS: a task's Due field: the task has no due date.
	return tr.T("No due date")
}
