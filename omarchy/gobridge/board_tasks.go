// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// The Board's ways into the tasks (docs/plans/tasks.md U11, U16, W4):
// beside each to-do the assistant noted on a case, Add to Tasks… until
// the user made a task of it, then In Tasks (or In Tasks, done); beside
// the deadline To Tasks… next to Add to Calendar…, the same in the case's
// menu (Add Deadline to Tasks…). Each opens New Task prefilled
// (tasks.FromCaseItem, tasks.FromCaseDue); the editor links the case
// (board.linkTask) after Save, and the daemon's next board.get carries the
// mark. Done on the case and done on the task stay apart.
//
// The Today page's block of today's tasks (tasks.BlockOf) stands under the
// calendar's: a row for every overdue task and every task of today, the
// overdue first, and "+N" past tasks.BlockShown, which opens the Tasks
// view's Today group. Its source is the Calendar bridge's tasks
// source (tasks.go TaskSource); without one the board's samples read the
// sample tasks.

// BoardTaskItem is a to-do of the assistant's summary: Text its line (with
// its bullet), Item its index in the annotation (the actions'), Offered
// Add to Tasks…, InTasks the mark of a task made of it ("" none), Task
// and TaskDone that task (the mark's click, showCaseTask).
type BoardTaskItem struct {
	Text     string `json:"text"`
	Item     int    `json:"item"`
	Offered  bool   `json:"offered"`
	InTasks  string `json:"inTasks"`
	Task     string `json:"task"`
	TaskDone bool   `json:"taskDone"`
}

// BoardTodayTasks is the Today page's block of today's tasks: Shown,
// Heading (upper case, as the calendar's), Rows, More ("+1", "" none),
// Open the button that opens the Tasks view's Today group.
type BoardTodayTasks struct {
	Shown   bool           `json:"shown"`
	Heading string         `json:"heading"`
	Open    string         `json:"open"`
	Rows    []BoardTaskRow `json:"rows"`
	More    string         `json:"more"`
}

// BoardTaskRow is a task of today or an overdue one: ID (Show it), Title,
// Color and List its list's, Due its due text, marked when Overdue.
type BoardTaskRow struct {
	ID      string `json:"id"`
	Title   string `json:"title"`
	Color   string `json:"color"`
	List    string `json:"list"`
	Due     string `json:"due"`
	Overdue bool   `json:"overdue"`
}

// todayTasks is what the line follows.
type todayTasks struct {
	source  tasksdata.DataSource
	samples bool
	block   tasks.Block
	shown   bool
	loading bool
}

// caseTaskEnv is the tasks' Env on the Board.
func (b *BoardBridge) caseTaskEnv() calendar.Env {
	return calendar.Env{Tr: translator{b.host}, Format: b.host.Strftime, Loc: b.loc}
}

// taskSource is the tasks' source the Board opens New Task over: the
// Calendar bridge's; nil without it.
func (b *BoardBridge) taskSource() (*Bridge, tasksdata.DataSource) {
	if c := bridge; c != nil && !c.stopped {
		return c, c.TaskSource()
	}
	return nil, nil
}

// caseTaskItems are d's to-dos with their marks.
func (b *BoardBridge) caseTaskItems(d board.Detail) []BoardTaskItem {
	out := []BoardTaskItem{}
	c, ok := b.deadlineCase(d.ID)
	annotated := b.ctl.Source().Snapshot().Annotated
	var items []int
	if ok {
		items = board.TaskItems(c, annotated)
	}
	tr := b.tr()
	canOpen := bridge != nil && !bridge.stopped
	for i, t := range d.Tasks {
		it := BoardTaskItem{Text: "• " + t, Item: -1}
		if i < len(items) {
			it.Item = items[i]
			m := tasks.CaseItemMark(c, annotated, items[i])
			it.Offered = m.Offered && canOpen
			it.InTasks = tasks.MarkText(m, tr)
			it.Task, it.TaskDone = string(m.Task), m.Done
		}
		out = append(out, it)
	}
	return out
}

// caseDueMark is the mark of d's deadline.
func (b *BoardBridge) caseDueMark(id board.CaseID) tasks.CaseMark {
	c, ok := b.deadlineCase(id)
	if !ok {
		return tasks.CaseMark{}
	}
	return tasks.CaseDueMark(c, b.ctl.Source().Snapshot().Annotated)
}

// canAddDueTask: the deadline offers To Tasks….
func (b *BoardBridge) canAddDueTask(id board.CaseID) bool {
	return b.caseDueMark(id).Offered && bridge != nil && !bridge.stopped
}

// addTaskFromDue is To Tasks… of the deadline of case id.
func (b *BoardBridge) addTaskFromDue(id board.CaseID) bool {
	if !b.canAddDueTask(id) {
		return false
	}
	c, _ := b.deadlineCase(id)
	annotated := b.ctl.Source().Snapshot().Annotated
	cal, src := b.taskSource()
	if src == nil {
		return false
	}
	env := b.caseTaskEnv()
	cal.withTaskLists(func(lists []api.TaskList) {
		if f, ok := tasks.FromCaseDue(c, annotated, lists, env); ok {
			cal.openTaskForm(f, nil)
		}
	})
	return true
}

