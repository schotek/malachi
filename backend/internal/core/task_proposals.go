// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package core

import (
	"context"
	"crypto/rand"
	"encoding/hex"
	"errors"
	"slices"
	"sync"
	"time"

	"github.com/schotek/malachi/backend/internal/board"
	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/pkg/api"
)

// Tasks an assistant proposed (docs/api.md §4.18 "Tasks an assistant
// proposed", docs/plans/tasks.md U17). The bridge's propose_task stores a
// proposal here; the app's panel shows it as a card and the user adds,
// edits or dismisses it. As the event proposals (event_proposals.go):
// in memory only, at most api.MaxTaskProposals, each for
// api.TaskProposalLifetime, gone with the daemon, their content never
// logged. A due date may carry the sentence of a stored message it comes
// from, checked verbatim as a board deadline's quote.

// taskProposals is the store of the proposals. The zero value is ready.
type taskProposals struct {
	mu   sync.Mutex
	list []*api.TaskProposal // oldest first
	// now is the clock (nil = time.Now); tests set it.
	now func() time.Time
}

func (e *taskProposals) clock() time.Time {
	if e.now != nil {
		return e.now()
	}
	return time.Now()
}

// pruneLocked drops expired proposals.
func (e *taskProposals) pruneLocked() {
	now := e.clock()
	e.list = slices.DeleteFunc(e.list, func(p *api.TaskProposal) bool { return !now.Before(p.ExpiresAt) })
}

// findLocked is the live proposal with id, nil when there is none.
func (e *taskProposals) findLocked(id string) *api.TaskProposal {
	e.pruneLocked()
	for _, p := range e.list {
		if p.ID == id {
			return p
		}
	}
	return nil
}

// copyTaskProposal is a copy of p for a result outside the lock. The
// pointers of an item's input are never written after the proposal is
// made, so they are shared.
func copyTaskProposal(p *api.TaskProposal) api.TaskProposal {
	out := *p
	out.Items = slices.Clone(p.Items)
	return out
}

func newTaskProposalID() (string, error) {
	var b [12]byte
	if _, err := rand.Read(b[:]); err != nil {
		return "", err
	}
	return "tp_" + hex.EncodeToString(b[:]), nil
}

func taskProposalNotFound() error {
	return api.NewError(api.CodeTaskProposalNotFound, "no such task proposal")
}

// taskProposalChanged sends notify.taskProposalChanged.
func (b *Backend) taskProposalChanged(id string) {
	if n, ok := b.getNotifier().(api.TasksNotifier); ok {
		n.TaskProposalChanged(api.TaskProposalChangedNotification{ID: id})
	}
}

// TaskPropose checks and keeps a proposal; the bridge calls it.
func (s *assistantService) TaskPropose(ctx context.Context, p api.AssistantTaskProposeParams) (*api.AssistantTaskProposeResult, error) {
	b := s.b
	if len(p.Items) == 0 || len(p.Items) > api.MaxTaskProposalItems {
		return nil, api.NewError(api.CodeInvalidArgument, "a proposal has 1 to %d tasks", api.MaxTaskProposalItems)
	}
	note, err := cleanProfileText(p.Note, api.MaxTaskProposalNote, "note")
	if err != nil {
		return nil, err
	}
	var l store.TaskList
	if p.ListID == "" {
		l, err = b.store.DefaultTaskList(ctx)
	} else {
		l, err = b.store.GetTaskList(ctx, string(p.ListID))
	}
	if errors.Is(err, store.ErrNotFound) {
		return nil, taskListNotFound()
	}
	if err != nil {
		return nil, taskStorageErr(err)
	}
	if err := writableList(l); err != nil {
		return nil, err
	}
	features := localFeatures
	if l.Kind != api.TaskListKindLocal {
		// A list whose source cannot take a task now is refused as
		// task.create would refuse it.
		w, err := b.serverWriteOf(ctx, l)
		if err != nil {
			return nil, err
		}
		features = w.prov.Features(l)
	}
	items := make([]api.TaskProposalItem, 0, len(p.Items))
	for i, in := range p.Items {
		task, err := cleanTaskInput(in.Task, true, features)
		if err != nil {
			return nil, itemErr(i, err)
		}
		item := api.TaskProposalItem{Task: task, State: api.ProposalItemPending}
		if err := b.checkTaskProposalSource(ctx, in, &item); err != nil {
			return nil, itemErr(i, err)
		}
		items = append(items, item)
	}
	id, err := newTaskProposalID()
	if err != nil {
		return nil, api.NewError(api.CodeInternalError, "%v", err)
	}
	e := &b.taskProposals
	now := e.clock().UTC()
	q := &api.TaskProposal{ID: id, CreatedAt: now, ExpiresAt: now.Add(api.TaskProposalLifetime),
		ListID: api.TaskListID(l.ID), Note: note, Items: items}
	e.mu.Lock()
	e.pruneLocked()
	e.list = append(e.list, q)
	if over := len(e.list) - api.MaxTaskProposals; over > 0 {
		e.list = e.list[over:]
	}
	out := copyTaskProposal(q)
	e.mu.Unlock()
	return &api.AssistantTaskProposeResult{Proposal: out}, nil
}

