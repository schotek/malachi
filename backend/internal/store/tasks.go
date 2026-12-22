// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package store

import (
	"context"
	"database/sql"
	"encoding/json"
	"errors"
	"fmt"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
)

// Task lists and tasks (migration 0032, docs/plans/tasks.md §4.1). The
// lists of a server are a cache; the local list (TaskListLocal) and its
// tasks are the user's own data: nothing here that drops a cache, and no
// removal by account, ever deletes them.

// TaskListLocal is the id of the local list, created by migration 0032.
const TaskListLocal = string(api.TaskListLocal)

var (
	// ErrTaskListLocal: the operation is one of a server's cache and the
	// list is the local one (or the other way round: a local write named a
	// server's list).
	ErrTaskListLocal = errors.New("store: not a list of that kind")
	// ErrTaskListFull: a list already holds api.MaxTasksPerList tasks.
	ErrTaskListFull = errors.New("store: the task list is full")
)

// TaskList is a row of task_lists with the count of its open tasks.
type TaskList struct {
	ID        string
	AccountID string // "" for the local list
	Kind      api.TaskListKind
	RemoteID  string
	Name      string
	Color     string
	ReadOnly  bool
	WellKnown api.TaskListWellKnown
	Visible   bool
	IsDefault bool
	TaskListSyncState
	Position  int
	OpenCount int
}

// TaskListSyncState is what the engine keeps of a list between passes.
type TaskListSyncState struct {
	SyncToken  string
	CTag       string
	DeltaLink  string
	Version    int
	LastSyncAt time.Time
}

// RemoteTaskList is a server's list as the engine stores it (cleaned).
// Hidden: a new row starts hidden (Microsoft To Do's flagged e-mails); an
// existing row keeps the user's visibility.
type RemoteTaskList struct {
	RemoteID  string
	Name      string
	Color     string
	ReadOnly  bool
	WellKnown api.TaskListWellKnown
	Hidden    bool
}

const taskListSelect = `SELECT l.id, COALESCE(l.account_id, ''), l.kind, l.remote_id, l.name, l.color, l.read_only,
		l.well_known, l.visible, l.is_default, l.sync_token, l.ctag, l.delta_link, l.version, l.last_sync_at, l.position,
		(SELECT COUNT(*) FROM tasks t WHERE t.list_id = l.id AND t.status = 'open')
	FROM task_lists l`

// taskListOrder: the local list first, then by the accounts' order, then
// the server's order within an account.
const taskListOrder = ` ORDER BY l.account_id IS NOT NULL,
		COALESCE((SELECT a.position FROM accounts a WHERE a.id = l.account_id), 0), l.account_id, l.position, l.id`

func scanTaskList(row scanner) (TaskList, error) {
	var l TaskList
	var kind, wk, last string
	var ro, vis, def int
	if err := row.Scan(&l.ID, &l.AccountID, &kind, &l.RemoteID, &l.Name, &l.Color, &ro, &wk, &vis, &def,
		&l.SyncToken, &l.CTag, &l.DeltaLink, &l.Version, &last, &l.Position, &l.OpenCount); err != nil {
		return TaskList{}, err
	}
	l.Kind, l.WellKnown = api.TaskListKind(kind), api.TaskListWellKnown(wk)
	l.ReadOnly, l.Visible, l.IsDefault = ro != 0, vis != 0, def != 0
	l.LastSyncAt = parseStamp(last)
	return l, nil
}

func taskListsWhere(ctx context.Context, q querier, where string, args ...any) ([]TaskList, error) {
	rows, err := q.QueryContext(ctx, taskListSelect+` WHERE `+where+taskListOrder, args...)
	if err != nil {
		return nil, fmt.Errorf("list task lists: %w", err)
	}
	defer rows.Close()
	out := []TaskList{}
	for rows.Next() {
		l, err := scanTaskList(rows)
		if err != nil {
			return nil, fmt.Errorf("scan task list: %w", err)
		}
		out = append(out, l)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("list task lists: %w", err)
	}
	return out, nil
}

// ListTaskLists returns the lists of an account, or with accountID "" the
// local list and every account's; the local list first, then in the
// accounts' order. Never nil.
func (s *Store) ListTaskLists(ctx context.Context, accountID string) ([]TaskList, error) {
	if accountID == "" {
		return taskListsWhere(ctx, s.db, `1`)
	}
	return taskListsWhere(ctx, s.db, `l.account_id = ?`, accountID)
}

// GetTaskList returns one list; ErrNotFound for an unknown id.
func (s *Store) GetTaskList(ctx context.Context, id string) (TaskList, error) {
	return getTaskListTx(ctx, s.db, id)
}

func getTaskListTx(ctx context.Context, q querier, id string) (TaskList, error) {
	if id == "" {
		return TaskList{}, ErrNotFound
	}
	ls, err := taskListsWhere(ctx, q, `l.id = ?`, id)
	if err != nil {
		return TaskList{}, err
	}
	if len(ls) == 0 {
		return TaskList{}, ErrNotFound
	}
	return ls[0], nil
}

// SetTaskListVisible sets the user's visibility of a list; changed is
// false when it already was. ErrNotFound for an unknown id.
func (s *Store) SetTaskListVisible(ctx context.Context, id string, visible bool) (TaskList, bool, error) {
	res, err := s.db.ExecContext(ctx, `UPDATE task_lists SET visible = ?, updated_at = ? WHERE id = ? AND visible != ?`,
		boolInt(visible), nowStamp(), id, boolInt(visible))
	if err != nil {
		return TaskList{}, false, fmt.Errorf("set task list visible: %w", err)
	}
	n, _ := res.RowsAffected()
	l, err := s.GetTaskList(ctx, id)
	return l, n > 0, err
}

