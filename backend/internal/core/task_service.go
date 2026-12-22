// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package core

import (
	"context"
	"errors"
	"strconv"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/internal/calendar"
	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/internal/tasksync"
	"github.com/schotek/malachi/backend/pkg/api"
)

// Tasks (docs/api.md §4.23, docs/plans/tasks.md): taskList.* and task.*.
// The local list is the daemon's own data, written here; a server's list
// is a cache kept by the engine (internal/tasksync), written through its
// provider first and stored only after the server accepted the write.
// The daemon logs counts and ids only, never a title or notes.

// TaskProviderFunc makes the task source of an account (tasksync).
type TaskProviderFunc func(ctx context.Context, a store.Account) (tasksync.Provider, error)

// Tasks is the task service.
func (b *Backend) Tasks() api.TaskService { return &taskService{b} }

type taskService struct{ b *Backend }

var _ api.TaskService = (*taskService)(nil)

// taskProviderFor is the registered source of an account's kind; nil
// when none (TaskProviders).
func (b *Backend) taskProviderFor(k api.AccountKind) TaskProviderFunc {
	if b.TaskProviders == nil {
		return nil
	}
	return b.TaskProviders[k]
}

// taskProvider is tasksync.Options.Providers.
func (b *Backend) taskProvider(ctx context.Context, a store.Account) (tasksync.Provider, error) {
	f := b.taskProviderFor(a.Config.Protocol())
	if f == nil {
		return nil, tasksync.ErrNoSource
	}
	return f(ctx, a)
}

// newTaskEngine makes the engine and the reminder scheduler (New).
func (b *Backend) newTaskEngine() {
	b.tasks = tasksync.New(tasksync.Options{
		Store:     b.store,
		Providers: b.taskProvider,
		Has:       b.tasksEngineHas,
		Changed:   b.tasksEngineChanged,
		Log:       b.log,
	})
	b.taskAlerts = tasksync.NewAlerts(tasksync.AlertOptions{
		Store: b.store,
		Notify: func(a api.TaskAlert) {
			if tn, ok := b.getNotifier().(api.TasksNotifier); ok {
				tn.TaskAlert(api.TaskAlertNotification{Alert: a})
			}
		},
		Log: b.log,
	})
}

// startTasks runs the engine and the reminder scheduler until ctx ends
// (StartSync); the channel closes when both stopped.
func (b *Backend) startTasks(ctx context.Context, accounts []store.Account) <-chan struct{} {
	done := make(chan struct{})
	engineDone, alertsDone := make(chan struct{}), make(chan struct{})
	go func() { defer close(engineDone); b.tasks.Run(ctx) }()
	go func() { defer close(alertsDone); b.taskAlerts.Run(ctx) }()
	for _, a := range accounts {
		b.tasks.Start(a)
	}
	go func() {
		<-engineDone
		<-alertsDone
		close(done)
	}()
	return done
}

// --- notifications -----------------------------------------------------------

// notifyTasksChanged sends notify.tasksChanged for lists of an account
// ("" = the local list).
func (b *Backend) notifyTasksChanged(accountID string, listIDs ...string) {
	tn, ok := b.getNotifier().(api.TasksNotifier)
	if !ok {
		return
	}
	n := api.TasksChangedNotification{AccountID: api.AccountID(accountID)}
	for _, id := range listIDs {
		if id != "" {
			n.ListIDs = append(n.ListIDs, api.TaskListID(id))
		}
	}
	tn.TasksChanged(n)
}

// tasksEngineChanged is told by a pass which lists of an account changed:
// notify.tasksChanged, the reminders, the board cases that show one of
// their tasks and the label of the linked messages.
func (b *Backend) tasksEngineChanged(accountID string, listIDs []string) {
	ctx := context.Background()
	b.notifyTasksChanged(accountID, listIDs...)
	if err := b.taskAlerts.Sync(ctx); err != nil {
		b.log.Warn("tasks: reminders", "err", err)
	}
	ids, err := b.store.BoardTasksOfLists(ctx, listIDs)
	if err != nil {
		b.log.Warn("tasks: board links", "err", err)
	}
	b.touchBoardTasks(ctx, ids...)
	accounts, err := b.store.TaskLinkAccountsOfLists(ctx, listIDs)
	if err != nil {
		b.log.Warn("tasks: message links", "err", err)
	}
	touched := map[string][]string{}
	for _, acc := range accounts {
		touched[acc] = []string{}
	}
	b.messagesChanged(touched)
}

// touchBoardTasks tells the board that tasks changed (done, gone):
// notify.boardChanged for the accounts of the cases that show them.
func (b *Backend) touchBoardTasks(ctx context.Context, taskIDs ...string) {
	accounts, err := b.store.TouchBoardTasks(ctx, taskIDs)
	if err != nil {
		b.log.Warn("tasks: board", "err", err)
		return
	}
	if len(accounts) > 0 {
		b.notifyBoard(false, accounts...)
	}
}

// taskLabelChanged sends notify.messagesChanged for the copies of the
// message a task links (its label changed).
func (b *Backend) taskLabelChanged(ctx context.Context, l *store.TaskMessageLink) {
	if l == nil {
		return
	}
	folders, err := b.store.CrmFoldersOf(ctx, l.AccountID, []string{l.MsgKey})
	if err != nil {
		b.log.Warn("tasks: folders of a linked message", "err", err)
		folders = nil
	}
	if folders == nil {
		folders = []string{}
	}
	b.messagesChanged(map[string][]string{l.AccountID: folders})
}

