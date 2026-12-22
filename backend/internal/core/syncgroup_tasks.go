// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package core

import (
	"context"
	"encoding/json"
	"errors"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/internal/board"
	"github.com/schotek/malachi/backend/internal/calendar"
	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/internal/syncgroup"
	"github.com/schotek/malachi/backend/internal/tasksync"
	"github.com/schotek/malachi/backend/pkg/api"
)

// The local task list in the sync group (docs/plans/instance-sync.md §12).
// A task keeps its id on every instance; its field groups go by the
// newest, without a question. A deletion holds against every change it
// is newer than; a change newer than the deletion brings the task back,
// made of the records of its groups this instance knows.

// The values of a task's records (Op.Value). Each has Changed, when the
// user changed the group: concurrent versions go by it, not by when the
// ops were published (an instance offline publishes late).
type (
	syncTaskChanged struct {
		Changed time.Time `json:"changed,omitzero"`
	}
	syncTaskText struct {
		Title   string    `json:"title"`
		Notes   string    `json:"notes,omitempty"`
		Changed time.Time `json:"changed,omitzero"`
	}
	syncTaskDue struct {
		api.TaskDue
		Changed time.Time `json:"changed,omitzero"`
	}
	syncTaskRemind struct {
		At      time.Time `json:"at,omitzero"`
		Changed time.Time `json:"changed,omitzero"`
	}
	syncTaskImportance struct {
		Importance api.TaskImportance `json:"importance"`
		Changed    time.Time          `json:"changed,omitzero"`
	}
	syncTaskStatus struct {
		Status      api.TaskStatus `json:"status"`
		CompletedAt time.Time      `json:"completedAt,omitzero"`
		Changed     time.Time      `json:"changed,omitzero"`
	}
	// syncTaskLink is the message a task was made from: its account's tag
	// and its bare Message-ID.
	syncTaskLink struct {
		Account   string       `json:"acct"`
		MessageID string       `json:"mid"`
		Subject   string       `json:"subject,omitempty"`
		From      *api.Address `json:"from,omitempty"`
		Changed   time.Time    `json:"changed,omitzero"`
	}
	// syncTaskAlert is the user's action on the reminder at Due:
	// dismissed, or snoozed until Until.
	syncTaskAlert struct {
		Due       time.Time `json:"due"`
		Dismissed bool      `json:"dismissed,omitempty"`
		Until     time.Time `json:"until,omitzero"`
		Changed   time.Time `json:"changed,omitzero"`
	}
	syncTaskDeleted struct {
		Deleted bool      `json:"deleted"`
		Changed time.Time `json:"changed,omitzero"`
	}
	// syncBoardTask is a case's link to a task (the task is the group).
	syncBoardTask struct {
		Source api.BoardTaskSource `json:"source"`
		Due    time.Time           `json:"due,omitzero"`
		Item   string              `json:"item,omitempty"`
	}
)

// syncTaskTombstoneMax is how long the records of a deleted task are
// kept: an instance that comes back later than that may bring it back.
const syncTaskTombstoneMax = 90 * 24 * time.Hour

// syncTaskFits checks the group of a task's or a case-to-task record.
func syncTaskFits(kind, grp string) bool {
	if kind == store.SyncKindTask {
		return store.IsSyncTaskGroup(grp)
	}
	return store.SyncBoardTaskOf(grp) != ""
}

