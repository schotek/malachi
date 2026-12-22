// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"strings"
	"time"

	"github.com/diamondburned/gotk4/pkg/glib/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"
	"github.com/diamondburned/gotk4/pkg/pango"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// The Board → Today block of today's tasks (tasks.BlockOf; the Omarchy
// client's BoardPage.qml boardTodayTasks): under the calendar's strip and
// framed like it, a row per open task that is overdue or due today, the
// overdue first, at most tasks.BlockShown, then "+N" in the heading row.
// A row shows the list's colour dot, the title, the list's pill and the
// due text (in the error colour when overdue); activated, it opens the
// Tasks view's Today group with the task selected. The heading's button
// opens the group. Every text is server data or a plain string of
// ui/internal/tasks, shown without markup.

// todayTasksTick is how often the block looks at the clock (a new day).
const todayTasksTick = 60 * time.Second

// todayTasksBlock is the Today page's block of today's tasks.
type todayTasksBlock struct {
	w       *Window
	source  tasksdata.DataSource
	root    *gtk.Box
	heading *gtk.Label
	more    *gtk.Label
	open    *gtk.Button
	list    *gtk.ListBox
	loading bool
	block   tasks.Block
	shown   bool
}

// todayTaskQuery is task.list's Today group (overdue tasks included).
func todayTaskQuery() api.TaskListParams { return api.TaskListParams{Group: api.TaskGroupToday} }

// bindTodayTasks puts the block after after in main and follows the
// window's tasks source.
func (p *boardPage) bindTodayTasks(main *gtk.Box, after gtk.Widgetter) *todayTasksBlock {
	if p.w == nil || main == nil {
		return nil
	}
	t := newTodayTasksBlock(p.w)
	main.InsertChildAfter(t.root, after)
	t.attach(p.w.tasksSource())
	return t
}

// newTodayTasksBlock builds the block, hidden and without a source.
func newTodayTasksBlock(w *Window) *todayTasksBlock {
	t := &todayTasksBlock{w: w}
	t.root = gtk.NewBox(gtk.OrientationVertical, 4)
	t.root.AddCSSClass("board-today-card")
	t.root.SetVisible(false)

	head := gtk.NewBox(gtk.OrientationHorizontal, 8)
	t.heading = gtk.NewLabel("")
	t.heading.SetUseMarkup(false)
	t.heading.SetXAlign(0)
	t.heading.SetHExpand(true)
	t.heading.SetEllipsize(pango.EllipsizeEnd)
	t.heading.AddCSSClass("caption-heading")
	t.heading.AddCSSClass("dim-label")
	head.Append(t.heading)
	t.more = gtk.NewLabel("")
	t.more.SetUseMarkup(false)
	t.more.AddCSSClass("caption")
	t.more.AddCSSClass("dim-label")
	t.more.SetVisible(false)
	head.Append(t.more)
	t.open = gtk.NewButton()
	content := gtk.NewBox(gtk.OrientationHorizontal, 6)
	content.Append(gtk.NewImageFromIconName("checkbox-checked-symbolic"))
	l := gtk.NewLabel(tasks.ViewTitle(i18n.Tr) + " ›")
	l.SetUseMarkup(false)
	content.Append(l)
	t.open.SetChild(content)
	t.open.AddCSSClass("flat")
	t.open.AddCSSClass("caption")
	t.open.SetVAlign(gtk.AlignCenter)
	t.open.ConnectClicked(func() { t.w.revealTasks(tasks.GroupScope(api.TaskGroupToday), "") })
	head.Append(t.open)
	t.root.Append(head)

	t.list = gtk.NewListBox()
	t.list.SetSelectionMode(gtk.SelectionNone)
	t.list.AddCSSClass("boxed-list-separate")
	t.list.ConnectRowActivated(func(row *gtk.ListBoxRow) {
		i := row.Index()
		if i < 0 || i >= len(t.block.Rows) {
			return
		}
		t.w.revealTasks(tasks.GroupScope(api.TaskGroupToday), t.block.Rows[i].ID)
	})
	t.root.Append(t.list)
	return t
}

// attach follows source from now on (once), with the clock's tick.
func (t *todayTasksBlock) attach(source tasksdata.DataSource) {
	if t.source != nil || source == nil {
		return
	}
	t.source = source
	source.Observe(func(c tasksdata.Change) {
		switch c.Kind {
		case tasksdata.ChangeSnapshot, tasksdata.ChangeTasks, tasksdata.ChangeTask:
			t.update()
		}
	})
	glib.TimeoutAdd(uint(todayTasksTick/time.Millisecond), func() bool {
		t.update()
		return true
	})
	t.update()
}

// update makes the block from the cached Today group, asking for it when
// it is not cached.
func (t *todayTasksBlock) update() {
	q := todayTaskQuery()
	if hit, ok := t.source.CachedTasks(q); ok {
		t.show(hit)
		return
	}
	if t.loading {
		return
	}
	t.loading = true
	t.source.Tasks(q, func(ts []api.Task, err *api.Error) {
		t.loading = false
		if err != nil {
			return
		}
		t.show(ts)
	})
}

// show renders the block of ts (the Today group's tasks).
func (t *todayTasksBlock) show(ts []api.Task) {
	t.block, t.shown = tasks.BlockOf(ts, t.source.Snapshot().Lists, time.Now(), t.w.calendarEnv())
	t.root.SetVisible(t.shown)
	t.list.RemoveAll()
	if !t.shown {
		return
	}
	t.heading.SetText(strings.ToUpper(t.block.Title))
	t.more.SetText(t.block.More)
	t.more.SetVisible(t.block.More != "")
	for _, r := range t.block.Rows {
		t.list.Append(todayTaskRow(r))
	}
}

// todayTaskRow is one row: the list's dot, the title, the list's pill and
// the due text.
func todayTaskRow(r tasks.Row) *gtk.ListBoxRow {
	box := gtk.NewBox(gtk.OrientationHorizontal, 8)
	box.SetMarginTop(4)
	box.SetMarginBottom(4)
	box.SetMarginStart(10)
	box.SetMarginEnd(10)

	if r.Color != "" {
		box.Append(taskDot(r.Color, 8))
	} else {
		dot := gtk.NewBox(gtk.OrientationHorizontal, 0)
		dot.SetVAlign(gtk.AlignCenter)
		dot.AddCSSClass("cal-dot")
		dot.AddCSSClass("cal-dot-accent")
		dot.AddCSSClass("cal-swatch")
		box.Append(dot)
	}

	title := gtk.NewLabel(r.Title)
	title.SetUseMarkup(false)
	title.SetXAlign(0)
	title.SetHExpand(true)
	title.SetEllipsize(pango.EllipsizeEnd)
	box.Append(title)

	if l := taskListBadge(r.ListName); l != nil {
		box.Append(l)
	}
	if r.Due != "" {
		due := gtk.NewLabel(r.Due)
		due.SetUseMarkup(false)
		due.AddCSSClass("caption")
		due.AddCSSClass("tasks-due")
		if r.Overdue {
			due.AddCSSClass("tasks-overdue")
		} else {
			due.AddCSSClass("dim-label")
		}
		box.Append(due)
	}
	row := gtk.NewListBoxRow()
	row.SetName(string(r.ID))
	row.SetChild(box)
	row.SetActivatable(true)
	return row
}
