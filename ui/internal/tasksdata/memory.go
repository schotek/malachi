// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasksdata

import (
	"encoding/json"
	"slices"
	"strconv"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/tasks"
)

// The in-memory source: the sample tasks of MALACHI_TASKS_SAMPLES
// (NewSampleSource) and the controllers' tests. Reads answer from the
// data the daemon's way (tasks.Filter, tasks.CountsOf); writes answer
// ErrPreview, unless a test turns EmulatesWrites on: then each write is
// recorded in Writes, fails with the error a test put in Failures (by
// method name), answers taskConflict with the stored task when the
// version does not match, or changes the data the simplest way. The
// lists' visibility always works: it only changes what is shown. Every
// answer comes through the loop, after the data changed and the
// observers heard of it.

// Write is a write as the in-memory source received it.
type Write struct {
	Method string
	Params any
}

// InMemorySource is a DataSource over tasks.Samples.
type InMemorySource struct {
	loop   board.Loop
	env    tasks.Env
	now    func() time.Time
	data   tasks.Samples
	snap   Snapshot
	obs    observers
	writes []Write
	reads  []string
	next   int

	// EmulatesWrites: writes change the data instead of answering
	// ErrPreview.
	EmulatesWrites bool
	// Failures is the error a method answers, by its name.
	Failures map[string]*api.Error
}

// NewInMemorySource holds data; now is the clock of the groups; answers go
// through loop (nil = at once).
func NewInMemorySource(data tasks.Samples, loc *time.Location, now func() time.Time, loop board.Loop) *InMemorySource {
	if loc == nil {
		loc = time.Local
	}
	if now == nil {
		now = time.Now
	}
	m := &InMemorySource{loop: loop, env: tasks.Env{Tr: identity{}, Format: calendar.EnglishStrftime, Loc: loc},
		now: now, data: cloneSamples(data), Failures: map[string]*api.Error{}}
	m.snap = m.snapshotOf(PhaseReady)
	return m
}

// NewSampleSource is the sample tasks of now in loc.
func NewSampleSource(now time.Time, loc *time.Location, loop board.Loop) *InMemorySource {
	if loc == nil {
		loc = time.Local
	}
	return NewInMemorySource(tasks.SampleData(now, loc), loc, func() time.Time { return now }, loop)
}

// identity is a translator for the source's own date arithmetic (no text
// leaves it).
type identity struct{}

func (identity) T(s string) string { return s }

func (identity) N(s, p string, n int) string {
	if n == 1 {
		return s
	}
	return p
}

func (identity) C(_, s string) string { return s }

func cloneSamples(s tasks.Samples) tasks.Samples {
	return tasks.Samples{Lists: slices.Clone(s.Lists), Accounts: slices.Clone(s.Accounts),
		Tasks: slices.Clone(s.Tasks), MailAccounts: slices.Clone(s.MailAccounts)}
}

// Snapshot implements DataSource.
func (m *InMemorySource) Snapshot() Snapshot { return m.snap }

// Data is the data held now.
func (m *InMemorySource) Data() tasks.Samples { return m.data }

// Writes are the writes received, in order.
func (m *InMemorySource) Writes() []Write { return m.writes }

// Reads are the methods of the reads received, in order.
func (m *InMemorySource) Reads() []string { return m.reads }

// Refresh implements DataSource: nothing to ask.
func (m *InMemorySource) Refresh() {}

// Observers is the number of observers installed (tests).
func (m *InMemorySource) Observers() int { return m.obs.o.Len() }

// Observe implements DataSource.
func (m *InMemorySource) Observe(f func(Change)) *board.ObserverToken { return m.obs.add(f) }

func (m *InMemorySource) answer(f func()) { post(m.loop, f) }

// snapshotOf is the data's snapshot with recounted lists and groups.
func (m *InMemorySource) snapshotOf(phase Phase) Snapshot {
	now := m.now()
	lists := slices.Clone(m.data.Lists)
	for i := range lists {
		lists[i].OpenCount = 0
		for _, t := range m.data.Tasks {
			if t.ListID == lists[i].ID && !tasks.IsClosed(t) {
				lists[i].OpenCount++
			}
		}
	}
	return Snapshot{Phase: phase, Lists: lists, Accounts: slices.Clone(m.data.Accounts),
		Counts: tasks.CountsOf(m.data.Tasks, lists, now, m.env), MailAccounts: slices.Clone(m.data.MailAccounts)}
}

