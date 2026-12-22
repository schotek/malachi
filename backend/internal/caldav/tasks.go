// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package caldav

import (
	"context"
	"encoding/xml"
	"errors"
	"log/slog"
	"net/http"
	"net/url"
	"strings"
	"sync"
	"time"

	"github.com/schotek/malachi/backend/internal/calendar"
	"github.com/schotek/malachi/backend/internal/calendar/ics"
	"github.com/schotek/malachi/backend/internal/tasksync"
	"github.com/schotek/malachi/backend/pkg/api"
)

// The CalDAV implementation of tasksync.Provider: the task lists of an account are the
// collections of its home set whose component set holds VTODO
// (ListCalendars' TaskLists), one resource is one task (the master VTODO
// of its first UID), and a change is a patch of the stored resource
// (calendar.PatchTodo) written with If-Match.
//
// Every byte from the server is hostile: hrefs outside the list's
// collection are ignored, resources go through calendar.ParseTodo (its
// limits, a recover boundary here as well), errors leave as *api.Error,
// tasksync.ErrGone or *tasksync.ConflictError.
//
// Remote ids are absolute URLs: a list is its collection's URL, a task
// its resource's URL, on the origin of the home set.

// TaskDataVersion is the version of how the provider maps the server's
// tasks (tasksync.Versioned); a change lists every list again.
const TaskDataVersion = 1

// TaskProviderOptions configure NewTaskProvider.
type TaskProviderOptions struct {
	// Zone is the user's zone: it reads floating and date due dates and
	// the reminders relative to them, and writes them back (the same zone
	// both ways). Nil = UTC.
	Zone *time.Location
	Now  func() time.Time
	Log  *slog.Logger
}

// TaskProvider is one CalDAV account's task source.
type TaskProvider struct {
	c    *Client
	zone *time.Location
	now  func() time.Time
	log  *slog.Logger

	mu sync.Mutex
	// others are the resources of a list that are not tasks (an event of
	// a mixed collection, an object that does not read), URL → ETag, so
	// that a pass does not fetch them again while they are unchanged. In
	// memory only: after a restart they are fetched once more.
	others map[string]map[string]string
}

var (
	_ tasksync.Provider  = (*TaskProvider)(nil)
	_ tasksync.Versioned = (*TaskProvider)(nil)
)

// NewTaskProvider builds the task provider over client (the account's
// client, as for NewProvider).
func NewTaskProvider(client *Client, opts TaskProviderOptions) *TaskProvider {
	p := &TaskProvider{c: client, zone: opts.Zone, now: opts.Now, log: opts.Log, others: map[string]map[string]string{}}
	if p.zone == nil {
		p.zone = time.UTC
	}
	if p.now == nil {
		p.now = time.Now
	}
	if p.log == nil {
		p.log = slog.New(slog.DiscardHandler)
	}
	return p
}

// DataVersion is TaskDataVersion.
func (p *TaskProvider) DataVersion() int { return TaskDataVersion }

// Features: a VTODO due date may carry a time.
func (p *TaskProvider) Features(tasksync.StoredList) tasksync.Features {
	return tasksync.Features{DueTime: true}
}

// ---------------------------------------------------------------------------
// Lists
// ---------------------------------------------------------------------------

// Lists are the VTODO collections of the home set, in the server's order;
// read only unless the privileges allow writing.
func (p *TaskProvider) Lists(ctx context.Context) ([]tasksync.RemoteList, error) {
	info, err := p.c.ListCalendars(ctx)
	if err != nil {
		return nil, ToAPIError(err)
	}
	home, err := url.Parse(info.HomeSetURL)
	if err != nil || home.Host == "" {
		return nil, malformed("the home set does not parse")
	}
	out := make([]tasksync.RemoteList, 0, len(info.TaskLists))
	for _, l := range info.TaskLists {
		out = append(out, tasksync.RemoteList{
			RemoteID: absolute(home, l.Href), Name: l.Name, Color: l.Color,
			ReadOnly: l.Access != api.CalendarAccessWrite,
		})
	}
	return out, nil
}

// absolute is path on the origin of base.
func absolute(base *url.URL, path string) string {
	return (&url.URL{Scheme: base.Scheme, Host: base.Host}).String() + path
}

// collection is a list's collection URL (a trailing slash).
func (p *TaskProvider) collection(list tasksync.StoredList) (*url.URL, error) {
	u, err := p.c.URL(list.RemoteID)
	if err != nil {
		return nil, err
	}
	if !strings.HasSuffix(u.Path, "/") {
		u.Path += "/"
	}
	return u, nil
}