// afterTaskWrite is what every write of a task is followed by: the
// reminders, the board, the label and notify.tasksChanged. labelled: the
// task's openness changed or it was created or deleted.
func (b *Backend) afterTaskWrite(ctx context.Context, t store.StoredTask, labelled bool) {
	if err := b.taskAlerts.Sync(ctx); err != nil {
		b.log.Warn("tasks: reminders", "err", err)
	}
	b.touchBoardTasks(ctx, t.ID)
	if labelled {
		b.taskLabelChanged(ctx, t.Link)
	}
	b.notifyTasksChanged(t.AccountID, t.ListID)
	if t.ListID == string(api.TaskListLocal) && !store.IsFromSync(ctx) {
		b.syncGroupChanged()
	}
}

// --- projection --------------------------------------------------------------

// taskReadOnly is why a stored task cannot be written ("" it can).
func taskReadOnly(t store.StoredTask) api.TaskReadOnlyReason {
	switch {
	case t.ListWellKnown == api.TaskListWellKnownFlaggedEmails:
		return api.TaskReadOnlyFlaggedEmails
	case t.ListReadOnly:
		return api.TaskReadOnlyList
	case t.Status == api.TaskCancelled && t.ReadOnlyReason == "":
		return api.TaskReadOnlyCancelled
	}
	return t.ReadOnlyReason
}

// taskVersion is the opaque version of a task: the local list's counter,
// a server's ETag.
func taskVersion(t store.StoredTask) string {
	if t.ListKind == api.TaskListKindLocal {
		return strconv.FormatInt(t.Version, 10)
	}
	return t.ETag
}

func optTime(t time.Time) *time.Time {
	if t.IsZero() {
		return nil
	}
	u := t.UTC()
	return &u
}

// toAPITask projects a stored task. full: notes and links (task.get and
// the writes); a listing gives hasNotes instead.
func toAPITask(t store.StoredTask, full bool) api.Task {
	out := api.Task{
		ID: api.TaskID(t.ID), ListID: api.TaskListID(t.ListID), AccountID: api.AccountID(t.AccountID),
		Title: t.Title, Status: t.Status, CompletedAt: optTime(t.CompletedAt), Due: tasksync.DueOf(t),
		RemindAt: optTime(t.RemindAt), Importance: t.Importance, Recurrence: t.Recurrence,
		SubtaskCount: t.SubtaskCount, Version: taskVersion(t), Created: optTime(t.Created), Modified: optTime(t.Modified),
	}
	switch out.Status {
	case api.TaskDone, api.TaskCancelled:
	default:
		out.Status = api.TaskOpen
	}
	if out.Importance == "" {
		out.Importance = api.TaskImportanceNormal
	}
	out.ReadOnlyReason = taskReadOnly(t)
	out.ReadOnly = out.ReadOnlyReason != ""
	if full {
		out.Notes = t.Notes
		if links := tasksync.Links(t.Notes); len(links) > 0 {
			out.Links = links
		}
	} else {
		out.HasNotes = t.HasNotes
	}
	if l := t.Link; l != nil {
		out.Link = &api.TaskLink{AccountID: api.AccountID(l.AccountID), Subject: l.Subject, From: l.From}
		if !strings.HasPrefix(l.MsgKey, "id:") {
			out.Link.RFCMessageID = l.MsgKey
		}
	}
	return out
}

// taskFull is the task as task.get and the writes return it: with notes,
// links, the stored copy of its message and the board case it was made
// of.
func (b *Backend) taskFull(ctx context.Context, t store.StoredTask) api.Task {
	out := toAPITask(t, true)
	if l := t.Link; l != nil {
		if id, err := b.store.TaskLinkMessage(ctx, l.AccountID, l.MsgKey); err == nil && id != "" {
			out.Link.MessageID = api.MessageID(id)
		}
	}
	caseID, err := b.store.BoardCaseOfTask(ctx, t.ID)
	if err != nil || caseID == "" {
		return out
	}
	c, err := b.store.GetBoardCase(ctx, caseID)
	if err != nil {
		return out
	}
	if out.Link == nil {
		out.Link = &api.TaskLink{}
	}
	if out.Link.AccountID == "" {
		out.Link.AccountID = api.AccountID(c.AccountID)
	}
	out.Link.CaseID = api.BoardCaseID(c.ID)
	out.Link.CaseState = c.RuleState
	if a := c.Annotation; a != nil && !a.Stale && a.State != "" {
		if prefs, err := b.boardPrefs(ctx); err == nil && prefs.Assistant {
			out.Link.CaseState = a.State
		}
	}
	if c.UserState != "" {
		out.Link.CaseState = c.UserState
	}
	out.Link.CaseDone = c.Visibility(b.boardNow()) == api.BoardDone
	return out
}

// toAPITaskList projects a stored list.
func toAPITaskList(l store.TaskList) api.TaskList {
	out := api.TaskList{
		ID: api.TaskListID(l.ID), AccountID: api.AccountID(l.AccountID), Kind: l.Kind, Name: l.Name,
		Color: tasksync.CleanColor(l.Color), ReadOnly: l.ReadOnly || l.WellKnown == api.TaskListWellKnownFlaggedEmails,
		WellKnown: l.WellKnown, Visible: l.Visible, IsDefault: l.IsDefault, OpenCount: l.OpenCount,
		LastSyncAt: optTime(l.LastSyncAt),
	}
	if l.Kind == api.TaskListKindLocal {
		out.Name, out.AccountID = "", ""
	}
	if out.Color == "" {
		out.Color = paletteColor(l.ID)
	}
	return out
}