// Replace replaces the data in a phase.
func (m *InMemorySource) Replace(data tasks.Samples, phase Phase) {
	m.data = cloneSamples(data)
	m.republish(phase)
	m.obs.notify(Change{Kind: ChangeTasks})
}

func (m *InMemorySource) republish(phase Phase) {
	s := m.snapshotOf(phase)
	if s.Equal(m.snap) {
		return
	}
	m.snap = s
	m.obs.notify(Change{Kind: ChangeSnapshot})
}

// Handle implements DataSource: a notification only tells the observers.
func (m *InMemorySource) Handle(method string, raw json.RawMessage) bool {
	switch method {
	case api.NotifyTasksChanged:
		m.obs.notify(Change{Kind: ChangeTasks})
	case api.NotifyTaskAlert:
		var n api.TaskAlertNotification
		if json.Unmarshal(raw, &n) == nil {
			a := n.Alert
			m.obs.notify(Change{Kind: ChangeAlert, Alert: &a})
		}
	default:
		return false
	}
	return true
}

// Tasks implements DataSource.
func (m *InMemorySource) Tasks(q api.TaskListParams, done func([]api.Task, *api.Error)) {
	m.reads = append(m.reads, api.MethodTaskList)
	if e := m.Failures[api.MethodTaskList]; e != nil {
		m.answer(func() { done(nil, e) })
		return
	}
	ts, _ := m.CachedTasks(q)
	m.answer(func() { done(ts, nil) })
}

// CachedTasks implements DataSource: always the data.
func (m *InMemorySource) CachedTasks(q api.TaskListParams) ([]api.Task, bool) {
	return tasks.Filter(m.data.Tasks, m.snap.Lists, q, m.now(), m.env), true
}

// Task implements DataSource.
func (m *InMemorySource) Task(id api.TaskID, _ bool, done func(*api.Task, *api.Error)) {
	m.reads = append(m.reads, api.MethodTaskGet)
	t, ok := m.CachedTask(id)
	m.answer(func() {
		if e := m.Failures[api.MethodTaskGet]; e != nil {
			call(done, nil, e)
		} else if !ok {
			call(done, nil, &api.Error{Code: api.CodeTaskNotFound, Message: "no task"})
		} else {
			call(done, &t, nil)
		}
	})
}

// CachedTask implements DataSource.
func (m *InMemorySource) CachedTask(id api.TaskID) (api.Task, bool) {
	i := m.index(id)
	if i < 0 {
		return api.Task{}, false
	}
	return m.data.Tasks[i], true
}

func (m *InMemorySource) index(id api.TaskID) int {
	return slices.IndexFunc(m.data.Tasks, func(t api.Task) bool { return t.ID == id })
}

// Search implements DataSource: a plain substring of the title or notes.
func (m *InMemorySource) Search(p api.TaskSearchParams, done func(*api.TaskSearchResult, *api.Error)) {
	m.reads = append(m.reads, api.MethodTaskSearch)
	q := strings.ToLower(strings.TrimSpace(p.Query))
	r := &api.TaskSearchResult{Tasks: []api.Task{}}
	for _, t := range m.data.Tasks {
		if q == "" || !p.IncludeDone && tasks.IsClosed(t) || len(p.ListIDs) > 0 && !slices.Contains(p.ListIDs, t.ListID) {
			continue
		}
		if strings.Contains(strings.ToLower(t.Title), q) || strings.Contains(strings.ToLower(t.Notes), q) {
			t.Notes, t.Links = "", nil
			r.Tasks = append(r.Tasks, t)
		}
	}
	r.Total = len(r.Tasks)
	m.answer(func() { call(done, r, nil) })
}