// member is the URL of path when it is a resource directly in coll ("" else:
// another collection, the collection itself, something nested).
func member(coll *url.URL, path string) string {
	base := coll.EscapedPath()
	rest, ok := strings.CutPrefix(path, base)
	if !ok || rest == "" || strings.Contains(rest, "/") {
		return ""
	}
	return absolute(coll, path)
}

// ---------------------------------------------------------------------------
// Sync
// ---------------------------------------------------------------------------

func taskSyncErr(err error) error {
	if errors.Is(err, ErrTooManyResources) {
		e := api.NewError(api.CodeServerError, "caldav: more than %d tasks in the list", MaxResources)
		e.Data = map[string]string{"reason": "tooManyTasks"}
		return e
	}
	return ToAPIError(err)
}

// Sync is one pass over a list: the depth-0 state, then sync-collection
// with the stored token, else a listing of the VTODO resources
// (calendar-query with a VTODO comp-filter and no time range, else every
// member); changed resources are fetched by multiget in batches. A
// listing names every task (Full).
func (p *TaskProvider) Sync(ctx context.Context, list tasksync.StoredList, known map[string]string, sink tasksync.Sink) (tasksync.SyncState, error) {
	coll, err := p.collection(list)
	if err != nil {
		return tasksync.SyncState{}, ToAPIError(err)
	}
	st, err := p.c.State(ctx, coll.String())
	if err != nil {
		return tasksync.SyncState{}, taskSyncErr(err)
	}
	if (st.CTag != "" || st.SyncToken != "") && st.CTag == list.CTag && st.SyncToken == list.SyncToken {
		return tasksync.SyncState{Token: list.SyncToken, CTag: list.CTag}, nil
	}
	tp := &taskPass{p: p, coll: coll, key: list.RemoteID, known: known, sink: sink}
	if list.SyncToken != "" && st.SupportsSync {
		tok, err := tp.incremental(ctx, list.SyncToken)
		switch {
		case err == nil:
			return tasksync.SyncState{Token: tok, CTag: st.CTag}, nil
		case errors.Is(err, ErrInvalidSyncToken):
			p.log.Debug("caldav: sync token of a task list refused, listing it")
		default:
			return tasksync.SyncState{}, taskSyncErr(err)
		}
	}
	if err := tp.listing(ctx); err != nil {
		return tasksync.SyncState{}, taskSyncErr(err)
	}
	tok := ""
	if st.SupportsSync {
		tok = st.SyncToken
	}
	return tasksync.SyncState{Token: tok, CTag: st.CTag, Full: true}, nil
}

// taskPass is the state of one Sync.
type taskPass struct {
	p     *TaskProvider
	coll  *url.URL
	key   string // the list's remote id (TaskProvider.others)
	known map[string]string
	sink  tasksync.Sink
}

// other reads and writes the list's resources that are not tasks.
func (tp *taskPass) other(u string) (string, bool) {
	tp.p.mu.Lock()
	defer tp.p.mu.Unlock()
	e, ok := tp.p.others[tp.key][u]
	return e, ok
}

func (tp *taskPass) setOther(u, etag string) {
	tp.p.mu.Lock()
	defer tp.p.mu.Unlock()
	m := tp.p.others[tp.key]
	if m == nil {
		m = map[string]string{}
		tp.p.others[tp.key] = m
	}
	if len(m) < MaxResources {
		m[u] = etag
	}
}

func (tp *taskPass) dropOther(u string) {
	tp.p.mu.Lock()
	defer tp.p.mu.Unlock()
	delete(tp.p.others[tp.key], u)
}

// keepOthers forgets the non-tasks that were not listed.
func (tp *taskPass) keepOthers(listed map[string]bool) {
	tp.p.mu.Lock()
	defer tp.p.mu.Unlock()
	for u := range tp.p.others[tp.key] {
		if !listed[u] {
			delete(tp.p.others[tp.key], u)
		}
	}
}

// fresh reports whether a listed resource need not be fetched: a stored
// task or a known non-task with the same (non-empty) ETag.
func (tp *taskPass) fresh(u, etag string) (task, ok bool) {
	if etag == "" {
		return false, false
	}
	if e, has := tp.known[u]; has && e == etag {
		return true, true
	}
	if e, has := tp.other(u); has && e == etag {
		return false, true
	}
	return false, false
}