// localTask is the current value of a task's record here, changed by
// the user at changed (zero: now).
func (x *syncRound) localTask(ctx context.Context, id, grp string, changed time.Time) (json.RawMessage, bool, error) {
	st := x.b.store
	if changed.IsZero() || changed.After(x.b.syncGroupNow()) {
		changed = x.b.syncGroupNow()
	}
	changed = changed.UTC()
	t, err := st.GetTask(ctx, id)
	if errors.Is(err, store.ErrNotFound) {
		if grp == store.SyncTaskDeleted {
			return marshalOK(syncTaskDeleted{Deleted: true, Changed: changed})
		}
		return nil, false, nil
	}
	if err != nil {
		return nil, false, err
	}
	if t.ListKind != api.TaskListKindLocal {
		return nil, false, nil
	}
	switch grp {
	case store.SyncTaskText:
		return marshalOK(syncTaskText{Title: t.Title, Notes: t.Notes, Changed: changed})
	case store.SyncTaskDue:
		d := syncTaskDue{Changed: changed}
		if due := tasksync.DueOf(t); due != nil {
			d.TaskDue = *due
		}
		return marshalOK(d)
	case store.SyncTaskRemind:
		return marshalOK(syncTaskRemind{At: t.RemindAt.UTC(), Changed: changed})
	case store.SyncTaskImportance:
		return marshalOK(syncTaskImportance{Importance: t.Importance, Changed: changed})
	case store.SyncTaskStatus:
		return marshalOK(syncTaskStatus{Status: t.Status, CompletedAt: t.CompletedAt.UTC(), Changed: changed})
	case store.SyncTaskLink:
		l := t.Link
		if l == nil || strings.HasPrefix(l.MsgKey, "id:") {
			return nil, false, nil // no message, or one without a Message-ID
		}
		tag, mid := x.tags[l.AccountID], syncgroup.NormalizeMessageID(l.MsgKey)
		if tag == "" || mid == "" {
			return nil, false, nil
		}
		return marshalOK(syncTaskLink{Account: tag, MessageID: mid, Subject: l.Subject, From: l.From, Changed: changed})
	case store.SyncTaskAlert:
		a, err := st.TaskAlertOf(ctx, id)
		if errors.Is(err, store.ErrNotFound) {
			return nil, false, nil
		}
		if err != nil {
			return nil, false, err
		}
		v := syncTaskAlert{Due: a.DueAt.UTC(), Changed: changed}
		switch {
		case a.State == store.AlertDismissed:
			v.Dismissed = true
		case a.State == store.AlertPending && !a.SnoozedUntil.IsZero():
			v.Until = a.SnoozedUntil.UTC()
		default:
			return nil, false, nil
		}
		return marshalOK(v)
	}
	return nil, false, nil
}

// localBoardTask is a case's link to a local task.
func (x *syncRound) localBoardTask(ctx context.Context, caseID, grp string) (json.RawMessage, bool, error) {
	taskID := store.SyncBoardTaskOf(grp)
	if taskID == "" {
		return nil, false, nil
	}
	source, due, item, err := x.b.store.BoardTaskLinkOf(ctx, caseID, taskID)
	if errors.Is(err, store.ErrNotFound) {
		return nil, false, nil
	}
	if err != nil {
		return nil, false, err
	}
	return marshalOK(syncBoardTask{Source: source, Due: due.UTC(), Item: item})
}

func marshalOK(v any) (json.RawMessage, bool, error) {
	raw, err := json.Marshal(v)
	return raw, err == nil, err
}

// taskChange is when a version of a task's record was changed: the time
// its value names, else (an instance that named none) its stamp's.
func taskChange(raw json.RawMessage, h syncgroup.HLC) time.Time {
	var v syncTaskChanged
	if json.Unmarshal(raw, &v) == nil && !v.Changed.IsZero() && !v.Changed.After(time.UnixMilli(h.Wall)) {
		return v.Changed
	}
	return time.UnixMilli(h.Wall)
}

// taskNewer reports whether version a (value, stamp) of a task's record
// is newer than b: by the time of the change, ties by stamp.
func taskNewer(av json.RawMessage, ah syncgroup.HLC, bv json.RawMessage, bh syncgroup.HLC) bool {
	at, bt := taskChange(av, ah), taskChange(bv, bh)
	if !at.Equal(bt) {
		return at.After(bt)
	}
	return ah.After(bh)
}

// taskTombstone is the task's deletion this instance knows (Current zero:
// none).
func (x *syncRound) taskTombstone(ctx context.Context, id string) (syncgroup.Entry, error) {
	rec, err := x.b.store.GetSyncRecord(ctx, store.SyncKindTask, id, store.SyncTaskDeleted)
	if err != nil {
		return syncgroup.Entry{}, err
	}
	return readEntry(rec), nil
}

