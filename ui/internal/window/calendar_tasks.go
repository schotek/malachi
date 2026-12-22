// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"time"

	"github.com/diamondburned/gotk4/pkg/gtk/v4"
	"github.com/diamondburned/gotk4/pkg/pango"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/settings"
	"github.com/schotek/malachi/ui/internal/style"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// The tasks in the Calendar's Week, Day and Month (docs/plans/tasks.md
// W2; the Omarchy client's rangeTaskDays, weekTaskLines and
// CalendarTaskLine.qml): one line per day under the all-day bars (the
// Week and the Day) or under the pills (the Month), from
// ui/internal/tasks (ByDay, WeekCell, MonthCell). The days' tasks come
// from one task.list of the shown range, cached by the source; its
// answer redraws the page. A line's check box marks the task done, a
// click on it opens the task's detail at the line; the Month's count line
// ("3 tasks") shows the Tasks view. Off with tasks-in-calendar.

// calendarTaskRange is the shown range's tasks: key is the range they
// are of, want the range asked for.
type calendarTaskRange struct {
	key, want string
	tasks     []api.Task
	// hooked: the window follows the two display settings.
	hooked bool
}

// tasksInCalendar is the setting "Tasks in Week and Month"; a window
// without settings (the tests' windows) draws no tasks.
func (w *Window) tasksInCalendar() bool {
	if w.settings == nil {
		return false
	}
	w.hookTaskSettings()
	return w.settings.TasksInCalendar()
}

// tasksHideDoneDays is "Hide Done Tasks" in days (tasks.HideDoneNever
// keeps them); the default without settings.
func (w *Window) tasksHideDoneDays() int {
	if w.settings == nil {
		return tasks.DefaultHideDoneDays
	}
	w.hookTaskSettings()
	return w.settings.TasksHideDoneDays()
}

// setTasksInCalendar writes "Tasks in Week and Month".
func (w *Window) setTasksInCalendar(on bool) {
	if w.settings != nil {
		w.settings.SetTasksInCalendar(on)
	}
}

// setTasksHideDoneDays writes "Hide Done Tasks".
func (w *Window) setTasksHideDoneDays(days int) {
	if w.settings != nil {
		w.settings.SetTasksHideDoneDays(days)
	}
}

// calendarTasksSourceChanged is the tasks source's change for the
// calendar's lines and the reminders: changed tasks are asked for again,
// changed lists drawn again, a reminder goes to the desktop.
func (w *Window) calendarTasksSourceChanged(ch tasksdata.Change) {
	switch ch.Kind {
	case tasksdata.ChangeTasks:
		if r := w.cal.tasks.lines; r.key != "" || r.want != "" {
			w.calendarTasksChanged()
		}
	case tasksdata.ChangeSnapshot:
		if w.cal.tasks.lines.key != "" {
			w.redrawCalendarTasks()
		}
	case tasksdata.ChangeAlert:
		if ch.Alert != nil {
			w.taskAlert(*ch.Alert)
		}
	}
}

// hookTaskSettings follows the two display settings once: the calendar's
// lines are drawn again, the Tasks view's sections are made again.
func (w *Window) hookTaskSettings() {
	r := &w.cal.tasks.lines
	if r.hooked || w.settings == nil {
		return
	}
	r.hooked = true
	w.settings.OnChanged(settings.KeyTasksInCalendar, w.calendarTasksChanged)
	w.settings.OnChanged(settings.KeyTasksHideDoneDays, func() {
		if p := w.cal.tasks.page; p != nil && p.ctl != nil {
			p.ctl.Rebuild()
		}
		w.calendarTasksChanged()
	})
}

// calendarTasksChanged forgets the range's tasks and draws the shown
// calendar again (the tasks changed, or a display setting).
func (w *Window) calendarTasksChanged() {
	r := &w.cal.tasks.lines
	r.key, r.want, r.tasks = "", "", nil
	w.redrawCalendarTasks()
}

// redrawCalendarTasks makes the Calendar's views again while its page
// exists.
func (w *Window) redrawCalendarTasks() {
	if p := w.cal.page; p != nil && p.ctl != nil {
		p.apply()
	}
}

// calendarTaskDays are the tasks of the days [from, to) by due day, nil
// while they load or with the setting off; the first ask for a range
// starts its load, whose answer draws the calendar again.
func (w *Window) calendarTaskDays(from, to time.Time) map[api.Date][]api.Task {
	if !w.tasksInCalendar() {
		return nil
	}
	env := w.taskOptions().Env
	q := tasks.RangeQuery(from, to, env)
	key := string(q.From) + "/" + string(q.To)
	r := &w.cal.tasks.lines
	src := w.tasksSource()
	if ts, ok := src.CachedTasks(q); ok {
		r.key, r.tasks = key, ts
	} else if r.want != key {
		r.want = key
		src.Tasks(q, func(ts []api.Task, e *api.Error) {
			if r.want != key || tasksdata.Superseded(e) {
				return
			}
			if e == nil {
				r.key, r.tasks = key, ts
			}
			w.redrawCalendarTasks()
		})
	}
	if r.key != key {
		return nil
	}
	return tasks.ByDay(r.tasks, env)
}

