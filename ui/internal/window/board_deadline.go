// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"time"

	"github.com/diamondburned/gotk4/pkg/gio/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/tasks"
)

// A deadline the assistant found in a case, put into the calendar on the
// user's request (docs/plans/board-deadline-calendar.md; macOS
// BoardActions.addToCalendar): Add to Calendar… at the detail's deadline,
// on a deadline row of Today and in the case's context menu opens New
// Event filled by board.DeadlineEvent; once that window is saved the case
// links the event (board.linkEvent) and the deadline shows In Calendar
// with Show in Calendar. Nothing is created before Save.

// registerBoardDeadlineActions adds win.board-add-to-calendar and
// win.board-show-deadline-event, acting on the selected case.
func (w *Window) registerBoardDeadlineActions() {
	w.registerBoardTaskActions()
	w.addAction("board-add-to-calendar", true, func() {
		if p := w.boardPage; p != nil {
			if id := p.ctl.State().Selection; id != "" {
				p.addToCalendar(id)
			}
		}
	})
	w.addAction("board-show-deadline-event", true, func() {
		if p := w.boardPage; p != nil {
			if id := p.ctl.State().Selection; id != "" {
				p.showDeadlineEvent(id)
			}
		}
	})
}

// deadlineCase is case id as the source has it.
func (p *boardPage) deadlineCase(id board.CaseID) (board.Case, bool) {
	return p.ctl.Source().Snapshot().Case(id)
}

// canAddToCalendar: the case's deadline offers Add to Calendar… (one
// that counts, no event of it yet, not done).
func (p *boardPage) canAddToCalendar(id board.CaseID) bool {
	c, ok := p.deadlineCase(id)
	return ok && board.DeadlineOffered(c, p.ctl.Source().Snapshot().Annotated)
}

// deadlineEvent is the event made of case id's deadline, "" when none.
func (p *boardPage) deadlineEvent(id board.CaseID) api.EventID {
	c, ok := p.deadlineCase(id)
	if !ok {
		return ""
	}
	return board.DeadlineLinked(c, p.ctl.Source().Snapshot().Annotated)
}

// addToCalendar opens New Event filled from case id's deadline, in the
// first writable calendar of the case's account (else the window's own
// choice); once saved, the case links the event. The samples only say it
// is for later.
func (p *boardPage) addToCalendar(id board.CaseID) {
	if !p.canAddToCalendar(id) {
		return
	}
	if p.daemon == nil {
		p.w.Toast(board.Later(i18n.Tr))
		return
	}
	c, _ := p.deadlineCase(id)
	env := board.Env{Tr: i18n.Tr, Dates: boardEnv{}, Loc: time.Local}
	ev, ok := board.DeadlineEvent(c, p.ctl.Source().Snapshot().Annotated, env)
	if !ok {
		return
	}
	cal := board.DeadlineCalendar(p.w.calendarSource().Snapshot().WritableCalendars(), c.Account)
	ctl := p.ctl
	p.w.openProposedEventWith(ev, cal, func(e api.Event) {
		if e.EventID != "" {
			ctl.LinkEvent(id, e.EventID)
		}
	})
}

// showDeadlineEvent is Show in Calendar of the event made of case id's
// deadline, on the deadline's day.
func (p *boardPage) showDeadlineEvent(id board.CaseID) {
	event := p.deadlineEvent(id)
	if event == "" {
		return
	}
	var day time.Time
	if c, ok := p.deadlineCase(id); ok && c.Annotation != nil && c.Annotation.Due != nil {
		day = c.Annotation.Due.Local()
	}
	p.w.showInCalendar(event, "", day)
}

