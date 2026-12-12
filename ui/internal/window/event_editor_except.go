// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"slices"

	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendarctl"
	"github.com/schotek/malachi/ui/internal/i18n"
)

// The New Event window of an event the assistant proposed (the panel
// card's Edit…; docs/plans/assistant-event-proposals.md N11; macOS
// EventEditorManager.openProposed and the row Except of
// EventEditorViewController): the form filled from the proposal and, for
// a series with left-out days, a row Except under Repeat with a button
// per day; clicking one puts the day back into the series.

// exceptRow is the grid row of Except: under Repeat (row 4 of
// event_editor.blp), inserted from here so the Blueprint stays as it is.
const exceptRow = 5

// editorExcept is the row Except.
type editorExcept struct {
	label *gtk.Label
	box   *adw.WrapBox
	shown []api.Date
}

// buildExcept inserts the row, hidden.
func (ed *eventEditor) buildExcept() {
	ed.grid.InsertRow(exceptRow)
	l := gtk.NewLabel(ed.ctl.ExcludedLabel())
	l.SetUseMarkup(false)
	l.SetXAlign(1)
	l.AddCSSClass("dim-label")
	box := adw.NewWrapBox()
	box.SetChildSpacing(6)
	box.SetLineSpacing(6)
	box.SetHAlign(gtk.AlignStart)
	ed.grid.Attach(l, 0, exceptRow, 1, 1)
	ed.grid.Attach(box, 1, exceptRow, 1, 1)
	ed.except = editorExcept{label: l, box: box}
	ed.renderExcept()
}

// renderExcept shows the left-out days, the row only when there are some.
func (ed *eventEditor) renderExcept() {
	x := &ed.except
	if x.box == nil {
		return
	}
	days := ed.ctl.ExcludedDates()
	x.label.SetVisible(len(days) > 0)
	x.box.SetVisible(len(days) > 0)
	if slices.Equal(days, x.shown) {
		return
	}
	x.shown = days
	for child := x.box.FirstChild(); child != nil; child = x.box.FirstChild() {
		x.box.Remove(child)
	}
	for _, d := range days {
		day := d
		content := gtk.NewBox(gtk.OrientationHorizontal, 4)
		t := gtk.NewLabel(ed.ctl.ExcludedTitle(day))
		t.SetUseMarkup(false)
		content.Append(t)
		content.Append(gtk.NewImageFromIconName("window-close-symbolic"))
		b := gtk.NewButton()
		b.SetChild(content)
		b.AddCSSClass("pill")
		b.AddCSSClass("small")
		b.SetTooltipText(i18n.T("Remove"))
		b.ConnectClicked(func() { ed.ctl.RemoveExcludedDate(day) })
		x.box.Append(b)
	}
}

// openProposedEvent is New Event filled with an event the assistant
// proposed, in calendarID; saved runs after the event was created (the
// card marks the item edited).
func (w *Window) openProposedEvent(ev api.EventInput, calendarID api.CalendarID, saved func()) {
	w.openProposedEventWith(ev, calendarID, func(api.Event) {
		if saved != nil {
			saved()
		}
	})
}

// openProposedEventWith is openProposedEvent whose saved hears the created
// event (the board's Add to Calendar… links it to its case).
func (w *Window) openProposedEventWith(ev api.EventInput, calendarID api.CalendarID, saved func(api.Event)) {
	ctl := calendarctl.NewEventEditorFrom(w.calendarSource(), w.calendarOptions(), ev, calendarID)
	ed := newEventEditor(w, ctl)
	close := ctl.OnSaved
	ctl.OnSaved = func(e api.Event) {
		if close != nil {
			close(e)
		}
		if saved != nil {
			saved(e)
		}
	}
	ed.present()
}
