// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package store

import (
	"context"
	"database/sql"
	"errors"
	"fmt"
	"time"
)

// TaskAlert is a row of task_alerts (migration 0032): the reminder of one
// task as the scheduler keeps it, with the user's state. DueAt is the
// task's remind_at when the row was made; a snoozed alert is pending
// again until SnoozedUntil.
type TaskAlert struct {
	ID           string
	TaskID       string
	DueAt        time.Time
	State        AlertState
	SnoozedUntil time.Time
}

// When is the time a pending alert fires: SnoozedUntil when snoozed, else
// DueAt.
func (a TaskAlert) When() time.Time {
	if !a.SnoozedUntil.IsZero() {
		return a.SnoozedUntil
	}
	return a.DueAt
}

const taskAlertColumns = `id, task_id, due_at, state, snoozed_until`

func scanTaskAlert(row scanner) (TaskAlert, error) {
	var a TaskAlert
	var due, state, snoozed string
	if err := row.Scan(&a.ID, &a.TaskID, &due, &state, &snoozed); err != nil {
		return TaskAlert{}, err
	}
	a.DueAt, a.State, a.SnoozedUntil = parseStamp(due), AlertState(state), parseStamp(snoozed)
	return a, nil
}

func taskAlertsWhere(ctx context.Context, q querier, where string, args ...any) ([]TaskAlert, error) {
	rows, err := q.QueryContext(ctx, `SELECT `+taskAlertColumns+` FROM task_alerts WHERE `+where, args...)
	if err != nil {
		return nil, fmt.Errorf("task alerts: %w", err)
	}
	defer rows.Close()
	var out []TaskAlert
	for rows.Next() {
		a, err := scanTaskAlert(rows)
		if err != nil {
			return nil, fmt.Errorf("scan task alert: %w", err)
		}
		out = append(out, a)
	}
	return out, rows.Err()
}

// taskAlertWanted is the condition, over tasks t and task_lists l, of a
// task that has a reminder to keep: open, with remind_at, in a visible
// list.
const taskAlertWanted = `t.status = 'open' AND t.remind_at != '' AND l.visible = 1`

// SyncTaskAlerts makes task_alerts follow the tasks: a task with a
// reminder to keep (open, remind_at set, visible list) has one row with
// DueAt its remind_at; a row whose remind_at changed is replaced by a
// pending one (a new reminder); rows of tasks that no longer have one go.
// Returns the rows it removed that had fired (their notification is to be
// withdrawn).
func (s *Store) SyncTaskAlerts(ctx context.Context) ([]TaskAlert, error) {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return nil, fmt.Errorf("sync task alerts: %w", err)
	}
	defer tx.Rollback()
	gone := `NOT EXISTS (SELECT 1 FROM tasks t JOIN task_lists l ON l.id = t.list_id
		WHERE t.id = task_alerts.task_id AND ` + taskAlertWanted + ` AND t.remind_at = task_alerts.due_at)`
	fired, err := taskAlertsWhere(ctx, tx, `state = 'fired' AND `+gone)
	if err != nil {
		return nil, err
	}
	if _, err := tx.ExecContext(ctx, `DELETE FROM task_alerts WHERE `+gone); err != nil {
		return nil, fmt.Errorf("sync task alerts: %w", err)
	}
	ids, err := stringColumn(ctx, tx, `SELECT t.id FROM tasks t JOIN task_lists l ON l.id = t.list_id
		WHERE `+taskAlertWanted+` AND NOT EXISTS (SELECT 1 FROM task_alerts a WHERE a.task_id = t.id)`)
	if err != nil {
		return nil, fmt.Errorf("sync task alerts: %w", err)
	}
	for _, id := range ids {
		if _, err := tx.ExecContext(ctx, `INSERT INTO task_alerts (id, task_id, due_at, state)
			SELECT ?, t.id, t.remind_at, 'pending' FROM tasks t WHERE t.id = ?`, newID("ta_"), id); err != nil {
			return nil, fmt.Errorf("insert task alert: %w", err)
		}
	}
	if err := tx.Commit(); err != nil {
		return nil, fmt.Errorf("sync task alerts: %w", err)
	}
	return fired, nil
}

