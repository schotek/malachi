// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package core

import (
	"context"
	"crypto/rand"
	"encoding/hex"
	"slices"
	"sync"
	"time"

	"github.com/schotek/malachi/backend/internal/calendar"
	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/pkg/api"
)

// Events an assistant proposed (docs/api.md §4.18,
// docs/plans/assistant-event-proposals.md). The bridge's propose_event
// stores a proposal here; the app's panel shows it as a card and the user
// accepts, edits or dismisses it. Proposals live in memory only: at most
// api.MaxEventProposals, each for api.EventProposalLifetime, gone with the
// daemon. Their content is never logged.

// eventProposals is the store of the proposals. The zero value is ready.
type eventProposals struct {
	mu   sync.Mutex
	list []*api.EventProposal // oldest first
	// now is the clock (nil = time.Now); tests set it.
	now func() time.Time
}

func (e *eventProposals) clock() time.Time {
	if e.now != nil {
		return e.now()
	}
	return time.Now()
}

// pruneLocked drops expired proposals.
func (e *eventProposals) pruneLocked() {
	now := e.clock()
	e.list = slices.DeleteFunc(e.list, func(p *api.EventProposal) bool { return !now.Before(p.ExpiresAt) })
}

// findLocked is the live proposal with id, nil when there is none.
func (e *eventProposals) findLocked(id string) *api.EventProposal {
	e.pruneLocked()
	for _, p := range e.list {
		if p.ID == id {
			return p
		}
	}
	return nil
}

// copyOf is a deep copy of p, for a result outside the lock.
func copyOf(p *api.EventProposal) api.EventProposal {
	out := *p
	out.Items = slices.Clone(p.Items)
	return out
}

func newEventProposalID() (string, error) {
	var b [12]byte
	if _, err := rand.Read(b[:]); err != nil {
		return "", err
	}
	return "ep_" + hex.EncodeToString(b[:]), nil
}

func proposalNotFound() error {
	return api.NewError(api.CodeEventProposalNotFound, "no such event proposal")
}

// eventProposalChanged sends notify.eventProposalChanged.
func (b *Backend) eventProposalChanged(id string) {
	if n, ok := b.getNotifier().(api.EventProposalNotifier); ok {
		n.EventProposalChanged(api.EventProposalChangedNotification{ID: id})
	}
}

// EventPropose checks and keeps a proposal; the bridge calls it.
func (s *assistantService) EventPropose(ctx context.Context, p api.AssistantEventProposeParams) (*api.AssistantEventProposeResult, error) {
	b := s.b
	if len(p.Items) == 0 || len(p.Items) > api.MaxEventProposalItems {
		return nil, api.NewError(api.CodeInvalidArgument, "a proposal has 1 to %d events", api.MaxEventProposalItems)
	}
	note, err := cleanProfileText(p.Note, api.MaxEventProposalNote, "note")
	if err != nil {
		return nil, err
	}
	calID := p.CalendarID
	if calID == "" {
		if calID = b.defaultEventCalendar(ctx); calID == "" {
			return nil, api.NewError(api.CodeCalendarNotFound, "no calendar to create events in")
		}
	}
	cal, acc, err := b.requireCalendar(ctx, string(calID))
	if err != nil {
		return nil, err
	}
	if calendarReadOnly(cal) || !acc.Enabled {
		return nil, api.NewError(api.CodeReadOnly, "the calendar does not take new events")
	}
	prefs, _ := b.store.CalendarPreferences(ctx)
	items := make([]api.EventProposalItem, 0, len(p.Items))
	for i, in := range p.Items {
		item, err := proposalItem(in, prefs.DefaultAlertMinutes)
		if err != nil {
			if e, ok := err.(*api.Error); ok {
				return nil, api.NewError(e.Code, "event %d: %s", i+1, e.Message)
			}
			return nil, err
		}
		items = append(items, item)
	}
	id, err := newEventProposalID()
	if err != nil {
		return nil, api.NewError(api.CodeInternalError, "%v", err)
	}
	e := &b.proposals
	now := e.clock().UTC()
	q := &api.EventProposal{ID: id, CreatedAt: now, ExpiresAt: now.Add(api.EventProposalLifetime),
		CalendarID: calID, Note: note, Items: items}
	e.mu.Lock()
	e.pruneLocked()
	e.list = append(e.list, q)
	if over := len(e.list) - api.MaxEventProposals; over > 0 {
		e.list = e.list[over:]
	}
	out := copyOf(q)
	e.mu.Unlock()
	return &api.AssistantEventProposeResult{Proposal: out}, nil
}

