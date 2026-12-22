// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package core

import (
	"context"
	"errors"
	"strings"
	"sync"
	"time"

	"github.com/schotek/malachi/backend/internal/caldav"
	"github.com/schotek/malachi/backend/internal/graph"
	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/internal/tasksync"
	"github.com/schotek/malachi/backend/pkg/api"
)

// The task sources of the account kinds (docs/plans/tasks.md §4.2):
// Microsoft To Do of a graph account here, VTODO of a caldav account from
// internal/caldav. Both are registered in defaultTaskProviders.

// defaultTaskProviders is Backend.TaskProviders as New installs it.
func (b *Backend) defaultTaskProviders() map[api.AccountKind]TaskProviderFunc {
	return map[api.AccountKind]TaskProviderFunc{
		api.AccountGraph:  b.graphTaskProvider,
		api.AccountCalDAV: b.calDAVTaskProvider,
	}
}

// calDAVTaskProvider is the VTODO source of a caldav account: the same
// client, trusted origins and password as its calendar (calDAVProvider),
// and the daemon's zone for floating and date due dates.
func (b *Backend) calDAVTaskProvider(_ context.Context, a store.Account) (tasksync.Provider, error) {
	cd := a.Config.CalDAV
	if cd == nil {
		return nil, api.NewError(api.CodeInvalidArgument, "caldav account %q without caldav settings", a.ID)
	}
	var mu sync.Mutex
	var cached string
	password := func(ctx context.Context) (string, error) {
		mu.Lock()
		defer mu.Unlock()
		if cached != "" {
			return cached, nil
		}
		pw, err := b.PasswordFor(ctx, a.ID)
		if err != nil {
			return "", err
		}
		cached = pw
		return pw, nil
	}
	c, err := b.newCalDAVClient(*cd, calDAVConfiguredOrigins(*cd), password)
	if err != nil {
		return nil, err
	}
	return caldav.NewTaskProvider(c, caldav.TaskProviderOptions{Zone: b.calendarLocation(), Log: b.log}), nil
}

// tasksCapable: an account of this configuration can have task lists
// (CapabilityTasks): every graph account (one signed in through GNOME
// Online Accounts is listed as unavailable) and every caldav account. It
// does not change with consent or the sync state.
func tasksCapable(c api.AccountConfig) bool {
	switch c.Protocol() {
	case api.AccountGraph, api.AccountCalDAV:
		return true
	}
	return false
}

// validateTasksConfig checks the tasks block: graph and caldav accounts
// only (TasksConfig.TasksOn resolves an absent one per kind).
func validateTasksConfig(c *api.AccountConfig) error {
	if c.Tasks != nil && !tasksCapable(*c) {
		return api.NewError(api.CodeInvalidArgument, "tasks: tasks settings apply to graph and caldav accounts only")
	}
	return nil
}

// tasksUnavailable is the account-wide reason its tasks cannot be had
// whatever the server says (nil none): a graph account signed in through
// GNOME Online Accounts, which grants no Tasks.ReadWrite.
func tasksUnavailable(a store.Account) *api.Error {
	if a.Config.Protocol() == api.AccountGraph && a.Config.Graph != nil && a.Config.Graph.Source == api.GraphSourceGOA {
		return api.NewError(api.CodeUnavailable, "a GNOME Online Accounts sign-in has no tasks access")
	}
	return nil
}

// tasksCacheDropped compares two configurations of an account: whether
// its cached task lists go (tasks switched off, the kind, server or user
// changed). The local list is never part of it.
func tasksCacheDropped(old, next api.AccountConfig) bool {
	if !tasksync.TasksOn(old) {
		return false
	}
	switch {
	case !tasksync.TasksOn(next), old.Protocol() != next.Protocol():
		return true
	case next.Protocol() == api.AccountCalDAV:
		return !sameCalDAVLogin(old, next)
	case next.Protocol() == api.AccountGraph:
		return store.NormalizeAddress(old.Email) != store.NormalizeAddress(next.Email)
	}
	return false
}

// dropTasksCache deletes the cached task lists an account update no
// longer covers; the account's task syncer is stopped first, the caller
// starts it again (tasksFollow).
func (b *Backend) dropTasksCache(ctx context.Context, old, next store.Account) {
	if !tasksCacheDropped(old.Config, next.Config) {
		return
	}
	b.tasks.Stop(old.ID)
	ids, _, err := b.store.DeleteTaskListsOfAccount(ctx, old.ID)
	if err != nil {
		b.log.Warn("delete account task lists", "account", old.ID, "err", err)
		return
	}
	b.log.Info("tasks cache dropped", "account", old.ID, "lists", len(ids))
	if err := b.taskAlerts.Sync(ctx); err != nil {
		b.log.Warn("tasks: reminders", "err", err)
	}
	// The default may have gone back to the local list.
	b.notifyTasksChanged(old.ID, ids...)
	b.notifyTasksChanged("")
}

