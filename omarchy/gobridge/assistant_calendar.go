// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"
	"slices"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendardata"
)

// Part 4a of the Assistant: the panel's calendar parts, the GTK window's
// assistant_panel_event_proposal.go, assistant_event_proposals.go,
// calendar_assistant.go and calendar_assistant_move.go without their
// widgets. The card of events the assistant proposed is
// calendar.ProposalCardOf over the application's
// assistantpanel.EventProposalStore (the daemon's proposal, never the
// model's words); an answer's calendar card opens the Calendar on its
// event; the calendar's quick actions (assistant.PanelActionsWith) show
// while the Calendar's source is ready; the event detail's Ask about This
// Event puts assistant.AskAboutEventPrompt in the panel's field. The
// Calendar is the archive's other bridge (dispatch.go bridge), reached as
// the Board reaches it (board_reply.go addToCalendar).

// The panel's calendar events (assistantbridge.h lists them).
const (
	// eventAssistantPanelAsk: the panel in the Calendar with the text in
	// its field and the keyboard there (askAboutEvent).
	eventAssistantPanelAsk = "assistant.panelAsk"
	// eventAssistantCalendarFollow: the Calendar opens on an event of the
	// panel's (openCalendarRef); a panel open in Mail goes with it.
	eventAssistantCalendarFollow = "assistant.calendarFollow"
)

// panelCalendar is what the panel follows of the Calendar's bridge: the
// bridge whose source it observes, and the observer.
type panelCalendar struct {
	bridge *Bridge
	token  *board.ObserverToken
}

// PanelEventProposal is a card of events the assistant proposed
// (eventProposalRow's refresh): Phase "loading", "ready" or "missing"
// (Title says it is gone); Title, Note, CalendarLabel ("Calendar:") and
// the calendar chosen (Calendar, CalendarTitle) among Calendars, which the
// user may change while CalendarEnabled; Items the events; Add with
// ShowAdd and CanAdd, Dismiss likewise; Busy while events are added;
// Status the line once nothing is open; ShowInCalendar the button of a
// card with an added event ("" none); Edit each open event's Edit….
type PanelEventProposal struct {
	ID              string           `json:"id"`
	Phase           string           `json:"phase"`
	Title           string           `json:"title"`
	Note            string           `json:"note"`
	CalendarLabel   string           `json:"calendarLabel"`
	Calendar        string           `json:"calendar"`
	CalendarTitle   string           `json:"calendarTitle"`
	Calendars       []PanelCalendar  `json:"calendars"`
	CalendarEnabled bool             `json:"calendarEnabled"`
	Items           []PanelEventItem `json:"items"`
	Add             string           `json:"add"`
	ShowAdd         bool             `json:"showAdd"`
	CanAdd          bool             `json:"canAdd"`
	Dismiss         string           `json:"dismiss"`
	ShowDismiss     bool             `json:"showDismiss"`
	CanDismiss      bool             `json:"canDismiss"`
	Busy            bool             `json:"busy"`
	Status          string           `json:"status"`
	ShowInCalendar  string           `json:"showInCalendar"`
	Edit            string           `json:"edit"`
}

// PanelCalendar is a choice of the card's calendar: "Account · Calendar".
type PanelCalendar struct {
	ID    string `json:"id"`
	Title string `json:"title"`
}

// PanelEventItem is one event of a card (calendar.ProposalItemView): its
// lines ("" none), Dates the disclosure's title with DateList and More
// under it, State its line after the user acted (Failed: an error),
// Warning, CanEdit Edit….
type PanelEventItem struct {
	Index    int      `json:"index"`
	Title    string   `json:"title"`
	When     string   `json:"when"`
	Repeat   string   `json:"repeat"`
	Except   string   `json:"except"`
	Location string   `json:"location"`
	Alerts   string   `json:"alerts"`
	Dates    string   `json:"dates"`
	DateList []string `json:"dateList"`
	More     string   `json:"more"`
	State    string   `json:"state"`
	Failed   bool     `json:"failed"`
	Warning  string   `json:"warning"`
	CanEdit  bool     `json:"canEdit"`
}

