// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"strings"
	"time"
	"unicode/utf16"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendarctl"
	"github.com/schotek/malachi/ui/internal/crm"
	"github.com/schotek/malachi/ui/internal/jira"
	"github.com/schotek/malachi/ui/internal/signin"
)

// The event detail popover (ui/internal/window/calendar_detail.go) without
// its widgets: one calendarctl.EventDetailController at a time, made when
// the calendar controller opens an occurrence (OnOpenDetail) and kept
// until the window closes it, Escape or leaving the Calendar closes it, or
// its controller is done (removed, Edit, a hand-off). Its state is the
// event "detailState" (DetailState); its buttons are the actions below.
// Delete on the selection without the popover runs the same remove flow
// on a controller of its own (removeCalendarOccurrence).

// DetailState is the detail popover (eventDetail.update). Open false: no
// detail (nothing else is set).
type DetailState struct {
	Open bool `json:"open"`
	// Key is the occurrence's key (what it points at), EventID its event.
	Key     string `json:"key"`
	EventID string `json:"eventId"`
	// Loaded: the event arrived (the rows below the time are set);
	// Loading: the spinner (not loaded yet, event.get on its way).
	Loaded  bool `json:"loaded"`
	Loading bool `json:"loading"`
	// Busy: a write is on its way (the buttons wait); Asking: a question
	// of the detail's is up (the popover is down meanwhile).
	Busy   bool   `json:"busy"`
	Asking bool   `json:"asking"`
	Error  string `json:"error"`

	// The header: the calendar's colour ("" no swatch), "Work · Calendar",
	// the account's kind capsule ("" none).
	Color        string `json:"color"`
	CalendarLine string `json:"calendarLine"`
	Badge        string `json:"badge"`
	Title        string `json:"title"`
	// Time and Time2 are the time row's lines (Time2 "" for one line).
	Time       string `json:"time"`
	Time2      string `json:"time2"`
	Recurrence string `json:"recurrence"`
	Location   string `json:"location"`
	// VideoCall is the call's link ("" no row), VideoHost its host.
	VideoCall string `json:"videoCall"`
	VideoHost string `json:"videoHost"`

	// The people: the line, the rows shown, Show All ("" none), the
	// user's answer ("You: …" with its choices) when CanRespond.
	PeopleLine    string           `json:"peopleLine"`
	Attendees     []DetailAttendee `json:"attendees"`
	ShowAll       string           `json:"showAll"`
	CanRespond    bool             `json:"canRespond"`
	MyResponse    string           `json:"myResponse"`
	ResponseTitle string           `json:"responseTitle"`
	Responses     []DetailResponse `json:"responses"`

	Alerts string `json:"alerts"`
	// Notes is plain text; Links the places of the daemon's links in it.
	Notes string     `json:"notes"`
	Links []NoteLink `json:"links"`

	ShowInvitation bool `json:"showInvitation"`
	CanEdit        bool `json:"canEdit"`
	CanRemove      bool `json:"canRemove"`
	// CanAsk: Ask about This Event is offered, while the Assistant's
	// panel exists (calendar_detail.go fillAssistant).
	CanAsk bool `json:"canAsk"`

	Texts DetailTexts `json:"texts"`
}

// DetailAttendee is a row of the attendee list.
type DetailAttendee struct {
	// Name is what the row shows (the address without a name), Address
	// its tooltip.
	Name    string `json:"name"`
	Address string `json:"address"`
	// Response is "accepted", "tentative", "declined", "delegated",
	// "needsAction" …; ResponseText its label (the icon's tooltip).
	Response     string `json:"response"`
	ResponseText string `json:"responseText"`
	Organizer    bool   `json:"organizer"`
	Optional     bool   `json:"optional"`
	Me           bool   `json:"me"`
	// Extra is "organiser", "optional" or both, dim after the name.
	Extra string `json:"extra"`
}

// DetailResponse is a choice of the "You: …" menu.
type DetailResponse struct {
	Response string `json:"response"`
	Title    string `json:"title"`
}

// NoteLink is a link's place in the notes, in UTF-16 units (a QML
// string's indices), end exclusive.
type NoteLink struct {
	Start int    `json:"start"`
	End   int    `json:"end"`
	URL   string `json:"url"`
}

// DetailTexts are the popover's fixed texts.
type DetailTexts struct {
	Edit                string `json:"edit"`
	Remove              string `json:"remove"`
	JoinVideoCall       string `json:"joinVideoCall"`
	ShowInvitation      string `json:"showInvitation"`
	FindAnotherTime     string `json:"findAnotherTime"`
	AskAboutEvent       string `json:"askAboutEvent"`
	DeclineWithoutReply string `json:"declineWithoutReply"`
}