// deadAfter reports a deletion newer than the version (value, stamp).
func deadAfter(dead syncgroup.Entry, v json.RawMessage, h syncgroup.HLC) bool {
	return !dead.Current.IsZero() && taskNewer(dead.Value, dead.Current, v, h)
}

// taskInput reads a field group's value as a task.update would get it,
// cleaned the same way; false when it does not read or fit.
func taskInput(grp string, raw json.RawMessage) (api.TaskInput, *syncTaskStatus, bool) {
	var in api.TaskInput
	switch grp {
	case store.SyncTaskText:
		var v syncTaskText
		if json.Unmarshal(raw, &v) != nil {
			return in, nil, false
		}
		in.Title, in.Notes = &v.Title, &v.Notes
	case store.SyncTaskDue:
		var v syncTaskDue
		if json.Unmarshal(raw, &v) != nil {
			return in, nil, false
		}
		in.Due = &v.TaskDue
	case store.SyncTaskRemind:
		var v syncTaskRemind
		if json.Unmarshal(raw, &v) != nil {
			return in, nil, false
		}
		r := api.TaskReminder{}
		if !v.At.IsZero() {
			r.At = &v.At
		}
		in.Reminder = &r
	case store.SyncTaskImportance:
		var v syncTaskImportance
		if json.Unmarshal(raw, &v) != nil {
			return in, nil, false
		}
		in.Importance = &v.Importance
	case store.SyncTaskStatus:
		var v syncTaskStatus
		if json.Unmarshal(raw, &v) != nil || (v.Status != api.TaskOpen && v.Status != api.TaskDone) {
			return in, nil, false
		}
		if v.Status == api.TaskOpen {
			v.CompletedAt = time.Time{}
		} else if v.CompletedAt.IsZero() {
			return in, nil, false
		}
		v.CompletedAt, v.Changed = v.CompletedAt.UTC(), time.Time{}
		return in, &v, true
	default:
		return in, nil, false
	}
	out, err := cleanTaskInput(in, false, localFeatures)
	if err != nil {
		return in, nil, false
	}
	return out, nil, true
}

// applyTaskFields applies a field group's value to a task.
func applyTaskFields(t *store.StoredTask, in api.TaskInput, status *syncTaskStatus) bool {
	if status == nil {
		return applyTaskInput(t, in)
	}
	if t.Status == status.Status && t.CompletedAt.Equal(status.CompletedAt) {
		return false
	}
	t.Status, t.CompletedAt = status.Status, status.CompletedAt
	return true
}

// applyTask writes another instance's value of a task's record.
func (x *syncRound) applyTask(ctx context.Context, id string, op syncgroup.Op) (applyResult, error) {
	st := x.b.store
	sctx := store.FromSync(ctx)
	at := time.UnixMilli(op.HLC.Wall).UTC()
	switch op.Group {
	case store.SyncTaskDeleted:
		return x.applyTaskDeleted(ctx, id, op)
	case store.SyncTaskLink:
		return x.applyTaskLink(ctx, id, op)
	case store.SyncTaskAlert:
		return x.applyTaskAlert(ctx, id, op)
	}
	in, status, ok := taskInput(op.Group, op.Value)
	if !ok {
		return applyResult{}, nil
	}
	t, err := st.GetTask(ctx, id)
	if errors.Is(err, store.ErrNotFound) {
		return x.createTask(ctx, id, op, at)
	}
	if err != nil {
		return applyResult{}, err
	}
	if t.ListKind != api.TaskListKindLocal {
		return applyResult{}, nil
	}
	after, before, err := st.UpdateLocalTask(sctx, id, -1, func(t *store.StoredTask) bool {
		if !applyTaskFields(t, in, status) {
			return false
		}
		t.Modified = at
		return true
	})
	if errors.Is(err, store.ErrNotFound) {
		return applyResult{wait: true}, nil
	}
	if err != nil {
		return applyResult{}, err
	}
	if after.Version == before.Version {
		return applyResult{}, nil
	}
	if status != nil && status.Status != api.TaskOpen {
		x.b.taskAlerts.DismissOf(ctx, id)
	}
	x.taskChanged(after, status != nil)
	return applyResult{done: true}, nil
}