// --- errors and validation ---------------------------------------------------

func taskStorageErr(err error) error {
	var ae *api.Error
	if errors.As(err, &ae) {
		return ae
	}
	return api.NewError(api.CodeStorageError, "%v", err)
}

func taskInvalid(format string, args ...any) error {
	return api.NewError(api.CodeInvalidArgument, format, args...)
}

func taskNotFound() error { return api.NewError(api.CodeTaskNotFound, "no such task") }

func taskListNotFound() error { return api.NewError(api.CodeTaskListNotFound, "no such task list") }

func readOnlyErr(reason api.TaskReadOnlyReason) error {
	if reason == api.TaskReadOnlyRecurring {
		return api.NewError(api.CodeRecurrenceUnsupported, "repeating tasks cannot be changed in this version")
	}
	e := api.NewError(api.CodeTaskListReadOnly, "the task cannot be changed")
	e.Data = api.TaskListReadOnlyData{Reason: reason}
	return e
}

func (b *Backend) taskErr(err error) error {
	switch {
	case errors.Is(err, store.ErrNotFound):
		return taskNotFound()
	}
	return taskStorageErr(err)
}

// taskZone is a request's zone ("" = the daemon's).
func (b *Backend) taskZone(tz api.TimeZone) (*time.Location, error) {
	if tz == "" {
		return b.calendarLocation(), nil
	}
	if string(tz) == "Local" {
		return nil, taskInvalid("unknown time zone")
	}
	loc, err := time.LoadLocation(string(tz))
	if err != nil {
		return nil, taskInvalid("unknown time zone")
	}
	return loc, nil
}

// cleanTaskInput checks and cleans an input: the caps on the cleaned
// text, a title that is not empty, a due date that reads (a time only
// where the list keeps one), a reminder with a moment, a known
// importance. create: the title is required.
func cleanTaskInput(in api.TaskInput, create bool, f tasksync.Features) (api.TaskInput, error) {
	var out api.TaskInput
	switch {
	case in.Title != nil:
		t := calendar.CleanLine(*in.Title, 0)
		if t == "" {
			return out, taskInvalid("the title is empty")
		}
		if len(t) > api.MaxTaskTitleBytes {
			return out, taskInvalid("the title is over %d bytes", api.MaxTaskTitleBytes)
		}
		out.Title = &t
	case create:
		return out, taskInvalid("a title is required")
	}
	if in.Notes != nil {
		n := calendar.CleanBlock(*in.Notes, 0)
		if len(n) > api.MaxTaskNotesBytes {
			return out, taskInvalid("the notes are over %d bytes", api.MaxTaskNotesBytes)
		}
		out.Notes = &n
	}
	if in.Due != nil {
		d := *in.Due
		if d.Date != "" {
			if _, err := time.Parse(time.DateOnly, string(d.Date)); err != nil {
				return out, taskInvalid("the due date does not read")
			}
			if d.Time != "" {
				if !f.DueTime {
					return out, taskInvalid("the list keeps no due time")
				}
				if _, err := time.Parse("15:04", d.Time); err != nil || len(d.Time) != 5 {
					return out, taskInvalid("the due time does not read")
				}
				if d.TimeZone != "" {
					if _, err := time.LoadLocation(string(d.TimeZone)); err != nil || d.TimeZone == "Local" {
						return out, taskInvalid("unknown time zone")
					}
				}
			} else {
				d.TimeZone = ""
			}
		} else {
			d = api.TaskDue{}
		}
		out.Due = &d
	}
	if in.Reminder != nil {
		r := *in.Reminder
		if r.At != nil && r.At.IsZero() {
			r.At = nil
		}
		if r.At == nil && create {
			return out, taskInvalid("a reminder without a moment")
		}
		if r.At != nil {
			u := r.At.UTC()
			r.At = &u
		}
		out.Reminder = &r
	}
	if in.Importance != nil {
		switch *in.Importance {
		case api.TaskImportanceLow, api.TaskImportanceNormal, api.TaskImportanceHigh:
			imp := *in.Importance
			out.Importance = &imp
		default:
			return out, taskInvalid("unknown importance")
		}
	}
	return out, nil
}

// applyTaskInput applies a cleaned input to a stored task; changed
// reports whether anything changed.
func applyTaskInput(t *store.StoredTask, in api.TaskInput) (changed bool) {
	if in.Title != nil && *in.Title != t.Title {
		t.Title, changed = *in.Title, true
	}
	if in.Notes != nil && *in.Notes != t.Notes {
		t.Notes, changed = *in.Notes, true
	}
	if in.Due != nil {
		date, hm, zone, at, ok := tasksync.DueColumns(in.Due)
		if !ok {
			date, hm, zone, at = "", "", "", time.Time{}
		}
		if date != t.DueDate || hm != t.DueTime || zone != t.DueZone || !at.Equal(t.DueAt) {
			t.DueDate, t.DueTime, t.DueZone, t.DueAt, changed = date, hm, zone, at, true
		}
	}
	if in.Reminder != nil {
		var at time.Time
		if in.Reminder.At != nil {
			at = in.Reminder.At.UTC()
		}
		if !at.Equal(t.RemindAt) {
			t.RemindAt, changed = at, true
		}
	}
	if in.Importance != nil && *in.Importance != t.Importance {
		t.Importance, changed = *in.Importance, true
	}
	return changed
}