// detailSession is the detail open.
type detailSession struct {
	ctl *calendarctl.EventDetailController
	key string
	// findingTime: Edit was Find Another Time; asking: questions up.
	findingTime bool
	asking      int
}

// openDetail opens the detail of o (showEventDetail); the one open
// closes. An occurrence with no event (an invitation not in a calendar)
// has none.
func (b *Bridge) openDetail(o api.Occurrence) {
	ctl := calendarctl.NewEventDetailFor(b.Source(), b.options(), o, b.confirmDelete)
	if ctl == nil {
		return
	}
	b.closeDetail()
	s := &detailSession{ctl: ctl, key: calendar.OccurrenceKey(o)}
	b.detail = s
	b.wireDetail(s)
	ctl.Start()
	b.detailChanged()
}

// closeDetail closes the detail open, if any, and withdraws its
// questions.
func (b *Bridge) closeDetail() {
	s := b.detail
	if s == nil {
		return
	}
	b.detail = nil
	s.ctl.OnChange = nil
	s.ctl.Stop()
	b.withdraw(ownerDetail)
	b.detailChanged()
}

// wireDetail connects the controller's continuations (eventDetail.wire).
func (b *Bridge) wireDetail(s *detailSession) {
	c := s.ctl
	mine := func() bool { return b.detail == s }
	c.OnChange = func() {
		if mine() {
			b.detailChanged()
		}
	}
	c.OnQuestion = func(q calendar.Question, answer func(calendarctl.Answer)) {
		s.asking++
		b.detailChanged()
		b.eventQuestion(ownerDetail, q, func(a calendarctl.Answer) {
			s.asking = max(0, s.asking-1)
			answer(a)
			b.detailChanged()
		})
	}
	c.OnScope = func(q calendar.ScopeQuestion, answer func(*api.EditScope)) {
		s.asking++
		b.detailChanged()
		b.scopeQuestion(ownerDetail, q, func(scope *api.EditScope) {
			s.asking = max(0, s.asking-1)
			answer(scope)
			b.detailChanged()
		})
	}
	c.OnClose = func() {
		if mine() {
			b.closeDetail()
		}
	}
	c.OnEdit = func(e api.Event, scope api.EditScope) {
		find := s.findingTime
		if mine() {
			b.closeDetail()
		}
		b.editEvent(e, scope, find)
	}
	c.OnShowInvitation = func(m api.MessageRef) {
		if mine() {
			b.closeDetail()
		}
		b.showInvitation(m)
	}
	c.OnOpenLink = func(url string) {
		if mine() {
			b.closeDetail()
		}
		b.emit(eventOpenLink, linkEvent{URL: url})
	}
	// ✦ Ask about This Event: the Assistant's panel in the Calendar with
	// the question in its field (calendar_assistant.go askAboutEvent).
	c.OnAsk = func(e api.Event) {
		if mine() {
			b.closeDetail()
		}
		if a := assistantBridge; a != nil {
			a.askAboutEvent(e)
		}
	}
}

// showInvitation is Show Invitation in Mail (showInvitationInMail): the
// samples' ids are invented, so they only say they are a preview.
func (b *Bridge) showInvitation(m api.MessageRef) {
	if b.samples {
		b.emit(eventToast, textEvent{Text: calendar.PreviewOnly(translator{b.host})})
		return
	}
	b.emit(eventShowInvitation, invitationEvent{Account: string(m.AccountID), Message: string(m.MessageID)})
}

// remove is Delete on the selection (removeCalendarOccurrence): the open
// detail of o runs its remove flow itself; otherwise a controller without
// a popover loads the event and runs it, its failure a toast.
func (b *Bridge) remove(o api.Occurrence) {
	if d := b.detail; d != nil && d.ctl.EventID() == o.EventID &&
		(o.RecurrenceID == "" || d.ctl.RecurrenceID() == o.RecurrenceID) {
		d.ctl.Remove()
		return
	}
	c := calendarctl.NewEventDetailFor(b.Source(), b.options(), o, b.confirmDelete)
	if c == nil {
		return
	}
	asked, pending, done := false, 0, false
	finish := func() {
		if done {
			return
		}
		done = true
		if e := c.Error(); e != "" {
			b.emit(eventToast, textEvent{Text: e})
		}
		c.Stop()
	}
	settle := func() {
		if asked && pending == 0 && !c.Busy() {
			finish()
		}
	}
	c.OnQuestion = func(q calendar.Question, answer func(calendarctl.Answer)) {
		pending++
		b.eventQuestion(ownerRemove, q, func(a calendarctl.Answer) {
			answer(a)
			pending--
			settle()
		})
	}
	c.OnScope = func(q calendar.ScopeQuestion, answer func(*api.EditScope)) {
		pending++
		b.scopeQuestion(ownerRemove, q, func(s *api.EditScope) {
			answer(s)
			pending--
			settle()
		})
	}
	c.OnClose = finish
	c.OnChange = func() {
		if done || c.Loading() {
			return
		}
		if !asked {
			e := c.Event()
			if e == nil || !e.CanDelete {
				finish()
				return
			}
			asked = true
			c.Remove()
		}
		settle()
	}
	c.Start()
}