// calendarBridge is the Calendar's bridge, nil without one (the tests of
// the Assistant alone) or once it stopped.
func calendarBridge() *Bridge {
	if b := bridge; b != nil && !b.stopped {
		return b
	}
	return nil
}

// calendarSource is the Calendar's source, followed from its first use
// (watchCalendarForAssistant: a new snapshot republishes the panel, for
// its quick actions and the cards' calendars); nil without a Calendar.
func (a *AssistantBridge) calendarSource() calendardata.DataSource {
	p := a.panel
	b := calendarBridge()
	if p == nil {
		return nil
	}
	if p.calendar.bridge != b {
		p.calendar.token.Cancel()
		p.calendar = panelCalendar{bridge: b}
		if b != nil {
			p.calendar.token = b.Source().Observe(func(c calendardata.Change) {
				if c.Kind == calendardata.ChangeSnapshot {
					a.panelChanged()
				}
			})
		}
	}
	if b == nil {
		return nil
	}
	return b.Source()
}

// stopCalendar stops following the Calendar.
func (p *assistantPanel) stopCalendar() {
	p.calendar.token.Cancel()
	p.calendar = panelCalendar{}
}

// calendarEnv is the Calendar's env (its zone and the host's strftime),
// the host's in the local zone without a Calendar.
func (a *AssistantBridge) calendarEnv() calendar.Env {
	if b := calendarBridge(); b != nil {
		return b.env()
	}
	return calendar.Env{Tr: translator{a.host}, Format: a.host.Strftime, Loc: namedLocal()}
}

// calendarActionsShown says whether the panel shows the calendar's quick
// actions (calendarActionsShown): the Calendar's source has loaded and
// some account has the calendar capability.
func (a *AssistantBridge) calendarActionsShown() bool {
	src := a.calendarSource()
	if src == nil {
		return false
	}
	s := src.Snapshot()
	return s.Phase == calendardata.PhaseReady && calendar.ShowsTodayStrip(s.Accounts)
}

// quickActionLabel is a quick action's button label (calendar_assistant_move.go).
func (a *AssistantBridge) quickActionLabel(act assistant.Action) string {
	if assistant.IsCalendarAction(act) {
		return assistant.CalendarLabel(a.tr(), act)
	}
	return assistant.Label(a.tr(), act)
}

// calendarChanged: the Calendar's bridge came or went (omcalInit,
// omcalStop); the panel follows the new one.
func (a *AssistantBridge) calendarChanged() {
	if a.panel != nil {
		a.panelChanged()
	}
}

// Notify takes the daemon's notifications that are the Assistant's:
// notify.eventProposalChanged reads the proposal again
// (Assistant.EventProposalChanged), notify.taskProposalChanged the task
// proposal (assistant_tasks.go).
func (a *AssistantBridge) Notify(method string, params json.RawMessage) {
	if a.stopped {
		return
	}
	if method == api.NotifyTaskProposalChanged {
		a.taskProposalChanged(params)
		return
	}
	if method != api.NotifyEventProposalChanged || a.panel == nil || a.panel.events == nil {
		return
	}
	var n api.EventProposalChangedNotification
	if json.Unmarshal(params, &n) != nil || n.ID == "" {
		return
	}
	a.panel.events.Changed(n.ID)
}

// --- the cards -------------------------------------------------------------------

// calendarCardDay is a calendar card's day ("" when the bridge named none):
// the bridge's, never text of an event (calendarCardDay).
func (a *AssistantBridge) calendarCardDay(ref assistant.CalendarRef) string {
	env := a.calendarEnv()
	d, ok := ref.Day(env.Loc)
	if !ok {
		return ""
	}
	return calendar.WeekdayDateText(d, env)
}

