// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasksdata

import (
	"context"
	"encoding/json"
	"errors"
	"io"
	"log/slog"
	"slices"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/client"
	"github.com/schotek/malachi/ui/internal/zonename"
)

// The daemon's source: taskList.list (with account.list) for the
// snapshot, reloaded on notify.tasksChanged and on demand, one load at a
// time (a request while one runs makes one more after it), retried with
// board.RetryDelay after a failure; task.list queries cached by their
// key and asked again after any change of the tasks; writes over
// board.Caller with their answers on the loop. A check mark and a list's
// visibility change at once and go back when the daemon refuses.

// maxTasks bounds the tasks a query reads (pages of api.MaxTaskListLimit).
const maxTasks = 4 * api.MaxTaskListLimit

// DaemonOptions are a DaemonSource's knobs.
type DaemonOptions struct {
	// RetryDelay is board.RetryDelay unless set.
	RetryDelay func(attempt int) time.Duration
	// CallTimeout is board.DefaultCallTimeout unless set.
	CallTimeout time.Duration
	// Loc is the zone of the queries (time.Local unless set).
	Loc *time.Location
	// Now is the clock of a pending check mark's completedAt.
	Now func() time.Time
	Log *slog.Logger
}

// DaemonSource is the DataSource over the daemon.
type DaemonSource struct {
	caller      board.Caller
	loop        board.Loop
	log         *slog.Logger
	retryDelay  func(int) time.Duration
	callTimeout time.Duration
	loc         *time.Location
	now         func() time.Time

	snapshot Snapshot
	base     Snapshot
	obs      observers

	pendingVisible map[api.TaskListID]pending
	pendingDone    map[api.TaskID]pending
	nextToken      int

	queries      map[string][]api.Task
	queryCalls   map[string][]func([]api.Task, *api.Error)
	queryGen     int
	tasks        map[api.TaskID]api.Task
	started      bool
	loadInFlight bool
	loadAgain    bool
	wantAccounts bool
	connGen      int
	retryArmed   bool
	retryToken   int
	failures     int
	calls        int
}

type pending struct {
	token int
	on    bool
}

// NewDaemonSource is a source over c; Start begins loading.
func NewDaemonSource(c board.Caller, loop board.Loop, o DaemonOptions) *DaemonSource {
	d := &DaemonSource{caller: c, loop: loop, log: o.Log, retryDelay: o.RetryDelay, callTimeout: o.CallTimeout,
		loc: o.Loc, now: o.Now, snapshot: EmptySnapshot(), base: EmptySnapshot(),
		pendingVisible: map[api.TaskListID]pending{}, pendingDone: map[api.TaskID]pending{},
		queries: map[string][]api.Task{}, queryCalls: map[string][]func([]api.Task, *api.Error){},
		tasks: map[api.TaskID]api.Task{}, wantAccounts: true}
	if d.log == nil {
		d.log = slog.New(slog.NewTextHandler(io.Discard, nil))
	}
	if d.retryDelay == nil {
		d.retryDelay = board.RetryDelay
	}
	if d.callTimeout <= 0 {
		d.callTimeout = board.DefaultCallTimeout
	}
	if d.loc == nil {
		d.loc = time.Local
	}
	if d.now == nil {
		d.now = time.Now
	}
	return d
}

// Snapshot is the current snapshot.
func (d *DaemonSource) Snapshot() Snapshot { return d.snapshot }

// Observe adds an observer.
func (d *DaemonSource) Observe(f func(Change)) *board.ObserverToken { return d.obs.add(f) }

// idle reports no call and no load running (tests).
func (d *DaemonSource) idle() bool { return d.calls == 0 && !d.loadInFlight }

// zone is the queries' zone.
func (d *DaemonSource) zone() api.TimeZone { return api.TimeZone(zonename.Of(d.loc)) }

// Start begins loading.
func (d *DaemonSource) Start() {
	d.started = true
	d.Refresh()
}

// Stop forgets every running call and the retry.
func (d *DaemonSource) Stop() {
	d.started = false
	d.connGen++
	d.loadInFlight, d.loadAgain = false, false
	d.cancelRetry()
	d.dropQueries()
}

// AccountsChanged reloads the snapshot with the accounts.
func (d *DaemonSource) AccountsChanged() {
	if !d.started {
		return
	}
	d.wantAccounts = true
	d.load()
}

