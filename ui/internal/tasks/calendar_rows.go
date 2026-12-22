// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"fmt"
	"slices"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// The tasks with a due date in the week and the month (U5, W2): a dashed
// line with a check box under the day's all-day events, never in the time
// grid (not even with a time), at most one line per day. The week shows
// the first task and "+N tasks"; the month a single task, or "N tasks"
// when there are more. The preference "Tasks in week and month" (on by
// default) turns them off; the Agenda stays without tasks.

// DefaultTasksInCalendar is the default of "Tasks in week and month".
const DefaultTasksInCalendar = true

// RangeQuery is task.list of the days [from, to) in env's zone (the
// visible lists, open and done tasks).
func RangeQuery(from, to time.Time, env Env) api.TaskListParams {
	z := loc(env)
	return api.TaskListParams{From: calendar.DateOf(from, z), To: calendar.DateOf(to, z)}
}

// ByDay groups tasks by their due day in env's zone, each day open tasks
// first (in the list's order), then the closed ones; tasks without a due
// date are left out.
func ByDay(tasks []api.Task, env Env) map[api.Date][]api.Task {
	z := loc(env)
	out := map[api.Date][]api.Task{}
	for _, t := range tasks {
		d, ok := ResolveDue(t.Due, z)
		if !ok {
			continue
		}
		k := calendar.DateOf(d.Day, z)
		out[k] = append(out[k], t)
	}
	for k, ts := range out {
		slices.SortStableFunc(ts, func(a, b api.Task) int {
			if IsClosed(a) != IsClosed(b) {
				if IsClosed(a) {
					return 1
				}
				return -1
			}
			if IsClosed(a) {
				return compareClosed(a, b)
			}
			return CompareOpen(a, b, z)
		})
		out[k] = ts
	}
	return out
}

// CellLine is a day's one line of tasks.
type CellLine struct {
	// Row is the task the line shows (its check box works); nil for the
	// month's count line.
	Row *Row
	// Text is the line: the task's title, or "3 tasks".
	Text string
	// Count is the day's tasks.
	Count int
	// More is the week's "+2 tasks" after the line ("" none).
	More string
	// AllChecked: the count line's tasks are all done.
	AllChecked bool
}

// WeekCell is a day's line in the week's all-day strip: the first task
// and "+N tasks" for the rest; false without tasks.
func WeekCell(day []api.Task, lists []api.TaskList, now time.Time, env Env) (CellLine, bool) {
	if len(day) == 0 {
		return CellLine{}, false
	}
	r := RowOf(day[0], lists, now, env)
	c := CellLine{Row: &r, Text: r.Title, Count: len(day)}
	if n := len(day) - 1; n > 0 {
		c.More = MoreTasks(n, env.Tr)
	}
	return c, true
}

// MonthCell is a day's line in the month's cell: the task when it is the
// only one, else "N tasks"; false without tasks.
func MonthCell(day []api.Task, lists []api.TaskList, now time.Time, env Env) (CellLine, bool) {
	switch len(day) {
	case 0:
		return CellLine{}, false
	case 1:
		r := RowOf(day[0], lists, now, env)
		return CellLine{Row: &r, Text: r.Title, Count: 1}, true
	}
	all := true
	for _, t := range day {
		all = all && IsClosed(t)
	}
	return CellLine{Text: TaskCount(len(day), env.Tr), Count: len(day), AllChecked: all}, true
}

// MoreTasks is "+2 tasks".
func MoreTasks(n int, tr Translator) string {
	// TRANSLATORS: after the one task shown on a day of the week: how many
	// more tasks are due that day.
	return fmt.Sprintf(tr.N("+%d task", "+%d tasks", n), n)
}

// TaskCount is "3 tasks".
func TaskCount(n int, tr Translator) string {
	return fmt.Sprintf(tr.N("%d task", "%d tasks", n), n)
}

// TasksInCalendarTitle is the preference's row (W5).
func TasksInCalendarTitle(tr Translator) string {
	// TRANSLATORS: Preferences → Calendar: show the tasks with a due date in
	// the Week and Month views.
	return tr.T("Tasks in Week and Month")
}

// HideDoneTitle is the row of "Hide done tasks" (W5).
func HideDoneTitle(tr Translator) string {
	// TRANSLATORS: Preferences → Calendar: a done task disappears from its
	// list after some days (the choices follow: "After 7 days", "Never").
	return tr.T("Hide Done Tasks")
}

// HideDoneChoice is a choice of HideDoneTitle, "After 7 days" or "Never".
func HideDoneChoice(days int, tr Translator) string {
	if days == HideDoneNever {
		// TRANSLATORS: the choice of "Hide Done Tasks" that keeps them.
		return tr.C("hide done tasks", "Never")
	}
	// TRANSLATORS: a choice of "Hide Done Tasks": a done task disappears
	// from its list this many days after it was done.
	return fmt.Sprintf(tr.N("After %d day", "After %d days", days), days)
}
