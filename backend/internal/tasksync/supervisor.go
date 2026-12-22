// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package tasksync

import (
	"context"
	"errors"
	"log/slog"
	"math/rand/v2"
	"slices"
	"sync"
	"time"

	"github.com/schotek/malachi/backend/internal/calendar"
	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/pkg/api"
)

// Cadence.
const (
	// Interval is the time between two passes of an account.
	Interval   = 15 * time.Minute
	backoffMin = 30 * time.Second
	backoffMax = time.Hour
)

// State is the state of an account's syncer.
type State struct {
	Status   api.TaskSyncStatus
	Error    *api.Error // the last failure, nil after a good pass
	LastSync time.Time  // the end of the last good pass
}

// ErrNoSource: no provider is registered for the account's kind (writes
// to its lists cannot go anywhere).
var ErrNoSource = api.NewError(api.CodeUnavailable, "tasksync: no task source for this account")

// Options wire the engine to the daemon. Store is required.
type Options struct {
	Store *store.Store
	// Providers makes the source of an account; asked when the syncer
	// starts and again after an account-wide failure. nil, or nil for a
	// kind, = no source: Start does nothing and ProviderFor answers
	// ErrNoSource. An *api.Error (authRequired, tasksConsentRequired, …)
	// is the account's state until the next attempt.
	Providers func(ctx context.Context, a store.Account) (Provider, error)
	// Has says whether the engine synchronises the account (nil =
	// HasTasks).
	Has func(a store.Account) bool
	// Changed is told which lists of an account changed (contents, list,
	// visibility); core coalesces it into notify.tasksChanged. nil =
	// nobody.
	Changed func(accountID string, listIDs []string)
	Log     *slog.Logger
	// Backoff overrides the retry delay after the attempt-th failure in a
	// row (nil = 30 s doubling to 1 h, ±10 % jitter).
	Backoff func(attempt int) time.Duration
	// Interval overrides the time between passes (0 = Interval).
	Interval time.Duration
}

// HasTasks reports whether an account's tasks are synchronised: an
// enabled graph or caldav account with TasksConfig resolved on.
func HasTasks(a store.Account) bool {
	return a.Enabled && TasksOn(a.Config)
}

// TasksOn reports whether a configuration has its tasks on.
func TasksOn(c api.AccountConfig) bool {
	switch k := c.Protocol(); k {
	case api.AccountGraph, api.AccountCalDAV:
		return c.Tasks.TasksOn(k)
	}
	return false
}

// ListKind is the kind of the lists of an account of kind k ("" when it
// has none).
func ListKind(k api.AccountKind) api.TaskListKind {
	switch k {
	case api.AccountGraph:
		return api.TaskListKindGraph
	case api.AccountCalDAV:
		return api.TaskListKindCalDAV
	}
	return ""
}

// Supervisor owns one syncer per account with tasks. Its methods are safe
// from any goroutine; syncers start once Run is called (Start before Run
// is queued).
type Supervisor struct {
	opts Options
	log  *slog.Logger

	mu      sync.Mutex
	ctx     context.Context
	running bool
	stopped bool
	entries map[string]*entry
	queued  []store.Account
	wg      sync.WaitGroup
}

type entry struct {
	syncer *syncer
	cancel context.CancelFunc
	done   chan struct{}
}

// New prepares a supervisor.
func New(opts Options) *Supervisor {
	if opts.Log == nil {
		opts.Log = slog.New(slog.DiscardHandler)
	}
	if opts.Interval <= 0 {
		opts.Interval = Interval
	}
	if opts.Has == nil {
		opts.Has = HasTasks
	}
	return &Supervisor{opts: opts, log: opts.Log.With("component", "tasksync"), entries: map[string]*entry{}}
}