// ConnectionChanged follows the daemon's connection.
func (d *DaemonSource) ConnectionChanged(connected bool) {
	if !d.started {
		return
	}
	d.connGen++
	d.loadInFlight, d.loadAgain = false, false
	d.cancelRetry()
	d.failures = 0
	if connected {
		d.dropQueries()
		d.obs.notify(Change{Kind: ChangeTasks})
		d.Refresh()
		return
	}
	d.base.Phase = PhaseUnavailable
	d.publish()
}

// Refresh reloads the snapshot.
func (d *DaemonSource) Refresh() {
	if !d.started {
		return
	}
	d.wantAccounts = true
	d.load()
}

// Handle takes the tasks' notifications.
func (d *DaemonSource) Handle(method string, raw json.RawMessage) bool {
	if !IsTasksNotification(method) {
		return false
	}
	if !d.started {
		return true
	}
	switch method {
	case api.NotifyTasksChanged:
		var n api.TasksChangedNotification
		if len(raw) > 0 && json.Unmarshal(raw, &n) != nil {
			return true
		}
		d.dropQueries()
		d.obs.notify(Change{Kind: ChangeTasks})
		d.load()
	case api.NotifyTaskAlert:
		var n api.TaskAlertNotification
		if json.Unmarshal(raw, &n) != nil {
			return true
		}
		a := n.Alert
		d.obs.notify(Change{Kind: ChangeAlert, Alert: &a})
	}
	return true
}

// errSuperseded answers a query the tasks changed under: ChangeTasks
// follows, and the caller asks again.
var errSuperseded = &api.Error{Code: api.CodeCancelled, Message: "superseded"}

// Superseded reports a query answered with errSuperseded (or cancelled
// otherwise): nothing to show, the caller asks again on ChangeTasks.
func Superseded(e *api.Error) bool { return e != nil && e.Code == api.CodeCancelled }

// dropQueries forgets the cached queries and every query on its way.
func (d *DaemonSource) dropQueries() {
	d.queries = map[string][]api.Task{}
	d.queryGen++
	waiting := d.queryCalls
	d.queryCalls = map[string][]func([]api.Task, *api.Error){}
	for _, ws := range waiting {
		for _, w := range ws {
			if w != nil {
				w(nil, errSuperseded)
			}
		}
	}
}

// ---------------------------------------------------------------------------
// The snapshot
// ---------------------------------------------------------------------------

type loaded struct {
	accounts *[]api.Account
	lists    *api.TaskListListResult
	err      error
}

func (d *DaemonSource) load() {
	if !d.started {
		return
	}
	if d.loadInFlight {
		d.loadAgain = true
		return
	}
	d.cancelRetry()
	d.loadInFlight = true
	accounts := d.wantAccounts || len(d.base.MailAccounts) == 0
	d.wantAccounts = false
	gen, timeout, caller, zone := d.connGen, d.callTimeout, d.caller, d.zone()
	go func() {
		var o loaded
		ask := func(method string, params, result any) bool {
			ctx, cancel := context.WithTimeout(context.Background(), timeout)
			defer cancel()
			o.err = caller.Call(ctx, method, params, result)
			return o.err == nil
		}
		func() {
			if accounts {
				var r api.AccountListResult
				if !ask(api.MethodAccountList, api.AccountListParams{}, &r) {
					return
				}
				o.accounts = &r.Accounts
			}
			var r api.TaskListListResult
			if ask(api.MethodTaskListList, api.TaskListListParams{TimeZone: zone}, &r) {
				o.lists = &r
			}
		}()
		post(d.loop, func() {
			if gen != d.connGen || !d.started {
				return
			}
			d.loadInFlight = false
			d.apply(o, accounts)
			if d.loadAgain {
				d.loadAgain = false
				d.load()
			}
		})
	}()
}

func (d *DaemonSource) apply(o loaded, askedAccounts bool) {
	if o.accounts != nil {
		d.base.MailAccounts = *o.accounts
	}
	if o.lists != nil {
		d.base.Lists, d.base.Accounts, d.base.Counts = o.lists.Lists, o.lists.Accounts, o.lists.Counts
	}
	if o.err == nil {
		d.failures = 0
		d.base.Phase = PhaseReady
		d.publish()
		return
	}
	d.log.Info("tasks load failed", "err", o.err)
	d.wantAccounts = d.wantAccounts || askedAccounts && o.accounts == nil
	d.base.Phase = phaseOf(o.err)
	d.publish()
	if d.base.Phase == PhaseFailed {
		d.armRetry()
	}
}