// localFeatures: the local list keeps a due time.
var localFeatures = tasksync.Features{DueTime: true}

// --- taskList.* ----------------------------------------------------------------

func (s *taskService) ListLists(ctx context.Context, p api.TaskListListParams) (*api.TaskListListResult, error) {
	b := s.b
	zone, err := b.taskZone(p.TimeZone)
	if err != nil {
		return nil, err
	}
	var accounts []store.Account
	if p.AccountID != "" {
		a, err := b.store.GetAccount(ctx, string(p.AccountID))
		if errors.Is(err, store.ErrNotFound) {
			return nil, api.NewError(api.CodeAccountNotFound, "account not found")
		}
		if err != nil {
			return nil, taskStorageErr(err)
		}
		accounts = []store.Account{a}
	} else if accounts, err = b.store.ListAccounts(ctx); err != nil {
		return nil, taskStorageErr(err)
	}
	lists, err := b.store.ListTaskLists(ctx, string(p.AccountID))
	if err != nil {
		return nil, taskStorageErr(err)
	}
	res := &api.TaskListListResult{Lists: make([]api.TaskList, 0, len(lists)), Accounts: []api.TaskAccount{}}
	for _, l := range lists {
		res.Lists = append(res.Lists, toAPITaskList(l))
	}
	for _, a := range accounts {
		if !hasCapability(capabilitiesFor(a.Config), api.CapabilityTasks) {
			continue
		}
		res.Accounts = append(res.Accounts, b.taskAccount(a))
	}
	if res.Counts, err = b.store.TaskGroupCounts(ctx, time.Now(), zone); err != nil {
		return nil, taskStorageErr(err)
	}
	return res, nil
}

func hasCapability(caps []api.AccountCapability, c api.AccountCapability) bool {
	for _, x := range caps {
		if x == c {
			return true
		}
	}
	return false
}

// taskAccount is the tasks state of an account with the capability.
func (b *Backend) taskAccount(a store.Account) api.TaskAccount {
	k := a.Config.Protocol()
	out := api.TaskAccount{AccountID: api.AccountID(a.ID), Kind: tasksync.ListKind(k), Sync: tasksync.TasksOn(a.Config)}
	switch {
	case !out.Sync:
		out.Status = api.TaskSyncDisabled
	case b.taskProviderFor(k) == nil:
		out.Status = api.TaskSyncUnavailable
	case tasksUnavailable(a) != nil:
		// A GNOME Online Accounts sign-in: not an error of the account.
		out.Status = api.TaskSyncUnavailable
	case !a.Enabled:
		out.Status = api.TaskSyncDisabled
	default:
		out.Status = api.TaskSyncIdle
		if st, ok := b.tasks.State(a.ID); ok {
			out.Status, out.Error, out.LastSync = st.Status, st.Error, optTime(st.LastSync)
		}
	}
	return out
}

func (s *taskService) SetList(ctx context.Context, p api.TaskListSetParams) (*api.TaskListSetResult, error) {
	b := s.b
	if p.ListID == "" {
		return nil, taskInvalid("listId is required")
	}
	if p.Visible == nil && p.IsDefault == nil {
		return nil, taskInvalid("nothing to set")
	}
	if p.IsDefault != nil && !*p.IsDefault {
		return nil, taskInvalid("isDefault takes true only")
	}
	l, err := b.store.GetTaskList(ctx, string(p.ListID))
	if errors.Is(err, store.ErrNotFound) {
		return nil, taskListNotFound()
	}
	if err != nil {
		return nil, taskStorageErr(err)
	}
	if p.IsDefault != nil && (l.ReadOnly || l.WellKnown == api.TaskListWellKnownFlaggedEmails) {
		reason := api.TaskReadOnlyList
		if l.WellKnown == api.TaskListWellKnownFlaggedEmails {
			reason = api.TaskReadOnlyFlaggedEmails
		}
		return nil, readOnlyErr(reason)
	}
	changed := map[string][]string{}
	if p.Visible != nil {
		_, did, err := b.store.SetTaskListVisible(ctx, l.ID, *p.Visible)
		if err != nil {
			return nil, taskStorageErr(err)
		}
		if did {
			changed[l.AccountID] = append(changed[l.AccountID], l.ID)
			if err := b.taskAlerts.Sync(ctx); err != nil {
				b.log.Warn("tasks: reminders", "err", err)
			}
			if *p.Visible && l.AccountID != "" {
				b.tasks.SyncNow(l.AccountID)
			}
		}
	}
	if p.IsDefault != nil {
		prev, err := b.store.SetDefaultTaskList(ctx, l.ID)
		if err != nil {
			return nil, taskStorageErr(err)
		}
		if prev != "" {
			changed[l.AccountID] = append(changed[l.AccountID], l.ID)
			if pl, err := b.store.GetTaskList(ctx, prev); err == nil {
				changed[pl.AccountID] = append(changed[pl.AccountID], pl.ID)
			}
		}
	}
	for acc, ids := range changed {
		b.notifyTasksChanged(acc, ids...)
	}
	after, err := b.store.GetTaskList(ctx, l.ID)
	if err != nil {
		return nil, taskStorageErr(err)
	}
	return &api.TaskListSetResult{List: toAPITaskList(after)}, nil
}

// --- task.list, task.get, task.search -------------------------------------------