// SetVisible implements DataSource: always works.
func (m *InMemorySource) SetVisible(id api.TaskListID, visible bool) {
	v := visible
	m.writes = append(m.writes, Write{api.MethodTaskListSet, api.TaskListSetParams{ListID: id, Visible: &v}})
	for i := range m.data.Lists {
		if m.data.Lists[i].ID == id {
			m.data.Lists[i].Visible = visible
		}
	}
	m.republish(m.snap.Phase)
	m.obs.notify(Change{Kind: ChangeTasks})
}

// write is the common start of a write: recorded, refused over the
// samples or by a failure; nil to go on.
func (m *InMemorySource) write(method string, params any) *api.Error {
	if !m.EmulatesWrites {
		return ErrPreview
	}
	m.writes = append(m.writes, Write{method, params})
	return m.Failures[method]
}

// bump gives t a new version and modification time.
func (m *InMemorySource) bump(t *api.Task) {
	v, _ := strconv.Atoi(t.Version)
	t.Version = strconv.Itoa(v + 1)
	at := m.now().UTC()
	t.Modified = &at
}

// conflict is taskConflict with the stored task when version is not its.
func (m *InMemorySource) conflict(i int, version string) *api.Error {
	if version == "" || version == m.data.Tasks[i].Version {
		return nil
	}
	return &api.Error{Code: api.CodeTaskConflict, Message: "version", Data: api.TaskConflictData{Server: m.data.Tasks[i]}}
}

func (m *InMemorySource) changed() {
	m.republish(m.snap.Phase)
	m.obs.notify(Change{Kind: ChangeTasks})
}

// SetDefault implements DataSource.
func (m *InMemorySource) SetDefault(id api.TaskListID, done func(*api.Error)) {
	yes := true
	if e := m.write(api.MethodTaskListSet, api.TaskListSetParams{ListID: id, IsDefault: &yes}); e != nil {
		m.answer(func() { callErr(done, e) })
		return
	}
	for i := range m.data.Lists {
		m.data.Lists[i].IsDefault = m.data.Lists[i].ID == id
	}
	m.republish(m.snap.Phase)
	m.answer(func() { callErr(done, nil) })
}

// Create implements DataSource.
func (m *InMemorySource) Create(p api.TaskCreateParams, done func(*api.Task, *api.Error)) {
	if e := m.write(api.MethodTaskCreate, p); e != nil {
		m.answer(func() { call(done, nil, e) })
		return
	}
	l, ok := m.snap.List(p.ListID)
	if !ok || l.ReadOnly {
		e := &api.Error{Code: api.CodeTaskListReadOnly, Message: "list", Data: api.TaskListReadOnlyData{Reason: api.TaskReadOnlyList}}
		m.answer(func() { call(done, nil, e) })
		return
	}
	m.next++
	at := m.now().UTC()
	t := api.Task{ID: tasks.SampleID(m.next), ListID: p.ListID, AccountID: l.AccountID, Status: api.TaskOpen,
		Importance: api.TaskImportanceNormal, Version: "1", Created: &at, Modified: &at}
	apply(&t, p.Task)
	if p.Message != nil {
		t.Link = &api.TaskLink{AccountID: p.Message.AccountID, MessageID: p.Message.MessageID, RFCMessageID: "sample@example.invalid"}
	}
	m.data.Tasks = append(m.data.Tasks, t)
	m.changed()
	m.answer(func() { call(done, &t, nil) })
}

// apply changes t by the patch in.
func apply(t *api.Task, in api.TaskInput) {
	if in.Title != nil {
		t.Title = *in.Title
	}
	if in.Notes != nil {
		t.Notes, t.HasNotes = *in.Notes, *in.Notes != ""
	}
	if in.Due != nil {
		if in.Due.Date == "" {
			t.Due = nil
		} else {
			d := *in.Due
			t.Due = &d
		}
	}
	if in.Reminder != nil {
		t.RemindAt = in.Reminder.At
	}
	if in.Importance != nil {
		t.Importance = *in.Importance
	}
}