func phaseOf(err error) Phase {
	if errors.Is(err, client.ErrDisconnected) {
		return PhaseUnavailable
	}
	var e *api.Error
	if errors.As(err, &e) && (e.Code == api.CodeMethodNotFound || e.Code == api.CodeNotImplemented) {
		return PhaseUnsupported
	}
	return PhaseFailed
}

func (d *DaemonSource) armRetry() {
	if d.retryArmed || d.loop == nil {
		return
	}
	d.failures++
	d.retryArmed = true
	d.retryToken++
	token := d.retryToken
	d.loop.After(d.retryDelay(d.failures), func() {
		if !d.retryArmed || token != d.retryToken {
			return
		}
		d.retryArmed = false
		d.load()
	})
}

func (d *DaemonSource) cancelRetry() {
	d.retryArmed = false
	d.retryToken++
}

// publish makes the snapshot from base and the pending visibility, and
// tells the observers when it changed.
func (d *DaemonSource) publish() {
	s := d.base.clone()
	for i, l := range s.Lists {
		if p, ok := d.pendingVisible[l.ID]; ok {
			s.Lists[i].Visible = p.on
		}
	}
	if s.Equal(d.snapshot) {
		return
	}
	d.snapshot = s
	d.obs.notify(Change{Kind: ChangeSnapshot})
}

// ---------------------------------------------------------------------------
// Reads
// ---------------------------------------------------------------------------

// overlay is ts with the pending check marks.
func (d *DaemonSource) overlay(ts []api.Task) []api.Task {
	if len(d.pendingDone) == 0 {
		return slices.Clone(ts)
	}
	out := make([]api.Task, len(ts))
	for i, t := range ts {
		if p, ok := d.pendingDone[t.ID]; ok {
			t = checked(t, p.on, d.now())
		}
		out[i] = t
	}
	return out
}

// checked is t checked (done) or unchecked (open) at now.
func checked(t api.Task, done bool, now time.Time) api.Task {
	if done {
		at := now.UTC()
		t.Status, t.CompletedAt = api.TaskDone, &at
	} else {
		t.Status, t.CompletedAt = api.TaskOpen, nil
	}
	return t
}

// Tasks answers a query, reading every page up to maxTasks.
func (d *DaemonSource) Tasks(q api.TaskListParams, done func([]api.Task, *api.Error)) {
	key := QueryKey(q)
	if ws, ok := d.queryCalls[key]; ok {
		d.queryCalls[key] = append(ws, done)
		return
	}
	d.queryCalls[key] = []func([]api.Task, *api.Error){done}
	gen := d.queryGen
	q.TimeZone = d.zone()
	q.Page = api.Page{Limit: api.MaxTaskListLimit}
	var all []api.Task
	var next func()
	next = func() {
		r := new(api.TaskListResult)
		d.call(api.MethodTaskList, q, r, 0, func(err error) {
			if gen != d.queryGen {
				return
			}
			if err == nil {
				all = append(all, r.Tasks...)
				if r.Page.NextCursor != "" && len(all) < maxTasks {
					q.Page.Cursor = r.Page.NextCursor
					next()
					return
				}
			}
			ws := d.queryCalls[key]
			delete(d.queryCalls, key)
			e := AsError(err)
			if e == nil {
				d.queries[key] = all
			} else {
				d.log.Info("task.list failed", "err", err)
			}
			for _, w := range ws {
				if w == nil {
					continue
				}
				if e != nil {
					w(nil, e)
				} else {
					w(d.overlay(all), nil)
				}
			}
		})
	}
	next()
}

// CachedTasks is the last answer to q.
func (d *DaemonSource) CachedTasks(q api.TaskListParams) ([]api.Task, bool) {
	ts, ok := d.queries[QueryKey(q)]
	if !ok {
		return nil, false
	}
	return d.overlay(ts), true
}