// Run serves until ctx is cancelled, then stops every syncer. A second,
// concurrent Run only waits for its ctx.
func (sv *Supervisor) Run(ctx context.Context) {
	sv.mu.Lock()
	if sv.running || sv.stopped {
		sv.mu.Unlock()
		<-ctx.Done()
		return
	}
	sv.running = true
	sv.ctx = ctx
	queued := sv.queued
	sv.queued = nil
	sv.mu.Unlock()
	for _, a := range queued {
		sv.Start(a)
	}
	<-ctx.Done()
	sv.mu.Lock()
	sv.stopped = true
	entries := sv.entries
	sv.entries = map[string]*entry{}
	sv.mu.Unlock()
	for _, e := range entries {
		e.cancel()
	}
	sv.wg.Wait()
}

// Start begins synchronising the account's task lists; a no-op for an
// account without tasks, without a source and for a running one.
func (sv *Supervisor) Start(a store.Account) {
	if !sv.opts.Has(a) || sv.opts.Providers == nil {
		return
	}
	sv.mu.Lock()
	defer sv.mu.Unlock()
	if sv.stopped {
		return
	}
	if sv.ctx == nil {
		if !slices.ContainsFunc(sv.queued, func(q store.Account) bool { return q.ID == a.ID }) {
			sv.queued = append(sv.queued, a)
		}
		return
	}
	if _, ok := sv.entries[a.ID]; ok {
		return
	}
	ctx, cancel := context.WithCancel(sv.ctx)
	s := newSyncer(sv, a)
	e := &entry{syncer: s, cancel: cancel, done: make(chan struct{})}
	sv.entries[a.ID] = e
	sv.wg.Add(1)
	go func() {
		defer sv.wg.Done()
		defer close(e.done)
		s.run(ctx)
	}()
}

// Stop ends the account's syncer and waits for it. The stored rows stay
// (removing them is core's: store.DeleteTaskListsOfAccount).
func (sv *Supervisor) Stop(accountID string) {
	sv.mu.Lock()
	e, ok := sv.entries[accountID]
	delete(sv.entries, accountID)
	sv.queued = slices.DeleteFunc(sv.queued, func(q store.Account) bool { return q.ID == accountID })
	sv.mu.Unlock()
	if ok {
		e.cancel()
		<-e.done
	}
}

// Restart applies a changed configuration: Stop followed by Start.
func (sv *Supervisor) Restart(a store.Account) {
	sv.Stop(a.ID)
	sv.Start(a)
}

// SyncNow asks for a pass of the account ("" = every account) now; false
// when the account has no running syncer.
func (sv *Supervisor) SyncNow(accountID string) bool {
	if accountID == "" {
		for _, e := range sv.snapshot() {
			e.syncer.request()
		}
		return true
	}
	e, ok := sv.entry(accountID)
	if ok {
		e.syncer.request()
	}
	return ok
}

// State returns the state of a running syncer.
func (sv *Supervisor) State(accountID string) (State, bool) {
	e, ok := sv.entry(accountID)
	if !ok {
		return State{}, false
	}
	return e.syncer.State(), true
}

// ProviderFor is the running syncer's provider, else a new one from
// Options.Providers; ErrNoSource without one.
func (sv *Supervisor) ProviderFor(ctx context.Context, a store.Account) (Provider, error) {
	if e, ok := sv.entry(a.ID); ok {
		if p, ok := e.syncer.provider(); ok {
			return p, nil
		}
	}
	if sv.opts.Providers == nil {
		return nil, ErrNoSource
	}
	p, err := sv.opts.Providers(ctx, a)
	if err != nil {
		return nil, err
	}
	if p == nil {
		return nil, ErrNoSource
	}
	return p, nil
}

func (sv *Supervisor) entry(accountID string) (*entry, bool) {
	sv.mu.Lock()
	defer sv.mu.Unlock()
	e, ok := sv.entries[accountID]
	return e, ok
}

func (sv *Supervisor) snapshot() []*entry {
	sv.mu.Lock()
	defer sv.mu.Unlock()
	out := make([]*entry, 0, len(sv.entries))
	for _, e := range sv.entries {
		out = append(out, e)
	}
	return out
}