// addTaskFromItem is Add to Tasks… of the to-do item (an index into the
// annotation's Tasks) of case id.
func (b *BoardBridge) addTaskFromItem(id board.CaseID, item int) bool {
	c, ok := b.deadlineCase(id)
	if !ok {
		return false
	}
	annotated := b.ctl.Source().Snapshot().Annotated
	if !tasks.CaseItemMark(c, annotated, item).Offered {
		return false
	}
	cal, src := b.taskSource()
	if src == nil {
		return false
	}
	cal.withTaskLists(func(lists []api.TaskList) {
		if f, ok := tasks.FromCaseItem(c, annotated, item, lists); ok {
			cal.openTaskForm(f, nil)
		}
	})
	return true
}

// todayTaskSource is the line's source: the Calendar bridge's tasks, else
// the sample tasks when the board shows its own samples.
func (b *BoardBridge) todayTaskSource() (tasksdata.DataSource, bool) {
	if c := bridge; c != nil && !c.stopped {
		return c.TaskSource(), c.samples
	}
	if b.samples {
		return tasksdata.NewSampleSource(b.now(), b.loc, b.loop), true
	}
	return nil, false
}

// attachTodayTasks follows the tasks' source from now on (once).
func (b *BoardBridge) attachTodayTasks() {
	if b.todayTasks.source != nil {
		return
	}
	src, samples := b.todayTaskSource()
	if src == nil {
		return
	}
	b.todayTasks.source, b.todayTasks.samples = src, samples
	src.Observe(func(c tasksdata.Change) {
		if b.stopped {
			return
		}
		if c.Kind == tasksdata.ChangeSnapshot || c.Kind == tasksdata.ChangeTasks || c.Kind == tasksdata.ChangeTask {
			b.updateTodayTasks()
			b.changed()
		}
	})
	b.updateTodayTasks()
}

// todayTaskQuery is task.list's Today group (with the overdue ones).
func todayTaskQuery() api.TaskListParams { return api.TaskListParams{Group: api.TaskGroupToday} }

// updateTodayTasks makes the line from the cached Today group, asking
// for it when it is not cached.
func (b *BoardBridge) updateTodayTasks() {
	t := &b.todayTasks
	if t.source == nil {
		return
	}
	q := todayTaskQuery()
	if hit, ok := t.source.CachedTasks(q); ok {
		b.showTodayTasks(hit, b.now())
		return
	}
	if t.loading {
		return
	}
	t.loading = true
	src := t.source
	src.Tasks(q, func(ts []api.Task, err *api.Error) {
		if b.todayTasks.source != src {
			return
		}
		b.todayTasks.loading = false
		if err != nil || b.stopped {
			return
		}
		b.showTodayTasks(ts, b.now())
		b.changed()
	})
}

func (b *BoardBridge) showTodayTasks(ts []api.Task, now time.Time) {
	t := &b.todayTasks
	t.block, t.shown = tasks.BlockOf(ts, t.source.Snapshot().Lists, now, b.caseTaskEnv())
}

// todayTasksOf is the line as the state carries it.
func (b *BoardBridge) todayTasksOf() BoardTodayTasks {
	t := &b.todayTasks
	out := BoardTodayTasks{Shown: t.source != nil && t.shown, Rows: []BoardTaskRow{}}
	if !out.Shown {
		return out
	}
	out.Heading = strings.ToUpper(t.block.Title)
	out.Open = tasks.ViewTitle(b.caseTaskEnv().Tr)
	for _, r := range t.block.Rows {
		out.Rows = append(out.Rows, BoardTaskRow{ID: string(r.ID), Title: r.Title, Color: r.Color, List: r.ListName,
			Due: r.Due, Overdue: r.Overdue})
	}
	out.More = t.block.More
	return out
}

// openTodayTasks is a row of the line (its task selected) and "N overdue
// ›" (no id: the Today group): the window turns to the Tasks view.
func (b *BoardBridge) openTodayTasks(id string) bool {
	cal := bridge
	if cal == nil || cal.stopped {
		return false
	}
	return cal.revealTasks(tasks.GroupScope(api.TaskGroupToday).Key(), api.TaskID(id))
}

// showCaseTask is a click on the mark In Tasks (In Tasks, done) of a
// to-do or of the deadline: the window turns to the Tasks view with the
// task selected, an open one in All Tasks (the group Open), a done one in
// Done (the GTK window's revealCaseTask).
func (b *BoardBridge) showCaseTask(task string, done bool) bool {
	cal := bridge
	if task == "" || cal == nil || cal.stopped {
		return false
	}
	g := api.TaskGroupOpen
	if done {
		g = api.TaskGroupDone
	}
	return cal.revealTasks(tasks.GroupScope(g).Key(), api.TaskID(task))
}
