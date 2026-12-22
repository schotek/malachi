// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"bytes"
	"encoding/json"
	"reflect"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendarctl"
	"github.com/schotek/malachi/ui/internal/calendardata"
)

// The invitation card of a message in Mail (ui/internal/window/
// invitation_card.go, invitation_card.blp) without its widgets: one
// calendarctl.InvitationController per card on screen, over the calendar
// source (made by the first cardOpen when the Calendar never showed, the
// samples too). Several cards show at once (the reading pane, message
// windows, every message of a conversation), so each is named by a handle
// the QML chooses. What the GTK card's render shows, hides and writes is
// decided here with the same helpers, and published per handle as one
// JSON state (the event "invitationState", CardState); cardClose ends it
// ("invitationClosed").

// cardProposeLayout is a moment of Propose New Time… as QML sends and
// gets it: the local wall clock to the minute.
const cardProposeLayout = "2006-01-02T15:04"

// cardSession is one card on screen (invitationCard).
type cardSession struct {
	handle  string
	account api.AccountID
	message api.MessageID
	partID  string
	// fed is the card message.get gave last (an answer's card stays in
	// the controller until message.get brings another); cardOn the
	// account's switch the controller was made with.
	fed    api.InvitationCard
	cardOn bool
	ctl    *calendarctl.InvitationController
	token  *board.ObserverToken
	out    channel
	// The Propose New Time… popover's draft (zero: the card's own times,
	// as GTK fills the popover on each opening).
	proposeStart, proposeEnd time.Time
	closed                   bool
}

// CardState is a card's state (CardModeOf and the GTK render).
type CardState struct {
	// Mode is "none" (hide the card: no invitation, an unreadable one, the
	// account's switch off), "full", "reply" or "cancelled".
	Mode   string `json:"mode"`
	PartID string `json:"partId"`
	Pill   struct {
		Kind  string `json:"kind"`
		Title string `json:"title"`
	} `json:"pill"`
	// Title is bold when Heading (a reply's one line is not); Struck:
	// struck through (a cancellation).
	Title    string    `json:"title"`
	Heading  bool      `json:"heading"`
	Struck   bool      `json:"struck"`
	DateTile *CardTile `json:"dateTile"`
	// Clock is the clock line with the repetition; Time the clock line
	// alone.
	Clock    string    `json:"clock"`
	Time     string    `json:"time"`
	Previous []string  `json:"previous"`
	Location string    `json:"location"`
	Video    CardVideo `json:"video"`
	People   string    `json:"people"`
	Conflict struct {
		Shown   bool   `json:"shown"`
		Text    string `json:"text"`
		Warning bool   `json:"warning"`
	} `json:"conflict"`
	DayStrip *CardStrip `json:"dayStrip"`
	// StateLine is the line of an invitation that cannot be answered;
	// StateShowsInCalendar: Show in Calendar on its row.
	StateLine            string `json:"stateLine"`
	StateShowsInCalendar bool   `json:"stateShowsInCalendar"`
	// The answers' row.
	ShowsResponses bool           `json:"showsResponses"`
	Target         CardTarget     `json:"target"`
	Responses      []CardResponse `json:"responses"`
	// The state strip after answering.
	ShowsState          bool           `json:"showsState"`
	StateStrip          string         `json:"stateStrip"`
	ShowsChangeResponse bool           `json:"showsChangeResponse"`
	ChangeChoices       []CardResponse `json:"changeChoices"`
	ShowsInCalendar     bool           `json:"showsInCalendar"`
	// A cancellation's Remove from Calendar.
	ShowsRemove bool `json:"showsRemove"`
	// The note under the answers; its last line is the organiser warning
	// when ReplyNoteWarning.
	ReplyNote        []string `json:"replyNote"`
	ReplyNoteWarning bool     `json:"replyNoteWarning"`
	// Reply is a reply's one line ("" else).
	Reply string `json:"reply"`
	// Propose New Time….
	ShowsPropose   bool        `json:"showsPropose"`
	ProposeInStrip bool        `json:"proposeInStrip"`
	Propose        CardPropose `json:"propose"`

	CancelApplied bool   `json:"cancelApplied"`
	Busy          bool   `json:"busy"`
	Error         string `json:"error"`
	MovedTo       string `json:"movedTo"`
	Texts         struct {
		JoinVideoCall       string `json:"joinVideoCall"`
		AddTo               string `json:"addTo"`
		DeclineWithoutReply string `json:"declineWithoutReply"`
		ChangeResponse      string `json:"changeResponse"`
		ShowInCalendar      string `json:"showInCalendar"`
		RemoveFromCalendar  string `json:"removeFromCalendar"`
		ProposeNewTime      string `json:"proposeNewTime"`
	} `json:"texts"`
}