// Update implements DataSource.
func (m *InMemorySource) Update(p api.TaskUpdateParams, done func(*api.Task, *api.Error)) {
	if e := m.write(api.MethodTaskUpdate, p); e != nil {
		m.answer(func() { call(done, nil, e) })
		return
	}
	i := m.index(p.TaskID)
	if i < 0 {
		m.answer(func() { call(done, nil, &api.Error{Code: api.CodeTaskNotFound, Message: "no task"}) })
		return
	}
	if e := m.conflict(i, p.Version); e != nil {
		m.obs.notify(Change{Kind: ChangeTask, Task: p.TaskID})
		m.answer(func() { call(done, nil, e) })
		return
	}
	t := &m.data.Tasks[i]
	apply(t, p.Task)
	m.bump(t)
	out := *t
	m.obs.notify(Change{Kind: ChangeTask, Task: t.ID})
	m.changed()
	m.answer(func() { call(done, &out, nil) })
}

// Complete implements DataSource.
func (m *InMemorySource) Complete(t api.Task, isDone bool, done func(*api.Task, *api.Error)) {
	e := m.write(api.MethodTaskComplete, api.TaskCompleteParams{TaskID: t.ID, Done: isDone, Version: t.Version})
	i := m.index(t.ID)
	if e == nil && i < 0 {
		e = &api.Error{Code: api.CodeTaskNotFound, Message: "no task"}
	}
	if e == nil {
		e = m.conflict(i, t.Version)
	}
	if e != nil {
		m.answer(func() {
			m.obs.notify(Change{Kind: ChangeTasks})
			if done == nil {
				m.obs.notify(Change{Kind: ChangeError, Err: e, Task: t.ID})
			}
			call(done, nil, e)
		})
		return
	}
	s := &m.data.Tasks[i]
	*s = checked(*s, isDone, m.now())
	m.bump(s)
	out := *s
	m.changed()
	m.answer(func() { call(done, &out, nil) })
}

// Delete implements DataSource.
func (m *InMemorySource) Delete(p api.TaskDeleteParams, done func(*api.Error)) {
	if e := m.write(api.MethodTaskDelete, p); e != nil {
		m.answer(func() { callErr(done, e) })
		return
	}
	if i := m.index(p.TaskID); i >= 0 {
		if e := m.conflict(i, p.Version); e != nil {
			m.answer(func() { callErr(done, e) })
			return
		}
		m.data.Tasks = slices.Delete(m.data.Tasks, i, i+1)
	}
	m.changed()
	m.answer(func() { callErr(done, nil) })
}

// SnoozeAlert implements DataSource.
func (m *InMemorySource) SnoozeAlert(p api.TaskSnoozeAlertParams, done func(*api.Error)) {
	e := m.write(api.MethodTaskSnoozeAlert, p)
	m.answer(func() { callErr(done, e) })
}

// DismissAlert implements DataSource.
func (m *InMemorySource) DismissAlert(p api.TaskDismissAlertParams, done func(*api.Error)) {
	e := m.write(api.MethodTaskDismissAlert, p)
	m.answer(func() { callErr(done, e) })
}

// LinkCase implements DataSource.
func (m *InMemorySource) LinkCase(p api.BoardLinkTaskParams, done func(*api.Error)) {
	e := m.write(api.MethodBoardLinkTask, p)
	m.answer(func() { callErr(done, e) })
}

// UpdateAccount implements DataSource: the tasks' switch of an account.
func (m *InMemorySource) UpdateAccount(p api.AccountUpdateParams, done func(*api.Error)) {
	if e := m.write(api.MethodAccountUpdate, p); e != nil {
		m.answer(func() { callErr(done, e) })
		return
	}
	if p.Config.Tasks != nil {
		for i := range m.data.Accounts {
			if m.data.Accounts[i].AccountID == p.AccountID {
				m.data.Accounts[i].Sync = p.Config.Tasks.Sync
				m.data.Accounts[i].Status = api.TaskSyncIdle
				if !p.Config.Tasks.Sync {
					m.data.Accounts[i].Status = api.TaskSyncDisabled
				}
			}
		}
	}
	m.changed()
	m.answer(func() { callErr(done, nil) })
}