// SetDefaultTaskList makes the list the default one (the previous default
// stops being it) and returns the previous default's id ("" when the list
// already was). ErrNotFound for an unknown id; the caller refuses a
// read-only list.
func (s *Store) SetDefaultTaskList(ctx context.Context, id string) (string, error) {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return "", fmt.Errorf("set default task list: %w", err)
	}
	defer tx.Rollback()
	l, err := getTaskListTx(ctx, tx, id)
	if err != nil {
		return "", err
	}
	if l.IsDefault {
		return "", nil
	}
	var prev string
	if err := tx.QueryRowContext(ctx, `SELECT id FROM task_lists WHERE is_default = 1`).Scan(&prev); err != nil && !errors.Is(err, sql.ErrNoRows) {
		return "", fmt.Errorf("set default task list: %w", err)
	}
	now := nowStamp()
	if _, err := tx.ExecContext(ctx, `UPDATE task_lists SET is_default = 0, updated_at = ? WHERE is_default = 1`, now); err != nil {
		return "", fmt.Errorf("set default task list: %w", err)
	}
	if _, err := tx.ExecContext(ctx, `UPDATE task_lists SET is_default = 1, updated_at = ? WHERE id = ?`, now, id); err != nil {
		return "", fmt.Errorf("set default task list: %w", err)
	}
	if err := tx.Commit(); err != nil {
		return "", fmt.Errorf("set default task list: %w", err)
	}
	return prev, nil
}

// DefaultTaskList returns the default list.
func (s *Store) DefaultTaskList(ctx context.Context) (TaskList, error) {
	ls, err := taskListsWhere(ctx, s.db, `l.is_default = 1`)
	if err != nil {
		return TaskList{}, err
	}
	if len(ls) == 0 {
		// Never left so by this package; the local list is the answer.
		return s.GetTaskList(ctx, TaskListLocal)
	}
	return ls[0], nil
}

// ensureDefaultTaskListTx hands the default back to the local list when
// no list is the default or the default became read only; reports
// whether it did.
func ensureDefaultTaskListTx(ctx context.Context, tx *sql.Tx) (bool, error) {
	now := nowStamp()
	if _, err := tx.ExecContext(ctx, `UPDATE task_lists SET is_default = 0, updated_at = ? WHERE is_default = 1 AND read_only = 1`, now); err != nil {
		return false, fmt.Errorf("task list default: %w", err)
	}
	var n int
	if err := tx.QueryRowContext(ctx, `SELECT COUNT(*) FROM task_lists WHERE is_default = 1`).Scan(&n); err != nil {
		return false, fmt.Errorf("task list default: %w", err)
	}
	if n > 0 {
		return false, nil
	}
	if _, err := tx.ExecContext(ctx, `UPDATE task_lists SET is_default = 1, updated_at = ? WHERE id = ?`, now, TaskListLocal); err != nil {
		return false, fmt.Errorf("task list default: %w", err)
	}
	return true, nil
}

// UpsertTaskLists stores the server's lists of an account of kind (graph,
// caldav), matched by remote id: a known list keeps its id and the user's
// visible and default; its name, colour, read-only and well-known flag and
// position (the order of want) are the server's. Lists of the account not
// in want are left alone (DeleteTaskList removes them). A default list
// that became read only hands the default back to the local list. Returns
// the account's stored lists.
func (s *Store) UpsertTaskLists(ctx context.Context, accountID string, kind api.TaskListKind, want []RemoteTaskList) ([]TaskList, error) {
	if accountID == "" || kind == api.TaskListKindLocal || kind == "" {
		return nil, ErrTaskListLocal
	}
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return nil, fmt.Errorf("upsert task lists: %w", err)
	}
	defer tx.Rollback()
	now := nowStamp()
	for i, w := range want {
		if w.RemoteID == "" {
			return nil, fmt.Errorf("upsert task lists: a list without a remote id")
		}
		if _, err := tx.ExecContext(ctx, `INSERT INTO task_lists
			(id, account_id, kind, remote_id, name, color, read_only, well_known, visible, position, updated_at)
			VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
			ON CONFLICT (account_id, remote_id) WHERE account_id IS NOT NULL DO UPDATE SET
				name = excluded.name, color = excluded.color, read_only = excluded.read_only,
				well_known = excluded.well_known, position = excluded.position, updated_at = excluded.updated_at`,
			newID("tl_"), accountID, string(kind), w.RemoteID, w.Name, w.Color, boolInt(w.ReadOnly), string(w.WellKnown),
			boolInt(!w.Hidden), i, now); err != nil {
			return nil, fmt.Errorf("upsert task list: %w", err)
		}
	}
	if _, err := ensureDefaultTaskListTx(ctx, tx); err != nil {
		return nil, err
	}
	if err := tx.Commit(); err != nil {
		return nil, fmt.Errorf("upsert task lists: %w", err)
	}
	return s.ListTaskLists(ctx, accountID)
}

// DeleteTaskList removes a server's list with its tasks, their links and
// alerts; a default list hands the default back to the local list
// (defaultMoved). ErrTaskListLocal for the local list, ErrNotFound for an
// unknown id.
func (s *Store) DeleteTaskList(ctx context.Context, id string) (defaultMoved bool, err error) {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return false, fmt.Errorf("delete task list: %w", err)
	}
	defer tx.Rollback()
	res, err := tx.ExecContext(ctx, `DELETE FROM task_lists WHERE id = ? AND kind != 'local' AND account_id IS NOT NULL`, id)
	if err != nil {
		return false, fmt.Errorf("delete task list: %w", err)
	}
	if n, _ := res.RowsAffected(); n == 0 {
		if _, err := getTaskListTx(ctx, tx, id); err != nil {
			return false, err
		}
		return false, ErrTaskListLocal
	}
	if defaultMoved, err = ensureDefaultTaskListTx(ctx, tx); err != nil {
		return false, err
	}
	if err := dropGoneBoardTasksTx(ctx, tx, nil); err != nil {
		return false, err
	}
	if err := tx.Commit(); err != nil {
		return false, fmt.Errorf("delete task list: %w", err)
	}
	return defaultMoved, nil
}