// weekTaskLines are the lines of days (the Week's or the Day's columns),
// one per day (nil: none that day); nil without any.
func (w *Window) weekTaskLines(days []time.Time) []*tasks.CellLine {
	if len(days) == 0 {
		return nil
	}
	by := w.calendarTaskDays(days[0], calendar.AddDays(days[len(days)-1], 1))
	if by == nil {
		return nil
	}
	env := w.taskOptions().Env
	lists := w.tasksSource().Snapshot().Lists
	applyTaskLineColors(lists)
	now := time.Now()
	out := make([]*tasks.CellLine, len(days))
	some := false
	for i, d := range days {
		if c, ok := tasks.WeekCell(by[calendar.DateOf(d, env.Loc)], lists, now, env); ok {
			out[i], some = &c, true
		}
	}
	if !some {
		return nil
	}
	return out
}

// monthTaskLines are the Month's lines of days (its 42 cells), as
// weekTaskLines.
func (w *Window) monthTaskLines(days []time.Time) []*tasks.CellLine {
	if len(days) == 0 {
		return nil
	}
	by := w.calendarTaskDays(days[0], calendar.AddDays(days[len(days)-1], 1))
	if by == nil {
		return nil
	}
	env := w.taskOptions().Env
	lists := w.tasksSource().Snapshot().Lists
	applyTaskLineColors(lists)
	now := time.Now()
	out := make([]*tasks.CellLine, len(days))
	some := false
	for i, d := range days {
		if c, ok := tasks.MonthCell(by[calendar.DateOf(d, env.Loc)], lists, now, env); ok {
			out[i], some = &c, true
		}
	}
	if !some {
		return nil
	}
	return out
}

// applyTaskLineColors loads the lists' colours for the lines
// (style.ApplyTaskLines; a colour that is not "#rrggbb" has no rule).
func applyTaskLineColors(lists []api.TaskList) {
	colors := make([]string, len(lists))
	for i, l := range lists {
		colors[i] = l.Color
	}
	style.ApplyTaskLines(colors)
}

// calendarTaskLineHeight is a line's height in the Month (a pill's).
const calendarTaskLineHeight = monthPillHeight

// newCalendarTaskLine is a day's line: the check box of the task it shows
// (none on the count line), then a flat button with the title or the
// count and "+N tasks"; the tooltip names the task, its due text and its
// list. The outline and the fill are the list's colour. Every text is
// plain.
func (w *Window) newCalendarTaskLine(c *tasks.CellLine) *gtk.Box {
	tr := i18n.Tr
	box := gtk.NewBox(gtk.OrientationHorizontal, 2)
	box.AddCSSClass("cal-task-line")
	box.SetOverflow(gtk.OverflowHidden)
	r := c.Row
	checked := c.AllChecked
	if r != nil {
		// The list's colour; the accent's without one (and on the count
		// line).
		if cls := style.TaskLineClass(r.Color); cls != "" {
			box.AddCSSClass(cls)
		}
		checked = r.Checked
		check := gtk.NewCheckButton()
		check.AddCSSClass("cal-task-check")
		check.SetActive(r.Checked)
		check.SetSensitive(r.CanToggle)
		check.SetVAlign(gtk.AlignCenter)
		if r.CanToggle {
			t := r.Task
			check.ConnectToggled(func() { w.toggleTaskOf(t) })
		} else if r.ToggleNote != "" {
			check.SetTooltipText(r.ToggleNote)
		}
		box.Append(check)
	}

	inner := gtk.NewBox(gtk.OrientationHorizontal, 4)
	title := gtk.NewLabel("")
	title.SetUseMarkup(false)
	title.SetText(c.Text)
	title.SetEllipsize(pango.EllipsizeEnd)
	title.SetWidthChars(1)
	title.SetMaxWidthChars(1)
	title.SetHExpand(true)
	title.SetXAlign(0)
	if checked {
		title.AddCSSClass("tasks-title-done")
	}
	if r != nil && r.Overdue {
		title.AddCSSClass("tasks-overdue")
	}
	inner.Append(title)
	if c.More != "" {
		more := gtk.NewLabel("")
		more.SetUseMarkup(false)
		more.SetText(c.More)
		more.AddCSSClass("dim-label")
		more.AddCSSClass("cal-task-more")
		inner.Append(more)
	}

	btn := gtk.NewButton()
	btn.SetHasFrame(false)
	btn.AddCSSClass("cal-task-open")
	btn.SetHExpand(true)
	btn.SetChild(inner)
	tip := c.Text
	if r != nil {
		tip = r.Title
		if r.Due != "" {
			tip = calendar.Dot(tip, r.Due, tr)
		}
		if r.ListName != "" {
			tip = calendar.Dot(tip, r.ListName, tr)
		}
		id := r.ID
		btn.ConnectClicked(func() { w.openTaskDetailAt(id, btn) })
	} else {
		btn.ConnectClicked(w.showTasks)
	}
	btn.SetTooltipText(tip)
	weekAccessibleLabel(btn, tip)
	box.Append(btn)
	return box
}
