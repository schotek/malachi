// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"github.com/diamondburned/gotk4/pkg/gdk/v4"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"
	"github.com/diamondburned/gotk4/pkg/pango"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksctl"
)

// A task's detail (docs/plans/tasks.md W3; the Omarchy client's
// TaskDetail.qml): one Gtk.Popover for the window, parented to the Tasks
// view's content (the Calendar page's while the Tasks view has none) and
// pointing at the task's row, over a tasksctl.DetailController. The
// content is made from Go on every change: the check box and the title,
// the read-only note, the labelled rows (List with its colour, Due in red
// when overdue, Remind, Repeat, Importance), the subtasks, the notes as
// plain text and their links (each through "Open This Link?"), the
// message the task was made from with Show in Mail, the board case, and
// Edit Task, Delete Task. A question (Delete's) is asked with the popover
// down, as the event detail's.

// taskDetail is the window's detail popover and the controller it shows.
type taskDetail struct {
	w       *Window
	popover *gtk.Popover
	box     *gtk.Box
	id      api.TaskID
	ctl     *tasksctl.DetailController
	// questions counts the questions up (the popover is down meanwhile).
	questions int
	// edit is the footer's Edit Task (nil when not offered); keysWired:
	// the popover has its key controller.
	edit      *gtk.Button
	keysWired bool
}

// ensureTaskDetail builds the popover on its first show; nil while no
// page could hold it.
func (w *Window) ensureTaskDetail() *taskDetail {
	t := &w.cal.tasks
	if t.detail != nil {
		return t.detail
	}
	var parent gtk.Widgetter
	switch {
	case t.page != nil:
		parent = t.page.content
	case w.cal.page != nil:
		parent = w.cal.page.split.Content()
	default:
		return nil
	}
	d := &taskDetail{w: w}
	d.popover = gtk.NewPopover()
	d.popover.SetAutohide(true)
	d.popover.SetPosition(gtk.PosRight)
	d.box = gtk.NewBox(gtk.OrientationVertical, 8)
	d.box.SetMarginTop(10)
	d.box.SetMarginBottom(10)
	d.box.SetMarginStart(12)
	d.box.SetMarginEnd(12)
	d.box.SetSizeRequest(340, -1)
	d.popover.SetChild(d.box)
	d.popover.SetParent(parent)
	d.popover.ConnectClosed(func() {
		// A question's popdown keeps the controller.
		if d.questions > 0 || d.popover.IsVisible() {
			return
		}
		d.stop()
	})
	t.detail = d
	return d
}

// open shows id's detail pointing at anchor.
func (d *taskDetail) open(id api.TaskID, anchor gtk.Widgetter) {
	w := d.w
	if d.ctl != nil && d.id == id && d.popover.IsVisible() {
		return
	}
	d.stop()
	if d.popover.IsVisible() {
		d.popover.Popdown()
	}
	c := tasksctl.NewDetailController(w.tasksSource(), w.taskOptions(), id)
	d.id, d.ctl = id, c
	c.OnChange = func() {
		if d.ctl == c {
			d.update()
		}
	}
	c.OnClose = func() {
		if d.ctl == c {
			d.close()
		}
	}
	c.OnQuestion = func(q tasksctl.Question) {
		d.down()
		w.askEventQuestion(q.Question, func(a tasksctl.Answer) {
			if q.Answer != nil {
				q.Answer(a)
			}
			d.up()
		})
	}
	c.OnError = w.tasksMessage
	c.OnOpenEditor = func(r tasksctl.EditorRequest) {
		d.close()
		w.openTaskEditor(r)
	}
	c.OnShowMessage = func(acc api.AccountID, msg api.MessageID) {
		d.close()
		w.showTaskMessage(acc, msg)
	}
	c.Start()
	d.update()
	parent := d.popover.Parent()
	rect := detailPointing(anchor, parent, nil)
	d.popover.SetPointingTo(&rect)
	d.popover.Popup()
	d.focusFirst()
}

