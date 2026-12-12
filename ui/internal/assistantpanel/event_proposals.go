// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package assistantpanel

import (
	"context"
	"errors"
	"log/slog"
	"slices"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
)

// The application's copy of the event proposals its panels show
// (docs/api.md §4.18, docs/plans/assistant-event-proposals.md): a card
// in a panel's transcript (ContentEventProposal) names a proposal by id;
// the store reads it from the daemon (assistant.eventProposalGet) when a
// card first shows, again on notify.eventProposalChanged, and sends the
// user's Add, Dismiss and the editor's save (assistant.eventProposalResolve).
// One per application, so two windows show the same state.

// eventProposalTimeout bounds a read; an accept waits
// eventProposalAddTimeout per event as well (the daemon creates them one
// by one, each server-first).
const (
	eventProposalTimeout    = 15 * time.Second
	eventProposalAddTimeout = 45 * time.Second
)

// ProposalPhase is where a card's proposal stands in the store.
type ProposalPhase int

const (
	// ProposalLoading: not read yet.
	ProposalLoading ProposalPhase = iota
	// ProposalReady: Proposal holds it.
	ProposalReady
	// ProposalMissing: the daemon has no such proposal (it expired, the
	// daemon restarted, an older daemon): calendar.ProposalExpired.
	ProposalMissing
)

// EventProposalCaller calls the daemon (the window's RPC client).
type EventProposalCaller = ProfileCaller

// EventProposalStore holds the proposals the panels show. Main loop only:
// every method and OnChange run on it.
type EventProposalStore struct {
	// OnChange: the proposal with that id changed (read, resolved, its
	// calendar chosen); cards showing it redraw.
	OnChange func(id string)

	caller EventProposalCaller
	loop   Loop
	log    *slog.Logger
	items  map[string]*proposalEntry
}

type proposalEntry struct {
	phase    ProposalPhase
	proposal api.EventProposal
	// calendar is the user's choice on the card ("" = the proposal's).
	calendar api.CalendarID
	// gen orders the reads and writes: an older answer that ends after a
	// newer call is dropped.
	gen     int
	reading bool
}

// NewEventProposalStore is an empty store.
func NewEventProposalStore(caller EventProposalCaller, loop Loop, log *slog.Logger) *EventProposalStore {
	if log == nil {
		log = slog.New(slog.DiscardHandler)
	}
	return &EventProposalStore{caller: caller, loop: loop, log: log, items: map[string]*proposalEntry{}}
}

// Proposal is the proposal with id and its phase; a proposal the store
// has not read yet is read now (Loading until it arrives).
func (s *EventProposalStore) Proposal(id string) (api.EventProposal, ProposalPhase) {
	e := s.entry(id)
	if e.phase == ProposalLoading && !e.reading {
		s.read(id)
	}
	return e.proposal, e.phase
}

// Calendar is the calendar the card shows chosen: the user's choice, else
// the proposal's.
func (s *EventProposalStore) Calendar(id string) api.CalendarID {
	e := s.entry(id)
	if e.calendar != "" {
		return e.calendar
	}
	return e.proposal.CalendarID
}

// SetCalendar is the card's calendar popup.
func (s *EventProposalStore) SetCalendar(id string, cal api.CalendarID) {
	e := s.entry(id)
	if cal == s.Calendar(id) {
		return
	}
	e.calendar = cal
	s.changed(id)
}

// Changed is notify.eventProposalChanged: a proposal the store holds is
// read again.
func (s *EventProposalStore) Changed(id string) {
	if e, ok := s.items[id]; ok && e.phase != ProposalMissing {
		s.read(id)
	}
}