func (sv *Supervisor) changed(accountID string, listIDs []string) {
	if len(listIDs) > 0 && sv.opts.Changed != nil {
		sv.opts.Changed(accountID, listIDs)
	}
}

// --- the syncer --------------------------------------------------------------

type syncer struct {
	sv      *Supervisor
	account store.Account
	log     *slog.Logger
	wake    chan struct{}

	mu    sync.Mutex
	state State
	prov  Provider
}

func newSyncer(sv *Supervisor, a store.Account) *syncer {
	return &syncer{sv: sv, account: a, log: sv.log.With("account", a.ID), wake: make(chan struct{}, 1),
		state: State{Status: api.TaskSyncIdle}}
}

func (s *syncer) State() State {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.state
}

func (s *syncer) provider() (Provider, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.prov, s.prov != nil
}

func (s *syncer) request() {
	select {
	case s.wake <- struct{}{}:
	default:
	}
}

func (s *syncer) run(ctx context.Context) {
	attempt := 0
	for ctx.Err() == nil {
		err := s.ensureProvider(ctx)
		if err == nil {
			err = s.pass(ctx)
		}
		if ctx.Err() != nil {
			return
		}
		if err != nil {
			s.fail(err)
			s.sleep(ctx, backoffDelay(s.sv.opts.Backoff, attempt))
			attempt++
			continue
		}
		attempt = 0
		s.sleep(ctx, s.sv.opts.Interval)
	}
}

func (s *syncer) sleep(ctx context.Context, d time.Duration) {
	t := time.NewTimer(d)
	defer t.Stop()
	select {
	case <-ctx.Done():
	case <-s.wake:
	case <-t.C:
	}
}

func backoffDelay(override func(int) time.Duration, attempt int) time.Duration {
	if override != nil {
		return override(attempt)
	}
	d := backoffMin
	for i := 0; i < attempt && d < backoffMax; i++ {
		d *= 2
	}
	d = min(d, backoffMax)
	return time.Duration(float64(d) * (1 + (rand.Float64()*2-1)*0.1))
}

func (s *syncer) ensureProvider(ctx context.Context) error {
	if _, ok := s.provider(); ok {
		return nil
	}
	p, err := s.sv.ProviderFor(ctx, s.account)
	if err != nil {
		return err
	}
	s.mu.Lock()
	s.prov = p
	s.mu.Unlock()
	return nil
}

// StatusOf classifies an error of a source.
func StatusOf(err error) (api.TaskSyncStatus, *api.Error) {
	var ae *api.Error
	if !errors.As(err, &ae) {
		ae = api.NewError(api.CodeStorageError, "tasksync: %s", calendar.CleanLine(err.Error(), 200))
	}
	switch ae.Code {
	case api.CodeOffline, api.CodeNetworkError, api.CodeServerTimeout, api.CodeTLSError:
		return api.TaskSyncOffline, ae
	case api.CodeAuthFailed, api.CodeAuthRequired:
		return api.TaskSyncAuthRequired, ae
	case api.CodeTasksConsentRequired:
		return api.TaskSyncConsentRequired, ae
	case api.CodeUnavailable:
		return api.TaskSyncUnavailable, ae
	}
	return api.TaskSyncError, ae
}

func (s *syncer) fail(err error) {
	if errors.Is(err, context.Canceled) {
		return
	}
	status, ae := StatusOf(err)
	if ae.Code == api.CodeCancelled {
		return
	}
	s.log.Warn("tasks sync failed", "status", status, "code", ae.Code)
	s.mu.Lock()
	if status != api.TaskSyncError {
		s.prov = nil // made again: a new token, a new consent
	}
	s.state.Status, s.state.Error = status, ae
	s.mu.Unlock()
}

func (s *syncer) setStatus(st api.TaskSyncStatus) {
	s.mu.Lock()
	s.state.Status = st
	s.mu.Unlock()
}

