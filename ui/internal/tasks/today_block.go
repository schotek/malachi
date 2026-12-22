// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"fmt"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// The board's Today page as a block of rows instead of the line (StripOf):
// every open task that is overdue or due today on a row of its own, the
// overdue ones first, each with its due text and its list, under the
// line's heading. More than BlockShown end in "+N", which opens the Tasks
// view's Today group.

// BlockShown is how many rows the block shows.
const BlockShown = 8

// Block is the block of today's tasks.
type Block struct {
	Title string
	// Rows are the overdue tasks, then today's, in the Today group's
	// order; at most BlockShown.
	Rows []Row
	// More is "+2" for the tasks the block does not show ("" none).
	More string
}

// BlockOf is the block for the Today group's tasks (task.list today);
// false when no open task is overdue or due today.
func BlockOf(tasks []api.Task, lists []api.TaskList, now time.Time, env Env) (Block, bool) {
	z := loc(env)
	today := Today(now, env)
	var due []api.Task
	for _, t := range tasks {
		if IsClosed(t) {
			continue
		}
		d, ok := ResolveDue(t.Due, z)
		if ok && (d.Day.Before(today) || calendar.SameDay(d.Day, today, z)) {
			due = append(due, t)
		}
	}
	if len(due) == 0 {
		return Block{}, false
	}
	b := Block{Title: StripTitle(env.Tr)}
	for _, sec := range Sections(due, DefaultScope(), SectionOptions{Now: now, Env: env, Lists: lists}) {
		for _, r := range sec.Rows {
			if len(b.Rows) < BlockShown {
				b.Rows = append(b.Rows, r)
			}
		}
	}
	if n := len(due) - len(b.Rows); n > 0 {
		b.More = fmt.Sprintf("+%d", n)
	}
	return b, true
}