// DeleteTaskListsOfAccount drops the cache of an account's task lists
// (tasks switched off, the server or user changed): its lists with their
// tasks, links and alerts. The local list and its tasks stay whatever
// they link to. Returns the removed lists' ids and whether the default
// went back to the local list.
func (s *Store) DeleteTaskListsOfAccount(ctx context.Context, accountID string) ([]string, bool, error) {
	if accountID == "" {
		return nil, false, nil
	}
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return nil, false, fmt.Errorf("delete task lists of account: %w", err)
	}
	defer tx.Rollback()
	ids, err := stringColumn(ctx, tx, `SELECT id FROM task_lists WHERE account_id = ? AND kind != 'local'`, accountID)
	if err != nil {
		return nil, false, fmt.Errorf("delete task lists of account: %w", err)
	}
	if _, err := tx.ExecContext(ctx, `DELETE FROM task_lists WHERE account_id = ? AND kind != 'local'`, accountID); err != nil {
		return nil, false, fmt.Errorf("delete task lists of account: %w", err)
	}
	moved, err := ensureDefaultTaskListTx(ctx, tx)
	if err != nil {
		return nil, false, err
	}
	if err := dropGoneBoardTasksTx(ctx, tx, nil); err != nil {
		return nil, false, err
	}
	if err := tx.Commit(); err != nil {
		return nil, false, fmt.Errorf("delete task lists of account: %w", err)
	}
	return ids, moved, nil
}

// deleteTasksAccountTx is the tasks part of DeleteAccount: the account's
// lists (cascading to their tasks, links and alerts) and the links of
// other tasks to its messages; a local task linked to one keeps living
// without the link. Board links to the tasks that went go too (their
// cases' versions bumped).
func deleteTasksAccountTx(ctx context.Context, tx *sql.Tx, accountID string) error {
	if _, err := tx.ExecContext(ctx, `DELETE FROM task_lists WHERE account_id = ? AND kind != 'local'`, accountID); err != nil {
		return fmt.Errorf("delete account task lists: %w", err)
	}
	if _, err := tx.ExecContext(ctx, `DELETE FROM task_links WHERE account_id = ?`, accountID); err != nil {
		return fmt.Errorf("delete account task links: %w", err)
	}
	if _, err := ensureDefaultTaskListTx(ctx, tx); err != nil {
		return err
	}
	return dropGoneBoardTasksTx(ctx, tx, nil)
}

// DeleteTaskListContents empties a server's list (a provider's new data
// version, a hidden list the engine stops keeping) and resets its sync
// state. ErrTaskListLocal for the local list.
func (s *Store) DeleteTaskListContents(ctx context.Context, listID string) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return fmt.Errorf("empty task list: %w", err)
	}
	defer tx.Rollback()
	l, err := getTaskListTx(ctx, tx, listID)
	if err != nil {
		return err
	}
	if l.Kind == api.TaskListKindLocal || l.AccountID == "" {
		return ErrTaskListLocal
	}
	if _, err := tx.ExecContext(ctx, `DELETE FROM tasks WHERE list_id = ?`, listID); err != nil {
		return fmt.Errorf("empty task list: %w", err)
	}
	if _, err := tx.ExecContext(ctx, `UPDATE task_lists SET sync_token = '', ctag = '', delta_link = '', updated_at = ?
		WHERE id = ?`, nowStamp(), listID); err != nil {
		return fmt.Errorf("empty task list: %w", err)
	}
	if err := dropGoneBoardTasksTx(ctx, tx, nil); err != nil {
		return err
	}
	if err := tx.Commit(); err != nil {
		return fmt.Errorf("empty task list: %w", err)
	}
	return nil
}

// SetTaskListSyncState stores the engine's state of a server's list.
func (s *Store) SetTaskListSyncState(ctx context.Context, listID string, st TaskListSyncState) error {
	res, err := s.db.ExecContext(ctx, `UPDATE task_lists SET sync_token = ?, ctag = ?, delta_link = ?, version = ?,
		last_sync_at = ?, updated_at = ? WHERE id = ? AND kind != 'local'`,
		st.SyncToken, st.CTag, st.DeltaLink, st.Version, optStamp(st.LastSyncAt), nowStamp(), listID)
	if err != nil {
		return fmt.Errorf("set task list sync state: %w", err)
	}
	if n, _ := res.RowsAffected(); n == 0 {
		return ErrNotFound
	}
	return nil
}

// ---------------------------------------------------------------------------
// Tasks
// ---------------------------------------------------------------------------

// StoredTask is a row of tasks with what its list says of it and its
// message link.
type StoredTask struct {
	ID     string
	ListID string
	// Of the list (read only): its account ("" local), kind, read-only
	// flag, built-in name and visibility.
	AccountID     string
	ListKind      api.TaskListKind
	ListReadOnly  bool
	ListWellKnown api.TaskListWellKnown
	ListVisible   bool

	RemoteID string
	ETag     string
	Raw      []byte // nil in listings
	RawKind  string // "", "ics", "graph"
	MatchKey string

	Title    string
	Notes    string // "" in listings (HasNotes says)
	HasNotes bool
	Status   api.TaskStatus
	// SourceStatus is the source's own status (Graph's five), restored
	// when the task is opened again.
	SourceStatus string
	CompletedAt  time.Time
	// DueDate "YYYY-MM-DD" ("" none), DueTime "HH:MM" ("" a day), DueZone
	// an IANA zone ("" floating); DueAt the instant of a due time in a zone
	// (zero for a day or a floating time), which the smart groups compare.
	DueDate, DueTime, DueZone string
	DueAt                     time.Time
	RemindAt                  time.Time
	Importance                api.TaskImportance
	Recurrence                *api.Recurrence
	SubtaskCount              int
	ReadOnlyReason            api.TaskReadOnlyReason
	// Version is the local list's own counter (every write bumps it).
	Version           int64
	Created, Modified time.Time
	Updated           time.Time

	// Link is the message the task was made from; nil when none. Read by
	// every select; written by CreateLocalTask and UpsertServerTasks when
	// set.
	Link *TaskMessageLink
}

// TaskMessageLink is a row of task_links.
type TaskMessageLink struct {
	AccountID string
	MsgKey    string // the message's Message-ID as stored, else "id:" and its id (TaskMessageKey)
	Subject   string
	From      *api.Address
}

// TaskMessageKey is the key a task links message m by: its Message-ID,
// else "id:" and its id (as CRM links, CrmMessageKey).
func TaskMessageKey(m Message) string { return CrmMessageKey(m) }

