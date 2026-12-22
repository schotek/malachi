// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Package tasksdata is the clients' tasks data seam, like calendardata
// for the calendar: where the tasks' controllers (ui/internal/tasksctl)
// get the task lists with their accounts and the smart groups' counts,
// the tasks of a query and single tasks, and where every write of the
// tasks contract (docs/api.md, taskList.* and task.*) goes.
//
// DataSource has two implementations: DaemonSource over board.Caller and
// board.Loop with the raw api.Method* names, and InMemorySource over
// tasks.SampleData (MALACHI_TASKS_SAMPLES and the controllers' tests).
//
// Pure Go: no gotk4. Everything runs on the main loop; a source delivers
// every answer through the board.Loop it was given (Post), so a callback
// never runs before the call that asked for it returns (a nil loop runs
// it at once). Texts are not made here: a refused write carries its
// *api.Error, the controllers turn it into a sentence (tasks.ErrorText).
package tasksdata

import (
	"encoding/json"
	"reflect"
	"slices"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendardata"
)

// SamplesEnv is the switch of the sample tasks, read once at start like
// MALACHI_CALENDAR_SAMPLES: "1" gives a window NewSampleSource instead of
// the daemon's source. A development aid, never the user's data.
const SamplesEnv = "MALACHI_TASKS_SAMPLES"

// Phase is the calendar's: loading, ready, unavailable, failed,
// unsupported (a daemon without tasks).
type Phase = calendardata.Phase

// The phases.
const (
	PhaseLoading     = calendardata.PhaseLoading
	PhaseReady       = calendardata.PhaseReady
	PhaseUnavailable = calendardata.PhaseUnavailable
	PhaseFailed      = calendardata.PhaseFailed
	PhaseUnsupported = calendardata.PhaseUnsupported
)

// ErrPreview is the error of a write over the samples.
var ErrPreview = calendardata.ErrPreview

// IsPreview reports ErrPreview.
func IsPreview(e *api.Error) bool { return calendardata.IsPreview(e) }

// AsError is err as an *api.Error (calendardata.AsError).
func AsError(err error) *api.Error { return calendardata.AsError(err) }

// Snapshot is what the sidebar and Preferences show.
type Snapshot struct {
	Phase Phase
	// Lists are taskList.list's, in its order, with the visibility a
	// pending SetVisible asked for.
	Lists    []api.TaskList
	Accounts []api.TaskAccount
	Counts   api.TaskGroupCounts
	// MailAccounts are account.list's (names and addresses for the
	// groups of Preferences and the consent banner).
	MailAccounts []api.Account
}

// EmptySnapshot is a source's snapshot before the first answer.
func EmptySnapshot() Snapshot { return Snapshot{Phase: PhaseLoading} }

// Equal reports the same snapshot.
func (s Snapshot) Equal(o Snapshot) bool { return reflect.DeepEqual(s, o) }

func (s Snapshot) clone() Snapshot {
	c := s
	c.Lists = slices.Clone(s.Lists)
	c.Accounts = slices.Clone(s.Accounts)
	c.MailAccounts = slices.Clone(s.MailAccounts)
	return c
}

// List is the list of id.
func (s Snapshot) List(id api.TaskListID) (api.TaskList, bool) {
	for _, l := range s.Lists {
		if l.ID == id {
			return l, true
		}
	}
	return api.TaskList{}, false
}

// Account is the tasks' state of an account.
func (s Snapshot) Account(id api.AccountID) (api.TaskAccount, bool) {
	for _, a := range s.Accounts {
		if a.AccountID == id {
			return a, true
		}
	}
	return api.TaskAccount{}, false
}

// MailAccount is account.list's account of id.
func (s Snapshot) MailAccount(id api.AccountID) (api.Account, bool) {
	for _, a := range s.MailAccounts {
		if a.ID == id {
			return a, true
		}
	}
	return api.Account{}, false
}

// AccountLabel is an account's address, else its name, cleaned; "" for
// an unknown one.
func (s Snapshot) AccountLabel(id api.AccountID) string {
	a, _ := s.MailAccount(id)
	if e := board.CleanLine(a.Config.Email, 256); e != "" {
		return e
	}
	return board.CleanLine(a.Config.Name, 256)
}

// ChangeKind is what changed.
type ChangeKind int

// The kinds.
const (
	// ChangeSnapshot: the snapshot changed.
	ChangeSnapshot ChangeKind = iota
	// ChangeTasks: the tasks of the queries changed (a notification, a
	// write, a check mark put in or back); ask again.
	ChangeTasks
	// ChangeTask: one task changed (Task).
	ChangeTask
	// ChangeAlert: a reminder (Alert).
	ChangeAlert
	// ChangeError: a write without its own callback failed (Err; Task
	// for a check mark that was put back).
	ChangeError
)

// Change is what a source tells its observers.
type Change struct {
	Kind ChangeKind
	// Task is the task of ChangeTask, and of a ChangeError whose check
	// mark was put back.
	Task  api.TaskID
	Alert *api.TaskAlert
	Err   *api.Error
}