// tasksFollow applies an account's state to its task syncer: running
// while it is enabled with tasks on (restarted, so a new configuration,
// credential or sign-in is used), stopped otherwise.
func (b *Backend) tasksFollow(a store.Account) {
	if a.Enabled && b.tasksEngineHas(a) {
		b.tasks.Restart(a)
		return
	}
	b.tasks.Stop(a.ID)
}

// tasksEngineHas is tasksync.Options.Has: an enabled account with tasks
// on, the capability, a registered source and nothing that makes its
// tasks unavailable as a whole.
func (b *Backend) tasksEngineHas(a store.Account) bool {
	return tasksync.HasTasks(a) && tasksCapable(a.Config) && b.taskProviderFor(a.Config.Protocol()) != nil &&
		tasksUnavailable(a) == nil
}

// --- Microsoft To Do ---------------------------------------------------------

// graphTaskDataVersion is the version of how graphTasks maps To Do; a new
// one lists every list again (tasksync.Versioned).
const graphTaskDataVersion = 1

// maxGraphLinkReads bounds the linkedResources reads of one Sync (one
// request per new or changed task, for pairing a moved task again).
const maxGraphLinkReads = 50

// graphTasks is the task source of a graph account: its To Do lists
// through the account's token and limiter.
type graphTasks struct {
	accountID api.AccountID
	signIn    bool
	todo      *graph.ToDo
}

var _ tasksync.Provider = (*graphTasks)(nil)
var _ tasksync.Versioned = (*graphTasks)(nil)

// graphTaskProvider: the account must sign in through the daemon (GNOME
// Online Accounts grants no tasks: unavailable) and its grant must have
// recorded Tasks.ReadWrite, else tasksConsentRequired with signIn.
func (b *Backend) graphTaskProvider(ctx context.Context, a store.Account) (tasksync.Provider, error) {
	g := a.Config.Graph
	if g == nil {
		return nil, api.NewError(api.CodeInvalidArgument, "graph account %q without graph settings", a.ID)
	}
	if e := tasksUnavailable(a); e != nil {
		return nil, e
	}
	ok, err := b.TasksConsent(ctx, a.ID)
	if err != nil {
		return nil, err
	}
	if !ok {
		return nil, tasksConsentError(api.AccountID(a.ID), true)
	}
	return b.newGraphTasks(a, true), nil
}

// newGraphTasks makes the source over the account's Graph client (the
// consent is the caller's).
func (b *Backend) newGraphTasks(a store.Account, signIn bool) *graphTasks {
	id := a.ID
	client := graph.NewClient(graph.Options{
		BaseURL:    b.CalendarGraphBaseURL,
		HTTP:       b.CalendarGraphHTTP,
		Token:      func(ctx context.Context) (string, error) { return b.GraphTokenFor(ctx, id) },
		Invalidate: func() { b.invalidateGraphTokenFor(id) },
		Log:        b.log.With("component", "graph", "account", id),
		Limiter:    b.graphLimiter(id),
	})
	return &graphTasks{accountID: api.AccountID(id), signIn: signIn, todo: graph.NewToDo(client, b.calendarLocation())}
}

func tasksConsentError(accountID api.AccountID, signIn bool) error {
	e := api.NewError(api.CodeTasksConsentRequired, "the account's sign-in does not allow tasks")
	e.Data = api.TasksConsentRequiredData{AccountID: accountID, SignIn: signIn}
	return e
}

func (p *graphTasks) DataVersion() int { return graphTaskDataVersion }

// Features: To Do keeps the day of a due date only.
func (p *graphTasks) Features(tasksync.StoredList) tasksync.Features {
	return tasksync.Features{DueTime: false}
}

// mapError maps the client's To Do errors onto the engine's.
func (p *graphTasks) mapError(err error) error {
	var ce *graph.ToDoConflictError
	var ae *api.Error
	switch {
	case err == nil:
		return nil
	case errors.As(err, &ce):
		return &tasksync.ConflictError{Server: remoteToDo(ce.Server)}
	case errors.Is(err, graph.ErrTasksAccessDenied):
		return tasksConsentError(p.accountID, p.signIn)
	case errors.Is(err, graph.ErrTasksUnavailable):
		return api.NewError(api.CodeUnavailable, "the mailbox has no Microsoft To Do")
	case errors.Is(err, graph.ErrToDoGone):
		return tasksync.ErrGone
	case errors.As(err, &ae):
		return ae
	case errors.Is(err, context.Canceled):
		return api.NewError(api.CodeCancelled, "cancelled")
	}
	return graph.ToAPIError(err)
}