// taskSelect reads a task with its list and link: t is tasks, l
// task_lists, k task_links. full reads raw and notes.
func taskSelect(full bool) string {
	raw, notes := `NULL`, `''`
	if full {
		raw, notes = `t.raw`, `t.notes`
	}
	return `SELECT t.id, t.list_id, COALESCE(l.account_id, ''), l.kind, l.read_only, l.well_known, l.visible,
		t.remote_id, t.etag, ` + raw + `, t.raw_kind, t.match_key, t.title, ` + notes + `, t.notes != '',
		t.status, t.source_status, t.completed_at, t.due_date, t.due_time, t.due_zone, t.due_at, t.remind_at,
		t.importance, t.recurrence, t.subtask_count, t.read_only_reason, t.version, t.created_at, t.modified_at, t.updated_at,
		k.task_id IS NOT NULL, COALESCE(k.account_id, ''), COALESCE(k.msg_key, ''), COALESCE(k.subject, ''), COALESCE(k.from_json, '')
	FROM tasks t
	JOIN task_lists l ON l.id = t.list_id
	LEFT JOIN task_links k ON k.task_id = t.id`
}

func scanTask(row scanner) (StoredTask, error) {
	var t StoredTask
	var kind, wk, status, completed, dueAt, remind, imp, rec, roReason, created, modified, updated string
	var ro, vis, hasNotes, hasLink int
	var lAccount, lKey, lSubject, lFrom string
	if err := row.Scan(&t.ID, &t.ListID, &t.AccountID, &kind, &ro, &wk, &vis,
		&t.RemoteID, &t.ETag, &t.Raw, &t.RawKind, &t.MatchKey, &t.Title, &t.Notes, &hasNotes,
		&status, &t.SourceStatus, &completed, &t.DueDate, &t.DueTime, &t.DueZone, &dueAt, &remind,
		&imp, &rec, &t.SubtaskCount, &roReason, &t.Version, &created, &modified, &updated,
		&hasLink, &lAccount, &lKey, &lSubject, &lFrom); err != nil {
		return StoredTask{}, err
	}
	t.ListKind, t.ListWellKnown = api.TaskListKind(kind), api.TaskListWellKnown(wk)
	t.ListReadOnly, t.ListVisible, t.HasNotes = ro != 0, vis != 0, hasNotes != 0
	t.Status, t.Importance, t.ReadOnlyReason = api.TaskStatus(status), api.TaskImportance(imp), api.TaskReadOnlyReason(roReason)
	t.CompletedAt, t.DueAt, t.RemindAt = parseStamp(completed), parseStamp(dueAt), parseStamp(remind)
	t.Created, t.Modified, t.Updated = parseStamp(created), parseStamp(modified), parseStamp(updated)
	if rec != "" {
		var r api.Recurrence
		if json.Unmarshal([]byte(rec), &r) == nil {
			t.Recurrence = &r
		}
	}
	if hasLink != 0 {
		l := &TaskMessageLink{AccountID: lAccount, MsgKey: lKey, Subject: lSubject}
		if lFrom != "" {
			var a api.Address
			if json.Unmarshal([]byte(lFrom), &a) == nil {
				l.From = &a
			}
		}
		t.Link = l
	}
	return t, nil
}

func tasksWhere(ctx context.Context, q querier, full bool, tail string, args ...any) ([]StoredTask, error) {
	rows, err := q.QueryContext(ctx, taskSelect(full)+` WHERE `+tail, args...)
	if err != nil {
		return nil, fmt.Errorf("list tasks: %w", err)
	}
	defer rows.Close()
	out := []StoredTask{}
	for rows.Next() {
		t, err := scanTask(rows)
		if err != nil {
			return nil, fmt.Errorf("scan task: %w", err)
		}
		out = append(out, t)
	}
	if err := rows.Err(); err != nil {
		return nil, fmt.Errorf("list tasks: %w", err)
	}
	return out, nil
}

func getTaskTx(ctx context.Context, q querier, id string) (StoredTask, error) {
	if id == "" {
		return StoredTask{}, ErrNotFound
	}
	ts, err := tasksWhere(ctx, q, true, `t.id = ?`, id)
	if err != nil {
		return StoredTask{}, err
	}
	if len(ts) == 0 {
		return StoredTask{}, ErrNotFound
	}
	return ts[0], nil
}

// GetTask returns one task in full (raw, notes, link); ErrNotFound for an
// unknown id.
func (s *Store) GetTask(ctx context.Context, id string) (StoredTask, error) {
	return getTaskTx(ctx, s.db, id)
}

// GetTasks returns the tasks of ids that exist, in no particular order,
// without raw and notes.
func (s *Store) GetTasks(ctx context.Context, ids []string) ([]StoredTask, error) {
	out := []StoredTask{}
	for _, chunk := range chunkStrings(dedupeStrings(ids), 500) {
		ts, err := tasksWhere(ctx, s.db, false, `t.id IN (`+inPlaceholders(len(chunk))+`)`, toAny(chunk)...)
		if err != nil {
			return nil, err
		}
		out = append(out, ts...)
	}
	return out, nil
}

// taskWriteArgs are the columns a write sets, in taskWriteColumns' order.
const taskWriteColumns = `remote_id, etag, raw, raw_kind, match_key, title, notes, status, source_status, completed_at,
	due_date, due_time, due_zone, due_at, remind_at, importance, recurrence, subtask_count, read_only_reason,
	created_at, modified_at`

// taskWriteSet is taskWriteColumns as a SET clause.
var taskWriteSet = func() string {
	cols := strings.Split(strings.Join(strings.Fields(taskWriteColumns), ""), ",")
	for i := range cols {
		cols[i] += " = ?"
	}
	return strings.Join(cols, ", ")
}()

func taskWriteArgs(t StoredTask) ([]any, error) {
	rec := ""
	if t.Recurrence != nil {
		b, err := json.Marshal(t.Recurrence)
		if err != nil {
			return nil, fmt.Errorf("task recurrence: %w", err)
		}
		rec = string(b)
	}
	status := t.Status
	if status != api.TaskDone && status != api.TaskCancelled {
		status = api.TaskOpen
	}
	imp := t.Importance
	if imp != api.TaskImportanceLow && imp != api.TaskImportanceHigh {
		imp = api.TaskImportanceNormal
	}
	return []any{t.RemoteID, t.ETag, t.Raw, t.RawKind, t.MatchKey, t.Title, t.Notes, string(status), t.SourceStatus,
		optStamp(t.CompletedAt), t.DueDate, t.DueTime, t.DueZone, optStamp(t.DueAt), optStamp(t.RemindAt), string(imp), rec,
		t.SubtaskCount, string(t.ReadOnlyReason), optStamp(t.Created), optStamp(t.Modified)}, nil
}