// createTask makes a task that is not here of what this instance knows of
// it: this op and the records of its other groups. Without its text (a
// task needs a title) it waits; a deletion newer than the op keeps it
// away.
func (x *syncRound) createTask(ctx context.Context, id string, op syncgroup.Op, at time.Time) (applyResult, error) {
	st := x.b.store
	dead, err := x.taskTombstone(ctx, id)
	if err != nil {
		return applyResult{}, err
	}
	if deadAfter(dead, op.Value, op.HLC) {
		return applyResult{}, nil // deleted after this change
	}
	recs, err := st.SyncRecordsOf(ctx, store.SyncKindTask, id)
	if err != nil {
		return applyResult{}, err
	}
	values := map[string]json.RawMessage{op.Group: op.Value}
	for _, r := range recs {
		if _, ok := values[r.Group]; !ok {
			if e := readEntry(r); len(e.Value) > 0 && !deadAfter(dead, e.Value, e.Current) {
				values[r.Group] = e.Value
			}
		}
	}
	if _, ok := values[store.SyncTaskText]; !ok {
		return applyResult{wait: true}, nil
	}
	if !x.linkAccountHere(id, values[store.SyncTaskLink]) {
		return applyResult{wait: true}, nil // shown only where its mail's account is
	}
	t := store.StoredTask{ID: id, Status: api.TaskOpen, Importance: api.TaskImportanceNormal, Created: at, Modified: at}
	for _, g := range store.SyncTaskGroups {
		raw, ok := values[g]
		if !ok {
			continue
		}
		in, status, ok := taskInput(g, raw)
		if !ok {
			if g == store.SyncTaskText {
				return applyResult{}, nil
			}
			continue
		}
		applyTaskFields(&t, in, status)
	}
	made, err := st.PutSyncedTask(ctx, t)
	switch {
	case errors.Is(err, store.ErrTaskListFull):
		return applyResult{}, nil
	case err != nil:
		return applyResult{}, err
	case !made:
		return applyResult{wait: true}, nil // made meanwhile: next round
	}
	stored, err := st.GetTask(ctx, id)
	if err != nil {
		return applyResult{}, err
	}
	x.taskChanged(stored, true)
	return applyResult{done: true}, nil
}

// linkAccountHere reports whether a task that is not here yet may be
// made: it links no message, or one of an account this instance has. The
// link is the one read this round, else the recorded one (raw).
func (x *syncRound) linkAccountHere(id string, raw json.RawMessage) bool {
	tag, ok := x.linkTags[id]
	if !ok && len(raw) > 0 {
		var v syncTaskLink
		if json.Unmarshal(raw, &v) == nil && v.MessageID != "" {
			tag = v.Account
		}
	}
	return tag == "" || x.byTagID[tag] != ""
}

// applyTaskDeleted deletes a task unless a change of it is newer than the
// deletion (here or published from here).
func (x *syncRound) applyTaskDeleted(ctx context.Context, id string, op syncgroup.Op) (applyResult, error) {
	st := x.b.store
	var v syncTaskDeleted
	if json.Unmarshal(op.Value, &v) != nil || !v.Deleted {
		return applyResult{}, nil
	}
	for _, g := range append([]string{store.SyncTaskLink}, store.SyncTaskGroups...) {
		dirty, err := st.IsSyncDirty(ctx, store.SyncKindTask, id, g)
		if err != nil {
			return applyResult{}, err
		}
		if dirty {
			return applyResult{wait: true}, nil // a change of here goes out first
		}
		rec, err := st.GetSyncRecord(ctx, store.SyncKindTask, id, g)
		if err != nil {
			return applyResult{}, err
		}
		if e := readEntry(rec); !e.Current.IsZero() && taskNewer(e.Value, e.Current, op.Value, op.HLC) {
			return applyResult{}, nil // changed after the deletion
		}
	}
	t, err := st.GetTask(ctx, id)
	if errors.Is(err, store.ErrNotFound) {
		return applyResult{}, nil
	}
	if err != nil {
		return applyResult{}, err
	}
	if t.ListKind != api.TaskListKindLocal {
		return applyResult{}, nil
	}
	x.b.taskAlerts.DismissOf(ctx, id)
	gone, err := st.DeleteLocalTask(store.FromSync(ctx), id, -1)
	if errors.Is(err, store.ErrNotFound) {
		return applyResult{}, nil
	}
	if err != nil {
		return applyResult{}, err
	}
	x.taskChanged(gone, true)
	return applyResult{done: true}, nil
}