// incremental follows sync-collection from token and returns the new
// token.
func (tp *taskPass) incremental(ctx context.Context, token string) (string, error) {
	var fetch []string
	seen := map[string]bool{}
	for round := 0; ; round++ {
		if round >= maxSyncRounds {
			return "", malformed("sync-collection truncation does not end")
		}
		res, err := tp.p.c.SyncCollection(ctx, tp.coll.String(), token)
		if err != nil {
			return "", err
		}
		for _, h := range res.Removed {
			u := member(tp.coll, NormaliseHref(h))
			if u == "" {
				continue
			}
			tp.dropOther(u)
			if _, has := tp.known[u]; has {
				if err := tp.sink.Remove(u); err != nil {
					return "", err
				}
				delete(tp.known, u)
			}
		}
		for _, r := range res.Changed {
			path := NormaliseHref(r.Href)
			u := member(tp.coll, path)
			if u == "" || seen[u] {
				continue
			}
			if _, ok := tp.fresh(u, r.ETag); ok {
				continue
			}
			seen[u] = true
			fetch = append(fetch, path)
		}
		if len(fetch) > MaxResources {
			return "", ErrTooManyResources
		}
		if res.Token == "" || res.Token == token || !res.Truncated {
			token = res.Token
			break
		}
		token = res.Token
	}
	if err := tp.fetch(ctx, fetch); err != nil {
		return "", err
	}
	return token, nil
}

// listing lists the VTODO resources, names the unchanged tasks (Seen),
// fetches the rest; the engine removes the stored tasks not named.
func (tp *taskPass) listing(ctx context.Context) error {
	res, _, err := tp.p.c.QueryComponentETags(ctx, tp.coll.String(), "VTODO")
	if err != nil {
		return err
	}
	listed := map[string]bool{}
	var fetch []string
	for _, r := range res {
		path := NormaliseHref(r.Href)
		u := member(tp.coll, path)
		if u == "" || listed[u] {
			continue
		}
		listed[u] = true
		if task, ok := tp.fresh(u, r.ETag); ok {
			if task {
				tp.sink.Seen(u)
			}
			continue
		}
		fetch = append(fetch, path)
	}
	tp.keepOthers(listed)
	return tp.fetch(ctx, fetch)
}

// fetch reads paths in batches and hands each task to the sink.
func (tp *taskPass) fetch(ctx context.Context, paths []string) error {
	for start := 0; start < len(paths); start += MultigetBatch {
		objs, err := tp.p.c.Multiget(ctx, tp.coll.String(), paths[start:min(start+MultigetBatch, len(paths))])
		if err != nil {
			return err
		}
		for _, o := range objs {
			if err := tp.take(o); err != nil {
				return err
			}
		}
	}
	return nil
}

// take stores, removes or sets aside one fetched resource.
func (tp *taskPass) take(o Object) error {
	u := member(tp.coll, NormaliseHref(o.Href))
	if u == "" {
		return nil
	}
	if o.Status == http.StatusNotFound {
		tp.dropOther(u)
		return tp.forget(u)
	}
	if !o.TooLarge {
		if t, ok := tp.p.task(u, o.ETag, o.Data); ok {
			tp.dropOther(u)
			return tp.sink.Upsert(t)
		}
	}
	// Not a task (an event, too big, not readable): set aside until its
	// ETag changes; a task it used to be leaves the list.
	tp.setOther(u, o.ETag)
	tp.p.log.Debug("caldav: resource of a task list is not a task", "tooLarge", o.TooLarge)
	return tp.forget(u)
}

// forget removes the stored task u, when there is one.
func (tp *taskPass) forget(u string) error {
	if _, has := tp.known[u]; !has {
		return nil
	}
	delete(tp.known, u)
	return tp.sink.Remove(u)
}

// ---------------------------------------------------------------------------
// Mapping
// ---------------------------------------------------------------------------

// parseTodo is calendar.ParseTodo behind a recover boundary.
func parseTodo(data []byte, opts calendar.TodoReadOptions) (t calendar.Todo, err error) {
	defer func() {
		if r := recover(); r != nil {
			t, err = calendar.Todo{}, malformed("task does not read")
		}
	}()
	return calendar.ParseTodo(data, opts)
}