// checkTaskLists checks that every list exists.
func (b *Backend) checkTaskLists(ctx context.Context, ids []api.TaskListID) ([]string, error) {
	out := make([]string, 0, len(ids))
	for _, id := range ids {
		if _, err := b.store.GetTaskList(ctx, string(id)); err != nil {
			if errors.Is(err, store.ErrNotFound) {
				return nil, taskListNotFound()
			}
			return nil, taskStorageErr(err)
		}
		out = append(out, string(id))
	}
	return out, nil
}

func (s *taskService) ListTasks(ctx context.Context, p api.TaskListParams) (*api.TaskListResult, error) {
	b := s.b
	zone, err := b.taskZone(p.TimeZone)
	if err != nil {
		return nil, err
	}
	q := store.TaskQuery{Group: p.Group, Zone: zone, Now: time.Now(), IncludeHidden: p.IncludeHidden}
	ranged := p.From != "" || p.To != ""
	switch {
	case p.Group != "" && ranged:
		return nil, taskInvalid("a group or a range, not both")
	case p.Group == "" && !ranged:
		return nil, taskInvalid("a group or a range is required")
	case p.Group != "":
		switch p.Group {
		case api.TaskGroupToday, api.TaskGroupOverdue, api.TaskGroupUpcoming, api.TaskGroupNoDate,
			api.TaskGroupOpen, api.TaskGroupDone:
		default:
			return nil, taskInvalid("unknown group")
		}
	default:
		from, err1 := time.Parse(time.DateOnly, string(p.From))
		to, err2 := time.Parse(time.DateOnly, string(p.To))
		if err1 != nil || err2 != nil {
			return nil, taskInvalid("the range needs from and to as dates")
		}
		if !to.After(from) {
			return nil, taskInvalid("to is not after from")
		}
		if to.Sub(from) > time.Duration(api.MaxTaskListDays)*24*time.Hour {
			return nil, taskInvalid("the range is over %d days", api.MaxTaskListDays)
		}
		q.From, q.To = from.Format(time.DateOnly), to.Format(time.DateOnly)
	}
	if q.ListIDs, err = b.checkTaskLists(ctx, p.ListIDs); err != nil {
		return nil, err
	}
	if p.Page.Cursor != "" {
		n, err := strconv.Atoi(strings.TrimPrefix(p.Page.Cursor, "o:"))
		if err != nil || n < 0 || !strings.HasPrefix(p.Page.Cursor, "o:") {
			return nil, taskInvalid("bad cursor")
		}
		q.Offset = n
	}
	q.Limit = p.Page.Limit
	switch {
	case q.Limit <= 0:
		q.Limit = api.DefaultTaskListLimit
	case q.Limit > api.MaxTaskListLimit:
		q.Limit = api.MaxTaskListLimit
	}
	rows, total, err := b.store.ListTasks(ctx, q)
	if err != nil {
		return nil, taskStorageErr(err)
	}
	res := &api.TaskListResult{Tasks: make([]api.Task, 0, len(rows)), Page: api.PageInfo{Total: total}}
	for _, t := range rows {
		res.Tasks = append(res.Tasks, toAPITask(t, false))
	}
	if next := q.Offset + len(rows); next < total && len(rows) > 0 {
		res.Page.NextCursor = "o:" + strconv.Itoa(next)
	}
	return res, nil
}

func (s *taskService) GetTask(ctx context.Context, p api.TaskGetParams) (*api.TaskGetResult, error) {
	t, err := s.b.store.GetTask(ctx, string(p.TaskID))
	if err != nil {
		return nil, s.b.taskErr(err)
	}
	return &api.TaskGetResult{Task: s.b.taskFull(ctx, t)}, nil
}

func (s *taskService) SearchTasks(ctx context.Context, p api.TaskSearchParams) (*api.TaskSearchResult, error) {
	b := s.b
	q := strings.TrimSpace(p.Query)
	if q == "" || len(p.Query) > api.MaxTaskSearchQueryBytes || !utf8.ValidString(p.Query) ||
		strings.IndexFunc(p.Query, unicode.IsControl) >= 0 {
		return nil, taskInvalid("the query is empty, too long or has control characters")
	}
	limit := p.Limit
	switch {
	case limit < 0:
		return nil, taskInvalid("bad limit")
	case limit == 0:
		limit = api.DefaultTaskSearchLimit
	case limit > api.MaxTaskSearchResults:
		limit = api.MaxTaskSearchResults
	}
	lists, err := b.checkTaskLists(ctx, p.ListIDs)
	if err != nil {
		return nil, err
	}
	rows, total, err := b.store.SearchTasks(ctx, store.TaskSearch{Query: q, ListIDs: lists, IncludeDone: p.IncludeDone, Limit: limit})
	if err != nil {
		return nil, taskStorageErr(err)
	}
	res := &api.TaskSearchResult{Tasks: make([]api.Task, 0, len(rows)), Total: total}
	for _, t := range rows {
		res.Tasks = append(res.Tasks, toAPITask(t, false))
	}
	return res, nil
}

// --- writes --------------------------------------------------------------------

// writableList checks a list for a new task.
func writableList(l store.TaskList) error {
	switch {
	case l.WellKnown == api.TaskListWellKnownFlaggedEmails:
		return readOnlyErr(api.TaskReadOnlyFlaggedEmails)
	case l.ReadOnly:
		return readOnlyErr(api.TaskReadOnlyList)
	}
	return nil
}

// serverWrite is a write of a server's list: the account, its provider
// and the stored list.
type serverWrite struct {
	account store.Account
	prov    tasksync.Provider
	list    store.TaskList
}

