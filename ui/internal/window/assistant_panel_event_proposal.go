// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"reflect"
	"slices"
	"strings"

	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendardata"
	"github.com/schotek/malachi/ui/internal/i18n"
)

// The assistant panel's card of events the assistant proposed
// (ContentEventProposal; docs/plans/assistant-event-proposals.md §5;
// macOS AssistantEventProposalView): calendar.ProposalCardOf over the
// application's EventProposalStore, never the model's words. A calendar
// drop-down, each event with its lines and a disclosure of its dates,
// Edit… per event, Add and Dismiss; after the user acted, each event's
// line and Show in Calendar. Every label is plain text.

// proposalCalendar is a choice of the card's calendar drop-down.
type proposalCalendar struct {
	ID    api.CalendarID
	Title string
}

// proposalCalendars are the writable calendars of the window's calendar
// source, titled "Account · Calendar"; chosen is kept as a choice (by its
// id) when the source has not listed it (yet).
func proposalCalendars(s calendardata.Snapshot, chosen api.CalendarID, tr calendar.Translator) []proposalCalendar {
	var out []proposalCalendar
	for _, c := range s.WritableCalendars() {
		out = append(out, proposalCalendar{ID: c.ID,
			Title: calendar.Dot(s.AccountName(c.AccountID), board.CleanLine(c.Name, api.MaxEventLocationBytes), tr)})
	}
	if chosen != "" && !slices.ContainsFunc(out, func(c proposalCalendar) bool { return c.ID == chosen }) {
		out = append([]proposalCalendar{{ID: chosen, Title: string(chosen)}}, out...)
	}
	return out
}

// bindEventProposals: the event proposal cards follow the application's
// store, and the calendars of the window's source once a card asked for
// them. The main window lives as long as the application: no unbinding.
func (p *assistantPanel) bindEventProposals() {
	if p.w.assist == nil {
		return
	}
	p.w.assist.OnEventProposalChange(p.refreshRows)
}

// refreshRows redraws the cards that follow a store.
func (p *assistantPanel) refreshRows() {
	for _, r := range p.rows {
		if r.refresh != nil {
			r.refresh()
		}
	}
}

// proposalSource is the window's calendar source for the cards' calendar
// drop-down, observed the first time a card asks (the source starts then).
func (p *assistantPanel) proposalSource() calendardata.DataSource {
	src := p.w.calendarSource()
	if !p.proposalSourceObserved {
		p.proposalSourceObserved = true
		src.Observe(func(calendardata.Change) { p.refreshRows() })
	}
	return src
}

