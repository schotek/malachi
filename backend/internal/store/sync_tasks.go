// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package store

import (
	"context"
	"database/sql"
	"errors"
	"fmt"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
)

// The local task list in the sync group (docs/plans/instance-sync.md §12).
// A task of the local list keeps its id on every instance (tk_ and 32
// random hex digits), so its records need no key: the entity is the id.
// Its fields go in groups, each the newest wins of: text (title, notes),
// due, remind, importance, status, link (the message it was made from),
// alert (the user dismissed or snoozed its reminder) and deleted. The
// tasks of the servers' lists are never shared: their sources sync them.
//
// The board's link to a local task (board.linkTask) is a record of the
// case (kind board.task, group "task:" and the task's id).

const (
	// SyncKindTask is a field group of a task of the local list.
	SyncKindTask = "task"
	// SyncKindBoardTask is a case's link to a task of the local list:
	// its group is SyncBoardTaskGroup of the task.
	SyncKindBoardTask = "board.task"
)

// The field groups of a task's records.
const (
	SyncTaskText       = "text"
	SyncTaskDue        = "due"
	SyncTaskRemind     = "remind"
	SyncTaskImportance = "importance"
	SyncTaskStatus     = "status"
	SyncTaskLink       = "link"
	SyncTaskAlert      = "alert"
	SyncTaskDeleted    = "deleted"
)

// SyncTaskGroups are the groups of a task that carry its fields (not the
// link, the alert or the deletion).
var SyncTaskGroups = []string{SyncTaskText, SyncTaskDue, SyncTaskRemind, SyncTaskImportance, SyncTaskStatus}

// IsSyncTaskGroup reports a group of a task's record.
func IsSyncTaskGroup(g string) bool {
	switch g {
	case SyncTaskText, SyncTaskDue, SyncTaskRemind, SyncTaskImportance, SyncTaskStatus, SyncTaskLink, SyncTaskAlert, SyncTaskDeleted:
		return true
	}
	return false
}

const syncBoardTaskPrefix = "task:"

// SyncBoardTaskGroup is the group of a case's link to a task.
func SyncBoardTaskGroup(taskID string) string { return syncBoardTaskPrefix + taskID }

// SyncBoardTaskOf is the task a board.task group names ("" none).
func SyncBoardTaskOf(g string) string {
	id, ok := strings.CutPrefix(g, syncBoardTaskPrefix)
	if !ok || !IsLocalTaskID(id) {
		return ""
	}
	return id
}

// IsLocalTaskID reports an id the store gives a task (tk_ and 32 lower
// hex digits): the only ids another instance's task may have here.
func IsLocalTaskID(id string) bool {
	h, ok := strings.CutPrefix(id, "tk_")
	if !ok || len(h) != 32 {
		return false
	}
	for i := 0; i < len(h); i++ {
		c := h[i]
		if (c < '0' || c > '9') && (c < 'a' || c > 'f') {
			return false
		}
	}
	return true
}

// markTaskSyncTx marks the records of a local task that a write changed:
// before nil is a new task, after nil a deleted one.
func markTaskSyncTx(ctx context.Context, tx *sql.Tx, before, after *StoredTask) error {
	t := after
	if t == nil {
		t = before
	}
	if t == nil || t.ListKind != api.TaskListKindLocal || isFromSync(ctx) {
		return nil
	}
	var groups []string
	switch {
	case after == nil:
		groups = []string{SyncTaskDeleted}
	case before == nil:
		groups = append(groups, SyncTaskGroups...)
		if after.Link != nil {
			groups = append(groups, SyncTaskLink)
		}
	default:
		for _, g := range SyncTaskGroups {
			if taskGroupChanged(g, *before, *after) {
				groups = append(groups, g)
			}
		}
	}
	for _, g := range groups {
		if err := markSyncDirtyTx(ctx, tx, SyncKindTask, t.ID, g); err != nil {
			return err
		}
	}
	return nil
}