// task maps one resource; ok false when it holds no task that reads. A
// resource of several UIDs is the task of its first one.
func (p *TaskProvider) task(u, etag string, data []byte) (tasksync.RemoteTask, bool) {
	if len(data) == 0 || len(data) > api.MaxICSBytes {
		return tasksync.RemoteTask{}, false
	}
	td, err := parseTodo(data, calendar.TodoReadOptions{Zone: p.zone})
	if err != nil {
		return tasksync.RemoteTask{}, false
	}
	for _, pr := range td.Problems {
		if pr.Code == calendar.ProblemMixedUIDs {
			p.log.Debug("caldav: task resource with several UIDs, the first one read")
			break
		}
	}
	return remoteTask(u, etag, data, td), true
}

func remoteTask(u, etag string, data []byte, td calendar.Todo) tasksync.RemoteTask {
	t := tasksync.RemoteTask{
		RemoteID: u, ETag: etag, Raw: data, RawKind: "ics", MatchKey: td.UID,
		Title: td.Title, Notes: td.Notes, Status: td.Status, CompletedAt: td.CompletedAt,
		RemindAt: td.RemindAt, Importance: td.Importance, Recurrence: td.Recurrence,
		ReadOnly: td.ReadOnlyReason, Created: td.Created, Modified: td.Modified,
	}
	if !td.ReadOnly {
		t.ReadOnly = ""
	}
	if td.Due != nil {
		d := td.Due.API()
		t.Due = &d
	}
	return t
}

// ---------------------------------------------------------------------------
// Writes
// ---------------------------------------------------------------------------

// changeOf is the patch of a task input.
func changeOf(in api.TaskInput) calendar.TodoChange {
	return calendar.TodoChange{Title: in.Title, Notes: in.Notes, Due: in.Due, Reminder: in.Reminder, Importance: in.Importance}
}

func (p *TaskProvider) writeOptions(uid string) calendar.TodoWriteOptions {
	return calendar.TodoWriteOptions{Now: p.now().UTC(), Zone: p.zone, UID: uid}
}

// readOnly is the error of a write of a task or list that cannot be
// changed: recurrenceUnsupported for a repeating task, else
// taskListReadOnly with the reason.
func readOnly(reason api.TaskReadOnlyReason) error {
	if reason == api.TaskReadOnlyRecurring {
		return api.NewError(api.CodeRecurrenceUnsupported, "caldav: repeating tasks cannot be changed")
	}
	e := api.NewError(api.CodeTaskListReadOnly, "caldav: the task cannot be changed")
	e.Data = api.TaskListReadOnlyData{Reason: reason}
	return e
}

// todoErr maps an error of PatchTodo or CreateTodo.
func todoErr(err error) error {
	var ro *calendar.TaskReadOnlyError
	switch {
	case errors.As(err, &ro):
		return readOnly(ro.Reason)
	case errors.Is(err, calendar.ErrTaskInput):
		return api.NewError(api.CodeInvalidArgument, "%s", strings.TrimPrefix(err.Error(), "calendar: "))
	case errors.Is(err, calendar.ErrNoTask):
		return api.NewError(api.CodeMalformedCalendar, "caldav: the stored resource holds no task")
	case errors.Is(err, ics.ErrTooBig):
		return api.NewError(api.CodeInvalidArgument, "caldav: task over %d bytes", api.MaxICSBytes)
	}
	return api.NewError(api.CodeMalformedCalendar, "caldav: the task does not write")
}

// Create stores a new task: a fresh UID, its resource <collection>/<uid>.ics
// written with If-None-Match: *. The link to a message is not written to
// the server.
func (p *TaskProvider) Create(ctx context.Context, list tasksync.StoredList, in api.TaskInput, _ *tasksync.LinkedMessage) (tasksync.RemoteTask, error) {
	if list.ReadOnly {
		return tasksync.RemoteTask{}, readOnly(api.TaskReadOnlyList)
	}
	coll, err := p.collection(list)
	if err != nil {
		return tasksync.RemoteTask{}, ToAPIError(err)
	}
	uid := NewUID()
	data, err := calendar.CreateTodo(uid, changeOf(in), p.writeOptions(""))
	if err != nil {
		return tasksync.RemoteTask{}, todoErr(err)
	}
	if len(data) > api.MaxICSBytes {
		return tasksync.RemoteTask{}, api.NewError(api.CodeInvalidArgument, "caldav: task over %d bytes", api.MaxICSBytes)
	}
	path := ObjectHref(coll.EscapedPath(), uid)
	tag, back, err := p.c.PutRead(ctx, path, data, "")
	if err != nil {
		switch {
		case IsForbidden(err):
			return tasksync.RemoteTask{}, readOnly(api.TaskReadOnlyList)
		case IsConflict(err):
			return tasksync.RemoteTask{}, api.NewError(api.CodeServerError, "caldav: the server already has a task of that UID")
		}
		return tasksync.RemoteTask{}, ToAPIError(err)
	}
	return p.written(absolute(coll, path), uid, data, tag, back)
}

