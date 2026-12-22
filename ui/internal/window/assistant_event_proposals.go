// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"maps"
	"slices"

	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/client"
)

// The event proposals of the assistant panels' cards (docs/api.md §4.18,
// docs/plans/assistant-event-proposals.md): one store for the
// application (assistantpanel.EventProposalStore), so two windows show
// the same state; it reads a proposal when a card first shows and again
// on notify.eventProposalChanged. macOS AppState.eventProposals.

// eventProposalState is the Assistant's part for the event proposals.
type eventProposalState struct {
	store     *assistantpanel.EventProposalStore
	observers map[int]func()
	nextID    int
}

// AttachEventProposals makes the application's event proposal store over
// rpc, once (main.go, next to AttachProfile).
func (a *Assistant) AttachEventProposals(rpc *client.Client) *assistantpanel.EventProposalStore {
	// The task proposals' store comes with it (main.go is left as is).
	a.AttachTaskProposals(rpc)
	if a.proposals.store != nil {
		return a.proposals.store
	}
	s := assistantpanel.NewEventProposalStore(rpc, glibLoop{}, a.log.With("part", "event proposals"))
	s.OnChange = func(string) { a.eventProposalsChanged() }
	a.proposals.store = s
	return s
}

// EventProposalStore is the application's store; nil before
// AttachEventProposals (and for a nil Assistant).
func (a *Assistant) EventProposalStore() *assistantpanel.EventProposalStore {
	if a == nil {
		return nil
	}
	return a.proposals.store
}

// EventProposalChanged is notify.eventProposalChanged.
func (a *Assistant) EventProposalChanged(id string) {
	if s := a.EventProposalStore(); s != nil {
		s.Changed(id)
	}
}

// OnEventProposalChange calls f after every change of the store, until
// the returned function is called.
func (a *Assistant) OnEventProposalChange(f func()) (remove func()) {
	if a.proposals.observers == nil {
		a.proposals.observers = map[int]func(){}
	}
	id := a.proposals.nextID
	a.proposals.nextID++
	a.proposals.observers[id] = f
	return func() { delete(a.proposals.observers, id) }
}

func (a *Assistant) eventProposalsChanged() {
	fs := make([]func(), 0, len(a.proposals.observers))
	for _, id := range slices.Sorted(maps.Keys(a.proposals.observers)) {
		fs = append(fs, a.proposals.observers[id])
	}
	for _, f := range fs {
		f()
	}
}