func storageError(err error) error {
	if err == nil {
		return nil
	}
	var ae *api.Error
	if errors.As(err, &ae) {
		return ae
	}
	return api.NewError(api.CodeStorageError, "tasksync: %v", err)
}

// pass lists the lists, stores them (vanished lists go), empties the
// hidden ones and synchronises the visible ones. An error of one list is
// recorded and the others go on; an account-wide error (network, sign-in,
// consent) ends the pass.
func (s *syncer) pass(ctx context.Context) error {
	st := s.sv.opts.Store
	prov, _ := s.provider()
	s.setStatus(api.TaskSyncSyncing)
	remote, err := prov.Lists(ctx)
	if err != nil {
		return err
	}
	before, err := st.ListTaskLists(ctx, s.account.ID)
	if err != nil {
		return storageError(err)
	}
	var want []store.RemoteTaskList
	seen := map[string]bool{}
	for _, r := range remote {
		if len(want) >= api.MaxTaskListsPerAccount {
			break
		}
		if r.RemoteID == "" || len(r.RemoteID) > maxRemoteIDBytes || seen[r.RemoteID] {
			continue
		}
		seen[r.RemoteID] = true
		ro := r.ReadOnly || r.WellKnown == api.TaskListWellKnownFlaggedEmails
		want = append(want, store.RemoteTaskList{RemoteID: r.RemoteID, Name: CleanListName(r.Name), Color: CleanColor(r.Color),
			ReadOnly: ro, WellKnown: r.WellKnown, Hidden: r.Hidden})
	}
	stored, err := st.UpsertTaskLists(ctx, s.account.ID, ListKind(s.account.Config.Protocol()), want)
	if err != nil {
		return storageError(err)
	}
	var changed []string
	keep := map[string]bool{}
	for _, l := range stored {
		keep[l.ID] = true
	}
	old := map[string]store.TaskList{}
	for _, l := range before {
		old[l.ID] = l
		if !keep[l.ID] {
			if _, err := st.DeleteTaskList(ctx, l.ID); err != nil && !errors.Is(err, store.ErrNotFound) {
				return storageError(err)
			}
			changed = append(changed, l.ID)
		}
	}
	for _, l := range stored {
		if o, ok := old[l.ID]; !ok || o.Name != l.Name || o.Color != l.Color || o.ReadOnly != l.ReadOnly ||
			o.Position != l.Position || o.IsDefault != l.IsDefault {
			changed = append(changed, l.ID)
		}
	}
	version := -1
	if v, ok := prov.(Versioned); ok {
		version = v.DataVersion()
	}
	var listErr error
	for _, l := range stored {
		if !l.Visible {
			// A hidden list is not synchronised at all: its tasks go.
			if l.OpenCount > 0 || l.SyncToken != "" || l.CTag != "" || l.DeltaLink != "" {
				if err := st.DeleteTaskListContents(ctx, l.ID); err != nil {
					return storageError(err)
				}
				changed = append(changed, l.ID)
			}
			continue
		}
		did, err := s.syncList(ctx, prov, l, version)
		if did {
			changed = append(changed, l.ID)
		}
		if err != nil {
			if ctx.Err() != nil {
				return ctx.Err()
			}
			if status, _ := StatusOf(err); status != api.TaskSyncError {
				s.sv.changed(s.account.ID, dedupe(changed))
				return err
			}
			_, ae := StatusOf(err)
			s.log.Warn("task list failed", "list", l.ID, "code", ae.Code)
			if listErr == nil {
				listErr = ae
			}
		}
	}
	s.sv.changed(s.account.ID, dedupe(changed))
	s.mu.Lock()
	defer s.mu.Unlock()
	if listErr != nil {
		_, ae := StatusOf(listErr)
		s.state.Status, s.state.Error = api.TaskSyncError, ae
		return nil
	}
	s.state = State{Status: api.TaskSyncIdle, LastSync: time.Now()}
	return nil
}