// written is the task as the server stored it: its own copy when it
// sent one back (a PUT without an ETag: it may have rewritten the
// object), else data with the new ETag.
func (p *TaskProvider) written(u, uid string, data []byte, etag string, back *Object) (tasksync.RemoteTask, error) {
	if back != nil && len(back.Data) > 0 {
		if td, err := parseTodo(back.Data, calendar.TodoReadOptions{UID: uid, Zone: p.zone}); err == nil {
			return remoteTask(u, back.ETag, back.Data, td), nil
		}
		p.log.Debug("caldav: the server's copy of a written task does not read, keeping the written one")
	}
	td, err := parseTodo(data, calendar.TodoReadOptions{UID: uid, Zone: p.zone})
	if err != nil {
		return tasksync.RemoteTask{}, ToAPIError(err)
	}
	return remoteTask(u, etag, data, td), nil
}

// Update patches the stored resource with the change.
func (p *TaskProvider) Update(ctx context.Context, list tasksync.StoredList, stored tasksync.StoredTask, patch api.TaskInput) (tasksync.RemoteTask, error) {
	return p.patch(ctx, list, stored, changeOf(patch))
}

// Complete marks the task done or opens it again.
func (p *TaskProvider) Complete(ctx context.Context, list tasksync.StoredList, stored tasksync.StoredTask, done bool) (tasksync.RemoteTask, error) {
	return p.patch(ctx, list, stored, calendar.TodoChange{Done: &done})
}

// object is the URL of a stored task, which must be in the list's
// collection.
func (p *TaskProvider) object(list tasksync.StoredList, stored tasksync.StoredTask) (string, error) {
	coll, err := p.collection(list)
	if err != nil {
		return "", ToAPIError(err)
	}
	u, err := p.c.URL(stored.RemoteID)
	if err != nil {
		return "", ToAPIError(err)
	}
	if !sameOrigin(u, coll) || member(coll, u.EscapedPath()) == "" {
		return "", api.NewError(api.CodeInvalidArgument, "caldav: the task is not in its list")
	}
	return absolute(coll, u.EscapedPath()), nil
}

// patch writes ch over the stored resource with If-Match: the stored raw
// and ETag, else (no raw, no ETag) the server's copy read first.
func (p *TaskProvider) patch(ctx context.Context, list tasksync.StoredList, stored tasksync.StoredTask, ch calendar.TodoChange) (tasksync.RemoteTask, error) {
	if list.ReadOnly {
		return tasksync.RemoteTask{}, readOnly(api.TaskReadOnlyList)
	}
	u, err := p.object(list, stored)
	if err != nil {
		return tasksync.RemoteTask{}, err
	}
	raw, etag := stored.Raw, stored.ETag
	if len(raw) == 0 || stored.RawKind != "ics" || etag == "" {
		o, err := p.c.Get(ctx, u)
		if err != nil {
			return tasksync.RemoteTask{}, p.readErr(err)
		}
		if stored.ETag != "" && o.ETag != "" && o.ETag != stored.ETag {
			return tasksync.RemoteTask{}, p.conflictOf(u, stored.MatchKey, o)
		}
		raw, etag = o.Data, o.ETag
	}
	out, changed, err := calendar.PatchTodo(raw, ch, p.writeOptions(stored.MatchKey))
	if err != nil {
		return tasksync.RemoteTask{}, todoErr(err)
	}
	if !changed {
		td, err := parseTodo(raw, calendar.TodoReadOptions{UID: stored.MatchKey, Zone: p.zone})
		if err != nil {
			return tasksync.RemoteTask{}, todoErr(err)
		}
		return remoteTask(u, etag, raw, td), nil
	}
	if etag == "" {
		// Without a version If-Match cannot hold the write to the copy
		// it changed.
		return tasksync.RemoteTask{}, api.NewError(api.CodeServerError, "caldav: the server names no version of the task")
	}
	if len(out) > api.MaxICSBytes {
		return tasksync.RemoteTask{}, api.NewError(api.CodeInvalidArgument, "caldav: task over %d bytes", api.MaxICSBytes)
	}
	tag, back, err := p.c.PutRead(ctx, u, out, etag)
	if err != nil {
		return tasksync.RemoteTask{}, p.writeErr(ctx, u, stored.MatchKey, err)
	}
	td, err := parseTodo(out, calendar.TodoReadOptions{UID: stored.MatchKey, Zone: p.zone})
	if err != nil {
		return tasksync.RemoteTask{}, todoErr(err)
	}
	return p.written(u, td.UID, out, tag, back)
}