// itemErr names the item an error of its check belongs to; the code and
// the data stay.
func itemErr(i int, err error) error {
	var e *api.Error
	if errors.As(err, &e) {
		out := api.NewError(e.Code, "task %d: %s", i+1, e.Message)
		out.Data = e.Data
		return out
	}
	return err
}

// checkTaskProposalSource checks an item's message and quote and keeps
// them on item: the message must be stored (as task.create's link), and
// a quote needs the message and a due date and must be found verbatim in
// the message's stored text (board.QuoteIn, as a board deadline's quote).
func (b *Backend) checkTaskProposalSource(ctx context.Context, in api.TaskProposalInput, item *api.TaskProposalItem) error {
	if in.Message == nil {
		if in.Quote != "" {
			return api.NewError(api.CodeInvalidArgument, "a quote needs its message")
		}
		return nil
	}
	if _, err := b.taskMessageLink(ctx, *in.Message); err != nil {
		return err
	}
	ref := api.MessageRef{AccountID: in.Message.AccountID, MessageID: in.Message.MessageID}
	item.Message = &ref
	if in.Quote == "" {
		return nil
	}
	if item.Task.Due == nil || item.Task.Due.Date == "" {
		return api.NewError(api.CodeInvalidArgument, "a quote needs a due date")
	}
	quote, ok := board.CleanQuote(in.Quote)
	if !ok {
		return api.NewError(api.CodeInvalidArgument, "the quote must be %d..%d bytes with %d characters that are not spaces",
			api.MinBoardQuoteBytes, api.MaxBoardQuoteBytes, api.MinBoardQuoteChars)
	}
	text, _, _, err := b.store.GetMessageText(ctx, string(ref.AccountID), string(ref.MessageID))
	if err != nil && !errors.Is(err, store.ErrNotFound) {
		return taskStorageErr(err)
	}
	// The quote as sent (a URL in it matches the same URL in the text);
	// the cleaned one is what the item keeps.
	if !board.QuoteIn(text, in.Quote) {
		return boardQuoteNotFound(api.QuoteFieldDue)
	}
	item.Quote = quote
	return nil
}

func (s *assistantService) TaskProposalGet(_ context.Context, p api.AssistantTaskProposalGetParams) (*api.AssistantTaskProposalGetResult, error) {
	e := &s.b.taskProposals
	e.mu.Lock()
	defer e.mu.Unlock()
	q := e.findLocked(p.ID)
	if q == nil {
		return nil, taskProposalNotFound()
	}
	return &api.AssistantTaskProposalGetResult{Proposal: copyTaskProposal(q)}, nil
}

// TaskProposalResolve accepts, dismisses or marks as edited the open
// items it names (all open items when it names none). Accepting creates
// the tasks one by one through task.create, each linked to its message;
// an item that fails keeps its error and stays open.
func (s *assistantService) TaskProposalResolve(ctx context.Context, p api.AssistantTaskProposalResolveParams) (*api.AssistantTaskProposalResolveResult, error) {
	b := s.b
	switch p.Action {
	case api.ProposalAccept, api.ProposalDismiss, api.ProposalEdited:
	default:
		return nil, api.NewError(api.CodeInvalidArgument, "unknown action %q", p.Action)
	}
	e := &b.taskProposals
	e.mu.Lock()
	q := e.findLocked(p.ID)
	if q == nil {
		e.mu.Unlock()
		return nil, taskProposalNotFound()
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
		out := copyTaskProposal(q)
		e.mu.Unlock()
		if len(todo) > 0 {
			b.taskProposalChanged(q.ID)
		}
		return &api.AssistantTaskProposalResolveResult{Proposal: out}, nil
	}
	if p.ListID != "" {
		q.ListID = p.ListID
	}
	listID := q.ListID
	inputs := make([]api.TaskCreateParams, len(todo))
	for n, i := range todo {
		q.Items[i].State, q.Items[i].Error = api.ProposalItemCreating, nil
		inputs[n] = api.TaskCreateParams{ListID: listID, Task: q.Items[i].Task, Message: q.Items[i].Message}
	}
	e.mu.Unlock()
	if len(todo) > 0 {
		b.taskProposalChanged(q.ID)
	}

	type outcome struct {
		res *api.TaskCreateResult
		err error
	}
	results := make([]outcome, len(todo))
	for n := range todo {
		// task.create checks the list (missing, read only, its source)
		// and the input against that list's features again: the user may
		// have chosen another list on the card.
		res, err := b.Tasks().CreateTask(ctx, inputs[n])
		results[n] = outcome{res, err}
	}

	e.mu.Lock()
	// The proposal may have gone (expired, pushed out) meanwhile: the
	// tasks exist either way, the result still says so.
	live := e.findLocked(q.ID)
	target := q
	if live != nil {
		target = live
	}
	for n, i := range todo {
		it := &target.Items[i]
		if r := results[n]; r.err == nil {
			it.State, it.TaskID = api.ProposalItemCreated, r.res.Task.ID
		} else {
			it.State = api.ProposalItemFailed
			it.Error = &api.EventProposalError{Code: apiCode(r.err), Message: errorMessage(r.err)}
		}
	}
	out := copyTaskProposal(target)
	e.mu.Unlock()
	if len(todo) > 0 {
		b.taskProposalChanged(q.ID)
	}
	return &api.AssistantTaskProposalResolveResult{Proposal: out}, nil
}