// CardTile is the date tile; Kind the pill whose colours it takes.
type CardTile struct {
	Weekday string `json:"weekday"`
	Day     string `json:"day"`
	Month   string `json:"month"`
	Kind    string `json:"kind"`
}

// CardVideo is Join Video Call beside the location: Host its tooltip.
type CardVideo struct {
	Shown bool   `json:"shown"`
	Host  string `json:"host"`
	Label string `json:"label"`
}

// CardStrip is the mini day strip, every position a fraction 0–1 of the
// axis.
type CardStrip struct {
	Ticks         []CardTick `json:"ticks"`
	Busy          []CardSpan `json:"busy"`
	Proposed      *CardSpan  `json:"proposed"`
	ProposedLabel string     `json:"proposedLabel"`
}

// CardTick is a whole hour on the strip.
type CardTick struct {
	Label string  `json:"label"`
	Pos   float64 `json:"pos"`
}

// CardSpan is a span of the strip.
type CardSpan struct {
	Start float64 `json:"start"`
	End   float64 `json:"end"`
}

// CardTarget is "Add to:".
type CardTarget struct {
	// Shown: the label "Add to:" and a popup (Popup) or the calendar's
	// name (Title).
	Shown   bool               `json:"shown"`
	Label   string             `json:"label"`
	Popup   bool               `json:"popup"`
	Choices []CardTargetChoice `json:"choices"`
	Value   string             `json:"value"`
	Title   string             `json:"title"`
	Enabled bool               `json:"enabled"`
}

// CardTargetChoice is a calendar of the popup.
type CardTargetChoice struct {
	Value string `json:"value"`
	Title string `json:"title"`
	Color string `json:"color"`
}

// CardResponse is an answer's button or menu item.
type CardResponse struct {
	Response string `json:"response"`
	Title    string `json:"title"`
	Checked  bool   `json:"checked"`
}

// CardPropose is the Propose New Time… popover.
type CardPropose struct {
	Heading    string `json:"heading"`
	StartLabel string `json:"startLabel"`
	EndLabel   string `json:"endLabel"`
	Cancel     string `json:"cancel"`
	Confirm    string `json:"confirm"`
	// Start and End are the draft ("YYYY-MM-DDTHH:MM", local), StartDay
	// and EndDay their days' labels ("14 October 2026").
	Start      string `json:"start"`
	End        string `json:"end"`
	StartDay   string `json:"startDay"`
	EndDay     string `json:"endDay"`
	CanPropose bool   `json:"canPropose"`
}

// cardEvent is a card's state with its handle.
type cardEvent struct {
	Handle string    `json:"handle"`
	State  CardState `json:"state"`
}

// handleEvent names a card that went away.
type handleEvent struct {
	Handle string `json:"handle"`
}

// cardOnFor is the account's "Show the Invitation Card" switch as the
// calendar source's snapshot has it (Window.invitationCardOn; an account
// not known shows it).
func (b *Bridge) cardOnFor(id api.AccountID) bool {
	if a, ok := b.Source().Snapshot().Account(id); ok {
		return calendar.ShowsInvitationCard(&a)
	}
	return calendar.ShowsInvitationCard(nil)
}