// applyTaskLink links a task to its message in the account of the tag.
func (x *syncRound) applyTaskLink(ctx context.Context, id string, op syncgroup.Op) (applyResult, error) {
	st := x.b.store
	var v syncTaskLink
	if json.Unmarshal(op.Value, &v) != nil || v.MessageID == "" || syncgroup.NormalizeMessageID(v.MessageID) != v.MessageID {
		return applyResult{}, nil
	}
	if x.linkTags == nil {
		x.linkTags = map[string]string{}
	}
	x.linkTags[id] = v.Account
	account := x.byTagID[v.Account]
	if account == "" {
		return applyResult{wait: true}, nil // the account is not here (yet)
	}
	t, err := st.GetTask(ctx, id)
	if errors.Is(err, store.ErrNotFound) {
		return applyResult{wait: true}, nil
	}
	if err != nil {
		return applyResult{}, err
	}
	if t.ListKind != api.TaskListKindLocal {
		return applyResult{}, nil
	}
	key, err := st.TaskLinkMsgKey(ctx, account, v.MessageID)
	if err != nil {
		return applyResult{}, err
	}
	if key == "" {
		key = v.MessageID
	}
	l := store.TaskMessageLink{AccountID: account, MsgKey: key, Subject: tasksync.CleanSubject(v.Subject)}
	if v.From != nil {
		f := *v.From
		f.Name = calendar.CleanLine(f.Name, 256)
		f.Address = calendar.CleanLine(f.Address, 320)
		l.From = &f
	}
	if t.Link != nil && t.Link.AccountID == l.AccountID && t.Link.MsgKey == l.MsgKey && t.Link.Subject == l.Subject &&
		sameAddress(t.Link.From, l.From) {
		return applyResult{}, nil
	}
	if err := st.SetTaskLink(store.FromSync(ctx), id, l); err != nil {
		if errors.Is(err, store.ErrNotFound) {
			return applyResult{wait: true}, nil
		}
		return applyResult{}, err
	}
	x.labels = append(x.labels, &l)
	if t.Link != nil {
		x.labels = append(x.labels, t.Link)
	}
	t.Link = &l
	x.taskChanged(t, false)
	return applyResult{done: true}, nil
}

func sameAddress(a, b *api.Address) bool {
	if a == nil || b == nil {
		return a == b
	}
	return a.Name == b.Name && a.Address == b.Address
}

// applyTaskAlert follows the user's dismissal or snooze of a reminder on
// another instance, when the reminder here is of the same time.
func (x *syncRound) applyTaskAlert(ctx context.Context, id string, op syncgroup.Op) (applyResult, error) {
	var v syncTaskAlert
	if json.Unmarshal(op.Value, &v) != nil || v.Due.IsZero() || (v.Dismissed == !v.Until.IsZero()) {
		return applyResult{}, nil
	}
	if !v.Until.IsZero() && v.Until.Sub(v.Due) > time.Duration(api.MaxTaskSnoozeMinutes)*time.Minute*366 {
		return applyResult{}, nil
	}
	if _, err := x.b.store.GetTask(ctx, id); errors.Is(err, store.ErrNotFound) {
		return applyResult{wait: true}, nil
	} else if err != nil {
		return applyResult{}, err
	}
	changed, err := x.b.taskAlerts.Follow(ctx, id, v.Due, v.Dismissed, v.Until)
	if errors.Is(err, store.ErrNotFound) {
		return applyResult{}, nil // no reminder here (done, hidden, changed)
	}
	if err != nil {
		return applyResult{}, err
	}
	return applyResult{done: changed}, nil
}