func dedupe(ids []string) []string {
	slices.Sort(ids)
	return slices.Compact(ids)
}

// syncList runs one Sync of a list and stores its state; did reports a
// change of its tasks.
func (s *syncer) syncList(ctx context.Context, prov Provider, l store.TaskList, version int) (did bool, err error) {
	st := s.sv.opts.Store
	if version >= 0 && l.Version != version {
		if err := st.DeleteTaskListContents(ctx, l.ID); err != nil {
			return false, storageError(err)
		}
		did = true
		l.SyncToken, l.CTag, l.DeltaLink = "", "", ""
	}
	known, err := st.TaskETags(ctx, l.ID)
	if err != nil {
		return did, storageError(err)
	}
	sk := &sink{ctx: ctx, st: st, account: s.account.ID, list: l, seen: map[string]bool{}}
	res, err := prov.Sync(ctx, l, known, sk)
	did = did || sk.changed
	if err != nil {
		return did, err
	}
	if res.Full {
		for remote := range known {
			if !sk.seen[remote] {
				if _, gone, err := st.RemoveServerTask(ctx, l.ID, remote); err != nil {
					return did, storageError(err)
				} else if gone {
					did = true
				}
			}
		}
	}
	v := l.Version
	if version >= 0 {
		v = version
	}
	if err := st.SetTaskListSyncState(ctx, l.ID, store.TaskListSyncState{
		SyncToken: res.Token, CTag: res.CTag, DeltaLink: res.DeltaLink, Version: v, LastSyncAt: time.Now(),
	}); err != nil && !errors.Is(err, store.ErrNotFound) {
		return did, storageError(err)
	}
	return did, nil
}

// sink writes one Sync's changes; its errors are *api.Error.
type sink struct {
	ctx     context.Context
	st      *store.Store
	account string
	list    store.TaskList
	seen    map[string]bool
	changed bool
}

func (k *sink) Upsert(t RemoteTask) error {
	if t.RemoteID == "" {
		return api.NewError(api.CodeServerError, "tasksync: a task without a remote id")
	}
	k.seen[t.RemoteID] = true
	_, err := StoreTask(k.ctx, k.st, k.account, k.list.ID, t)
	if errors.Is(err, store.ErrTaskListFull) {
		return nil // past the cap the list is not kept further
	}
	if err == nil {
		k.changed = true
	}
	return storageError(err)
}

func (k *sink) Remove(remoteID string) error {
	k.seen[remoteID] = true
	_, gone, err := k.st.RemoveServerTask(k.ctx, k.list.ID, remoteID)
	if err != nil {
		return storageError(err)
	}
	k.changed = k.changed || gone
	return nil
}

func (k *sink) Seen(remoteID string) { k.seen[remoteID] = true }

// StoreTask stores one task of a server's list as read (a pass or core's
// write) and returns its id: a task another client moved here from a list
// of the same account is found again by its match key and keeps its id.
// A task the store cannot keep returns "" and no error.
func StoreTask(ctx context.Context, st *store.Store, accountID, listID string, t RemoteTask) (string, error) {
	if t.Link != nil && t.Link.AccountID == "" {
		l := *t.Link
		l.AccountID = accountID
		t.Link = &l
	}
	row, ok := Row(t)
	if !ok {
		return "", nil
	}
	reuse := ""
	if row.MatchKey != "" {
		if prev, err := st.TaskByMatchKey(ctx, accountID, row.MatchKey); err == nil && prev.ListID != listID {
			reuse = prev.ID
		}
	}
	var ids []string
	err := st.Paced(ctx, func() error {
		var err error
		ids, err = st.UpsertServerTasks(ctx, listID, []store.ServerTaskRow{{Task: row, ReuseID: reuse}})
		return err
	})
	if err != nil {
		return "", err
	}
	if len(ids) == 0 {
		return "", nil
	}
	return ids[0], nil
}
