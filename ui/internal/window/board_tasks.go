// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksctl"
)

// The Board's ways into the tasks (docs/plans/tasks.md U11, U16, W4; the
// Omarchy client's gobridge/board_tasks.go): beside each to-do the
// assistant noted on a case, Add to Tasks… until the user made a task of
// it, then In Tasks (or In Tasks, done), which shows the task; beside the
// deadline To Tasks… next to Add to Calendar…, the same in the case's menu
// (Add Deadline to Tasks…). Each opens New Task prefilled
// (tasks.FromCaseItem, tasks.FromCaseDue); the editor links the case
// (board.linkTask) after Save and the next board.get carries the mark.
// Done on the case and done on the task stay apart.
//
// The Today page's block of today's tasks (tasks.BlockOf,
// board_today_tasks.go) stands under the calendar's strip and looks like
// it: a row for every open task that is overdue or due today, the overdue
// first, "+N" past tasks.BlockShown; a row opens the Tasks view's Today
// group with its task selected, the heading's button the group.

// boardAddDueTaskAction is Add Deadline to Tasks… of the case's menu, on
// the selected case.
const boardAddDueTaskAction = "board-add-due-task"

// registerBoardTaskActions adds win.board-add-due-task.
func (w *Window) registerBoardTaskActions() {
	w.addAction(boardAddDueTaskAction, true, func() {
		if p := w.boardPage; p != nil {
			if id := p.ctl.State().Selection; id != "" {
				p.addTaskFromDue(id)
			}
		}
	})
}

// annotated says whether the assistant's notes count (board.get's).
func (p *boardPage) annotated() bool { return p.ctl.Source().Snapshot().Annotated }

// tasksOffered: a new task of the Board can be saved and linked. The
// board's samples link only into the sample tasks.
func (p *boardPage) tasksOffered() bool {
	return p.daemon != nil || tasksSamples || calendarSamples || p.w.client == nil
}

// caseDueMark is the mark of case id's deadline.
func (p *boardPage) caseDueMark(id board.CaseID) tasks.CaseMark {
	c, ok := p.deadlineCase(id)
	if !ok {
		return tasks.CaseMark{}
	}
	return tasks.CaseDueMark(c, p.annotated())
}

// canAddDueTask: the deadline offers To Tasks….
func (p *boardPage) canAddDueTask(id board.CaseID) bool {
	return p.caseDueMark(id).Offered
}

// addTaskFromDue is To Tasks… of case id's deadline.
func (p *boardPage) addTaskFromDue(id board.CaseID) {
	if !p.canAddDueTask(id) {
		return
	}
	if !p.tasksOffered() {
		p.w.Toast(board.Later(i18n.Tr))
		return
	}
	w := p.w
	env := w.calendarEnv()
	w.withTaskLists(func(lists []api.TaskList) {
		c, ok := p.deadlineCase(id)
		if !ok {
			return
		}
		if f, ok := tasks.FromCaseDue(c, p.annotated(), lists, env); ok {
			w.openTaskEditor(tasksctl.EditorRequest{Form: f})
		}
	})
}

// addTaskFromItem is Add to Tasks… of case id's to-do item (an index into
// its annotation's Tasks).
func (p *boardPage) addTaskFromItem(id board.CaseID, item int) {
	c, ok := p.deadlineCase(id)
	if !ok || !tasks.CaseItemMark(c, p.annotated(), item).Offered {
		return
	}
	if !p.tasksOffered() {
		p.w.Toast(board.Later(i18n.Tr))
		return
	}
	w := p.w
	w.withTaskLists(func(lists []api.TaskList) {
		c, ok := p.deadlineCase(id)
		if !ok {
			return
		}
		if f, ok := tasks.FromCaseItem(c, p.annotated(), item, lists); ok {
			w.openTaskEditor(tasksctl.EditorRequest{Form: f})
		}
	})
}

// caseTaskMarks are the marks of d's to-dos as the detail lists them
// (board.TaskItems maps them to the annotation's items; -1 none).
func (p *boardPage) caseTaskMarks(d board.Detail) (items []int, marks []tasks.CaseMark) {
	c, ok := p.deadlineCase(d.ID)
	var idx []int
	if ok {
		idx = board.TaskItems(c, p.annotated())
	}
	for i := range d.Tasks {
		if i < len(idx) {
			items = append(items, idx[i])
			marks = append(marks, tasks.CaseItemMark(c, p.annotated(), idx[i]))
		} else {
			items = append(items, -1)
			marks = append(marks, tasks.CaseMark{})
		}
	}
	return items, marks
}

// taskMarkWidget is a to-do's or the deadline's tasks control: Add to
// Tasks… (label) while offered, the mark of the task made of it (a click
// shows it), nil for neither.
func (p *boardPage) taskMarkWidget(m tasks.CaseMark, label string, add func()) gtk.Widgetter {
	switch {
	case m.Task != "":
		b := gtk.NewButton()
		l := gtk.NewLabel("✓ " + tasks.MarkText(m, i18n.Tr))
		l.SetUseMarkup(false)
		b.SetChild(l)
		b.AddCSSClass("link")
		b.AddCSSClass("caption")
		b.AddCSSClass("success")
		b.SetVAlign(gtk.AlignStart)
		b.SetTooltipText(tasks.ViewTitle(i18n.Tr))
		b.ConnectClicked(func() { p.w.revealCaseTask(m) })
		return b
	case m.Offered:
		b := gtk.NewButton()
		content := gtk.NewBox(gtk.OrientationHorizontal, 6)
		content.Append(gtk.NewImageFromIconName("checkbox-checked-symbolic"))
		l := gtk.NewLabel(label)
		l.SetUseMarkup(false)
		content.Append(l)
		b.SetChild(content)
		b.AddCSSClass("link")
		b.AddCSSClass("caption")
		b.SetVAlign(gtk.AlignStart)
		b.ConnectClicked(add)
		return b
	}
	return nil
}

// dueActionsRow is the line after the detail's deadline: the calendar's
// (deadlineDetailRow) and To Tasks… or its mark beside it; nil for none.
func (p *boardPage) dueActionsRow(d board.Detail) gtk.Widgetter {
	cal := p.deadlineDetailRow(d)
	id := d.ID
	tw := p.taskMarkWidget(p.caseDueMark(id), tasks.DeadlineToTasks(i18n.Tr), func() { p.addTaskFromDue(id) })
	switch {
	case tw == nil && cal == nil:
		return nil
	case tw == nil:
		return cal
	}
	row := gtk.NewBox(gtk.OrientationHorizontal, 12)
	if cal != nil {
		row.Append(cal)
	}
	row.Append(tw)
	return row
}

// todoRow is a to-do of the assistant's summary (label) with Add to
// Tasks… or the mark of its task after it.
func (p *boardPage) todoRow(d board.Detail, label *gtk.Label, item int, m tasks.CaseMark) gtk.Widgetter {
	id := d.ID
	tw := p.taskMarkWidget(m, tasks.AddToTasks(i18n.Tr), func() { p.addTaskFromItem(id, item) })
	if tw == nil {
		return label
	}
	label.SetHExpand(true)
	row := gtk.NewBox(gtk.OrientationHorizontal, 8)
	row.Append(label)
	row.Append(tw)
	return row
}
