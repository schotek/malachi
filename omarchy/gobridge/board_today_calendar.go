// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendardata"
)

// The Today page's "Today in Calendar" strip (board_today_calendar.go of
// the GTK client, macOS BoardTodayCalendarStrip.swift): under the
// greeting, today's occurrences of the window's calendar source in the
// agenda's order (calendar.TodayRows), each with its time range (or All
// Day), its calendar's colour and its title, then "took place" for one
// that is over, Respond for an unanswered invitation, or the place; "Open
// Calendar ›" opens the Calendar on today and a row on its event. Hidden
// while no account has the calendar capability (calendar.ShowsTodayStrip);
// without events today it says so (calendar.NothingToday).
//
// The source is the Calendar's (bridge.go Source: the archive holds both
// bridges, as the GTK window holds both pages), made when the Board shows
// first, as the GTK page attaches it when it is built; without a
// Calendar's bridge the board's samples read the calendar's samples. The
// strip looks at the clock every minute (a new day, "took place").

// todayCalendarTick is how often the strip looks at the clock.
const todayCalendarTick = 60 * time.Second

// BoardTodayCalendar is the strip: Shown, Heading (upper case, the GTK
// caption heading), Open ("Open Calendar ›"), Empty the line without
// events, Rows.
type BoardTodayCalendar struct {
	Shown   bool               `json:"shown"`
	Heading string             `json:"heading"`
	Open    string             `json:"open"`
	Empty   string             `json:"empty"`
	Rows    []BoardCalendarRow `json:"rows"`
}

// BoardCalendarRow is an occurrence of today: Key its occurrence key (the
// actions'), Time, Title, Color the calendar's ("" the accent),
// Unanswered an invitation not answered (a hollow dot); Trailing what
// follows the title ("took place" or the place, "" none), Respond the
// button's text for an unanswered invitation ("" none); TookPlace dims the
// row.
type BoardCalendarRow struct {
	Key        string `json:"key"`
	Time       string `json:"time"`
	Title      string `json:"title"`
	Color      string `json:"color"`
	Unanswered bool   `json:"unanswered"`
	TookPlace  bool   `json:"tookPlace"`
	Trailing   string `json:"trailing"`
	Respond    string `json:"respond"`
}

// todayStrip is what the strip follows and shows.
type todayStrip struct {
	source calendardata.DataSource
	// samples: the calendar's samples (Respond only says so).
	samples bool
	// shown: some account has the calendar; rows today's, of last.
	shown     bool
	rows      []calendar.TodayRow
	loadedDay time.Time
	loading   bool
	last      []api.Occurrence
	hasLast   bool
	ticking   bool
}

// calendarSource is the strip's source: the Calendar's, else the
// calendar's samples when the board shows its own; nil for neither.
func (b *BoardBridge) calendarSource() (calendardata.DataSource, bool) {
	if c := bridge; c != nil && !c.stopped {
		return c.Source(), c.samples
	}
	if b.samples {
		return calendardata.NewSampleSource(b.now(), b.loc, b.loop), true
	}
	return nil, false
}

// attachTodayCalendar follows the calendar's source from now on (once),
// with the clock's tick.
func (b *BoardBridge) attachTodayCalendar() {
	if b.today.source != nil {
		return
	}
	src, samples := b.calendarSource()
	if src == nil {
		return
	}
	b.today.source, b.today.samples = src, samples
	src.Observe(b.todaySourceChanged)
	b.todayTick()
	b.updateToday()
}

// todayTick looks at the clock every minute while the board runs.
func (b *BoardBridge) todayTick() {
	if b.today.ticking || b.stopped {
		return
	}
	b.today.ticking = true
	b.loop.After(todayCalendarTick, func() {
		b.today.ticking = false
		if b.stopped {
			return
		}
		if b.entered && !b.today.loadedDay.Equal(calendar.StartOfDay(b.now(), b.loc)) {
			b.today.loadedDay = time.Time{}
		}
		if b.entered {
			b.updateToday()
			b.changed()
		}
		b.todayTick()
	})
}

// todaySourceChanged: a new snapshot (accounts, visible calendars,
// invitations) or today's occurrences dropped load the rows again.
func (b *BoardBridge) todaySourceChanged(c calendardata.Change) {
	if b.stopped {
		return
	}
	switch c.Kind {
	case calendardata.ChangeSnapshot:
		b.today.loadedDay = time.Time{}
		b.updateToday()
		b.changed()
	case calendardata.ChangeOccurrences:
		day := calendar.StartOfDay(b.now(), b.loc)
		if c.Overlaps(day, calendar.AddDays(day, 1)) {
			b.today.loadedDay = time.Time{}
			b.updateToday()
			b.changed()
		}
	}
}