func taskGroupChanged(g string, a, b StoredTask) bool {
	switch g {
	case SyncTaskText:
		return a.Title != b.Title || a.Notes != b.Notes
	case SyncTaskDue:
		return a.DueDate != b.DueDate || a.DueTime != b.DueTime || a.DueZone != b.DueZone
	case SyncTaskRemind:
		return !a.RemindAt.Equal(b.RemindAt)
	case SyncTaskImportance:
		return a.Importance != b.Importance
	case SyncTaskStatus:
		return a.Status != b.Status || !a.CompletedAt.Equal(b.CompletedAt)
	}
	return false
}

// localTaskTx reports whether a task is of the local list.
func localTaskTx(ctx context.Context, q *sql.Tx, taskID string) (bool, error) {
	var kind string
	err := q.QueryRowContext(ctx, `SELECT l.kind FROM tasks t JOIN task_lists l ON l.id = t.list_id WHERE t.id = ?`,
		taskID).Scan(&kind)
	if errors.Is(err, sql.ErrNoRows) {
		return false, nil
	}
	if err != nil {
		return false, fmt.Errorf("task list kind: %w", err)
	}
	return kind == string(api.TaskListKindLocal), nil
}

// markTaskRecordTx marks one record of a task when it is of the local
// list (a link, an alert, a case's link to it).
func markTaskRecordTx(ctx context.Context, tx *sql.Tx, kind, entity, grp, taskID string) error {
	if isFromSync(ctx) {
		return nil
	}
	local, err := localTaskTx(ctx, tx, taskID)
	if err != nil || !local {
		return err
	}
	return markSyncDirtyTx(ctx, tx, kind, entity, grp)
}

// MarkTaskSyncAll marks every task of the local list, its links and the
// alerts the user acted on dirty, to publish what this instance has
// (creating or joining a group, or turning the tasks' scope on).
func (s *Store) MarkTaskSyncAll(ctx context.Context) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return fmt.Errorf("mark task sync: %w", err)
	}
	defer tx.Rollback()
	now := nowStamp()
	mark := func(q string, args ...any) error {
		if _, err := tx.ExecContext(ctx, q+` ON CONFLICT (kind, entity, grp) DO UPDATE SET rev = rev + 1,
			changed_at = excluded.changed_at`, args...); err != nil {
			return fmt.Errorf("mark task sync: %w", err)
		}
		return nil
	}
	// a task's fields were last changed when it was (modified_at), not now:
	// a later change of the group's wins over them
	for _, g := range SyncTaskGroups {
		if err := mark(`INSERT INTO sync_dirty (kind, entity, grp, changed_at)
			SELECT ?, id, ?, CASE WHEN modified_at != '' THEN modified_at ELSE created_at END FROM tasks WHERE list_id = ?`,
			SyncKindTask, g, TaskListLocal); err != nil {
			return err
		}
	}
	if err := mark(`INSERT INTO sync_dirty (kind, entity, grp, changed_at)
		SELECT ?, k.task_id, ?, k.created_at FROM task_links k JOIN tasks t ON t.id = k.task_id WHERE t.list_id = ? AND k.msg_key NOT LIKE 'id:%'`,
		SyncKindTask, SyncTaskLink, TaskListLocal); err != nil {
		return err
	}
	if err := mark(`INSERT INTO sync_dirty (kind, entity, grp, changed_at)
		SELECT ?, a.task_id, ?, ? FROM task_alerts a JOIN tasks t ON t.id = a.task_id
		WHERE t.list_id = ? AND (a.state = 'dismissed' OR a.snoozed_until != '')`,
		SyncKindTask, SyncTaskAlert, now, TaskListLocal); err != nil {
		return err
	}
	if err := mark(`INSERT INTO sync_dirty (kind, entity, grp, changed_at)
		SELECT ?, bt.case_id, ? || bt.task_id, bt.created_at FROM board_case_tasks bt
		JOIN board_cases c ON c.id = bt.case_id AND c.orphaned_at = ''
		JOIN tasks t ON t.id = bt.task_id WHERE t.list_id = ?`,
		SyncKindBoardTask, syncBoardTaskPrefix, TaskListLocal); err != nil {
		return err
	}
	return tx.Commit()
}