// detailChanged publishes the detail's state in the next drain.
func (b *Bridge) detailChanged() {
	b.schedule(&b.detailOut, eventDetailState, func() any { return b.DetailState() })
}

// detailAction runs a detail action; ok false when name is none.
func (b *Bridge) detailAction(name string, a Args) (taken, ok bool) {
	switch name {
	case "closeDetail", "detailEdit", "detailFindAnotherTime", "detailRemove", "detailRespond",
		"detailJoinVideoCall", "detailOpenLink", "detailShowAllAttendees", "detailShowInvitation", "detailAsk":
	default:
		return false, false
	}
	s := b.detail
	if s == nil {
		return false, true
	}
	c := s.ctl
	switch name {
	case "closeDetail":
		b.closeDetail()
	case "detailEdit":
		s.findingTime = false
		c.Edit()
	case "detailFindAnotherTime":
		// The editor's Next Free Slot: Edit, the series question first.
		s.findingTime = true
		c.Edit()
	case "detailRemove":
		c.Remove()
	case "detailRespond":
		r := api.EventResponse(a.Response)
		if !a.WithoutReply && !validResponse(r) {
			return false, true
		}
		if a.WithoutReply {
			r = api.ResponseDeclined
		}
		c.Respond(r, a.WithoutReply)
	case "detailJoinVideoCall":
		c.JoinVideoCall()
	case "detailOpenLink":
		c.OpenLink(a.URL)
	case "detailShowAllAttendees":
		c.ExpandAttendees()
	case "detailShowInvitation":
		c.ShowInvitation()
	case "detailAsk":
		if !canAskAboutEvents() || c.Event() == nil {
			return false, true
		}
		c.AskAssistant()
	}
	return true, true
}

func validResponse(r api.EventResponse) bool {
	for _, c := range calendar.ResponseChoices {
		if c == r {
			return true
		}
	}
	return false
}

// DetailState is the detail's state now (eventDetail.update).
func (b *Bridge) DetailState() DetailState {
	s := b.detail
	if s == nil || b.ctl == nil {
		return DetailState{Attendees: []DetailAttendee{}, Responses: []DetailResponse{}, Links: []NoteLink{}}
	}
	c := s.ctl
	env := b.env()
	tr := env.Tr
	snap := b.ctl.Snapshot()
	det, loaded := c.Detail()
	var o api.Occurrence
	if e := c.Event(); e != nil {
		o = e.Occurrence
	} else if p := c.Occurrence(); p != nil {
		o = *p
	}
	out := DetailState{Open: true, Key: s.key, EventID: string(c.EventID()), Loaded: loaded,
		Loading: !loaded && c.Loading(), Busy: c.Busy(), Asking: s.asking > 0, Error: c.Error(),
		Attendees: []DetailAttendee{}, Responses: []DetailResponse{}, Links: []NoteLink{},
		Texts: DetailTexts{Edit: calendar.Edit(tr), JoinVideoCall: calendar.JoinVideoCall(tr),
			ShowInvitation: calendar.ShowInvitation(tr), FindAnotherTime: calendar.FindAnotherTime(tr),
			AskAboutEvent: calendar.AskAboutEvent(tr), DeclineWithoutReply: calendar.DeclineWithoutReply(tr)},
		CanAsk: canAskAboutEvents()}
	if o.CalendarID != "" {
		out.Color = b.colors().of(o.CalendarID)
	}
	if a, ok := snap.Account(o.AccountID); ok {
		out.Badge = detailBadge(a)
	}
	if loaded {
		out.CalendarLine, out.Title = det.CalendarLine, det.Title
	} else if out.Title = board.CleanLine(o.Title, api.MaxEventTitleBytes); out.Title == "" {
		out.Title = calendar.Untitled(tr)
	}
	fallback := calendar.TimeLine(o, env)
	if loaded && det.TimeLine != "" {
		fallback = det.TimeLine
	}
	lines := detailTimeLines(o, fallback, env)
	out.Time, out.Time2 = lines[0], lines[1]
	if !loaded {
		return out
	}

	out.Recurrence, out.Location = det.Recurrence, det.Location
	out.VideoCall, out.VideoHost = det.VideoCall, det.VideoHost
	out.PeopleLine = det.PeopleLine
	for _, a := range c.ShownAttendees() {
		row := DetailAttendee{Name: a.Name, Address: a.Address, Response: string(a.Response),
			ResponseText: a.ResponseText, Organizer: a.Organizer, Optional: a.Optional, Me: a.Me}
		if row.Name == "" {
			row.Name = a.Address
		}
		var extra []string
		if a.Organizer {
			extra = append(extra, calendar.OrganizerLabel(tr))
		}
		if a.Optional {
			extra = append(extra, calendar.OptionalLabel(tr))
		}
		row.Extra = strings.Join(extra, ", ")
		out.Attendees = append(out.Attendees, row)
	}
	out.ShowAll = c.ShowAllAttendees()
	out.CanRespond = det.CanRespond
	out.MyResponse = string(det.MyResponse)
	out.ResponseTitle = calendar.MyResponseText(det.MyResponse, tr)
	for _, r := range c.ResponseChoices() {
		out.Responses = append(out.Responses, DetailResponse{Response: string(r), Title: calendar.ResponseAction(r, tr)})
	}
	if e := c.Event(); e != nil {
		out.Alerts = detailAlertLine(e.Alerts, e.AllDay, tr)
	}
	out.Notes = det.Notes
	out.Links = noteLinkRanges(det.Notes, det.Links)
	out.ShowInvitation = det.ShowInvitation
	out.CanEdit, out.CanRemove = det.CanEdit, det.CanRemove
	out.Texts.Remove = det.RemoveTitle
	return out
}