// updateToday shows or hides the strip, and loads today's occurrences
// when they are not loaded for today (todayCalendarStrip.update).
func (b *BoardBridge) updateToday() {
	t := &b.today
	if t.source == nil {
		return
	}
	t.shown = calendar.ShowsTodayStrip(t.source.Snapshot().Accounts)
	if !t.shown {
		return
	}
	now := b.now()
	day := calendar.StartOfDay(now, b.loc)
	r := calendardata.Range{From: day, To: calendar.AddDays(day, 1), Loc: b.loc}
	if hit, ok := t.source.CachedOccurrences(r); ok {
		t.loadedDay = day
		b.showToday(hit, true, now)
		return
	}
	if t.loadedDay.Equal(day) {
		b.showToday(nil, false, now)
		return
	}
	if t.loading {
		return
	}
	t.loading = true
	src := t.source
	src.Occurrences(r, func(o []api.Occurrence, err *api.Error) {
		if b.today.source != src {
			return
		}
		b.today.loading = false
		if err != nil || b.stopped {
			return
		}
		b.today.loadedDay = day
		b.showToday(o, true, b.now())
		b.changed()
	})
}

// showToday makes the rows of occurrences (fresh) or of the last ones.
func (b *BoardBridge) showToday(occurrences []api.Occurrence, fresh bool, now time.Time) {
	t := &b.today
	if fresh {
		t.last, t.hasLast = occurrences, true
	}
	if !t.hasLast {
		return
	}
	snap := t.source.Snapshot()
	visible := snap.VisibleCalendars()
	var kept []api.Occurrence
	for _, o := range t.last {
		if o.CalendarID == "" || visible[o.CalendarID] {
			kept = append(kept, o)
		}
	}
	env := calendar.Env{Tr: translator{b.host}, Format: b.host.Strftime, Loc: b.loc}
	t.rows = calendar.TodayRows(kept, now, env, snap.Preferences.ShowDeclined)
}

// todayCalendarOf is the strip as the state carries it.
func (b *BoardBridge) todayCalendarOf() BoardTodayCalendar {
	tr := b.tr()
	t := &b.today
	out := BoardTodayCalendar{Shown: t.source != nil && t.shown, Heading: strings.ToUpper(calendar.TodayHeading(tr)),
		Open: calendar.OpenCalendar(tr) + " ›", Empty: calendar.NothingToday(tr), Rows: []BoardCalendarRow{}}
	if !out.Shown {
		return out
	}
	colors := colorsOf(t.source.Snapshot().CalendarAccounts)
	for _, r := range t.rows {
		row := BoardCalendarRow{Key: calendar.OccurrenceKey(r.Occurrence), Time: r.Time, Title: r.Title,
			Unanswered: r.State == calendar.BlockUnanswered, TookPlace: r.TookPlace}
		if r.Occurrence.CalendarID != "" {
			row.Color = colors.of(r.Occurrence.CalendarID)
		}
		switch {
		case r.TookPlace:
			row.Trailing = calendar.TookPlace(tr)
		case r.Respond && r.Occurrence.Invitation != nil:
			row.Respond = calendar.Respond(tr)
		case r.Place != "":
			row.Trailing = r.Place
		}
		out.Rows = append(out.Rows, row)
	}
	return out
}

// todayRow is the row of key.
func (b *BoardBridge) todayRow(key string) (calendar.TodayRow, bool) {
	for _, r := range b.today.rows {
		if key != "" && calendar.OccurrenceKey(r.Occurrence) == key {
			return r, true
		}
	}
	return calendar.TodayRow{}, false
}

// openCalendar is "Open Calendar ›" (no key: today) and a row (its
// event, on today): the window turns to the Calendar.
func (b *BoardBridge) openCalendar(key string) bool {
	cal := bridge
	if cal == nil || cal.stopped {
		return false
	}
	if key == "" {
		cal.revealInCalendar("", "", nil)
		return true
	}
	r, ok := b.todayRow(key)
	if !ok {
		return false
	}
	now := b.now()
	cal.revealInCalendar(r.Occurrence.EventID, r.Occurrence.RecurrenceID, &now)
	return true
}

// respondToday is Respond of an unanswered invitation: its message shown
// in Mail, where its card answers it; the calendar's samples only say they
// are a preview.
func (b *BoardBridge) respondToday(key string) bool {
	r, ok := b.todayRow(key)
	if !ok || !r.Respond || r.Occurrence.Invitation == nil {
		return false
	}
	if b.today.samples {
		b.emit(eventBoardToast, textEvent{Text: calendar.PreviewOnly(b.tr())})
		return true
	}
	ref := *r.Occurrence.Invitation
	return b.showInMail(board.Detail{AccountID: ref.AccountID, LatestMessage: ref.MessageID})
}