// setTaskLinkTx stores the task's message link; with keep an existing
// link stays (a server's link never replaces the daemon's).
func setTaskLinkTx(ctx context.Context, tx *sql.Tx, taskID string, l *TaskMessageLink, keep bool) error {
	if l == nil {
		return nil
	}
	if l.AccountID == "" || l.MsgKey == "" {
		return fmt.Errorf("task link: missing key")
	}
	from := ""
	if l.From != nil {
		b, err := json.Marshal(l.From)
		if err != nil {
			return fmt.Errorf("task link: %w", err)
		}
		from = string(b)
	}
	if _, err := tx.ExecContext(ctx, `INSERT INTO task_links (task_id, account_id, msg_key, subject, from_json, created_at)
		VALUES (?, ?, ?, ?, ?, ?)
		ON CONFLICT (task_id) DO UPDATE SET account_id = excluded.account_id, msg_key = excluded.msg_key,
			subject = excluded.subject, from_json = excluded.from_json WHERE ?`,
		taskID, l.AccountID, l.MsgKey, l.Subject, from, nowStamp(), boolInt(!keep)); err != nil {
		return fmt.Errorf("task link: %w", err)
	}
	return nil
}

func listFullTx(ctx context.Context, tx *sql.Tx, listID string) error {
	var n int
	if err := tx.QueryRowContext(ctx, `SELECT COUNT(*) FROM tasks WHERE list_id = ?`, listID).Scan(&n); err != nil {
		return fmt.Errorf("count tasks: %w", err)
	}
	if n >= api.MaxTasksPerList {
		return ErrTaskListFull
	}
	return nil
}

// CreateLocalTask stores a new task of the local list (t.ListID must be
// it; its id, version and remote columns are the store's), with t.Link
// when set, and returns it as stored. ErrTaskListLocal for another list,
// ErrTaskListFull at api.MaxTasksPerList.
func (s *Store) CreateLocalTask(ctx context.Context, t StoredTask) (StoredTask, error) {
	if t.ListID != TaskListLocal {
		return StoredTask{}, ErrTaskListLocal
	}
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return StoredTask{}, fmt.Errorf("create task: %w", err)
	}
	defer tx.Rollback()
	if err := listFullTx(ctx, tx, t.ListID); err != nil {
		return StoredTask{}, err
	}
	t.ID = newID("tk_")
	t.RemoteID, t.ETag, t.Raw, t.RawKind = "", "", nil, ""
	args, err := taskWriteArgs(t)
	if err != nil {
		return StoredTask{}, err
	}
	if _, err := tx.ExecContext(ctx, `INSERT INTO tasks (id, list_id, version, `+taskWriteColumns+`)
		VALUES (?, ?, 1, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`,
		append([]any{t.ID, t.ListID}, args...)...); err != nil {
		return StoredTask{}, fmt.Errorf("create task: %w", err)
	}
	if err := setTaskLinkTx(ctx, tx, t.ID, t.Link, false); err != nil {
		return StoredTask{}, err
	}
	out, err := getTaskTx(ctx, tx, t.ID)
	if err != nil {
		return StoredTask{}, err
	}
	if err := markTaskSyncTx(ctx, tx, nil, &out); err != nil {
		return StoredTask{}, err
	}
	if err := tx.Commit(); err != nil {
		return StoredTask{}, fmt.Errorf("create task: %w", err)
	}
	return out, nil
}

// UpdateLocalTask changes a task of the local list: apply edits a copy of
// the stored task (its link, id and list are not written) and reports
// whether anything changed; a change bumps the version. version < 0 skips
// the check, else a version other than the stored one is ErrConflict
// (before is then the stored task). ErrNotFound for an unknown id,
// ErrTaskListLocal for a server's task.
func (s *Store) UpdateLocalTask(ctx context.Context, id string, version int64, apply func(*StoredTask) bool) (after, before StoredTask, err error) {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return StoredTask{}, StoredTask{}, fmt.Errorf("update task: %w", err)
	}
	defer tx.Rollback()
	before, err = getTaskTx(ctx, tx, id)
	if err != nil {
		return StoredTask{}, StoredTask{}, err
	}
	if before.ListKind != api.TaskListKindLocal {
		return StoredTask{}, before, ErrTaskListLocal
	}
	if version >= 0 && version != before.Version {
		return StoredTask{}, before, ErrConflict
	}
	t := before
	if !apply(&t) {
		return before, before, nil
	}
	args, err := taskWriteArgs(t)
	if err != nil {
		return StoredTask{}, before, err
	}
	if _, err := tx.ExecContext(ctx, `UPDATE tasks SET `+taskWriteSet+`, version = version + 1, updated_at = ?
		WHERE id = ?`, append(args, nowStamp(), id)...); err != nil {
		return StoredTask{}, before, fmt.Errorf("update task: %w", err)
	}
	if after, err = getTaskTx(ctx, tx, id); err != nil {
		return StoredTask{}, before, err
	}
	if err := markTaskSyncTx(ctx, tx, &before, &after); err != nil {
		return StoredTask{}, before, err
	}
	if err := tx.Commit(); err != nil {
		return StoredTask{}, before, fmt.Errorf("update task: %w", err)
	}
	return after, before, nil
}

// DeleteLocalTask deletes a task of the local list with its link and
// alert and returns it as it was. version < 0 skips the check, else
// another version is ErrConflict. ErrNotFound, ErrTaskListLocal as
// UpdateLocalTask. Board links to it go (their cases' versions bumped).
func (s *Store) DeleteLocalTask(ctx context.Context, id string, version int64) (StoredTask, error) {
	return s.deleteTask(ctx, id, func(t StoredTask) error {
		if t.ListKind != api.TaskListKindLocal {
			return ErrTaskListLocal
		}
		if version >= 0 && version != t.Version {
			return ErrConflict
		}
		return nil
	})
}