// proposalItem checks one proposed event the way event.create would and
// lists its instances: no attendees, video call or attachments, a series
// that ends, at most api.MaxEventProposalOccurrences instances. The
// stored input carries the cleaned texts.
func proposalItem(in api.EventInput, defaultAlert int) (api.EventProposalItem, error) {
	switch {
	case len(in.Attendees) > 0:
		return api.EventProposalItem{}, api.NewError(api.CodeInvalidArgument, "a proposed event has no attendees")
	case in.VideoCall != nil && in.VideoCall.Mode != api.VideoCallNone:
		return api.EventProposalItem{}, api.NewError(api.CodeInvalidArgument, "a proposed event has no video call")
	case len(in.Attachments) > 0:
		return api.EventProposalItem{}, api.NewError(api.CodeInvalidArgument, "a proposed event has no attachments")
	case in.KeepRecurrence:
		return api.EventProposalItem{}, api.NewError(api.CodeInvalidArgument, "keepRecurrence is for event.update")
	case in.Recurrence != nil && in.Recurrence.Until == "" && in.Recurrence.Count == 0:
		return api.EventProposalItem{}, api.NewError(api.CodeInvalidArgument, "a proposed series needs until or count")
	}
	in.VideoCall, in.Attachments, in.Attendees = nil, nil, nil
	ev, err := calendar.FromInput(in, calendar.InputOptions{UID: "proposal", DefaultAlertMinutes: defaultAlert})
	if err != nil {
		return api.EventProposalItem{}, err
	}
	in.Title, in.Location, in.Notes = ev.Title, ev.Location, ev.Notes
	limit := api.MaxEventProposalOccurrences + 1
	far := time.Date(9999, 1, 1, 0, 0, 0, 0, time.UTC)
	occs, _, err := calendar.Occurrences(calendar.Object{Master: &ev}, calendar.Window{From: ev.Start.Add(-48 * time.Hour), To: far}, time.UTC, limit)
	if err != nil {
		return api.EventProposalItem{}, api.NewError(api.CodeInvalidArgument, "recurrence not supported")
	}
	if len(occs) > api.MaxEventProposalOccurrences {
		return api.EventProposalItem{}, api.NewError(api.CodeInvalidArgument, "a proposed series has more than %d instances", api.MaxEventProposalOccurrences)
	}
	item := api.EventProposalItem{Event: in, State: api.ProposalItemPending, Occurrences: make([]api.EventProposalOccurrence, 0, len(occs))}
	for _, o := range occs {
		if o.AllDay {
			item.Occurrences = append(item.Occurrences, api.EventProposalOccurrence{
				StartDate: api.Date(o.Start.Format(time.DateOnly)), EndDate: api.Date(o.End.Format(time.DateOnly))})
			continue
		}
		start, end := o.Start.UTC(), o.End.UTC()
		item.Occurrences = append(item.Occurrences, api.EventProposalOccurrence{Start: &start, End: &end})
	}
	return item, nil
}

// defaultEventCalendar is where a proposal without a calendar goes: the
// first writable events calendar that is its account's default, else the
// first writable one ("" when there is none).
func (b *Backend) defaultEventCalendar(ctx context.Context) api.CalendarID {
	targets := b.invitationTargets(ctx, store.Account{}, nil)
	for _, t := range targets {
		if t.IsDefault {
			return t.CalendarID
		}
	}
	if len(targets) > 0 {
		return targets[0].CalendarID
	}
	return ""
}