// MarkUnsharedTasks marks the tasks of the local list that have no record
// yet (never exchanged with the group) dirty.
func (s *Store) MarkUnsharedTasks(ctx context.Context) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return fmt.Errorf("mark task sync: %w", err)
	}
	defer tx.Rollback()
	ids, err := stringColumn(ctx, tx, `SELECT t.id FROM tasks t WHERE t.list_id = ?
		AND NOT EXISTS (SELECT 1 FROM sync_records r WHERE r.kind = ? AND r.entity = t.id)`, TaskListLocal, SyncKindTask)
	if err != nil {
		return fmt.Errorf("mark task sync: %w", err)
	}
	for _, id := range ids {
		t, err := getTaskTx(ctx, tx, id)
		if err != nil {
			return err
		}
		if err := markTaskSyncTx(ctx, tx, nil, &t); err != nil {
			return err
		}
	}
	return tx.Commit()
}

// PutSyncedTask stores another instance's task of the local list under
// its id (t.ID; t.ListID is ignored), marking nothing. A task already
// here is left as it is (false). ErrTaskListFull at api.MaxTasksPerList.
func (s *Store) PutSyncedTask(ctx context.Context, t StoredTask) (bool, error) {
	if !IsLocalTaskID(t.ID) {
		return false, fmt.Errorf("synced task: bad id")
	}
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return false, fmt.Errorf("synced task: %w", err)
	}
	defer tx.Rollback()
	var n int
	if err := tx.QueryRowContext(ctx, `SELECT COUNT(*) FROM tasks WHERE id = ?`, t.ID).Scan(&n); err != nil {
		return false, fmt.Errorf("synced task: %w", err)
	}
	if n > 0 {
		return false, nil
	}
	if err := listFullTx(ctx, tx, TaskListLocal); err != nil {
		return false, err
	}
	t.ListID, t.RemoteID, t.ETag, t.Raw, t.RawKind, t.MatchKey = TaskListLocal, "", "", nil, "", ""
	t.Recurrence, t.SubtaskCount, t.ReadOnlyReason, t.SourceStatus = nil, 0, "", ""
	args, err := taskWriteArgs(t)
	if err != nil {
		return false, err
	}
	if _, err := tx.ExecContext(ctx, `INSERT INTO tasks (id, list_id, version, `+taskWriteColumns+`)
		VALUES (?, ?, 1, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`,
		append([]any{t.ID, t.ListID}, args...)...); err != nil {
		return false, fmt.Errorf("synced task: %w", err)
	}
	if err := tx.Commit(); err != nil {
		return false, fmt.Errorf("synced task: %w", err)
	}
	return true, nil
}

// TaskLinkMsgKey is the key a stored message of the account has for a
// bare Message-ID (as messages hold it); "" when the account holds no
// message of it, in which case the bare id itself is the key.
func (s *Store) TaskLinkMsgKey(ctx context.Context, accountID, rfc string) (string, error) {
	var key string
	err := s.db.QueryRowContext(ctx, `SELECT rfc_message_id FROM messages WHERE account_id = ? AND rfc_message_id IN (?, ?) LIMIT 1`,
		accountID, rfc, "<"+rfc+">").Scan(&key)
	if errors.Is(err, sql.ErrNoRows) {
		return "", nil
	}
	if err != nil {
		return "", fmt.Errorf("task link key: %w", err)
	}
	return key, nil
}

// SetSyncedTaskAlert makes the reminder of a task at due follow another
// instance's action: dismissed, or snoozed until until. It does nothing
// when the task's reminder here is of another time, or already so.
// Returns the alert as it was and whether it changed.
func (s *Store) SetSyncedTaskAlert(ctx context.Context, taskID string, due time.Time, dismissed bool, until time.Time) (TaskAlert, bool, error) {
	a, err := s.TaskAlertOf(ctx, taskID)
	if err != nil {
		return TaskAlert{}, false, err
	}
	if !a.DueAt.Equal(due) {
		return a, false, nil
	}
	var set string
	var args []any
	switch {
	case dismissed:
		if a.State == AlertDismissed {
			return a, false, nil
		}
		set = `state = 'dismissed', snoozed_until = ''`
	case !until.IsZero():
		if a.State == AlertPending && a.SnoozedUntil.Equal(until) {
			return a, false, nil
		}
		set, args = `state = 'pending', snoozed_until = ?`, []any{fmtStamp(until)}
	default:
		return a, false, nil
	}
	if _, err := s.db.ExecContext(ctx, `UPDATE task_alerts SET `+set+` WHERE id = ?`, append(args, a.ID)...); err != nil {
		return a, false, fmt.Errorf("synced task alert: %w", err)
	}
	return a, true, nil
}