// applyBoardTask links a case to a task of the local list.
func (x *syncRound) applyBoardTask(ctx context.Context, caseID string, op syncgroup.Op) (applyResult, error) {
	taskID := store.SyncBoardTaskOf(op.Group)
	var v syncBoardTask
	if taskID == "" || json.Unmarshal(op.Value, &v) != nil {
		return applyResult{}, nil
	}
	switch v.Source {
	case api.BoardTaskFromDue:
		if v.Due.IsZero() {
			return applyResult{}, nil
		}
		v.Item = ""
	case api.BoardTaskFromTask:
		item, ok := board.CleanLine(v.Item, api.MaxBoardTaskBytes)
		if !ok || item == "" {
			return applyResult{}, nil
		}
		v.Item, v.Due = item, time.Time{}
	default:
		return applyResult{}, nil
	}
	c, changed, err := x.b.store.LinkSyncedBoardTask(store.FromSync(ctx), caseID, taskID, v.Source, v.Due, v.Item)
	if errors.Is(err, store.ErrNotFound) {
		return applyResult{wait: true}, nil // the task has not arrived yet
	}
	if err != nil || !changed {
		return applyResult{}, err
	}
	x.touched[c.AccountID] = true
	return applyResult{done: true}, nil
}

// taskChanged notes a task changed by the round: the reminders, the
// board and the clients follow at the end of the round.
func (x *syncRound) taskChanged(t store.StoredTask, labelled bool) {
	x.tasks = append(x.tasks, t.ID)
	if labelled && t.Link != nil {
		x.labels = append(x.labels, t.Link)
	}
}

// afterTasks follows the tasks the round changed.
func (x *syncRound) afterTasks(ctx context.Context) {
	if len(x.tasks) == 0 {
		return
	}
	b := x.b
	if err := b.taskAlerts.Sync(ctx); err != nil {
		b.log.Warn("sync group: task reminders", "err", err)
	}
	b.touchBoardTasks(ctx, x.tasks...)
	seen := map[store.TaskMessageLink]bool{}
	for _, l := range x.labels {
		k := *l
		k.From = nil
		if !seen[k] {
			seen[k] = true
			b.taskLabelChanged(ctx, l)
		}
	}
	b.notifyTasksChanged("", store.TaskListLocal)
}

// markUnsharedTasks publishes, after the first read of a group taken as
// it is, the local tasks the group does not have: a task is this
// instance's own until it was exchanged, so joining never hides it.
func (x *syncRound) markUnsharedTasks(ctx context.Context) error {
	if api.SyncGroupInitial(x.g.Initial) != api.SyncGroupTakeGroup || !x.scopes.TasksOn() {
		return nil
	}
	return x.b.store.MarkUnsharedTasks(ctx)
}

// pruneTasks forgets the records of tasks deleted long ago.
func (x *syncRound) pruneTasks(ctx context.Context) error {
	recs, err := x.b.store.SyncRecordsOfKind(ctx, store.SyncKindTask)
	if err != nil {
		return err
	}
	now := x.b.syncGroupNow()
	for _, r := range recs {
		if r.Group != store.SyncTaskDeleted {
			continue
		}
		e := readEntry(r)
		if now.Sub(taskChange(e.Value, e.Current)) < syncTaskTombstoneMax {
			continue
		}
		if _, err := x.b.store.GetTask(ctx, r.Entity); !errors.Is(err, store.ErrNotFound) {
			continue // brought back
		}
		if err := x.b.store.DeleteSyncEntity(ctx, store.SyncKindTask, r.Entity); err != nil {
			return err
		}
	}
	return nil
}