func (b *Backend) serverWriteOf(ctx context.Context, l store.TaskList) (serverWrite, error) {
	a, err := b.store.GetAccount(ctx, l.AccountID)
	if err != nil {
		if errors.Is(err, store.ErrNotFound) {
			return serverWrite{}, taskListNotFound()
		}
		return serverWrite{}, taskStorageErr(err)
	}
	if !a.Enabled || !tasksync.TasksOn(a.Config) {
		return serverWrite{}, api.NewError(api.CodeUnavailable, "the account's tasks are off")
	}
	p, err := b.tasks.ProviderFor(ctx, a)
	if err != nil {
		return serverWrite{}, err
	}
	return serverWrite{account: a, prov: p, list: l}, nil
}

// providerErr maps an error of a provider's write: a conflict stores the
// server's task and answers taskConflict with it; gone removes the task
// from the cache and answers taskNotFound.
func (b *Backend) providerErr(ctx context.Context, w serverWrite, stored store.StoredTask, err error) error {
	var ce *tasksync.ConflictError
	switch {
	case errors.As(err, &ce):
		e := api.NewError(api.CodeTaskConflict, "the task changed on the server")
		if ce.Server.RemoteID != "" {
			if id, serr := tasksync.StoreTask(ctx, b.store, w.account.ID, w.list.ID, ce.Server); serr == nil && id != "" {
				if t, gerr := b.store.GetTask(ctx, id); gerr == nil {
					e.Data = api.TaskConflictData{Server: b.taskFull(ctx, t)}
				}
				b.notifyTasksChanged(w.account.ID, w.list.ID)
			}
		}
		return e
	case errors.Is(err, tasksync.ErrGone):
		if stored.ID != "" {
			b.taskAlerts.DismissOf(ctx, stored.ID)
			if _, derr := b.store.DeleteCachedTask(ctx, stored.ID); derr == nil {
				b.afterTaskWrite(ctx, stored, true)
			}
		}
		return taskNotFound()
	}
	var ae *api.Error
	if errors.As(err, &ae) {
		return ae
	}
	return api.NewError(api.CodeServerError, "the task source failed")
}

// storeServerResult stores what a provider answered for a write and
// returns the stored task.
func (b *Backend) storeServerResult(ctx context.Context, w serverWrite, rt tasksync.RemoteTask) (store.StoredTask, error) {
	id, err := tasksync.StoreTask(ctx, b.store, w.account.ID, w.list.ID, rt)
	if err != nil {
		return store.StoredTask{}, taskStorageErr(err)
	}
	if id == "" {
		return store.StoredTask{}, api.NewError(api.CodeServerError, "the server answered a task the store cannot keep")
	}
	t, err := b.store.GetTask(ctx, id)
	if err != nil {
		return store.StoredTask{}, b.taskErr(err)
	}
	return t, nil
}

func (s *taskService) CreateTask(ctx context.Context, p api.TaskCreateParams) (*api.TaskCreateResult, error) {
	b := s.b
	var l store.TaskList
	var err error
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
	var w serverWrite
	features := localFeatures
	if l.Kind != api.TaskListKindLocal {
		// Checked before the input, so that an input refused for a time
		// names the list's own features.
		if w, err = b.serverWriteOf(ctx, l); err != nil {
			return nil, err
		}
		features = w.prov.Features(l)
	}
	in, err := cleanTaskInput(p.Task, true, features)
	if err != nil {
		return nil, err
	}
	var link *store.TaskMessageLink
	if p.Message != nil {
		if link, err = b.taskMessageLink(ctx, *p.Message); err != nil {
			return nil, err
		}
	}
	var t store.StoredTask
	if l.Kind == api.TaskListKindLocal {
		row := store.StoredTask{ListID: l.ID, Status: api.TaskOpen, Importance: api.TaskImportanceNormal,
			Created: time.Now().UTC(), Link: link}
		applyTaskInput(&row, in)
		row.Modified = row.Created
		if t, err = b.store.CreateLocalTask(ctx, row); err != nil {
			if errors.Is(err, store.ErrTaskListFull) {
				return nil, taskInvalid("the list holds %d tasks", api.MaxTasksPerList)
			}
			return nil, taskStorageErr(err)
		}
	} else {
		var lm *tasksync.LinkedMessage
		if link != nil && !strings.HasPrefix(link.MsgKey, "id:") {
			lm = &tasksync.LinkedMessage{AccountID: link.AccountID, RFCMessageID: link.MsgKey, Subject: link.Subject}
		}
		rt, err := w.prov.Create(ctx, l, in, lm)
		if err != nil {
			return nil, b.providerErr(ctx, w, store.StoredTask{}, err)
		}
		rt.Link = nil // the daemon's link is stored below
		if t, err = b.storeServerResult(ctx, w, rt); err != nil {
			return nil, err
		}
		if link != nil {
			if err := b.store.SetTaskLink(ctx, t.ID, *link); err != nil {
				return nil, taskStorageErr(err)
			}
			if t, err = b.store.GetTask(ctx, t.ID); err != nil {
				return nil, b.taskErr(err)
			}
		}
	}
	b.log.Info("task created", "task", t.ID, "list", t.ListID)
	b.afterTaskWrite(ctx, t, true)
	return &api.TaskCreateResult{Task: b.taskFull(ctx, t)}, nil
}