// BoardTaskLinkOf is a case's link to a task: its source, the deadline it
// was made of and the to-do's text. ErrNotFound when none.
func (s *Store) BoardTaskLinkOf(ctx context.Context, caseID, taskID string) (api.BoardTaskSource, time.Time, string, error) {
	var source, due, text string
	err := s.db.QueryRowContext(ctx, `SELECT source, due_at, item_text FROM board_case_tasks WHERE case_id = ? AND task_id = ?`,
		caseID, taskID).Scan(&source, &due, &text)
	if errors.Is(err, sql.ErrNoRows) {
		return "", time.Time{}, "", ErrNotFound
	}
	if err != nil {
		return "", time.Time{}, "", fmt.Errorf("board task link: %w", err)
	}
	return api.BoardTaskSource(source), parseStamp(due), text, nil
}

// LinkSyncedBoardTask stores another instance's link of a case to a task
// (whose deadline or to-do text it was made of) and bumps the case's
// version; the same link again changes nothing (false). ErrNotFound for
// an unknown case or task.
func (s *Store) LinkSyncedBoardTask(ctx context.Context, caseID, taskID string, source api.BoardTaskSource, due time.Time, text string) (BoardCase, bool, error) {
	changed := false
	c, err := s.setBoardUser(ctx, caseID, "link board task", func(tx *sql.Tx, c BoardCase) (string, []any, error) {
		var n int
		if err := tx.QueryRowContext(ctx, `SELECT COUNT(*) FROM tasks WHERE id = ?`, taskID).Scan(&n); err != nil {
			return "", nil, err
		}
		if n == 0 {
			return "", nil, ErrNotFound
		}
		dueAt := ""
		if source == api.BoardTaskFromDue {
			dueAt, text = stamp(due), ""
		}
		res, err := tx.ExecContext(ctx, `INSERT INTO board_case_tasks (case_id, task_id, source, due_at, item_text, created_at)
			VALUES (?, ?, ?, ?, ?, ?)
			ON CONFLICT (case_id, task_id) DO UPDATE SET source = excluded.source, due_at = excluded.due_at,
				item_text = excluded.item_text
			WHERE source != excluded.source OR due_at != excluded.due_at OR item_text != excluded.item_text`,
			caseID, taskID, string(source), dueAt, text, nowStamp())
		if err != nil {
			return "", nil, err
		}
		if k, _ := res.RowsAffected(); k == 0 {
			return "", nil, nil
		}
		changed = true
		return boardBumpOnly, nil, nil
	})
	return c, changed, err
}

// SyncRecordsOf lists the records of one entity of a kind.
func (s *Store) SyncRecordsOf(ctx context.Context, kind, entity string) ([]SyncRecord, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT kind, entity, grp, entry, own_op FROM sync_records WHERE kind = ? AND entity = ?`,
		kind, entity)
	if err != nil {
		return nil, fmt.Errorf("sync records: %w", err)
	}
	defer rows.Close()
	var out []SyncRecord
	for rows.Next() {
		var r SyncRecord
		if err := rows.Scan(&r.Kind, &r.Entity, &r.Group, &r.Entry, &r.OwnOp); err != nil {
			return nil, fmt.Errorf("sync records: %w", err)
		}
		out = append(out, r)
	}
	return out, rows.Err()
}

// DeleteSyncEntity forgets every record of one entity of a kind (a task
// deleted long ago), and the links of cases to it.
func (s *Store) DeleteSyncEntity(ctx context.Context, kind, entity string) error {
	if _, err := s.db.ExecContext(ctx, `DELETE FROM sync_records WHERE kind = ? AND entity = ?`, kind, entity); err != nil {
		return fmt.Errorf("delete sync records: %w", err)
	}
	if kind == SyncKindTask {
		if _, err := s.db.ExecContext(ctx, `DELETE FROM sync_records WHERE kind = ? AND grp = ?`,
			SyncKindBoardTask, SyncBoardTaskGroup(entity)); err != nil {
			return fmt.Errorf("delete sync records: %w", err)
		}
	}
	return nil
}