// cardOpen makes or updates the card of handle (showCard): the same
// message keeps its controller (a newer card replaces the shown one, a
// changed switch makes it again), another message gets a new one.
func (b *Bridge) cardOpen(a Args) bool {
	if a.Handle == "" || a.AccountID == "" || a.MessageID == "" || len(a.Card) == 0 ||
		bytes.Equal(bytes.TrimSpace(a.Card), []byte("null")) {
		return false
	}
	var card api.InvitationCard
	if err := json.Unmarshal(a.Card, &card); err != nil {
		return false
	}
	acc, msg := api.AccountID(a.AccountID), api.MessageID(a.MessageID)
	partID := a.PartID
	if partID == "" {
		partID = card.PartID
	}
	cardOn := b.cardOnFor(acc)
	if b.cards == nil {
		b.cards = map[string]*cardSession{}
	}
	if s := b.cards[a.Handle]; s != nil && s.account == acc && s.message == msg {
		s.partID = partID
		if !reflect.DeepEqual(s.fed, card) {
			s.fed = card
			s.proposeStart, s.proposeEnd = time.Time{}, time.Time{}
			s.ctl.Replace(card)
		}
		if s.cardOn != cardOn {
			b.remakeCard(s, cardOn)
		}
		b.cardChanged(s)
		return true
	}
	b.cardClose(a.Handle, false)
	s := &cardSession{handle: a.Handle, account: acc, message: msg, partID: partID, fed: card}
	b.cards[a.Handle] = s
	b.remakeCard(s, cardOn)
	// The calendars' and accounts' names, and the account's switch
	// (Preferences → Calendar), follow the source (invitationCard.observe).
	s.token = b.Source().Observe(func(calendardata.Change) {
		if s.closed {
			return
		}
		if on := b.cardOnFor(s.account); on != s.cardOn {
			b.remakeCard(s, on)
		}
		b.cardChanged(s)
	})
	b.cardChanged(s)
	return true
}

// remakeCard makes the controller of s with the switch cardOn, over the
// card it shows now (GTK makes it from message.get's card; an answer
// given meanwhile stays here).
func (b *Bridge) remakeCard(s *cardSession, cardOn bool) {
	card := s.fed
	if s.ctl != nil {
		card = s.ctl.Card()
		s.ctl.Stop()
	}
	s.cardOn = cardOn
	k := calendarctl.NewInvitationController(b.Source(), b.options(), s.account, s.message, card, cardOn)
	k.OnChange = func() {
		if b.cards[s.handle] == s && s.ctl == k {
			b.cardChanged(s)
		}
	}
	k.OnOpenLink = func(url string) { b.emit(eventOpenLink, linkEvent{URL: url}) }
	k.OnShowInCalendar = b.revealInCalendar
	s.ctl = k
}

// cardClose ends the card of handle (invitationCard.clear); announce:
// tell the window ("invitationClosed").
func (b *Bridge) cardClose(handle string, announce bool) bool {
	s := b.cards[handle]
	if s == nil {
		return false
	}
	delete(b.cards, handle)
	s.closed = true
	if s.token != nil {
		s.token.Cancel()
	}
	s.ctl.Stop()
	if announce {
		b.emit(eventInvitationClosed, handleEvent{Handle: handle})
	}
	return true
}

// closeCards ends every card (Stop), without telling the window.
func (b *Bridge) closeCards() {
	for h := range b.cards {
		b.cardClose(h, false)
	}
}

// cardsChanged publishes every card again (a new language).
func (b *Bridge) cardsChanged() {
	for _, s := range b.cards {
		b.cardChanged(s)
	}
}