// focusFirst gives the keyboard to Edit Task when it is offered.
func (d *taskDetail) focusFirst() {
	if d.edit != nil {
		d.edit.GrabFocus()
	}
}

// down is a question asked: the popover goes down meanwhile.
func (d *taskDetail) down() {
	d.questions++
	if d.popover.IsVisible() {
		d.popover.Popdown()
	}
}

// up is a question answered: the popover comes back unless the answer
// closed it.
func (d *taskDetail) up() {
	if d.questions > 0 {
		d.questions--
	}
	if d.questions == 0 && d.ctl != nil && !d.popover.IsVisible() {
		d.popover.Popup()
	}
}

// close closes the popover and stops its controller.
func (d *taskDetail) close() {
	d.questions = 0
	d.stop()
	if d.popover.IsVisible() {
		d.popover.Popdown()
	}
}

// stop closes the controller shown, if any.
func (d *taskDetail) stop() {
	if d.ctl != nil {
		c := d.ctl
		d.ctl = nil
		c.Close()
	}
}

// update shows the controller's state.
func (d *taskDetail) update() {
	c := d.ctl
	if c == nil {
		return
	}
	tr := i18n.Tr
	hadEdit := d.edit != nil && d.edit.HasFocus()
	d.edit = nil
	for ch := d.box.FirstChild(); ch != nil; ch = d.box.FirstChild() {
		d.box.Remove(ch)
	}
	det, ok := c.Detail()
	if !ok {
		if f := c.Failed(); f != "" {
			d.box.Append(detailText(f, "error"))
		} else {
			s := gtk.NewSpinner()
			s.SetSpinning(true)
			d.box.Append(s)
		}
		return
	}

	head := gtk.NewBox(gtk.OrientationHorizontal, 8)
	check := gtk.NewCheckButton()
	check.SetActive(det.Checked)
	check.SetInconsistent(det.Cancelled)
	check.SetSensitive(det.CanToggle)
	check.SetVAlign(gtk.AlignStart)
	check.ConnectToggled(func() {
		if check.Active() != det.Checked {
			check.SetActive(det.Checked)
			c.Toggle()
		}
	})
	head.Append(check)
	title := detailText(det.Title, "tasks-detail-title")
	if det.Checked || det.Cancelled {
		title.AddCSSClass("tasks-title-done")
	}
	title.SetHExpand(true)
	head.Append(title)
	d.box.Append(head)
	if det.ReadOnly != "" {
		d.box.Append(detailText(det.ReadOnly, "dim-label"))
	}

	grid := gtk.NewGrid()
	grid.SetRowSpacing(4)
	grid.SetColumnSpacing(10)
	for i, r := range det.Rows {
		l := detailText(r.Label, "dim-label")
		l.SetXAlign(1)
		l.SetVAlign(gtk.AlignStart)
		grid.Attach(l, 0, i, 1, 1)
		line := gtk.NewBox(gtk.OrientationHorizontal, 6)
		if r.Color != "" {
			line.Append(taskDot(r.Color, 8))
		}
		v := detailText(r.Value, "")
		if r.Warn {
			v.AddCSSClass("tasks-detail-warn")
		}
		line.Append(v)
		grid.Attach(line, 1, i, 1, 1)
	}
	d.box.Append(grid)
	if det.Subtasks != "" {
		d.box.Append(detailText(det.Subtasks, "dim-label"))
	}
	if det.Notes != "" {
		d.box.Append(detailText(det.NotesLabel, "heading"))
		notes := detailText(det.Notes, "")
		notes.SetSelectable(true)
		d.box.Append(notes)
		for _, url := range det.Links {
			url := url
			b := gtk.NewButton()
			lb := gtk.NewLabel(url)
			lb.SetUseMarkup(false)
			lb.SetEllipsize(pango.EllipsizeMiddle)
			lb.SetXAlign(0)
			b.SetChild(lb)
			b.SetTooltipText(url)
			b.AddCSSClass("flat")
			b.AddCSSClass("event-editor-link")
			b.ConnectClicked(func() {
				d.close()
				d.w.openEventLink(url)
			})
			d.box.Append(b)
		}
	}
	if m := det.Message; m != nil {
		d.box.Append(detailText(m.Label, "heading"))
		if m.Subject != "" {
			d.box.Append(detailText(m.Subject, ""))
		}
		if m.Line != "" {
			d.box.Append(detailText(m.Line, "dim-label"))
		}
		if m.Note != "" {
			d.box.Append(detailText(m.Note, "dim-label"))
		}
	}
	if cs := det.Case; cs != nil {
		d.box.Append(detailText(cs.Label, "heading"))
		line := cs.State
		if cs.Subject != "" {
			line = calendar.Dot(cs.Subject, cs.State, tr)
			if cs.State == "" {
				line = cs.Subject
			}
		}
		if line != "" {
			d.box.Append(detailText(line, ""))
		}
	}

	foot := gtk.NewBox(gtk.OrientationHorizontal, 6)
	foot.SetMarginTop(6)
	if det.CanDelete {
		del := gtk.NewButtonWithLabel(tasks.KeyTitle(tasks.KeyDelete, tr))
		del.AddCSSClass("destructive-action")
		del.ConnectClicked(c.Delete)
		foot.Append(del)
	}
	spacer := gtk.NewBox(gtk.OrientationHorizontal, 0)
	spacer.SetHExpand(true)
	foot.Append(spacer)
	if det.CanShowInMail {
		show := gtk.NewButtonWithLabel(tasks.ShowInMail(tr))
		show.ConnectClicked(c.ShowInMail)
		foot.Append(show)
	}
	if det.CanEdit {
		edit := gtk.NewButtonWithLabel(tasks.EditTask(tr))
		edit.AddCSSClass("suggested-action")
		edit.ConnectClicked(c.Edit)
		foot.Append(edit)
		d.edit = edit
	}
	d.box.Append(foot)
	d.wireKeys()
	if hadEdit || d.popover.IsVisible() && d.w.Focus() == nil {
		d.focusFirst()
	}
}

