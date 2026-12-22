// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"fmt"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// A task's reminder (notify.taskAlert, W4): "Task: …", the due date and
// the list, with Done (only when the daemon says the task can be
// completed) and Snooze a Day. The title is plain text; a client never
// gives it markup.

// SnoozeMinutes is how long Snooze a Day puts a reminder off.
const SnoozeMinutes = 24 * 60

// Notification is a notification's title and body.
type Notification = calendar.Notification

// AlertNotification is a reminder's notification.
func AlertNotification(a api.TaskAlert, lists []api.TaskList, now time.Time, env Env) Notification {
	tr := env.Tr
	// TRANSLATORS: the title of a task's reminder; %s is the task's title.
	n := Notification{Title: fmt.Sprintf(tr.T("Task: %s"), cleanTitle(a.Title, tr))}
	when := AlertDue(a.Due, now, env)
	list := ""
	if l, ok := ListOf(lists, a.ListID); ok {
		list = ListWithCapsule(l, tr)
	}
	n.Body = dots(tr, when, list)
	return n
}

// AlertDue is the due date in a reminder: "Due today", "Due tomorrow",
// "Due Fri 11 Dec", "Was due Fri 11 Dec"; "" without one.
func AlertDue(d *api.TaskDue, now time.Time, env Env) string {
	r, ok := ResolveDue(d, loc(env))
	if !ok {
		return ""
	}
	tr := env.Tr
	today := Today(now, env)
	switch {
	case r.Day.Equal(today):
		return withTime(tr.T("Due today"), r, env)
	case r.Day.Equal(calendar.AddDays(today, 1)):
		return withTime(tr.T("Due tomorrow"), r, env)
	case r.Day.Before(today):
		// TRANSLATORS: a task's reminder; %s is a past date, e.g. "Fri 11 Dec".
		return fmt.Sprintf(tr.T("Was due %s"), ShortDateText(r.Day, now, env))
	}
	// TRANSLATORS: a task's reminder; %s is a date, e.g. "Fri 11 Dec".
	return withTime(fmt.Sprintf(tr.T("Due %s"), ShortDateText(r.Day, now, env)), r, env)
}

// dots joins the non-empty parts with calendar.Dot.
func dots(tr Translator, parts ...string) string {
	out := ""
	for _, p := range parts {
		switch {
		case p == "":
		case out == "":
			out = p
		default:
			out = calendar.Dot(out, p, tr)
		}
	}
	return out
}

// MarkDone is a reminder's button that completes the task.
func MarkDone(tr Translator) string {
	// TRANSLATORS: a button of a task's reminder: mark the task done.
	return tr.C("task alert", "Done")
}

// SnoozeADay is a reminder's button that puts it off by a day.
func SnoozeADay(tr Translator) string {
	// TRANSLATORS: a button of a task's reminder.
	return tr.T("Snooze a Day")
}