// eventProposalRow is the card of the proposal id.
func (p *assistantPanel) eventProposalRow(id string) *transcriptRow {
	env := p.w.calendarEnv()
	box := gtk.NewBox(gtk.OrientationVertical, 8)
	box.AddCSSClass("assistant-card")
	head := gtk.NewBox(gtk.OrientationHorizontal, 8)
	head.Append(gtk.NewImageFromIconName("x-office-calendar-symbolic"))
	title := transcriptLabel("caption", "dim-label")
	title.SetHExpand(true)
	head.Append(title)
	note := transcriptLabel("caption", "dim-label")
	calLabel := transcriptLabel("caption")
	calLabel.SetHExpand(false)
	calDrop := gtk.NewDropDown(nil, nil)
	calRow := gtk.NewBox(gtk.OrientationHorizontal, 6)
	calRow.Append(calLabel)
	calRow.Append(calDrop)
	items := gtk.NewBox(gtk.OrientationVertical, 10)
	status := transcriptLabel("caption", "dim-label")
	add := gtk.NewButtonWithLabel("")
	add.AddCSSClass("suggested-action")
	dismiss := gtk.NewButtonWithLabel("")
	show := gtk.NewButtonWithLabel("")
	spinner := gtk.NewSpinner()
	// A wrap box: Add, Dismiss and Show in Calendar do not fit a narrow
	// panel on one line.
	buttons := adw.NewWrapBox()
	buttons.SetChildSpacing(6)
	buttons.SetLineSpacing(6)
	buttons.SetHAlign(gtk.AlignStart)
	for _, b := range []*gtk.Button{add, dismiss, show} {
		b.AddCSSClass("chip-action")
	}
	buttons.Append(add)
	buttons.Append(dismiss)
	buttons.Append(spinner)
	buttons.Append(show)
	for _, w := range []gtk.Widgetter{head, note, calRow, items, status, buttons} {
		box.Append(w)
	}

	store := func() *assistantpanel.EventProposalStore { return p.w.assist.EventProposalStore() }
	var (
		calIDs   []api.CalendarID
		calKey   string
		syncing  bool
		shown    *calendar.ProposalCard
		unfolded = map[int]bool{}
		refresh  func()
	)
	calDrop.NotifyProperty("selected", func() {
		i := int(calDrop.Selected())
		if syncing || i < 0 || i >= len(calIDs) {
			return
		}
		if s := store(); s != nil {
			s.SetCalendar(id, calIDs[i])
		}
	})
	renderCalendars := func(s *assistantpanel.EventProposalStore, locked bool) {
		chosen := s.Calendar(id)
		cals := proposalCalendars(p.proposalSource().Snapshot(), chosen, i18n.Tr)
		titles := make([]string, len(cals))
		ids := make([]api.CalendarID, len(cals))
		for i, c := range cals {
			titles[i], ids[i] = c.Title, c.ID
		}
		syncing = true
		defer func() { syncing = false }()
		if key := strings.Join(titles, "\x00"); key != calKey || !slices.Equal(ids, calIDs) {
			calKey, calIDs = key, ids
			calDrop.SetModel(gtk.NewStringList(titles))
		}
		if i := slices.Index(calIDs, chosen); i >= 0 && int(calDrop.Selected()) != i {
			calDrop.SetSelected(uint(i))
		}
		calDrop.SetSensitive(!locked && len(calIDs) > 1)
		calRow.SetVisible(len(calIDs) > 0)
	}
	renderItems := func(c calendar.ProposalCard, q api.EventProposal) {
		for child := items.FirstChild(); child != nil; child = items.FirstChild() {
			items.Remove(child)
		}
		for _, v := range c.Items {
			items.Append(p.eventProposalItem(v, q, unfolded, func(index int) {
				unfolded[index] = !unfolded[index]
				shown = nil
				refresh()
			}, func(index int) {
				s := store()
				if s == nil || index >= len(q.Items) {
					return
				}
				p.w.openProposedEvent(q.Items[index].Event, s.Calendar(id), func() { s.Edited(id, index, nil) })
			}))
		}
	}
	refresh = func() {
		s := store()
		if s == nil {
			box.SetVisible(false)
			return
		}
		q, phase := s.Proposal(id)
		if phase != assistantpanel.ProposalReady {
			if phase == assistantpanel.ProposalMissing {
				title.SetText(calendar.ProposalExpired(i18n.Tr))
			} else {
				title.SetText(i18n.T("Loading…"))
			}
			for _, w := range []gtk.Widgetter{note, calRow, items, status, buttons} {
				gtk.BaseWidget(w).SetVisible(false)
			}
			return
		}
		c := calendar.ProposalCardOf(q, env)
		title.SetText(c.Title)
		note.SetText(c.Note)
		note.SetVisible(c.Note != "")
		calLabel.SetText(c.CalendarLabel)
		renderCalendars(s, !c.CanAdd)
		if shown == nil || !reflect.DeepEqual(*shown, c) {
			renderItems(c, q)
		}
		cc := c
		shown = &cc
		items.SetVisible(true)
		status.SetText(c.Status)
		status.SetVisible(c.Status != "")
		add.SetLabel(c.Add)
		add.SetVisible(c.CanAdd || c.Busy)
		add.SetSensitive(c.CanAdd)
		dismiss.SetLabel(c.Dismiss)
		dismiss.SetVisible(c.CanDismiss || c.Busy)
		dismiss.SetSensitive(c.CanDismiss)
		show.SetLabel(c.ShowInCalendar)
		show.SetVisible(c.ShowInCalendar != "" && !c.Busy)
		spinner.SetVisible(c.Busy)
		spinner.SetSpinning(c.Busy)
		buttons.SetVisible(add.Visible() || dismiss.Visible() || show.Visible() || c.Busy)
	}
	add.ConnectClicked(func() {
		if s := store(); s != nil {
			s.Add(id, nil, func(err error) {
				if err != nil {
					p.w.log.Info("event proposal: add", "err", err)
					box.ErrorBell()
				}
			})
		}
	})
	dismiss.ConnectClicked(func() {
		if s := store(); s != nil {
			s.Dismiss(id, nil)
		}
	})
	show.ConnectClicked(func() {
		s := store()
		if s == nil {
			return
		}
		q, _ := s.Proposal(id)
		for _, it := range q.Items {
			if it.State != api.ProposalItemCreated || it.EventID == "" {
				continue
			}
			ref := assistant.CalendarRef{EventID: it.EventID}
			if len(it.Occurrences) > 0 {
				ref.Start, ref.Date = it.Occurrences[0].Start, it.Occurrences[0].StartDate
			}
			p.w.openCalendarRef(ref)
			return
		}
	})
	refresh()
	return &transcriptRow{root: box, update: func(assistantpanel.Content) {}, refresh: refresh}
}