// wireKeys gives the popover the view's keys on the task (Space, e, m,
// Delete) once; Escape is the popover's own.
func (d *taskDetail) wireKeys() {
	if d.keysWired {
		return
	}
	d.keysWired = true
	keys := gtk.NewEventControllerKey()
	keys.ConnectKeyPressed(func(val, _ uint, state gdk.ModifierType) bool {
		c := d.ctl
		if c == nil || focusTakesTyping(d.w.Focus()) {
			return false
		}
		press, ok := calendarPress(val, state)
		if !ok {
			return false
		}
		det, loaded := c.Detail()
		a, ok := tasks.KeyFor(press, tasks.KeyContext{InTasks: true, InCalendar: true, Selected: loaded}, i18n.Tr)
		if !ok {
			return false
		}
		switch {
		case a == tasks.KeyToggle && det.CanToggle:
			c.Toggle()
		case a == tasks.KeyEdit && det.CanEdit, a == tasks.KeyDue && det.CanEdit:
			c.Edit()
		case a == tasks.KeyShowInMail && det.CanShowInMail:
			c.ShowInMail()
		case a == tasks.KeyDelete && det.CanDelete:
			c.Delete()
		default:
			return false
		}
		return true
	})
	d.popover.AddController(keys)
}

// detailText is a label of the detail: plain text, wrapped, with class.
func detailText(text, class string) *gtk.Label {
	l := gtk.NewLabel(text)
	l.SetUseMarkup(false)
	l.SetXAlign(0)
	l.SetWrap(true)
	l.SetWrapMode(pango.WrapWordChar)
	l.SetMaxWidthChars(48)
	if class != "" {
		l.AddCSSClass(class)
	}
	return l
}