// Task is task.get.
func (d *DaemonSource) Task(id api.TaskID, reload bool, done func(*api.Task, *api.Error)) {
	if t, ok := d.tasks[id]; ok && !reload {
		t = d.overlay([]api.Task{t})[0]
		d.later(func() { call(done, &t, nil) })
		return
	}
	r := new(api.TaskGetResult)
	d.call(api.MethodTaskGet, api.TaskGetParams{TaskID: id}, r, 0, func(err error) {
		if e := AsError(err); e != nil {
			if e.Code == api.CodeTaskNotFound {
				delete(d.tasks, id)
			}
			call(done, nil, e)
			return
		}
		d.tasks[id] = r.Task
		t := d.overlay([]api.Task{r.Task})[0]
		call(done, &t, nil)
	})
}

// CachedTask is the last task.get or write of id.
func (d *DaemonSource) CachedTask(id api.TaskID) (api.Task, bool) {
	t, ok := d.tasks[id]
	if !ok {
		return api.Task{}, false
	}
	return d.overlay([]api.Task{t})[0], true
}

// Search is task.search.
func (d *DaemonSource) Search(p api.TaskSearchParams, done func(*api.TaskSearchResult, *api.Error)) {
	ask(d, api.MethodTaskSearch, p, nil, done)
}

// ---------------------------------------------------------------------------
// Writes
// ---------------------------------------------------------------------------

// changed tells the observers that the tasks changed: the queries are
// asked again and the counts reloaded.
func (d *DaemonSource) changed() {
	d.dropQueries()
	d.obs.notify(Change{Kind: ChangeTasks})
	d.load()
}

// store keeps a task a write or a conflict returned.
func (d *DaemonSource) store(t api.Task) {
	if t.ID == "" {
		return
	}
	d.tasks[t.ID] = t
	d.obs.notify(Change{Kind: ChangeTask, Task: t.ID})
}

// SetVisible shows or hides a list at once.
func (d *DaemonSource) SetVisible(id api.TaskListID, visible bool) {
	l, ok := d.snapshot.List(id)
	if !ok || l.Visible == visible {
		return
	}
	d.nextToken++
	token := d.nextToken
	d.pendingVisible[id] = pending{token: token, on: visible}
	d.publish()
	v := visible
	r := new(api.TaskListSetResult)
	d.call(api.MethodTaskListSet, api.TaskListSetParams{ListID: id, Visible: &v}, r, 0, func(err error) {
		if p, ok := d.pendingVisible[id]; !ok || p.token != token {
			return
		}
		delete(d.pendingVisible, id)
		if err == nil {
			d.replaceList(r.List)
			d.publish()
			d.changed()
			return
		}
		d.log.Info("taskList.set failed", "err", err)
		d.publish()
		d.obs.notify(Change{Kind: ChangeError, Err: AsError(err)})
	})
}

func (d *DaemonSource) replaceList(l api.TaskList) {
	for i := range d.base.Lists {
		if d.base.Lists[i].ID == l.ID {
			d.base.Lists[i] = l
		}
	}
}

// SetDefault makes id the default list.
func (d *DaemonSource) SetDefault(id api.TaskListID, done func(*api.Error)) {
	yes := true
	r := new(api.TaskListSetResult)
	d.call(api.MethodTaskListSet, api.TaskListSetParams{ListID: id, IsDefault: &yes}, r, 0, func(err error) {
		e := AsError(err)
		if e == nil {
			for i := range d.base.Lists {
				d.base.Lists[i].IsDefault = d.base.Lists[i].ID == id
			}
			d.replaceList(r.List)
			d.publish()
		}
		callErr(done, e)
	})
}

// Create is task.create.
func (d *DaemonSource) Create(p api.TaskCreateParams, done func(*api.Task, *api.Error)) {
	r := new(api.TaskCreateResult)
	d.call(api.MethodTaskCreate, p, r, 0, func(err error) {
		if e := AsError(err); e != nil {
			call(done, nil, e)
			return
		}
		d.store(r.Task)
		d.changed()
		t := r.Task
		call(done, &t, nil)
	})
}

// Update is task.update.
func (d *DaemonSource) Update(p api.TaskUpdateParams, done func(*api.Task, *api.Error)) {
	r := new(api.TaskUpdateResult)
	d.call(api.MethodTaskUpdate, p, r, 0, func(err error) {
		if e := AsError(err); e != nil {
			if t, ok := ConflictTask(e); ok {
				d.store(t)
			}
			call(done, nil, e)
			return
		}
		d.store(r.Task)
		d.changed()
		t := r.Task
		call(done, &t, nil)
	})
}