func (s *assistantService) EventProposalGet(_ context.Context, p api.AssistantEventProposalGetParams) (*api.AssistantEventProposalGetResult, error) {
	e := &s.b.proposals
	e.mu.Lock()
	defer e.mu.Unlock()
	q := e.findLocked(p.ID)
	if q == nil {
		return nil, proposalNotFound()
	}
	return &api.AssistantEventProposalGetResult{Proposal: copyOf(q)}, nil
}

// openItem reports whether the user can still act on an item.
func openItem(st api.EventProposalItemState) bool {
	return st == api.ProposalItemPending || st == api.ProposalItemFailed
}

// EventProposalResolve accepts, dismisses or marks as edited the open
// items it names (all open items when it names none). Accepting creates
// the events one by one through event.create; an item that fails keeps
// its error and stays open.
func (s *assistantService) EventProposalResolve(ctx context.Context, p api.AssistantEventProposalResolveParams) (*api.AssistantEventProposalResolveResult, error) {
	b := s.b
	switch p.Action {
	case api.ProposalAccept, api.ProposalDismiss, api.ProposalEdited:
	default:
		return nil, api.NewError(api.CodeInvalidArgument, "unknown action %q", p.Action)
	}
	e := &b.proposals
	e.mu.Lock()
	q := e.findLocked(p.ID)
	if q == nil {
		e.mu.Unlock()
		return nil, proposalNotFound()
	}
	idx := p.Items
	if idx == nil {
		for i := range q.Items {
			idx = append(idx, i)
		}
	}
	for _, i := range idx {
		if i < 0 || i >= len(q.Items) {
			e.mu.Unlock()
			return nil, api.NewError(api.CodeInvalidArgument, "no item %d", i)
		}
	}
	var todo []int
	for _, i := range idx {
		if openItem(q.Items[i].State) && !slices.Contains(todo, i) {
			todo = append(todo, i)
		}
	}
	if p.Action != api.ProposalAccept {
		st := api.ProposalItemDismissed
		if p.Action == api.ProposalEdited {
			st = api.ProposalItemEdited
		}
		for _, i := range todo {
			q.Items[i].State, q.Items[i].Error = st, nil
		}
		out := copyOf(q)
		e.mu.Unlock()
		if len(todo) > 0 {
			b.eventProposalChanged(q.ID)
		}
		return &api.AssistantEventProposalResolveResult{Proposal: out}, nil
	}
	if p.CalendarID != "" {
		q.CalendarID = p.CalendarID
	}
	calID := q.CalendarID
	inputs := make([]api.EventInput, len(todo))
	for n, i := range todo {
		q.Items[i].State, q.Items[i].Error = api.ProposalItemCreating, nil
		inputs[n] = q.Items[i].Event
	}
	e.mu.Unlock()
	if len(todo) > 0 {
		b.eventProposalChanged(q.ID)
	}

	type outcome struct {
		res *api.EventCreateResult
		err error
	}
	results := make([]outcome, len(todo))
	for n := range todo {
		res, err := b.Events().Create(ctx, api.EventCreateParams{CalendarID: calID, Event: inputs[n]})
		results[n] = outcome{res, err}
	}

	e.mu.Lock()
	// The proposal may have gone (expired, pushed out) meanwhile: the
	// events exist either way, the result still says so.
	live := e.findLocked(q.ID)
	target := q
	if live != nil {
		target = live
	}
	for n, i := range todo {
		it := &target.Items[i]
		if r := results[n]; r.err == nil {
			it.State, it.EventID, it.ExcludedFailed = api.ProposalItemCreated, r.res.Event.EventID, r.res.ExcludedFailed
		} else {
			it.State = api.ProposalItemFailed
			it.Error = &api.EventProposalError{Code: apiCode(r.err), Message: errorMessage(r.err)}
		}
	}
	out := copyOf(target)
	e.mu.Unlock()
	if len(todo) > 0 {
		b.eventProposalChanged(q.ID)
	}
	return &api.AssistantEventProposalResolveResult{Proposal: out}, nil
}

// errorMessage is an error's technical English message.
func errorMessage(err error) string {
	if e, ok := err.(*api.Error); ok {
		return e.Message
	}
	return err.Error()
}