// DeleteCachedTask deletes a server's task from the cache (the server
// deleted it, or a write found it gone) and returns it as it was.
// ErrTaskListLocal for a local task.
func (s *Store) DeleteCachedTask(ctx context.Context, id string) (StoredTask, error) {
	return s.deleteTask(ctx, id, func(t StoredTask) error {
		if t.ListKind == api.TaskListKindLocal {
			return ErrTaskListLocal
		}
		return nil
	})
}

func (s *Store) deleteTask(ctx context.Context, id string, check func(StoredTask) error) (StoredTask, error) {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return StoredTask{}, fmt.Errorf("delete task: %w", err)
	}
	defer tx.Rollback()
	t, err := getTaskTx(ctx, tx, id)
	if err != nil {
		return StoredTask{}, err
	}
	if err := check(t); err != nil {
		return t, err
	}
	if _, err := tx.ExecContext(ctx, `DELETE FROM tasks WHERE id = ?`, id); err != nil {
		return t, fmt.Errorf("delete task: %w", err)
	}
	if err := dropGoneBoardTasksTx(ctx, tx, nil); err != nil {
		return t, err
	}
	if err := markTaskSyncTx(ctx, tx, &t, nil); err != nil {
		return t, err
	}
	if err := tx.Commit(); err != nil {
		return t, fmt.Errorf("delete task: %w", err)
	}
	return t, nil
}

// UpsertServerTasks stores tasks of a server's list as the engine read
// them, matched by remote id: a known task keeps its id and its link (a
// row's link is stored only where the task has none), and its source status
// and match key when the row names none; a new one gets an id, or, when ReuseID
// names a task of the same account (found again by its match key after
// another client moved it), that task moves here under its id. Returns
// the ids in rows' order. ErrTaskListLocal for the local list;
// ErrTaskListFull when a new task would pass api.MaxTasksPerList (the
// rows before it are stored).
func (s *Store) UpsertServerTasks(ctx context.Context, listID string, rows []ServerTaskRow) ([]string, error) {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return nil, fmt.Errorf("upsert tasks: %w", err)
	}
	defer tx.Rollback()
	l, err := getTaskListTx(ctx, tx, listID)
	if err != nil {
		return nil, err
	}
	if l.Kind == api.TaskListKindLocal || l.AccountID == "" {
		return nil, ErrTaskListLocal
	}
	now := nowStamp()
	ids := make([]string, 0, len(rows))
	var full error
	for _, r := range rows {
		t := r.Task
		if t.RemoteID == "" {
			return nil, fmt.Errorf("upsert tasks: a task without a remote id")
		}
		var id string
		err := tx.QueryRowContext(ctx, `SELECT id FROM tasks WHERE list_id = ? AND remote_id = ?`, listID, t.RemoteID).Scan(&id)
		switch {
		case err == nil:
		case errors.Is(err, sql.ErrNoRows):
			if r.ReuseID != "" {
				var acc string
				if err := tx.QueryRowContext(ctx, `SELECT COALESCE(l.account_id, '') FROM tasks t JOIN task_lists l ON l.id = t.list_id
					WHERE t.id = ?`, r.ReuseID).Scan(&acc); err == nil && acc == l.AccountID {
					id = r.ReuseID
				}
			}
			if id == "" {
				if err := listFullTx(ctx, tx, listID); err != nil {
					full = err
					break
				}
				id = newID("tk_")
				if _, err := tx.ExecContext(ctx, `INSERT INTO tasks (id, list_id) VALUES (?, ?)`, id, listID); err != nil {
					return nil, fmt.Errorf("insert task: %w", err)
				}
			}
		default:
			return nil, fmt.Errorf("upsert tasks: %w", err)
		}
		if full != nil {
			break
		}
		if t.SourceStatus == "" || t.MatchKey == "" {
			// What the row does not name stays as stored: the source status
			// a task had before it was completed, the match key a provider
			// read only once.
			var status, key string
			if err := tx.QueryRowContext(ctx, `SELECT source_status, match_key FROM tasks WHERE id = ?`, id).Scan(&status, &key); err != nil {
				return nil, fmt.Errorf("upsert tasks: %w", err)
			}
			if t.SourceStatus == "" {
				t.SourceStatus = status
			}
			if t.MatchKey == "" {
				t.MatchKey = key
			}
		}
		args, err := taskWriteArgs(t)
		if err != nil {
			return nil, err
		}
		if _, err := tx.ExecContext(ctx, `UPDATE tasks SET list_id = ?, `+taskWriteSet+`, updated_at = ? WHERE id = ?`,
			append(append([]any{listID}, args...), now, id)...); err != nil {
			return nil, fmt.Errorf("update task: %w", err)
		}
		if err := setTaskLinkTx(ctx, tx, id, t.Link, true); err != nil {
			return nil, err
		}
		ids = append(ids, id)
	}
	if err := tx.Commit(); err != nil {
		return nil, fmt.Errorf("upsert tasks: %w", err)
	}
	return ids, full
}

// ServerTaskRow is one task UpsertServerTasks stores.
type ServerTaskRow struct {
	Task StoredTask
	// ReuseID: the id of a task of the same account this one is (a
	// Microsoft To Do task another client moved to this list); "" = none.
	ReuseID string
}

// RemoveServerTask deletes the task of a server's list with that remote
// id; ok false when there is none. Returns it as it was (its link
// included).
func (s *Store) RemoveServerTask(ctx context.Context, listID, remoteID string) (StoredTask, bool, error) {
	var id string
	err := s.db.QueryRowContext(ctx, `SELECT t.id FROM tasks t JOIN task_lists l ON l.id = t.list_id
		WHERE t.list_id = ? AND t.remote_id = ? AND l.kind != 'local'`, listID, remoteID).Scan(&id)
	if errors.Is(err, sql.ErrNoRows) || remoteID == "" {
		return StoredTask{}, false, nil
	}
	if err != nil {
		return StoredTask{}, false, fmt.Errorf("remove task: %w", err)
	}
	t, err := s.DeleteCachedTask(ctx, id)
	if errors.Is(err, ErrNotFound) {
		return StoredTask{}, false, nil
	}
	return t, err == nil, err
}