// deadlineDetailRow is the line after the detail's deadline: Add to
// Calendar… while it offers that, else In Calendar with Show in Calendar
// once its event exists; nil for neither.
func (p *boardPage) deadlineDetailRow(d board.Detail) *gtk.Box {
	id := d.ID
	switch {
	case d.DueEvent != "":
		row := gtk.NewBox(gtk.OrientationHorizontal, 6)
		icon := gtk.NewImageFromIconName("object-select-symbolic")
		icon.AddCSSClass("success")
		row.Append(icon)
		mark := gtk.NewLabel(board.InCalendar(i18n.Tr))
		mark.SetUseMarkup(false)
		mark.AddCSSClass("caption")
		mark.AddCSSClass("success")
		row.Append(mark)
		show := gtk.NewButtonWithLabel(calendar.ShowInCalendar(i18n.Tr))
		show.AddCSSClass("link")
		show.AddCSSClass("caption")
		show.ConnectClicked(func() { p.showDeadlineEvent(id) })
		row.Append(show)
		return row
	case d.DueOffered:
		row := gtk.NewBox(gtk.OrientationHorizontal, 0)
		add := gtk.NewButton()
		content := gtk.NewBox(gtk.OrientationHorizontal, 6)
		content.Append(gtk.NewImageFromIconName("x-office-calendar-symbolic"))
		label := gtk.NewLabel(board.AddToCalendar(i18n.Tr))
		label.SetUseMarkup(false)
		content.Append(label)
		add.SetChild(content)
		add.AddCSSClass("link")
		add.AddCSSClass("caption")
		add.ConnectClicked(func() { p.addToCalendar(id) })
		row.Append(add)
		return row
	}
	return nil
}

// dueRow is a deadline row of Today: btn (the deadline, a click selects
// the case) and beside it the calendar button: Add to Calendar… (shown
// while the pointer or the keyboard is on the row), or the event made of
// the deadline (always shown, Show in Calendar). Without either, btn
// alone. The calendar button is not inside btn: a button in a button
// takes no clicks of its own.
func (t *boardToday) dueRow(item board.DueItem, btn *gtk.Button) gtk.Widgetter {
	p := t.p
	id := item.CaseID
	var b *gtk.Button
	hidden := false
	switch {
	case item.Event != "":
		b = gtk.NewButtonFromIconName("object-select-symbolic")
		b.AddCSSClass("success")
		b.SetTooltipText(board.InCalendar(i18n.Tr) + " · " + calendar.ShowInCalendar(i18n.Tr))
		b.ConnectClicked(func() { p.showDeadlineEvent(id) })
	case item.Offered && p.canAddToCalendar(id):
		b = gtk.NewButtonFromIconName("x-office-calendar-symbolic")
		b.SetTooltipText(board.AddToCalendar(i18n.Tr))
		b.ConnectClicked(func() { p.addToCalendar(id) })
		hidden = true
	default:
		return btn
	}
	b.AddCSSClass("flat")
	b.AddCSSClass("circular")
	b.SetVAlign(gtk.AlignStart)
	b.SetFocusOnClick(false)
	btn.SetHExpand(true)
	row := gtk.NewBox(gtk.OrientationHorizontal, 4)
	row.Append(btn)
	row.Append(b)
	if hidden {
		b.SetOpacity(0)
		show := func(on bool) {
			if on {
				b.SetOpacity(1)
			} else {
				b.SetOpacity(0)
			}
		}
		motion := gtk.NewEventControllerMotion()
		motion.ConnectEnter(func(x, y float64) { show(true) })
		motion.ConnectLeave(func() { show(false) })
		row.AddController(motion)
		focus := gtk.NewEventControllerFocus()
		focus.ConnectEnter(func() { show(true) })
		focus.ConnectLeave(func() { show(false) })
		row.AddController(focus)
	}
	return row
}

// deadlineMenu is the deadline's section of the case's context menu: Add
// Deadline to Calendar… while it offers that, Show in Calendar once its
// event exists, then Add Deadline to Tasks… while offered; nil for none.
func (p *boardPage) deadlineMenu(d board.Detail) *gio.Menu {
	m := gio.NewMenu()
	switch {
	case d.DueOffered && p.canAddToCalendar(d.ID):
		m.Append(board.AddDeadlineToCalendar(i18n.Tr), "win.board-add-to-calendar")
	case d.DueEvent != "":
		m.Append(calendar.ShowInCalendar(i18n.Tr), "win.board-show-deadline-event")
	}
	// Add Deadline to Tasks… beside the calendar's (board_tasks.go).
	if p.canAddDueTask(d.ID) {
		m.Append(tasks.DeadlineToTasksMenu(i18n.Tr), "win."+boardAddDueTaskAction)
	}
	if m.NItems() == 0 {
		return nil
	}
	return m
}