// DataSource is the seam.
type DataSource interface {
	Snapshot() Snapshot
	Observe(f func(Change)) *board.ObserverToken
	Refresh()
	// Handle takes a notification; true when it was the tasks'.
	Handle(method string, raw json.RawMessage) bool

	// Tasks answers a task.list query (every page; the source adds the
	// zone), with the check marks pending.
	Tasks(q api.TaskListParams, done func([]api.Task, *api.Error))
	// CachedTasks is the last answer to q, with the check marks pending.
	CachedTasks(q api.TaskListParams) ([]api.Task, bool)
	// Task is task.get (from the cache unless reload).
	Task(id api.TaskID, reload bool, done func(*api.Task, *api.Error))
	// CachedTask is the last task.get or write of id.
	CachedTask(id api.TaskID) (api.Task, bool)
	Search(p api.TaskSearchParams, done func(*api.TaskSearchResult, *api.Error))

	// SetVisible shows or hides a list at once and puts it back when the
	// daemon refuses (ChangeError).
	SetVisible(id api.TaskListID, visible bool)
	SetDefault(id api.TaskListID, done func(*api.Error))
	Create(p api.TaskCreateParams, done func(*api.Task, *api.Error))
	// Update stores the server's task of a conflict (ChangeTask) before
	// done gets the error.
	Update(p api.TaskUpdateParams, done func(*api.Task, *api.Error))
	// Complete checks or unchecks t at once (ChangeTasks) and puts the
	// mark back when the daemon refuses (ChangeTasks, then ChangeError
	// with Task); done may be nil.
	Complete(t api.Task, isDone bool, done func(*api.Task, *api.Error))
	Delete(p api.TaskDeleteParams, done func(*api.Error))
	SnoozeAlert(p api.TaskSnoozeAlertParams, done func(*api.Error))
	DismissAlert(p api.TaskDismissAlertParams, done func(*api.Error))
	// LinkCase is board.linkTask after a task was made from a case.
	LinkCase(p api.BoardLinkTaskParams, done func(*api.Error))
	// UpdateAccount is account.update (the tasks' sync switch).
	UpdateAccount(p api.AccountUpdateParams, done func(*api.Error))
}

// IsTasksNotification reports a notification of the tasks.
func IsTasksNotification(method string) bool {
	return method == api.NotifyTasksChanged || method == api.NotifyTaskAlert
}

// QueryKey is a query as one string (the cache's key).
func QueryKey(q api.TaskListParams) string {
	q.Page = api.Page{}
	q.TimeZone = ""
	raw, _ := json.Marshal(q)
	return string(raw)
}

// ConflictTask is the server's task in a conflict's data
// (api.TaskConflictData); false for another error or one without it.
func ConflictTask(e *api.Error) (api.Task, bool) {
	if e == nil || e.Code != api.CodeTaskConflict || e.Data == nil {
		return api.Task{}, false
	}
	var c api.TaskConflictData
	switch v := e.Data.(type) {
	case api.TaskConflictData:
		c = v
	case *api.TaskConflictData:
		if v == nil {
			return api.Task{}, false
		}
		c = *v
	default:
		raw, err := json.Marshal(v)
		if err != nil || json.Unmarshal(raw, &c) != nil {
			return api.Task{}, false
		}
	}
	if c.Server.ID == "" {
		return api.Task{}, false
	}
	return c.Server, true
}

// ConsentData is a tasksConsentRequired's data; false for another error.
func ConsentData(e *api.Error) (api.TasksConsentRequiredData, bool) {
	if e == nil || e.Code != api.CodeTasksConsentRequired {
		return api.TasksConsentRequiredData{}, false
	}
	var c api.TasksConsentRequiredData
	switch v := e.Data.(type) {
	case api.TasksConsentRequiredData:
		c = v
	case *api.TasksConsentRequiredData:
		if v != nil {
			c = *v
		}
	case nil:
	default:
		raw, err := json.Marshal(v)
		if err == nil {
			_ = json.Unmarshal(raw, &c)
		}
	}
	return c, true
}

// observers is calendardata's: the change being told sits on a stack.
type observers struct {
	o   board.Observers
	cur []Change
}

func (s *observers) add(f func(Change)) *board.ObserverToken {
	return s.o.Add(func() { f(s.cur[len(s.cur)-1]) })
}

func (s *observers) notify(c Change) {
	s.cur = append(s.cur, c)
	s.o.Notify()
	s.cur = s.cur[:len(s.cur)-1]
}

func post(loop board.Loop, f func()) {
	if loop == nil {
		f()
		return
	}
	loop.Post(f)
}

func call[R any](done func(*R, *api.Error), r *R, e *api.Error) {
	if done != nil {
		done(r, e)
	}
}

func callErr(done func(*api.Error), e *api.Error) {
	if done != nil {
		done(e)
	}
}
