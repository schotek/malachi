// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"maps"
	"slices"

	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/client"
)

// The task proposals of the assistant panels' cards (docs/api.md §4.18,
// docs/plans/tasks.md U17): one store for the application
// (assistantpanel.TaskProposalStore), read when a card first shows and
// again on notify.taskProposalChanged. The event proposals
// (assistant_event_proposals.go) are its model.

// taskProposalState is the Assistant's part for the task proposals.
type taskProposalState struct {
	store     *assistantpanel.TaskProposalStore
	observers map[int]func()
	nextID    int
}

// AttachTaskProposals makes the application's task proposal store over
// rpc, once (main.go, next to AttachEventProposals).
func (a *Assistant) AttachTaskProposals(rpc *client.Client) *assistantpanel.TaskProposalStore {
	if a.taskProposals.store != nil {
		return a.taskProposals.store
	}
	s := assistantpanel.NewTaskProposalStore(rpc, glibLoop{}, a.log.With("part", "task proposals"))
	s.OnChange = func(string) { a.taskProposalsChanged() }
	a.taskProposals.store = s
	return s
}

// TaskProposalStore is the application's store; nil before
// AttachTaskProposals (and for a nil Assistant).
func (a *Assistant) TaskProposalStore() *assistantpanel.TaskProposalStore {
	if a == nil {
		return nil
	}
	return a.taskProposals.store
}

// TaskProposalChanged is notify.taskProposalChanged.
func (a *Assistant) TaskProposalChanged(id string) {
	if s := a.TaskProposalStore(); s != nil {
		s.Changed(id)
	}
}

// OnTaskProposalChange calls f after every change of the store, until
// the returned function is called.
func (a *Assistant) OnTaskProposalChange(f func()) (remove func()) {
	if a.taskProposals.observers == nil {
		a.taskProposals.observers = map[int]func(){}
	}
	id := a.taskProposals.nextID
	a.taskProposals.nextID++
	a.taskProposals.observers[id] = f
	return func() { delete(a.taskProposals.observers, id) }
}

func (a *Assistant) taskProposalsChanged() {
	fs := make([]func(), 0, len(a.taskProposals.observers))
	for _, id := range slices.Sorted(maps.Keys(a.taskProposals.observers)) {
		fs = append(fs, a.taskProposals.observers[id])
	}
	for _, f := range fs {
		f()
	}
}
