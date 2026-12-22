// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package assistantpanel

import (
	"context"
	"errors"
	"log/slog"
	"slices"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
)

// The application's copy of the task proposals its panels show (U17,
// docs/api.md §4.18, docs/plans/tasks.md): a card in a panel's transcript
// (ContentTaskProposal) names a proposal by id; the store reads it from
// the daemon (assistant.taskProposalGet) when a card first shows, again on
// notify.taskProposalChanged, and sends the user's Add, Dismiss and the
// editor's save (assistant.taskProposalResolve). One per application.
// EventProposalStore is its model; the phases are the same.

// taskProposalTimeout bounds a read; an accept waits taskProposalAddTimeout
// per task as well (the daemon creates them one by one, each server-first).
const (
	taskProposalTimeout    = 15 * time.Second
	taskProposalAddTimeout = 30 * time.Second
)

// The first line of the bridge's propose_task result (mcpbridge
// tools_tasks.go): "task proposal tp_… is pending: …".
const (
	taskProposalHead = "task proposal "
	taskProposalTail = " is pending:"
)

// ParseTaskProposalResult is the proposal id of a propose_task result the
// bridge wrote; false for anything else (a failed call's text, the
// model's words).
func ParseTaskProposalResult(text string) (string, bool) {
	line, _, _ := strings.Cut(text, "\n")
	rest, ok := strings.CutPrefix(line, taskProposalHead)
	if !ok {
		return "", false
	}
	id, rest, ok := strings.Cut(rest, taskProposalTail)
	if !ok || !taskProposalID(id) || (rest != "" && rest[0] != ' ') {
		return "", false
	}
	return id, true
}

// taskProposalID: 1 to 64 ASCII letters, digits, "_" or "-".
func taskProposalID(s string) bool {
	if s == "" || len(s) > 64 {
		return false
	}
	for _, r := range s {
		if !(r >= 'a' && r <= 'z' || r >= 'A' && r <= 'Z' || r >= '0' && r <= '9' || r == '_' || r == '-') {
			return false
		}
	}
	return true
}

// TaskProposalStore holds the task proposals the panels show. Main loop
// only: every method and OnChange run on it.
type TaskProposalStore struct {
	// OnChange: the proposal with that id changed (read, resolved, its
	// list chosen); cards showing it redraw.
	OnChange func(id string)

	caller ProfileCaller
	loop   Loop
	log    *slog.Logger
	items  map[string]*taskProposalEntry
}

type taskProposalEntry struct {
	phase    ProposalPhase
	proposal api.TaskProposal
	// list is the user's choice on the card ("" = the proposal's).
	list    api.TaskListID
	gen     int
	reading bool
}

// NewTaskProposalStore is an empty store.
func NewTaskProposalStore(caller ProfileCaller, loop Loop, log *slog.Logger) *TaskProposalStore {
	if log == nil {
		log = slog.New(slog.DiscardHandler)
	}
	return &TaskProposalStore{caller: caller, loop: loop, log: log, items: map[string]*taskProposalEntry{}}
}

// Proposal is the proposal with id and its phase; a proposal the store
// has not read yet is read now (Loading until it arrives).
func (s *TaskProposalStore) Proposal(id string) (api.TaskProposal, ProposalPhase) {
	e := s.entry(id)
	if e.phase == ProposalLoading && !e.reading {
		s.read(id)
	}
	return e.proposal, e.phase
}

// List is the list the card shows chosen: the user's choice, else the
// proposal's.
func (s *TaskProposalStore) List(id string) api.TaskListID {
	e := s.entry(id)
	if e.list != "" {
		return e.list
	}
	return e.proposal.ListID
}

// SetList is the card's list popup.
func (s *TaskProposalStore) SetList(id string, list api.TaskListID) {
	e := s.entry(id)
	if list == s.List(id) {
		return
	}
	e.list = list
	s.changed(id)
}

// Changed is notify.taskProposalChanged: a proposal the store holds is
// read again.
func (s *TaskProposalStore) Changed(id string) {
	if e, ok := s.items[id]; ok && e.phase != ProposalMissing {
		s.read(id)
	}
}

// Add is the card's Add button: the open items (all, or those of items)
// go into the chosen list. The items show Adding… at once; done gets the
// daemon's error (nil also when some tasks failed: their items say why).
func (s *TaskProposalStore) Add(id string, items []int, done func(error)) {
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
	s.resolve(id, api.AssistantTaskProposalResolveParams{ID: id, Action: api.ProposalAccept, Items: items, ListID: s.List(id)},
		taskProposalTimeout+time.Duration(n)*taskProposalAddTimeout, done)
}

// Dismiss is the card's Dismiss button: every open item goes.
func (s *TaskProposalStore) Dismiss(id string, done func(error)) {
	s.resolve(id, api.AssistantTaskProposalResolveParams{ID: id, Action: api.ProposalDismiss}, taskProposalTimeout, done)
}

// Edited marks item index as created in the task editor (the editor
// opened from the card's Edit… saved it).
func (s *TaskProposalStore) Edited(id string, index int, done func(error)) {
	s.resolve(id, api.AssistantTaskProposalResolveParams{ID: id, Action: api.ProposalEdited, Items: []int{index}}, taskProposalTimeout, done)
}

func (s *TaskProposalStore) entry(id string) *taskProposalEntry {
	e, ok := s.items[id]
	if !ok {
		e = &taskProposalEntry{}
		s.items[id] = e
	}
	return e
}

func (s *TaskProposalStore) read(id string) {
	e := s.entry(id)
	e.gen++
	e.reading = true
	my := e.gen
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), taskProposalTimeout)
		defer cancel()
		var res api.AssistantTaskProposalGetResult
		err := s.caller.Call(ctx, api.MethodAssistantTaskProposalGet, api.AssistantTaskProposalGetParams{ID: id}, &res)
		s.loop.Post(func() {
			e := s.entry(id)
			if my != e.gen {
				return
			}
			e.reading = false
			switch {
			case err == nil:
				e.phase, e.proposal = ProposalReady, res.Proposal
			case taskProposalGone(err):
				e.phase = ProposalMissing
			default:
				s.log.Info("task proposal: read", "err", err)
				return
			}
			s.changed(id)
		})
	}()
}

func (s *TaskProposalStore) resolve(id string, p api.AssistantTaskProposalResolveParams, timeout time.Duration, done func(error)) {
	e := s.entry(id)
	e.gen++
	my := e.gen
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), timeout)
		defer cancel()
		var res api.AssistantTaskProposalResolveResult
		err := s.caller.Call(ctx, api.MethodAssistantTaskProposalResolve, p, &res)
		s.loop.Post(func() {
			e := s.entry(id)
			switch {
			case err == nil && my == e.gen:
				e.phase, e.proposal = ProposalReady, res.Proposal
				s.changed(id)
			case taskProposalGone(err):
				e.phase = ProposalMissing
				s.changed(id)
			case err != nil:
				s.read(id)
			}
			if done != nil {
				done(err)
			}
		})
	}()
}

func (s *TaskProposalStore) changed(id string) {
	if s.OnChange != nil {
		s.OnChange(id)
	}
}

// taskProposalGone is the error of a proposal the daemon does not have, or
// of a daemon without task proposals.
func taskProposalGone(err error) bool {
	var e *api.Error
	return errors.As(err, &e) && (e.Code == api.CodeTaskProposalNotFound || e.Code == api.CodeMethodNotFound || e.Code == api.CodeNotImplemented)
}