func (p *graphTasks) Lists(ctx context.Context) ([]tasksync.RemoteList, error) {
	lists, err := p.todo.Lists(ctx)
	if err != nil {
		return nil, p.mapError(err)
	}
	out := make([]tasksync.RemoteList, 0, len(lists))
	for _, l := range lists {
		flagged := l.WellKnown == api.TaskListWellKnownFlaggedEmails
		out = append(out, tasksync.RemoteList{
			RemoteID: l.ID, Name: l.Name, WellKnown: l.WellKnown,
			// Graph says nothing of a member's rights on a list shared with
			// the user: a list the user does not own is read only. The
			// flagged e-mails list is read only and starts hidden (U13).
			ReadOnly: flagged || (l.IsShared && !l.IsOwner),
			Hidden:   flagged,
		})
	}
	return out, nil
}

// toDoVersion is the version a task is stored with: its @odata.etag, else
// (a service that sent none) its modification time, which never goes to
// the service as If-Match (toDoETag).
func toDoVersion(t graph.ToDoTask) string {
	if t.ETag != "" {
		return t.ETag
	}
	if t.Modified != nil {
		return "m:" + t.Modified.UTC().Format(time.RFC3339Nano)
	}
	return ""
}

// toDoETag is the @odata.etag a guarded write sends ("" unguarded).
func toDoETag(version string) string {
	if strings.HasPrefix(version, "m:") {
		return ""
	}
	return version
}

// remoteToDo maps a To Do task. A done task names no source status, so
// the stored one (the open state it had) stays for reopening it.
func remoteToDo(t graph.ToDoTask) tasksync.RemoteTask {
	rt := tasksync.RemoteTask{
		RemoteID: t.ID, ETag: toDoVersion(t),
		Title: t.Title, Notes: t.Notes, Status: t.Status, Importance: t.Importance, Recurrence: t.Recurrence,
	}
	if t.Status != api.TaskDone {
		rt.SourceStatus = t.GraphStatus
	}
	if t.Recurring && rt.Recurrence == nil {
		rt.Recurrence = &api.Recurrence{Frequency: api.FrequencyDaily, Interval: 1, Complex: true}
	}
	if t.CompletedAt != nil {
		rt.CompletedAt = *t.CompletedAt
	}
	if t.Due != "" {
		rt.Due = &api.TaskDue{Date: t.Due}
	}
	if t.RemindAt != nil {
		rt.RemindAt = *t.RemindAt
	}
	if t.Created != nil {
		rt.Created = *t.Created
	}
	if t.Modified != nil {
		rt.Modified = *t.Modified
	}
	return rt
}

// linkOf reads the match key of a task from the linkedResource the
// daemon wrote (its application name and a Message-ID): it finds the task
// again after another client moved it to another list. The link itself is
// the daemon's (it stays with the task's id); others' linked resources
// (Outlook's flagged e-mails) are not Message-IDs and are left.
func (p *graphTasks) linkOf(ctx context.Context, listID string, rt *tasksync.RemoteTask) error {
	lrs, err := p.todo.LinkedResources(ctx, listID, rt.RemoteID)
	if err != nil {
		return err
	}
	for _, lr := range lrs {
		if lr.ApplicationName != graph.ToDoApplicationName {
			continue
		}
		if key, ok := messageIDKey(lr.ExternalID); ok {
			rt.MatchKey = key
			return nil
		}
	}
	return nil
}

// messageIDKey is a Message-ID as the store keys it (without the angle
// brackets) when s is one: "<…@…>" or "…@…" of printable ASCII.
func messageIDKey(s string) (string, bool) {
	if len(s) > graph.MaxToDoExternalIDBytes {
		return "", false
	}
	key := strings.TrimSuffix(strings.TrimPrefix(s, "<"), ">")
	if key == "" || !strings.Contains(key, "@") || strings.ContainsAny(key, "<>") {
		return "", false
	}
	for i := 0; i < len(key); i++ {
		if key[i] < 0x21 || key[i] > 0x7e {
			return "", false
		}
	}
	return key, true
}

