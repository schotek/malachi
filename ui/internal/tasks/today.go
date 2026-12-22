// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"fmt"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// The board's Today page gets a line of today's tasks under "Today in the
// calendar" (W4): "Tasks today", at most two open tasks with their check
// boxes, "+1" for the rest, and "1 overdue ›" to the Tasks view's Today
// group; no line when nothing is due today and nothing is overdue.

// StripShown is how many tasks the line shows.
const StripShown = 2

// Strip is the line.
type Strip struct {
	Title string
	// Rows are at most StripShown of today's open tasks (not the overdue
	// ones), in the list's order.
	Rows []Row
	// More is "+1" for today's others ("" none).
	More string
	// Overdue is "1 overdue ›" ("" none); it opens the Today group.
	Overdue      string
	OverdueCount int
}

// StripOf is the line for the Today group's tasks (task.list today);
// false when there is nothing to show.
func StripOf(tasks []api.Task, lists []api.TaskList, now time.Time, env Env) (Strip, bool) {
	z := loc(env)
	today := Today(now, env)
	var due []api.Task
	overdue := 0
	for _, t := range tasks {
		if IsClosed(t) {
			continue
		}
		d, ok := ResolveDue(t.Due, z)
		switch {
		case !ok:
		case d.Day.Before(today):
			overdue++
		case calendar.SameDay(d.Day, today, z):
			due = append(due, t)
		}
	}
	if len(due) == 0 && overdue == 0 {
		return Strip{}, false
	}
	s := Strip{Title: StripTitle(env.Tr), OverdueCount: overdue}
	sorted := Sections(due, DefaultScope(), SectionOptions{Now: now, Env: env, Lists: lists})
	for _, sec := range sorted {
		for _, r := range sec.Rows {
			if len(s.Rows) < StripShown {
				s.Rows = append(s.Rows, r)
			}
		}
	}
	if n := len(due) - len(s.Rows); n > 0 {
		s.More = fmt.Sprintf("+%d", n)
	}
	if overdue > 0 {
		// TRANSLATORS: the board's line of today's tasks: how many tasks are
		// overdue; the arrow opens the Tasks view.
		s.Overdue = fmt.Sprintf(env.Tr.N("%d overdue ›", "%d overdue ›", overdue), overdue)
	}
	return s, true
}

// StripTitle heads the line.
func StripTitle(tr Translator) string {
	// TRANSLATORS: the board's Today page: the heading of the line of the
	// tasks due today.
	return tr.T("Tasks Today")
}