// Add is the card's Add button: the open items (all, or those of items)
// go into the chosen calendar. The items show Adding… at once; done gets
// the daemon's error (nil also when some events failed: their items say
// why).
func (s *EventProposalStore) Add(id string, items []int, done func(error)) {
	e := s.entry(id)
	n := 0
	for i := range e.proposal.Items {
		if (items == nil || slices.Contains(items, i)) && openItem(e.proposal.Items[i].State) {
			e.proposal.Items[i].State, e.proposal.Items[i].Error = api.ProposalItemCreating, nil
			n++
		}
	}
	if n == 0 {
		if done != nil {
			done(nil)
		}
		return
	}
	s.changed(id)
	s.resolve(id, api.AssistantEventProposalResolveParams{ID: id, Action: api.ProposalAccept, Items: items, CalendarID: s.Calendar(id)},
		eventProposalTimeout+time.Duration(n)*eventProposalAddTimeout, done)
}

// Dismiss is the card's Dismiss button: every open item goes.
func (s *EventProposalStore) Dismiss(id string, done func(error)) {
	s.resolve(id, api.AssistantEventProposalResolveParams{ID: id, Action: api.ProposalDismiss}, eventProposalTimeout, done)
}

// Edited marks item index as created in the event editor (the editor
// opened from the card's Edit… saved it).
func (s *EventProposalStore) Edited(id string, index int, done func(error)) {
	s.resolve(id, api.AssistantEventProposalResolveParams{ID: id, Action: api.ProposalEdited, Items: []int{index}}, eventProposalTimeout, done)
}

func (s *EventProposalStore) entry(id string) *proposalEntry {
	e, ok := s.items[id]
	if !ok {
		e = &proposalEntry{}
		s.items[id] = e
	}
	return e
}

func (s *EventProposalStore) read(id string) {
	e := s.entry(id)
	e.gen++
	e.reading = true
	my := e.gen
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), eventProposalTimeout)
		defer cancel()
		var res api.AssistantEventProposalGetResult
		err := s.caller.Call(ctx, api.MethodAssistantEventProposalGet, api.AssistantEventProposalGetParams{ID: id}, &res)
		s.loop.Post(func() {
			e := s.entry(id)
			if my != e.gen {
				return
			}
			e.reading = false
			switch {
			case err == nil:
				e.phase, e.proposal = ProposalReady, res.Proposal
			case proposalGone(err):
				e.phase = ProposalMissing
			default:
				// A transient failure keeps what was read; a card still
				// loading tries again when it is drawn next.
				s.log.Info("event proposal: read", "err", err)
				return
			}
			s.changed(id)
		})
	}()
}

func (s *EventProposalStore) resolve(id string, p api.AssistantEventProposalResolveParams, timeout time.Duration, done func(error)) {
	e := s.entry(id)
	e.gen++
	my := e.gen
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), timeout)
		defer cancel()
		var res api.AssistantEventProposalResolveResult
		err := s.caller.Call(ctx, api.MethodAssistantEventProposalResolve, p, &res)
		s.loop.Post(func() {
			e := s.entry(id)
			switch {
			case err == nil && my == e.gen:
				e.phase, e.proposal = ProposalReady, res.Proposal
				s.changed(id)
			case proposalGone(err):
				e.phase = ProposalMissing
				s.changed(id)
			case err != nil:
				// The daemon's state is unknown (a timeout, a lost
				// connection): read it again rather than guess.
				s.read(id)
			}
			if done != nil {
				done(err)
			}
		})
	}()
}

func (s *EventProposalStore) changed(id string) {
	if s.OnChange != nil {
		s.OnChange(id)
	}
}

// openItem: the user can still act on the item.
func openItem(st api.EventProposalItemState) bool {
	return st == api.ProposalItemPending || st == api.ProposalItemFailed
}

// proposalGone is the error of a proposal the daemon does not have, or of
// a daemon without proposals.
func proposalGone(err error) bool {
	var e *api.Error
	return errors.As(err, &e) && (e.Code == api.CodeEventProposalNotFound || e.Code == api.CodeMethodNotFound || e.Code == api.CodeNotImplemented)
}