// Delete removes the stored task's version (If-Match its ETag; without
// one, the version the server has now).
func (p *TaskProvider) Delete(ctx context.Context, list tasksync.StoredList, stored tasksync.StoredTask) error {
	if list.ReadOnly {
		return readOnly(api.TaskReadOnlyList)
	}
	u, err := p.object(list, stored)
	if err != nil {
		return err
	}
	etag := stored.ETag
	if etag == "" {
		o, err := p.c.Get(ctx, u)
		if err != nil {
			return p.readErr(err)
		}
		etag = o.ETag
	}
	if err := p.c.Delete(ctx, u, etag); err != nil {
		return p.writeErr(ctx, u, stored.MatchKey, err)
	}
	return nil
}

// readErr maps a failed GET of a task.
func (p *TaskProvider) readErr(err error) error {
	if IsGone(err) {
		return tasksync.ErrGone
	}
	return ToAPIError(err)
}

// writeErr maps a failed PUT or DELETE: 412 is a conflict with the
// server's copy (read again), 404/410 gone, 403 a read-only list.
func (p *TaskProvider) writeErr(ctx context.Context, u, uid string, err error) error {
	switch {
	case IsGone(err):
		return tasksync.ErrGone
	case IsForbidden(err):
		return readOnly(api.TaskReadOnlyList)
	case !IsConflict(err):
		return ToAPIError(err)
	}
	o, gerr := p.c.Get(ctx, u)
	if gerr != nil {
		if IsGone(gerr) {
			return tasksync.ErrGone
		}
		return &tasksync.ConflictError{}
	}
	return p.conflictOf(u, uid, o)
}

// conflictOf is the conflict with the server's copy o (Server empty when
// it does not read as a task).
func (p *TaskProvider) conflictOf(u, uid string, o Object) error {
	td, err := parseTodo(o.Data, calendar.TodoReadOptions{UID: uid, Zone: p.zone})
	if err != nil && uid != "" {
		td, err = parseTodo(o.Data, calendar.TodoReadOptions{Zone: p.zone})
	}
	if err != nil {
		return &tasksync.ConflictError{}
	}
	return &tasksync.ConflictError{Server: remoteTask(u, o.ETag, o.Data, td)}
}

// ---------------------------------------------------------------------------
// Client
// ---------------------------------------------------------------------------

// QueryComponentETags lists the objects of collection holding component
// comp (VTODO, VEVENT) with a calendar-query comp-filter and no time
// range (RFC 4791 §7.8). A server that refuses the query is asked with a
// depth-1 PROPFIND for every member instead; filtered reports which of
// the two answered.
func (c *Client) QueryComponentETags(ctx context.Context, collection, comp string) (res []Resource, filtered bool, err error) {
	if comp == "" || len(comp) > 32 || !isToken(comp) {
		return nil, false, api.NewError(api.CodeInvalidArgument, "caldav: unusable component name")
	}
	u, err := c.URL(collection)
	if err != nil {
		return nil, false, err
	}
	ms, err := c.report(ctx, u, "1", componentQueryBody(comp))
	if err != nil {
		if refused(err) {
			res, err := c.listETags(ctx, u)
			return res, false, err
		}
		return nil, false, err
	}
	res, err = members(ms, u.EscapedPath())
	return res, true, err
}

// componentQueryBody asks for the hrefs and ETags of the objects holding
// comp.
func componentQueryBody(comp string) []byte {
	var b strings.Builder
	b.WriteString(`<?xml version="1.0" encoding="utf-8"?><c:calendar-query` + nsDecl + `>`)
	propList(&b, []xml.Name{PropGetETag})
	b.WriteString(`<c:filter><c:comp-filter name="VCALENDAR"><c:comp-filter name="` + escapeText(comp) + `"/>`)
	b.WriteString(`</c:comp-filter></c:filter></c:calendar-query>`)
	return []byte(b.String())
}