// NextTaskAlert returns when the next pending task alert fires; false
// when none is pending.
func (s *Store) NextTaskAlert(ctx context.Context) (time.Time, bool, error) {
	var next sql.NullString
	if err := s.db.QueryRowContext(ctx, `SELECT MIN(CASE WHEN snoozed_until != '' THEN snoozed_until ELSE due_at END)
		FROM task_alerts WHERE state = 'pending'`).Scan(&next); err != nil {
		return time.Time{}, false, fmt.Errorf("next task alert: %w", err)
	}
	if !next.Valid {
		return time.Time{}, false, nil
	}
	return parseStamp(next.String), true, nil
}

// DueTaskAlerts returns the pending task alerts whose time is at or
// before now, earliest first.
func (s *Store) DueTaskAlerts(ctx context.Context, now time.Time) ([]TaskAlert, error) {
	return taskAlertsWhere(ctx, s.db, `state = 'pending' AND (CASE WHEN snoozed_until != '' THEN snoozed_until ELSE due_at END) <= ?
		ORDER BY CASE WHEN snoozed_until != '' THEN snoozed_until ELSE due_at END, id`, fmtStamp(now))
}

// GetTaskAlert returns one alert; ErrNotFound for an unknown id.
func (s *Store) GetTaskAlert(ctx context.Context, id string) (TaskAlert, error) {
	as, err := taskAlertsWhere(ctx, s.db, `id = ?`, id)
	if err != nil {
		return TaskAlert{}, err
	}
	if len(as) == 0 {
		return TaskAlert{}, ErrNotFound
	}
	return as[0], nil
}

// TaskAlertOf returns the alert of a task; ErrNotFound when it has none.
func (s *Store) TaskAlertOf(ctx context.Context, taskID string) (TaskAlert, error) {
	as, err := taskAlertsWhere(ctx, s.db, `task_id = ?`, taskID)
	if err != nil {
		return TaskAlert{}, err
	}
	if len(as) == 0 {
		return TaskAlert{}, ErrNotFound
	}
	return as[0], nil
}

// FireTaskAlert marks a pending alert fired and clears its snooze.
// ErrNotFound for an unknown id, ErrConflict when it is not pending.
func (s *Store) FireTaskAlert(ctx context.Context, id string) error {
	return s.setTaskAlert(ctx, id, `state = 'fired', snoozed_until = ''`, nil, `state = 'pending'`)
}

// SnoozeTaskAlert makes a fired alert pending again until until.
// ErrNotFound for an unknown id, ErrConflict when it has not fired.
func (s *Store) SnoozeTaskAlert(ctx context.Context, id string, until time.Time) error {
	return s.setTaskAlert(ctx, id, `state = 'pending', snoozed_until = ?`, []any{fmtStamp(until)}, `state = 'fired'`)
}

// DismissTaskAlert marks an alert dismissed, whatever its state.
// ErrNotFound for an unknown id.
func (s *Store) DismissTaskAlert(ctx context.Context, id string) error {
	return s.setTaskAlert(ctx, id, `state = 'dismissed', snoozed_until = ''`, nil, `1`)
}

func (s *Store) setTaskAlert(ctx context.Context, id, set string, args []any, cond string) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return fmt.Errorf("update task alert: %w", err)
	}
	defer tx.Rollback()
	res, err := tx.ExecContext(ctx, `UPDATE task_alerts SET `+set+` WHERE id = ? AND `+cond, append(args, id)...)
	if err != nil {
		return fmt.Errorf("update task alert: %w", err)
	}
	if n, _ := res.RowsAffected(); n > 0 {
		var taskID, state string
		if err := tx.QueryRowContext(ctx, `SELECT task_id, state FROM task_alerts WHERE id = ?`, id).Scan(&taskID, &state); err != nil {
			return fmt.Errorf("update task alert: %w", err)
		}
		// the user's dismissal or snooze reaches the other instances
		// (a firing does not: each fires its own)
		if state != string(AlertFired) {
			if err := markTaskRecordTx(ctx, tx, SyncKindTask, taskID, SyncTaskAlert, taskID); err != nil {
				return err
			}
		}
		if err := tx.Commit(); err != nil {
			return fmt.Errorf("update task alert: %w", err)
		}
		return nil
	}
	_ = tx.Rollback()
	if _, err := s.GetTaskAlert(ctx, id); err != nil {
		if errors.Is(err, ErrNotFound) {
			return ErrNotFound
		}
		return err
	}
	return ErrConflict
}