// proposalCalendars are the writable calendars of the Calendar's source,
// titled "Account · Calendar"; chosen is kept as a choice (by its id) when
// the source has not listed it (yet) (proposalCalendars).
func proposalCalendars(s calendardata.Snapshot, chosen api.CalendarID, tr calendar.Translator) []PanelCalendar {
	out := []PanelCalendar{}
	for _, c := range s.WritableCalendars() {
		out = append(out, PanelCalendar{ID: string(c.ID),
			Title: calendar.Dot(s.AccountName(c.AccountID), board.CleanLine(c.Name, api.MaxEventLocationBytes), tr)})
	}
	if chosen != "" && !slices.ContainsFunc(out, func(c PanelCalendar) bool { return c.ID == string(chosen) }) {
		out = append([]PanelCalendar{{ID: string(chosen), Title: string(chosen)}}, out...)
	}
	return out
}

// eventCard is the card of proposal id now (eventProposalRow's refresh);
// nil without the store (no daemon), where GTK hides it.
func (a *AssistantBridge) eventCard(id string) *PanelEventProposal {
	s := a.panel.events
	if s == nil {
		return nil
	}
	tr := translator{a.host}
	out := &PanelEventProposal{ID: id, Calendars: []PanelCalendar{}, Items: []PanelEventItem{}}
	q, phase := s.Proposal(id)
	switch phase {
	case assistantpanel.ProposalMissing:
		out.Phase, out.Title = "missing", calendar.ProposalExpired(tr)
		return out
	case assistantpanel.ProposalLoading:
		out.Phase, out.Title = "loading", a.host.T("Loading…")
		return out
	}
	c := calendar.ProposalCardOf(q, a.calendarEnv())
	out.Phase, out.Title, out.Note, out.CalendarLabel = "ready", c.Title, c.Note, c.CalendarLabel
	var snap calendardata.Snapshot
	if src := a.calendarSource(); src != nil {
		snap = src.Snapshot()
	}
	chosen := s.Calendar(id)
	out.Calendars = proposalCalendars(snap, chosen, tr)
	out.Calendar = string(chosen)
	for _, cal := range out.Calendars {
		if cal.ID == out.Calendar {
			out.CalendarTitle = cal.Title
		}
	}
	out.CalendarEnabled = c.CanAdd && len(out.Calendars) > 1
	for _, v := range c.Items {
		out.Items = append(out.Items, PanelEventItem{Index: v.Index, Title: v.Title, When: v.When, Repeat: v.Repeat,
			Except: v.Except, Location: v.Location, Alerts: v.Alerts, Dates: v.Dates,
			DateList: append([]string{}, v.DateList...), More: v.More, State: v.State, Failed: v.Failed,
			Warning: v.Warning, CanEdit: v.CanEdit})
	}
	out.Add, out.CanAdd, out.ShowAdd = c.Add, c.CanAdd, c.CanAdd || c.Busy
	out.Dismiss, out.CanDismiss, out.ShowDismiss = c.Dismiss, c.CanDismiss, c.CanDismiss || c.Busy
	out.Busy, out.Status = c.Busy, c.Status
	if !c.Busy {
		out.ShowInCalendar = c.ShowInCalendar
	}
	out.Edit = calendar.ProposalEdit(tr)
	return out
}

// --- the actions -----------------------------------------------------------------

// panelCalendarAction runs the panel's calendar actions; handled says
// whether name is one, ok whether it was taken. The panel shows (checked
// by panelAction).
func (a *AssistantBridge) panelCalendarAction(name string, args AssistantArgs) (ok, handled bool) {
	switch name {
	case "panelCalendar":
		return a.openCalendarItem(args.ItemID), true
	case "panelEventAdd", "panelEventDismiss", "panelEventEdit", "panelEventCalendar", "panelEventShow":
	default:
		return false, false
	}
	card := a.eventCard(args.ID)
	if card == nil || card.Phase != "ready" || !a.hasEventCard(args.ID) {
		return false, true
	}
	s := a.panel.events
	switch name {
	case "panelEventAdd":
		if !card.CanAdd {
			return false, true
		}
		s.Add(args.ID, nil, func(err error) {
			if err != nil {
				a.cfg.Log.Info("event proposal: add", "err", err)
			}
		})
	case "panelEventDismiss":
		if !card.CanDismiss {
			return false, true
		}
		s.Dismiss(args.ID, nil)
	case "panelEventEdit":
		return a.editProposedEvent(args.ID, args.Index, card), true
	case "panelEventCalendar":
		if !card.CalendarEnabled || !slices.ContainsFunc(card.Calendars, func(c PanelCalendar) bool { return c.ID == args.Calendar }) {
			return false, true
		}
		s.SetCalendar(args.ID, api.CalendarID(args.Calendar))
	case "panelEventShow":
		return a.showProposedEvent(args.ID), true
	}
	return true, true
}