// cardChanged publishes the card of s in the next drain, once for every
// change before it, and only when it differs from the last.
func (b *Bridge) cardChanged(s *cardSession) {
	if s.closed || s.out.queued {
		return
	}
	s.out.queued = true
	b.loop.Post(func() {
		s.out.queued = false
		if s.closed {
			return
		}
		raw, err := json.Marshal(cardEvent{Handle: s.handle, State: b.cardState(s)})
		if err == nil && !bytes.Equal(raw, s.out.last) {
			s.out.last = raw
			b.host.Emit(eventInvitationState, raw)
		}
	})
}

// revealInCalendar is Show in Calendar of a card (Window.showInCalendar):
// the window turns to Calendar mode (showInCalendar; it sends enter),
// the Day view of day (nil: today) with the occurrence of eventID
// selected and its detail opened once the day has loaded and the
// Calendar shows. A Tasks view left open gives way to the calendar.
func (b *Bridge) revealInCalendar(eventID api.EventID, rec api.DateOrTime, day *time.Time) {
	b.emit(eventShowInCalendar, struct{}{})
	b.ensure()
	b.hideTasks()
	if !b.started {
		b.started = true
		b.ctl.Start()
	}
	d := b.now()
	if day != nil {
		d = day.In(b.loc)
	}
	key := ""
	if eventID != "" {
		key = calendar.OccurrenceKey(api.Occurrence{EventID: eventID, RecurrenceID: rec})
	}
	b.pendingDetail = key
	b.ctl.Show(d, calendar.ViewDay, key)
	b.openPendingDetail()
}

// cardAction runs the cards' actions; ok false when name is none of them.
func (b *Bridge) cardAction(name string, a Args) (taken, ok bool) {
	switch name {
	case "cardOpen":
		return b.cardOpen(a), true
	case "cardClose":
		return b.cardClose(a.Handle, true), true
	case "cardTarget", "cardRespond", "cardPropose", "cardProposeDraft", "cardApplyCancel", "cardShowInCalendar",
		"cardJoinVideo":
	default:
		return false, false
	}
	s := b.cards[a.Handle]
	if s == nil {
		return false, true
	}
	k := s.ctl
	switch name {
	case "cardTarget":
		if a.Value == "" {
			return false, true
		}
		k.SetTarget(api.CalendarID(a.Value))
	case "cardRespond":
		r, valid := parseResponse(a.Response)
		if a.WithoutReply {
			// Decline Without Reply.
			r, valid = api.ResponseDeclined, true
		}
		if !valid {
			return false, true
		}
		k.Respond(r, a.WithoutReply)
	case "cardPropose":
		start, end, valid := b.proposeTimes(a)
		if !valid || !end.After(start) {
			return false, true
		}
		k.ProposeNewTime(start, end)
	case "cardProposeDraft":
		if a.Start == "" || a.End == "" {
			s.proposeStart, s.proposeEnd = time.Time{}, time.Time{}
		} else {
			start, end, valid := b.proposeTimes(a)
			if !valid {
				return false, true
			}
			s.proposeStart, s.proposeEnd = start, end
		}
		b.cardChanged(s)
	case "cardApplyCancel":
		k.ApplyCancel()
	case "cardShowInCalendar":
		k.ShowInCalendar()
	case "cardJoinVideo":
		k.JoinVideoCall()
	}
	return true, true
}

// proposeTimes reads Start and End of a ("YYYY-MM-DDTHH:MM", local).
func (b *Bridge) proposeTimes(a Args) (start, end time.Time, ok bool) {
	s, err1 := time.ParseInLocation(cardProposeLayout, a.Start, b.loc)
	e, err2 := time.ParseInLocation(cardProposeLayout, a.End, b.loc)
	return s, e, err1 == nil && err2 == nil
}

// parseResponse is an answer's name.
func parseResponse(s string) (api.EventResponse, bool) {
	for _, r := range calendar.ResponseChoices {
		if string(r) == s {
			return r, true
		}
	}
	return "", false
}