// taskMessageLink is the link of a new task to a stored message.
func (b *Backend) taskMessageLink(ctx context.Context, ref api.MessageRef) (*store.TaskMessageLink, error) {
	if ref.AccountID == "" || ref.MessageID == "" {
		return nil, taskInvalid("message needs accountId and messageId")
	}
	m, err := b.store.GetMessage(ctx, string(ref.AccountID), string(ref.MessageID))
	if errors.Is(err, store.ErrNotFound) {
		return nil, api.NewError(api.CodeMessageNotFound, "message not found")
	}
	if err != nil {
		return nil, taskStorageErr(err)
	}
	l := &store.TaskMessageLink{AccountID: m.AccountID, MsgKey: store.TaskMessageKey(m),
		Subject: tasksync.CleanSubject(m.Subject)}
	if len(m.From) > 0 {
		f := m.From[0]
		f.Name = calendar.CleanLine(f.Name, 256)
		f.Address = calendar.CleanLine(f.Address, 320)
		l.From = &f
	}
	return l, nil
}

// writableTask loads a task for a write and checks that it may be
// written.
func (b *Backend) writableTask(ctx context.Context, id api.TaskID) (store.StoredTask, error) {
	if id == "" {
		return store.StoredTask{}, taskInvalid("taskId is required")
	}
	t, err := b.store.GetTask(ctx, string(id))
	if err != nil {
		return store.StoredTask{}, b.taskErr(err)
	}
	if reason := taskReadOnly(t); reason != "" {
		return t, readOnlyErr(reason)
	}
	if t.Recurrence != nil {
		return t, readOnlyErr(api.TaskReadOnlyRecurring)
	}
	return t, nil
}

// localVersion reads the version a write names for a local task: -1
// none (no check), else the counter; a version that does not read
// conflicts.
func localVersion(v string) int64 {
	if v == "" {
		return -1
	}
	n, err := strconv.ParseInt(v, 10, 64)
	if err != nil || n < 0 {
		return -2 // never a stored version
	}
	return n
}

// conflictErr is taskConflict with the current task.
func (b *Backend) conflictErr(ctx context.Context, t store.StoredTask) error {
	e := api.NewError(api.CodeTaskConflict, "the task changed since that version")
	e.Data = api.TaskConflictData{Server: b.taskFull(ctx, t)}
	return e
}

// taskServerVersion checks the version a write names against the cache.
func (b *Backend) taskServerVersion(ctx context.Context, t store.StoredTask, v string) error {
	if v != "" && v != t.ETag {
		return b.conflictErr(ctx, t)
	}
	return nil
}

func (s *taskService) UpdateTask(ctx context.Context, p api.TaskUpdateParams) (*api.TaskUpdateResult, error) {
	b := s.b
	if p.Version == "" {
		return nil, taskInvalid("version is required")
	}
	t, err := b.writableTask(ctx, p.TaskID)
	if err != nil {
		return nil, err
	}
	if t.ListKind == api.TaskListKindLocal {
		in, err := cleanTaskInput(p.Task, false, localFeatures)
		if err != nil {
			return nil, err
		}
		v := localVersion(p.Version)
		if v < 0 {
			return nil, b.conflictErr(ctx, t)
		}
		after, before, err := b.store.UpdateLocalTask(ctx, t.ID, v, func(x *store.StoredTask) bool {
			if !applyTaskInput(x, in) {
				return false
			}
			x.Modified = time.Now().UTC()
			return true
		})
		switch {
		case errors.Is(err, store.ErrConflict):
			return nil, b.conflictErr(ctx, before)
		case err != nil:
			return nil, b.taskErr(err)
		}
		if after.Version != before.Version {
			b.afterTaskWrite(ctx, after, false)
		}
		return &api.TaskUpdateResult{Task: b.taskFull(ctx, after)}, nil
	}
	l, err := b.store.GetTaskList(ctx, t.ListID)
	if err != nil {
		return nil, taskStorageErr(err)
	}
	w, err := b.serverWriteOf(ctx, l)
	if err != nil {
		return nil, err
	}
	in, err := cleanTaskInput(p.Task, false, w.prov.Features(l))
	if err != nil {
		return nil, err
	}
	if err := b.taskServerVersion(ctx, t, p.Version); err != nil {
		return nil, err
	}
	probe := t
	if !applyTaskInput(&probe, in) {
		return &api.TaskUpdateResult{Task: b.taskFull(ctx, t)}, nil
	}
	rt, err := w.prov.Update(ctx, l, t, in)
	if err != nil {
		return nil, b.providerErr(ctx, w, t, err)
	}
	after, err := b.storeServerResult(ctx, w, rt)
	if err != nil {
		return nil, err
	}
	b.afterTaskWrite(ctx, after, false)
	return &api.TaskUpdateResult{Task: b.taskFull(ctx, after)}, nil
}