// Complete checks or unchecks t at once.
func (d *DaemonSource) Complete(t api.Task, isDone bool, done func(*api.Task, *api.Error)) {
	d.nextToken++
	token := d.nextToken
	d.pendingDone[t.ID] = pending{token: token, on: isDone}
	d.obs.notify(Change{Kind: ChangeTasks})
	r := new(api.TaskCompleteResult)
	d.call(api.MethodTaskComplete, api.TaskCompleteParams{TaskID: t.ID, Done: isDone, Version: t.Version}, r, 0, func(err error) {
		mine := false
		if p, ok := d.pendingDone[t.ID]; ok && p.token == token {
			delete(d.pendingDone, t.ID)
			mine = true
		}
		e := AsError(err)
		if e != nil {
			d.log.Info("task.complete failed", "err", err)
			if s, ok := ConflictTask(e); ok {
				d.store(s)
			}
			if mine {
				d.obs.notify(Change{Kind: ChangeTasks})
				if done == nil {
					d.obs.notify(Change{Kind: ChangeError, Err: e, Task: t.ID})
				}
			}
			call(done, nil, e)
			return
		}
		d.store(r.Task)
		if mine {
			d.changed()
		}
		out := r.Task
		call(done, &out, nil)
	})
}

// Delete is task.delete.
func (d *DaemonSource) Delete(p api.TaskDeleteParams, done func(*api.Error)) {
	d.call(api.MethodTaskDelete, p, new(api.TaskDeleteResult), 0, func(err error) {
		e := AsError(err)
		if e == nil {
			delete(d.tasks, p.TaskID)
			d.changed()
		} else if t, ok := ConflictTask(e); ok {
			d.store(t)
		}
		callErr(done, e)
	})
}

// SnoozeAlert is task.snoozeAlert.
func (d *DaemonSource) SnoozeAlert(p api.TaskSnoozeAlertParams, done func(*api.Error)) {
	askErr[api.TaskSnoozeAlertResult](d, api.MethodTaskSnoozeAlert, p, done)
}

// DismissAlert is task.dismissAlert.
func (d *DaemonSource) DismissAlert(p api.TaskDismissAlertParams, done func(*api.Error)) {
	askErr[api.TaskDismissAlertResult](d, api.MethodTaskDismissAlert, p, done)
}

// LinkCase is board.linkTask.
func (d *DaemonSource) LinkCase(p api.BoardLinkTaskParams, done func(*api.Error)) {
	askErr[api.BoardLinkTaskResult](d, api.MethodBoardLinkTask, p, done)
}

// UpdateAccount is account.update; the snapshot is reloaded after it.
func (d *DaemonSource) UpdateAccount(p api.AccountUpdateParams, done func(*api.Error)) {
	d.call(api.MethodAccountUpdate, p, new(api.AccountUpdateResult), saveTimeout, func(err error) {
		e := AsError(err)
		if e == nil {
			d.wantAccounts = true
			d.changed()
		}
		callErr(done, e)
	})
}

// saveTimeout is account.update's: the keyring may prompt.
const saveTimeout = 30 * time.Second

// ---------------------------------------------------------------------------
// Calls
// ---------------------------------------------------------------------------

// later runs f on the loop, counted as a call.
func (d *DaemonSource) later(f func()) {
	d.calls++
	post(d.loop, func() {
		d.calls--
		f()
	})
}

// call runs a call off the loop and delivers its error on it.
func (d *DaemonSource) call(method string, params, result any, timeout time.Duration, done func(error)) {
	if timeout <= 0 {
		timeout = d.callTimeout
	}
	d.calls++
	caller := d.caller
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), timeout)
		defer cancel()
		err := caller.Call(ctx, method, params, result)
		post(d.loop, func() {
			d.calls--
			done(err)
		})
	}()
}

func ask[R any](d *DaemonSource, method string, params any, then func(*R), done func(*R, *api.Error)) {
	r := new(R)
	d.call(method, params, r, 0, func(err error) {
		if e := AsError(err); e != nil {
			d.log.Info("tasks call failed", "method", method, "err", err)
			call(done, nil, e)
			return
		}
		if then != nil {
			then(r)
		}
		call(done, r, nil)
	})
}

func askErr[R any](d *DaemonSource, method string, params any, done func(*api.Error)) {
	ask[R](d, method, params, nil, func(_ *R, e *api.Error) { callErr(done, e) })
}