func (p *graphTasks) Sync(ctx context.Context, list tasksync.StoredList, known map[string]string, sink tasksync.Sink) (tasksync.SyncState, error) {
	full := list.DeltaLink == ""
	reads := 0
	d, err := p.todo.DeltaTasks(ctx, list.RemoteID, list.DeltaLink, func(pg graph.ToDoPage) error {
		full = full || pg.Full
		for _, t := range pg.Changed {
			rt := remoteToDo(t)
			if prev, ok := known[rt.RemoteID]; ok && prev != "" && prev == rt.ETag {
				sink.Seen(rt.RemoteID)
				continue
			}
			if reads < maxGraphLinkReads {
				reads++
				if err := p.linkOf(ctx, list.RemoteID, &rt); err != nil {
					if ctx.Err() != nil {
						return ctx.Err()
					}
					if errors.Is(err, graph.ErrToDoGone) {
						continue // gone since the page: the next pass says so
					}
					// The links are a nicety: the task is stored without.
				}
			}
			if err := sink.Upsert(rt); err != nil {
				return err
			}
		}
		for _, id := range pg.Removed {
			if err := sink.Remove(id); err != nil {
				return err
			}
		}
		return nil
	})
	if err != nil {
		if errors.Is(err, graph.ErrToDoGone) {
			// The list went: the next pass no longer lists it.
			return tasksync.SyncState{}, api.NewError(api.CodeServerError, "the task list is no longer on the server")
		}
		if errors.Is(err, graph.ErrToDoResync) {
			return tasksync.SyncState{}, api.NewError(api.CodeServerError, "the task list cannot be listed")
		}
		return tasksync.SyncState{}, p.mapError(err)
	}
	return tasksync.SyncState{DeltaLink: d.DeltaLink, Full: full}, nil
}

func (p *graphTasks) Create(ctx context.Context, list tasksync.StoredList, in api.TaskInput, link *tasksync.LinkedMessage) (tasksync.RemoteTask, error) {
	if in.Title == nil {
		return tasksync.RemoteTask{}, api.NewError(api.CodeInvalidArgument, "a title is required")
	}
	n := graph.ToDoNewTask{Title: *in.Title}
	if in.Notes != nil {
		n.Notes = *in.Notes
	}
	if in.Due != nil {
		if in.Due.Time != "" {
			return tasksync.RemoteTask{}, api.NewError(api.CodeInvalidArgument, "Microsoft To Do keeps no due time")
		}
		n.Due = in.Due.Date
	}
	if in.Reminder != nil {
		n.RemindAt = in.Reminder.At
	}
	if in.Importance != nil {
		n.Importance = *in.Importance
	}
	key := ""
	if link != nil {
		if k, ok := messageIDKey(link.RFCMessageID); ok && len(k)+2 <= graph.MaxToDoExternalIDBytes {
			// U10: the Message-ID and the subject, never the text or a URL.
			key = k
			n.Link = &graph.ToDoLink{DisplayName: link.Subject, ExternalID: "<" + k + ">"}
		}
	}
	t, err := p.todo.CreateTask(ctx, list.RemoteID, n)
	if err != nil {
		return tasksync.RemoteTask{}, p.mapError(err)
	}
	rt := remoteToDo(t)
	rt.MatchKey = key
	return rt, nil
}

func (p *graphTasks) Update(ctx context.Context, list tasksync.StoredList, stored tasksync.StoredTask, patch api.TaskInput) (tasksync.RemoteTask, error) {
	tp := graph.ToDoPatch{Title: patch.Title, Notes: patch.Notes, Reminder: patch.Reminder, Importance: patch.Importance}
	if patch.Due != nil {
		if patch.Due.Time != "" {
			return tasksync.RemoteTask{}, api.NewError(api.CodeInvalidArgument, "Microsoft To Do keeps no due time")
		}
		d := patch.Due.Date
		tp.Due = &d
	}
	t, err := p.todo.UpdateTask(ctx, list.RemoteID, stored.RemoteID, toDoETag(stored.ETag), tp)
	if err != nil {
		return tasksync.RemoteTask{}, p.mapError(err)
	}
	return remoteToDo(t), nil
}

// Complete completes the task (status completed) or opens it again with
// the status it had before (the stored source status; notStarted when
// none was kept).
func (p *graphTasks) Complete(ctx context.Context, list tasksync.StoredList, stored tasksync.StoredTask, done bool) (tasksync.RemoteTask, error) {
	var t graph.ToDoTask
	var err error
	if done {
		t, err = p.todo.CompleteTask(ctx, list.RemoteID, stored.RemoteID, toDoETag(stored.ETag))
	} else {
		t, err = p.todo.ReopenTask(ctx, list.RemoteID, stored.RemoteID, toDoETag(stored.ETag), stored.SourceStatus)
	}
	if err != nil {
		return tasksync.RemoteTask{}, p.mapError(err)
	}
	return remoteToDo(t), nil
}

func (p *graphTasks) Delete(ctx context.Context, list tasksync.StoredList, stored tasksync.StoredTask) error {
	return p.mapError(p.todo.DeleteTask(ctx, list.RemoteID, stored.RemoteID, toDoETag(stored.ETag)))
}