// TaskETags returns the remote id → etag of a list's stored tasks.
func (s *Store) TaskETags(ctx context.Context, listID string) (map[string]string, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT remote_id, etag FROM tasks WHERE list_id = ? AND remote_id != ''`, listID)
	if err != nil {
		return nil, fmt.Errorf("task etags: %w", err)
	}
	defer rows.Close()
	out := map[string]string{}
	for rows.Next() {
		var r, e string
		if err := rows.Scan(&r, &e); err != nil {
			return nil, fmt.Errorf("task etags: %w", err)
		}
		out[r] = e
	}
	return out, rows.Err()
}

// TaskByMatchKey returns a task of the account with that match key (the
// newest), for the engine to find a moved task again; ErrNotFound when
// none.
func (s *Store) TaskByMatchKey(ctx context.Context, accountID, key string) (StoredTask, error) {
	if accountID == "" || key == "" {
		return StoredTask{}, ErrNotFound
	}
	ts, err := tasksWhere(ctx, s.db, false, `l.account_id = ? AND t.match_key = ? ORDER BY t.updated_at DESC, t.id LIMIT 1`, accountID, key)
	if err != nil {
		return StoredTask{}, err
	}
	if len(ts) == 0 {
		return StoredTask{}, ErrNotFound
	}
	return ts[0], nil
}

// ---------------------------------------------------------------------------
// Listing
// ---------------------------------------------------------------------------

// TaskQuery is what ListTasks lists: a Group, or due dates From–To (To
// exclusive), by the day in Zone at Now. ListIDs narrows to these lists
// (none = the visible lists, the hidden too with IncludeHidden).
type TaskQuery struct {
	Group         api.TaskGroup
	From, To      string // dates, with no Group
	Zone          *time.Location
	Now           time.Time
	ListIDs       []string
	IncludeHidden bool
	Offset, Limit int
}

// taskDays are the bounds of "today" in a zone: the date and the
// instants of its start and of tomorrow's.
type taskDays struct {
	today               string
	todayAt, tomorrowAt string
}

func taskDaysOf(now time.Time, zone *time.Location) taskDays {
	if zone == nil {
		zone = time.Local
	}
	n := now.In(zone)
	start := time.Date(n.Year(), n.Month(), n.Day(), 0, 0, 0, 0, zone)
	next := time.Date(n.Year(), n.Month(), n.Day()+1, 0, 0, 0, 0, zone)
	return taskDays{today: start.Format(time.DateOnly), todayAt: stamp(start), tomorrowAt: stamp(next)}
}

// dayStartStamp is the instant date (YYYY-MM-DD) begins in zone; "" when
// it does not read.
func dayStartStamp(date string, zone *time.Location) string {
	d, err := time.ParseInLocation(time.DateOnly, date, zone)
	if err != nil {
		return ""
	}
	return stamp(d)
}

const (
	// A task whose due time has a zone compares its instant (due_at);
	// one due on a day, or at a floating time, its date.
	taskDueToday    = `((t.due_at != '' AND t.due_at < ?) OR (t.due_at = '' AND t.due_date != '' AND t.due_date <= ?))`
	taskDueOverdue  = `((t.due_at != '' AND t.due_at < ?) OR (t.due_at = '' AND t.due_date != '' AND t.due_date < ?))`
	taskDueUpcoming = `((t.due_at != '' AND t.due_at >= ?) OR (t.due_at = '' AND t.due_date > ?))`
	taskImportance  = `CASE t.importance WHEN 'high' THEN 0 WHEN 'normal' THEN 1 ELSE 2 END`
	// taskDueOrder: by due date, timed before untimed within a day, then
	// importance, then title.
	taskDueOrder = ` ORDER BY t.due_date = '', t.due_date, t.due_time = '', t.due_time, ` + taskImportance +
		`, t.title COLLATE NOCASE, t.id`
)

func taskScope(listIDs []string, includeHidden bool) (string, []any) {
	if len(listIDs) > 0 {
		return `t.list_id IN (` + inPlaceholders(len(listIDs)) + `)`, toAny(listIDs)
	}
	if includeHidden {
		return `1`, nil
	}
	return `l.visible = 1`, nil
}

// taskGroupWhere is the condition of a group (or a range) and its order.
func taskGroupWhere(q TaskQuery) (where string, args []any, order string, err error) {
	d := taskDaysOf(q.Now, q.Zone)
	switch q.Group {
	case api.TaskGroupToday:
		return `t.status = 'open' AND ` + taskDueToday, []any{d.tomorrowAt, d.today}, taskDueOrder, nil
	case api.TaskGroupOverdue:
		return `t.status = 'open' AND ` + taskDueOverdue, []any{d.todayAt, d.today}, taskDueOrder, nil
	case api.TaskGroupUpcoming:
		return `t.status = 'open' AND ` + taskDueUpcoming, []any{d.tomorrowAt, d.today}, taskDueOrder, nil
	case api.TaskGroupNoDate:
		return `t.status = 'open' AND t.due_date = ''`, nil,
			` ORDER BY ` + taskImportance + `, COALESCE(NULLIF(t.created_at, ''), t.updated_at) DESC, t.id DESC`, nil
	case api.TaskGroupOpen:
		return `t.status = 'open'`, nil, taskDueOrder, nil
	case api.TaskGroupDone:
		return `t.status IN ('done', 'cancelled')`, nil, ` ORDER BY t.completed_at DESC, t.updated_at DESC, t.id`, nil
	case "":
		zone := q.Zone
		if zone == nil {
			zone = time.Local
		}
		from, to := dayStartStamp(q.From, zone), dayStartStamp(q.To, zone)
		if from == "" || to == "" {
			return "", nil, "", fmt.Errorf("task range: dates do not read")
		}
		return `((t.due_at != '' AND t.due_at >= ? AND t.due_at < ?) OR (t.due_at = '' AND t.due_date >= ? AND t.due_date < ?))`,
			[]any{from, to, q.From, q.To}, taskDueOrder, nil
	}
	return "", nil, "", fmt.Errorf("unknown task group %q", q.Group)
}

// ListTasks lists a page of tasks (without raw and notes) and the total
// of the query.
func (s *Store) ListTasks(ctx context.Context, q TaskQuery) ([]StoredTask, int, error) {
	where, args, order, err := taskGroupWhere(q)
	if err != nil {
		return nil, 0, err
	}
	scope, scopeArgs := taskScope(q.ListIDs, q.IncludeHidden)
	where = scope + ` AND ` + where
	args = append(scopeArgs, args...)
	var total int
	if err := s.db.QueryRowContext(ctx, `SELECT COUNT(*) FROM tasks t JOIN task_lists l ON l.id = t.list_id WHERE `+where,
		args...).Scan(&total); err != nil {
		return nil, 0, fmt.Errorf("count tasks: %w", err)
	}
	limit := q.Limit
	if limit <= 0 {
		limit = api.DefaultTaskListLimit
	}
	out, err := tasksWhere(ctx, s.db, false, where+order+` LIMIT ? OFFSET ?`, append(args, limit, max(q.Offset, 0))...)
	return out, total, err
}

// TaskGroupCounts counts the open tasks of the visible lists in the smart
// groups, by the day in zone at now.
func (s *Store) TaskGroupCounts(ctx context.Context, now time.Time, zone *time.Location) (api.TaskGroupCounts, error) {
	d := taskDaysOf(now, zone)
	var c api.TaskGroupCounts
	err := s.db.QueryRowContext(ctx, `SELECT
			COALESCE(SUM(CASE WHEN `+taskDueToday+` THEN 1 ELSE 0 END), 0),
			COALESCE(SUM(CASE WHEN `+taskDueOverdue+` THEN 1 ELSE 0 END), 0),
			COALESCE(SUM(CASE WHEN `+taskDueUpcoming+` THEN 1 ELSE 0 END), 0),
			COALESCE(SUM(CASE WHEN t.due_date = '' THEN 1 ELSE 0 END), 0)
		FROM tasks t JOIN task_lists l ON l.id = t.list_id
		WHERE t.status = 'open' AND l.visible = 1`,
		d.tomorrowAt, d.today, d.todayAt, d.today, d.tomorrowAt, d.today).Scan(&c.Today, &c.Overdue, &c.Upcoming, &c.NoDate)
	if err != nil {
		return c, fmt.Errorf("count task groups: %w", err)
	}
	return c, nil
}

// MaxTaskSearchTotal caps SearchTasks' total (api task.search total).
const MaxTaskSearchTotal = 1000

// TaskSearch is what SearchTasks looks for: the words of Query (each a
// prefix), in ListIDs or the visible lists; open tasks unless
// IncludeDone. Limit 0 = api.DefaultTaskSearchLimit.
type TaskSearch struct {
	Query       string
	ListIDs     []string
	IncludeDone bool
	Limit       int
}

// SearchTasks returns the matching tasks (open first, then by due date)
// and their total up to MaxTaskSearchTotal. A query without a word
// matches nothing.
func (s *Store) SearchTasks(ctx context.Context, q TaskSearch) ([]StoredTask, int, error) {
	match := EventSearchMatch(q.Query)
	if match == "" {
		return []StoredTask{}, 0, nil
	}
	scope, args := taskScope(q.ListIDs, false)
	where := scope + ` AND t.id IN (SELECT d.task_id FROM tasks_fts f JOIN tasks_fts_docs d ON d.docid = f.rowid
		WHERE tasks_fts MATCH ?)`
	args = append(args, match)
	if !q.IncludeDone {
		where += ` AND t.status = 'open'`
	}
	var total int
	if err := s.db.QueryRowContext(ctx, `SELECT COUNT(*) FROM (SELECT 1 FROM tasks t JOIN task_lists l ON l.id = t.list_id
		WHERE `+where+` LIMIT ?)`, append(args, MaxTaskSearchTotal)...).Scan(&total); err != nil {
		return nil, 0, fmt.Errorf("search tasks: %w", err)
	}
	limit := q.Limit
	if limit <= 0 {
		limit = api.DefaultTaskSearchLimit
	}
	out, err := tasksWhere(ctx, s.db, false, where+` ORDER BY t.status != 'open', t.due_date = '', t.due_date, t.due_time = '',
		t.due_time, `+taskImportance+`, t.title COLLATE NOCASE, t.id LIMIT ?`, append(args, limit)...)
	return out, total, err
}

// TaskReminders returns the open tasks with a reminder in [from, to) of
// the visible lists: the local list's, and with accountIDs only those
// accounts' (nil = every account's).
func (s *Store) TaskReminders(ctx context.Context, from, to time.Time, accountIDs []string) ([]StoredTask, error) {
	where := `t.status = 'open' AND t.remind_at != '' AND t.remind_at >= ? AND t.remind_at < ? AND l.visible = 1`
	args := []any{stamp(from), stamp(to)}
	if accountIDs != nil {
		where += ` AND (l.account_id IS NULL`
		if len(accountIDs) > 0 {
			where += ` OR l.account_id IN (` + inPlaceholders(len(accountIDs)) + `)`
			args = append(args, toAny(accountIDs)...)
		}
		where += `)`
	}
	return tasksWhere(ctx, s.db, false, where+` ORDER BY t.remind_at, t.id`, args...)
}

// SetTaskLink stores (or replaces) the message link of a task.
// ErrNotFound for an unknown task.
func (s *Store) SetTaskLink(ctx context.Context, taskID string, l TaskMessageLink) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return fmt.Errorf("task link: %w", err)
	}
	defer tx.Rollback()
	if _, err := getTaskTx(ctx, tx, taskID); err != nil {
		return err
	}
	if err := setTaskLinkTx(ctx, tx, taskID, &l, false); err != nil {
		return err
	}
	if !strings.HasPrefix(l.MsgKey, "id:") {
		if err := markTaskRecordTx(ctx, tx, SyncKindTask, taskID, SyncTaskLink, taskID); err != nil {
			return err
		}
	}
	if err := tx.Commit(); err != nil {
		return fmt.Errorf("task link: %w", err)
	}
	return nil
}