// cardModeName is a mode's name in the state.
func cardModeName(m calendar.CardMode) string {
	switch m {
	case calendar.CardFull:
		return "full"
	case calendar.CardReply:
		return "reply"
	case calendar.CardCancelled:
		return "cancelled"
	}
	return "none"
}

// pillName is a pill's name in the state.
func pillName(p calendar.InvitationPill) string {
	switch p {
	case calendar.PillInvitation:
		return "invitation"
	case calendar.PillUpdate:
		return "update"
	case calendar.PillCancelled:
		return "cancelled"
	case calendar.PillReply:
		return "reply"
	}
	return "none"
}

// cardState is what the GTK card's render shows of s.
func (b *Bridge) cardState(s *cardSession) CardState {
	k := s.ctl
	tr := translator{b.host}
	env := b.env()
	mode := k.Mode()
	out := CardState{Mode: cardModeName(mode), PartID: s.partID, Previous: []string{}, Responses: []CardResponse{},
		ChangeChoices: []CardResponse{}, ReplyNote: []string{}, CancelApplied: k.CancelApplied(), Busy: k.Busy(),
		Error: k.Error(), MovedTo: string(k.MovedTo())}
	out.Target.Choices = []CardTargetChoice{}
	if mode == calendar.CardNone {
		return out
	}
	card := k.Card()
	full := mode == calendar.CardFull
	cancelled := mode == calendar.CardCancelled
	reply := mode == calendar.CardReply
	busy := k.Busy()

	out.Texts.JoinVideoCall = calendar.JoinVideoCall(tr)
	out.Texts.AddTo = calendar.AddTo(tr)
	out.Texts.DeclineWithoutReply = calendar.DeclineWithoutReply(tr)
	out.Texts.ChangeResponse = calendar.ChangeResponse(tr)
	out.Texts.ShowInCalendar = calendar.ShowInCalendar(tr)
	out.Texts.RemoveFromCalendar = calendar.RemoveFromCalendar(tr)
	out.Texts.ProposeNewTime = calendar.ProposeNewTime(tr)

	pill := k.Pill()
	out.Pill.Kind, out.Pill.Title = pillName(pill), k.PillTitle()
	// A reply's card is its one line beside the pill.
	if reply {
		out.Title = k.ReplyCard()
		out.Reply = out.Title
	} else {
		out.Title = k.Title()
		out.Heading = true
	}
	out.Struck = cancelled

	if tile, ok := k.DateTile(); ok && !reply {
		kind := pill
		if kind == calendar.PillNone {
			kind = calendar.PillInvitation
		}
		out.DateTile = &CardTile{Weekday: tile.Weekday, Day: tile.Day, Month: tile.Month, Kind: pillName(kind)}
	}
	if !reply {
		out.Clock = k.ClockLine()
		out.Time = k.TimeLine()
	}
	if full {
		out.Previous = append(out.Previous, k.PreviousLines()...)
		out.Location = k.Location()
		out.People = k.PeopleLine()
	}
	out.Video = CardVideo{Shown: full && card.VideoCall != nil && card.VideoCall.URL != "", Host: k.VideoHost(),
		Label: calendar.JoinVideoCall(tr)}

	live := full && k.ShowsResponses()
	strip := full && k.ShowsStateStrip()
	conflicts := live || strip
	out.Conflict.Shown = conflicts
	if conflicts {
		out.Conflict.Text = k.ConflictLine()
		out.Conflict.Warning = len(card.Conflicts) > 0
		if d := k.DayStrip(); d != nil {
			out.DayStrip = stripState(d)
		}
	}

	// The line of an invitation that cannot be answered, with Show in
	// Calendar on its row for the user's own event.
	if !reply {
		out.StateLine = k.StateLine()
	}
	out.StateShowsInCalendar = out.StateLine != "" && !k.ShowsStateStrip() && k.ShowsInCalendar()

	out.ShowsResponses = live
	for _, r := range calendar.ResponseChoices {
		out.Responses = append(out.Responses, CardResponse{Response: string(r), Title: calendar.ResponseAction(r, tr)})
	}
	out.Target = b.cardTarget(k, live, busy)

	out.ShowsState = strip
	if strip {
		out.StateStrip = k.StateStrip()
		out.ShowsChangeResponse = card.CanRespond
		for _, r := range calendar.ResponseChoices {
			out.ChangeChoices = append(out.ChangeChoices, CardResponse{Response: string(r),
				Title: calendar.ResponseAction(r, tr), Checked: card.Response == r})
		}
		out.ShowsInCalendar = k.ShowsInCalendar()
	}

	out.ShowsRemove = cancelled && card.EventID != "" && !k.CancelApplied()

	if live {
		out.ReplyNote = append(out.ReplyNote, k.ReplyNote()...)
		out.ReplyNoteWarning = card.OrganizerMismatch && len(out.ReplyNote) > 0
	}

	propose := full && k.ShowsProposeNewTime() && card.Start != nil && card.End != nil
	out.ShowsPropose = propose
	out.ProposeInStrip = propose && strip
	if propose {
		out.Propose = b.proposeState(s, card, env, tr)
	}
	return out
}