// eventProposalItem is one event of the card: its title with Edit…, the
// lines that are not empty, the dates' disclosure and its line after the
// user acted.
func (p *assistantPanel) eventProposalItem(v calendar.ProposalItemView, _ api.EventProposal, unfolded map[int]bool,
	toggle, edit func(int)) gtk.Widgetter {
	box := gtk.NewBox(gtk.OrientationVertical, 2)
	head := gtk.NewBox(gtk.OrientationHorizontal, 6)
	name := transcriptLabel("heading")
	name.SetText(v.Title)
	name.SetHExpand(true)
	head.Append(name)
	if v.CanEdit {
		e := gtk.NewButtonWithLabel(calendar.ProposalEdit(i18n.Tr))
		e.AddCSSClass("chip-action")
		e.SetVAlign(gtk.AlignStart)
		index := v.Index
		e.ConnectClicked(func() { edit(index) })
		head.Append(e)
	}
	box.Append(head)
	for _, line := range []string{v.When, v.Repeat, v.Except, v.Location, v.Alerts} {
		if line == "" {
			continue
		}
		l := transcriptLabel("caption")
		l.SetText(line)
		box.Append(l)
	}
	if v.Dates != "" {
		open := unfolded[v.Index]
		icon := "pan-end-symbolic"
		if open {
			icon = "pan-down-symbolic"
		}
		content := gtk.NewBox(gtk.OrientationHorizontal, 4)
		content.Append(gtk.NewImageFromIconName(icon))
		dl := gtk.NewLabel(v.Dates)
		dl.SetUseMarkup(false)
		content.Append(dl)
		t := gtk.NewButton()
		t.SetChild(content)
		t.AddCSSClass("flat")
		t.SetHAlign(gtk.AlignStart)
		index := v.Index
		t.ConnectClicked(func() { toggle(index) })
		box.Append(t)
		if open {
			list := v.DateList
			if v.More != "" {
				list = append(slices.Clone(list), v.More)
			}
			l := transcriptLabel("caption", "dim-label")
			l.SetText(strings.Join(list, "\n"))
			box.Append(l)
		}
	}
	if v.State != "" {
		l := transcriptLabel("caption")
		if v.Failed {
			l.AddCSSClass("error")
		} else {
			l.AddCSSClass("dim-label")
		}
		l.SetText(v.State)
		box.Append(l)
	}
	if v.Warning != "" {
		l := transcriptLabel("caption", "warning")
		l.SetText(v.Warning)
		box.Append(l)
	}
	return box
}