func (s *taskService) CompleteTask(ctx context.Context, p api.TaskCompleteParams) (*api.TaskCompleteResult, error) {
	b := s.b
	t, err := b.writableTask(ctx, p.TaskID)
	if err != nil {
		return nil, err
	}
	want := api.TaskOpen
	if p.Done {
		want = api.TaskDone
	}
	if t.ListKind == api.TaskListKindLocal {
		v := localVersion(p.Version)
		if v == -2 {
			return nil, b.conflictErr(ctx, t)
		}
		after, before, err := b.store.UpdateLocalTask(ctx, t.ID, v, func(x *store.StoredTask) bool {
			if x.Status == want {
				return false
			}
			now := time.Now().UTC()
			x.Status, x.Modified = want, now
			x.CompletedAt = time.Time{}
			if p.Done {
				x.CompletedAt = now
			}
			return true
		})
		switch {
		case errors.Is(err, store.ErrConflict):
			return nil, b.conflictErr(ctx, before)
		case err != nil:
			return nil, b.taskErr(err)
		}
		if after.Version != before.Version {
			if p.Done {
				b.taskAlerts.DismissOf(ctx, after.ID)
			}
			b.afterTaskWrite(ctx, after, true)
		}
		return &api.TaskCompleteResult{Task: b.taskFull(ctx, after)}, nil
	}
	if err := b.taskServerVersion(ctx, t, p.Version); err != nil {
		return nil, err
	}
	if t.Status == want {
		return &api.TaskCompleteResult{Task: b.taskFull(ctx, t)}, nil
	}
	l, err := b.store.GetTaskList(ctx, t.ListID)
	if err != nil {
		return nil, taskStorageErr(err)
	}
	w, err := b.serverWriteOf(ctx, l)
	if err != nil {
		return nil, err
	}
	rt, err := w.prov.Complete(ctx, l, t, p.Done)
	if err != nil {
		return nil, b.providerErr(ctx, w, t, err)
	}
	after, err := b.storeServerResult(ctx, w, rt)
	if err != nil {
		return nil, err
	}
	if p.Done {
		b.taskAlerts.DismissOf(ctx, after.ID)
	}
	b.afterTaskWrite(ctx, after, true)
	return &api.TaskCompleteResult{Task: b.taskFull(ctx, after)}, nil
}

func (s *taskService) DeleteTask(ctx context.Context, p api.TaskDeleteParams) (*api.TaskDeleteResult, error) {
	b := s.b
	if p.Version == "" {
		return nil, taskInvalid("version is required")
	}
	t, err := b.writableTask(ctx, p.TaskID)
	if err != nil {
		return nil, err
	}
	if t.ListKind == api.TaskListKindLocal {
		if t.Version != localVersion(p.Version) {
			return nil, b.conflictErr(ctx, t)
		}
		b.taskAlerts.DismissOf(ctx, t.ID)
		gone, err := b.store.DeleteLocalTask(ctx, t.ID, t.Version)
		switch {
		case errors.Is(err, store.ErrConflict):
			cur, gerr := b.store.GetTask(ctx, t.ID)
			if gerr != nil {
				return nil, b.taskErr(gerr)
			}
			return nil, b.conflictErr(ctx, cur)
		case err != nil:
			return nil, b.taskErr(err)
		}
		b.log.Info("task deleted", "task", gone.ID, "list", gone.ListID)
		b.afterTaskWrite(ctx, gone, gone.Status == api.TaskOpen)
		return &api.TaskDeleteResult{}, nil
	}
	if err := b.taskServerVersion(ctx, t, p.Version); err != nil {
		return nil, err
	}
	l, err := b.store.GetTaskList(ctx, t.ListID)
	if err != nil {
		return nil, taskStorageErr(err)
	}
	w, err := b.serverWriteOf(ctx, l)
	if err != nil {
		return nil, err
	}
	if err := w.prov.Delete(ctx, l, t); err != nil && !errors.Is(err, tasksync.ErrGone) {
		return nil, b.providerErr(ctx, w, t, err)
	}
	b.taskAlerts.DismissOf(ctx, t.ID)
	gone, err := b.store.DeleteCachedTask(ctx, t.ID)
	if err != nil && !errors.Is(err, store.ErrNotFound) {
		return nil, taskStorageErr(err)
	}
	if err == nil {
		b.afterTaskWrite(ctx, gone, gone.Status == api.TaskOpen)
	}
	return &api.TaskDeleteResult{}, nil
}

// --- reminders -------------------------------------------------------------------

func (s *taskService) SnoozeAlert(ctx context.Context, p api.TaskSnoozeAlertParams) (*api.TaskSnoozeAlertResult, error) {
	if p.AlertID == "" {
		return nil, taskInvalid("alertId is required")
	}
	if p.Minutes < 1 || p.Minutes > api.MaxTaskSnoozeMinutes {
		return nil, taskInvalid("minutes is 1–%d", api.MaxTaskSnoozeMinutes)
	}
	if err := s.b.taskAlerts.Snooze(ctx, string(p.AlertID), p.Minutes); err != nil {
		return nil, err
	}
	s.b.syncGroupChanged()
	return &api.TaskSnoozeAlertResult{}, nil
}

func (s *taskService) DismissAlert(ctx context.Context, p api.TaskDismissAlertParams) (*api.TaskDismissAlertResult, error) {
	if p.AlertID == "" {
		return nil, taskInvalid("alertId is required")
	}
	if err := s.b.taskAlerts.Dismiss(ctx, string(p.AlertID)); err != nil {
		return nil, err
	}
	s.b.syncGroupChanged()
	return &api.TaskDismissAlertResult{}, nil
}

// tasksAccountRemoved follows account.remove: the account's task syncer
// stops, its lists (gone with the rows) and the local list (the default
// may have come back to it, local tasks may have lost a link) are
// announced, and the reminders follow.
func (b *Backend) tasksAccountRemoved(ctx context.Context, accountID string) {
	b.tasks.Stop(accountID)
	if err := b.taskAlerts.Sync(ctx); err != nil {
		b.log.Warn("tasks: reminders", "err", err)
	}
	b.notifyTasksChanged(accountID)
	b.notifyTasksChanged("")
}