// detailBadge is the detail's kind capsule (calendarKindBadge): "CALDAV"
// for a CalDAV account, else the mail sidebar's (accountHeaderBadge).
// Protocol and brand names, never translated.
func detailBadge(a api.Account) string {
	switch {
	case a.Config.Kind == api.AccountCalDAV:
		return "CALDAV"
	case jira.IsJira(a.Config):
		return jira.KindBadge
	case a.Config.Protocol() == api.AccountEway:
		return crm.KindBadge
	}
	switch signin.Provider(a.Config) {
	case signin.ProviderGoogle:
		return "GOOGLE"
	case signin.ProviderMicrosoft365:
		return "M365"
	}
	return "IMAP"
}

// detailTimeLines are the time row's two lines: a timed event within one
// day as its date and "10:00–11:30 · 1 h 30 min", anything else as
// fallback alone (the second line "").
func detailTimeLines(o api.Occurrence, fallback string, env calendar.Env) [2]string {
	loc := env.Loc
	if loc == nil {
		loc = time.Local
	}
	s, e, ok := calendar.Span(o, loc)
	if o.AllDay || !ok || (!s.Equal(e) && !calendar.StartOfDay(s, loc).Equal(calendar.StartOfDay(e.Add(-time.Second), loc))) {
		return [2]string{fallback, ""}
	}
	tr := env.Tr
	return [2]string{calendar.LongDateText(s, env),
		calendar.Dot(calendar.TimeRangeText(s, e, env), calendar.DurationText(e.Sub(s), tr), tr)}
}

// detailAlertLine is the alerts' row: each alert's title (the editor's,
// calendar.AlertTitleFor) joined by " · "; "" without one.
func detailAlertLine(alerts []int, allDay bool, tr calendar.Translator) string {
	line := ""
	for _, m := range alerts {
		if m < 0 {
			continue
		}
		t := calendar.AlertTitleFor(m, allDay, tr)
		if line == "" {
			line = t
		} else {
			line = calendar.Dot(line, t, tr)
		}
	}
	return line
}

// noteLinkRanges are the places of each link in notes (every occurrence,
// longer links first where two overlap), in UTF-16 units.
func noteLinkRanges(notes string, links []string) []NoteLink {
	out := []NoteLink{}
	taken := func(s, e int) bool {
		for _, r := range out {
			if s < r.End && r.Start < e {
				return true
			}
		}
		return false
	}
	units := func(s string) int { return len(utf16.Encode([]rune(s))) }
	sorted := append([]string(nil), links...)
	for i := 1; i < len(sorted); i++ {
		for j := i; j > 0 && len(sorted[j]) > len(sorted[j-1]); j-- {
			sorted[j], sorted[j-1] = sorted[j-1], sorted[j]
		}
	}
	for _, l := range sorted {
		if l == "" {
			continue
		}
		for from := 0; from < len(notes); {
			i := strings.Index(notes[from:], l)
			if i < 0 {
				break
			}
			at := from + i
			s := units(notes[:at])
			e := s + units(l)
			if !taken(s, e) {
				out = append(out, NoteLink{Start: s, End: e, URL: l})
			}
			from = at + len(l)
		}
	}
	return out
}