// cardTarget is "Add to:" (renderTargets): a popup of the targets, the
// calendar's name when the server chose it (or there is one), nothing
// without targets.
func (b *Bridge) cardTarget(k *calendarctl.InvitationController, live, busy bool) CardTarget {
	out := CardTarget{Label: calendar.AddTo(translator{b.host}), Choices: []CardTargetChoice{},
		Value: string(k.Target()), Enabled: !busy}
	if !live {
		return out
	}
	choices := k.Targets()
	out.Shown = len(choices) > 0
	out.Popup = k.TargetIsPopup()
	for _, t := range choices {
		out.Choices = append(out.Choices, CardTargetChoice{Value: string(t.ID), Title: t.Title, Color: t.Color})
		if t.ID == k.Target() {
			out.Title = t.Title
		}
	}
	if out.Title == "" && len(choices) > 0 {
		out.Title = choices[0].Title
	}
	return out
}

// proposeState is the popover (proposePopover): Starts and Ends from the
// draft, else from the invitation's time; Propose only with the end after
// the start.
func (b *Bridge) proposeState(s *cardSession, card api.InvitationCard, env calendar.Env, tr translator) CardPropose {
	start, end := s.proposeStart, s.proposeEnd
	if start.IsZero() || end.IsZero() {
		start, end = card.Start.In(b.loc).Truncate(time.Minute), card.End.In(b.loc).Truncate(time.Minute)
	}
	return CardPropose{
		Heading:    calendar.ProposeNewTime(tr),
		StartLabel: calendar.FieldLabel(calendar.FieldStart, tr),
		EndLabel:   calendar.FieldLabel(calendar.FieldEnd, tr),
		Cancel:     calendar.Cancel(tr),
		Confirm:    calendar.Propose(tr),
		Start:      start.Format(cardProposeLayout),
		End:        end.Format(cardProposeLayout),
		StartDay:   calendar.DayMonthYearText(start, env),
		EndDay:     calendar.DayMonthYearText(end, env),
		CanPropose: end.After(start),
	}
}

// stripState is the day strip's geometry as published.
func stripState(d *calendar.DayStrip) *CardStrip {
	out := &CardStrip{Ticks: []CardTick{}, Busy: []CardSpan{}, ProposedLabel: d.ProposedLabel}
	for _, t := range d.Ticks {
		out.Ticks = append(out.Ticks, CardTick{Label: t.Label, Pos: t.At})
	}
	for _, s := range d.Busy {
		out.Busy = append(out.Busy, CardSpan{Start: s.From, End: s.To})
	}
	if p := d.Proposed; p != nil {
		out.Proposed = &CardSpan{Start: p.From, End: p.To}
	}
	return out
}