// hasEventCard says whether the transcript has the card of proposal id
// (a card's buttons act only on a card that shows).
func (a *AssistantBridge) hasEventCard(id string) bool {
	for _, it := range a.panel.ctl.Items() {
		if it.Content.Kind == assistantpanel.ContentEventProposal && it.Content.Proposal == id {
			return true
		}
	}
	return false
}

// editProposedEvent is an event's Edit…: New Event filled with it in the
// card's calendar (openProposedEvent); once saved the proposal hears the
// event was made in the editor.
func (a *AssistantBridge) editProposedEvent(id string, index int, card *PanelEventProposal) bool {
	cal := calendarBridge()
	s := a.panel.events
	if cal == nil || index < 0 || index >= len(card.Items) || card.Items[index].Index != index || !card.Items[index].CanEdit {
		return false
	}
	q, _ := s.Proposal(id)
	if index >= len(q.Items) {
		return false
	}
	cal.openProposedEvent(q.Items[index].Event, s.Calendar(id), func(api.Event) {
		if !a.stopped {
			s.Edited(id, index, nil)
		}
	})
	return true
}

// showProposedEvent is the card's Show in Calendar: the first event added.
func (a *AssistantBridge) showProposedEvent(id string) bool {
	q, _ := a.panel.events.Proposal(id)
	for _, it := range q.Items {
		if it.State != api.ProposalItemCreated || it.EventID == "" {
			continue
		}
		ref := assistant.CalendarRef{EventID: it.EventID}
		if len(it.Occurrences) > 0 {
			ref.Start, ref.Date = it.Occurrences[0].Start, it.Occurrences[0].StartDate
		}
		return a.openCalendarRef(ref)
	}
	return false
}

// openCalendarItem is a calendar card's Show in Calendar.
func (a *AssistantBridge) openCalendarItem(itemID int) bool {
	for _, it := range a.panel.ctl.Items() {
		if it.ID == itemID && it.Content.Kind == assistantpanel.ContentCalendar {
			if calendarBridge() == nil {
				return false
			}
			a.panel.ctl.OpenCalendarItem(itemID)
			return true
		}
	}
	return false
}

// openCalendarRef is a calendar card's Show in Calendar
// (openCalendarRef): the Calendar's Day view of the event, its detail
// open; the panel, open in Mail, goes with it (the window, told by
// calendarFollow before the Calendar turns).
func (a *AssistantBridge) openCalendarRef(ref assistant.CalendarRef) bool {
	cal := calendarBridge()
	if cal == nil {
		return false
	}
	rec, _ := ref.Recurrence()
	var day *time.Time
	if d, ok := ref.Day(cal.loc); ok {
		day = &d
	}
	a.emit(eventAssistantCalendarFollow, struct{}{})
	cal.revealInCalendar(ref.EventID, rec, day)
	return true
}

// askAboutEvent is the event detail's Ask about This Event
// (askAboutEvent): the panel in the Calendar with the question about e
// (its ids only) in its field, the keyboard there, for the user's words.
func (a *AssistantBridge) askAboutEvent(e api.Event) bool {
	if a.stopped || !a.panelShown() || e.EventID == "" {
		return false
	}
	a.emit(eventAssistantPanelAsk, textEvent{Text: assistant.AskAboutEventPrompt(a.tr(), string(e.EventID),
		string(e.RecurrenceID))})
	return true
}

// canAskAboutEvents says whether the event detail offers Ask about This
// Event: the panel exists (fillAssistant's canAsk).
func canAskAboutEvents() bool {
	a := assistantBridge
	return a != nil && !a.stopped && a.panelShown()
}
