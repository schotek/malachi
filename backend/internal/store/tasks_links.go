// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package store

import (
	"context"
	"database/sql"
	"errors"
	"fmt"
	"sort"

	"github.com/schotek/malachi/backend/pkg/api"
)

// The links of tasks (migration 0032): a task to the message it was made
// from (task_links, the Task label of the message list) and a board case
// to the tasks made of it (board_case_tasks).

var (
	// ErrBoardNoAnnotation: the case has no annotation that is not stale
	// (LinkBoardTask).
	ErrBoardNoAnnotation = errors.New("store: the case has no current annotation")
	// ErrBoardNoItem: the annotation has no to-do of that index
	// (LinkBoardTask).
	ErrBoardNoItem = errors.New("store: the annotation has no such to-do")
)

// taskOpenLinked is the condition, over messages m, that an open task
// links the message (by its key and account).
const taskOpenLinked = `EXISTS (SELECT 1 FROM task_links k JOIN tasks t ON t.id = k.task_id AND t.status = 'open'
	WHERE k.account_id = m.account_id AND k.msg_key = ` + crmMemberKey + `)`

// anyTaskLink reports whether an open task links any message at all:
// listings skip the label's lookups while none does.
func anyTaskLink(ctx context.Context, q querier) (bool, error) {
	rows, err := q.QueryContext(ctx, `SELECT EXISTS (SELECT 1 FROM task_links k JOIN tasks t ON t.id = k.task_id AND t.status = 'open')`)
	if err != nil {
		return false, fmt.Errorf("task links: %w", err)
	}
	defer rows.Close()
	var yes bool
	if rows.Next() {
		if err := rows.Scan(&yes); err != nil {
			return false, fmt.Errorf("task links: %w", err)
		}
	}
	return yes, rows.Err()
}

// attachTasksTo sets Message.HasTask of the listed rows an open task
// links (docs/api.md §4.23): one indexed lookup per account and chunk,
// nothing while no open task links a message.
func attachTasksTo(ctx context.Context, q querier, msgs []*Message) error {
	if len(msgs) == 0 {
		return nil
	}
	if yes, err := anyTaskLink(ctx, q); err != nil || !yes {
		return err
	}
	byAccount := map[string]map[string][]*Message{}
	for _, m := range msgs {
		k := TaskMessageKey(*m)
		if byAccount[m.AccountID] == nil {
			byAccount[m.AccountID] = map[string][]*Message{}
		}
		byAccount[m.AccountID][k] = append(byAccount[m.AccountID][k], m)
	}
	for acc, keyed := range byAccount {
		keys := make([]string, 0, len(keyed))
		for k := range keyed {
			keys = append(keys, k)
		}
		for _, chunk := range chunkStrings(keys, 500) {
			args := append([]any{acc}, toAny(chunk)...)
			rows, err := q.QueryContext(ctx, `SELECT DISTINCT k.msg_key FROM task_links k
				JOIN tasks t ON t.id = k.task_id AND t.status = 'open'
				WHERE k.account_id = ? AND k.msg_key IN (`+inPlaceholders(len(chunk))+`)`, args...)
			if err != nil {
				return fmt.Errorf("task links: %w", err)
			}
			for rows.Next() {
				var k string
				if err := rows.Scan(&k); err != nil {
					rows.Close()
					return fmt.Errorf("task links: %w", err)
				}
				for _, m := range keyed[k] {
					m.HasTask = true
				}
			}
			rows.Close()
			if err := rows.Err(); err != nil {
				return fmt.Errorf("task links: %w", err)
			}
		}
	}
	return nil
}

// taskCounts counts the members of the threads in scope (folderID's, or
// the account's visible members when "") that an open task links.
func (s *Store) taskCounts(ctx context.Context, accountID, folderID string, ids []string) (map[string]int, error) {
	out := map[string]int{}
	if yes, err := anyTaskLink(ctx, s.db); err != nil || !yes {
		return out, err
	}
	for _, chunk := range chunkStrings(ids, linkChunk) {
		where := `m.account_id = ? AND m.hidden = 0`
		args := []any{accountID}
		if folderID != "" {
			where += ` AND m.folder_id = ?`
			args = append(args, folderID)
		}
		args = append(args, toAny(chunk)...)
		rows, err := s.db.QueryContext(ctx, `SELECT m.thread_id, COUNT(*) FROM messages m WHERE `+where+
			` AND m.thread_id IN (`+inPlaceholders(len(chunk))+`) AND `+taskOpenLinked+` GROUP BY m.thread_id`, args...)
		if err != nil {
			return nil, fmt.Errorf("thread task counts: %w", err)
		}
		for rows.Next() {
			var tid string
			var n int
			if err := rows.Scan(&tid, &n); err != nil {
				rows.Close()
				return nil, fmt.Errorf("thread task counts: %w", err)
			}
			out[tid] = n
		}
		rows.Close()
		if err := rows.Err(); err != nil {
			return nil, fmt.Errorf("thread task counts: %w", err)
		}
	}
	return out, nil
}

// TaskLinkMessage returns the id of a stored, visible copy of the
// account's message with that key (the newest); "" when none is stored.
func (s *Store) TaskLinkMessage(ctx context.Context, accountID, key string) (string, error) {
	if accountID == "" || key == "" {
		return "", nil
	}
	var id string
	err := s.db.QueryRowContext(ctx, `SELECT m.id FROM messages m WHERE m.account_id = ? AND m.hidden = 0 AND `+crmMemberKey+` = ?
		ORDER BY m.date DESC, m.id LIMIT 1`, accountID, key).Scan(&id)
	if errors.Is(err, sql.ErrNoRows) {
		return "", nil
	}
	if err != nil {
		return "", fmt.Errorf("task link message: %w", err)
	}
	return id, nil
}

// ---------------------------------------------------------------------------
// The board's links (board.linkTask)
// ---------------------------------------------------------------------------

// BoardTaskLink is a task made of one of an annotation's to-dos, at its
// index now.
type BoardTaskLink struct {
	Item   int
	TaskID string
	Done   bool // the task is done or cancelled
}

// attachBoardTaskLinks fills Annotation.TaskLinks of the cases: a link of
// source task shows while an item of the annotation has the text it was
// made of (each item at most once, the newest link first).
func attachBoardTaskLinks(ctx context.Context, q querier, cases []*BoardCase) error {
	var ids []string
	byID := map[string]*BoardCase{}
	for _, c := range cases {
		if c.Annotation != nil && len(c.Annotation.Tasks) > 0 {
			ids = append(ids, c.ID)
			byID[c.ID] = c
		}
	}
	if len(ids) == 0 {
		return nil
	}
	type row struct {
		caseID, taskID, text string
		done                 bool
	}
	var found []row
	for _, chunk := range chunkStrings(ids, 500) {
		rows, err := q.QueryContext(ctx, `SELECT bt.case_id, bt.task_id, bt.item_text, t.status != 'open'
			FROM board_case_tasks bt JOIN tasks t ON t.id = bt.task_id
			WHERE bt.source = 'task' AND bt.case_id IN (`+inPlaceholders(len(chunk))+`)
			ORDER BY bt.created_at DESC, bt.task_id`, toAny(chunk)...)
		if err != nil {
			return fmt.Errorf("board task links: %w", err)
		}
		for rows.Next() {
			var r row
			if err := rows.Scan(&r.caseID, &r.taskID, &r.text, &r.done); err != nil {
				rows.Close()
				return fmt.Errorf("board task links: %w", err)
			}
			found = append(found, r)
		}
		rows.Close()
		if err := rows.Err(); err != nil {
			return fmt.Errorf("board task links: %w", err)
		}
	}
	used := map[string]map[int]bool{}
	for _, r := range found {
		c := byID[r.caseID]
		if used[r.caseID] == nil {
			used[r.caseID] = map[int]bool{}
		}
		for i, text := range c.Annotation.Tasks {
			if text == r.text && !used[r.caseID][i] {
				used[r.caseID][i] = true
				c.Annotation.TaskLinks = append(c.Annotation.TaskLinks, BoardTaskLink{Item: i, TaskID: r.taskID, Done: r.done})
				break
			}
		}
	}
	for _, c := range byID {
		sort.Slice(c.Annotation.TaskLinks, func(i, j int) bool { return c.Annotation.TaskLinks[i].Item < c.Annotation.TaskLinks[j].Item })
	}
	return nil
}

// LinkBoardTask records that the user made task taskID of the case's
// current deadline (source due) or of its to-do number item (source task)
// and bumps the case's version. ErrNotFound for an unknown case;
// ErrBoardNoAnnotation without an annotation that is not stale;
// ErrBoardNoDeadline for due without a deadline; ErrBoardNoItem for an
// item out of range. Linking what the case shows already changes nothing
// (version kept). The caller checks that the task exists.
func (s *Store) LinkBoardTask(ctx context.Context, id, taskID string, source api.BoardTaskSource, item int) (BoardCase, error) {
	return s.setBoardUser(ctx, id, "link board task", func(tx *sql.Tx, c BoardCase) (string, []any, error) {
		a := c.Annotation
		if a == nil || a.Stale {
			return "", nil, ErrBoardNoAnnotation
		}
		var dueAt, text string
		switch source {
		case api.BoardTaskFromDue:
			if a.Due == nil {
				return "", nil, ErrBoardNoDeadline
			}
			if a.Due.TaskID == taskID {
				return "", nil, nil
			}
			dueAt = stamp(a.Due.At)
		case api.BoardTaskFromTask:
			if item < 0 || item >= len(a.Tasks) {
				return "", nil, ErrBoardNoItem
			}
			text = a.Tasks[item]
			for _, l := range a.TaskLinks {
				if l.TaskID == taskID && l.Item == item {
					return "", nil, nil
				}
			}
		default:
			return "", nil, fmt.Errorf("link board task: unknown source %q", source)
		}
		if _, err := tx.ExecContext(ctx, `INSERT INTO board_case_tasks (case_id, task_id, source, due_at, item_text, created_at)
			VALUES (?, ?, ?, ?, ?, ?)
			ON CONFLICT (case_id, task_id) DO UPDATE SET source = excluded.source, due_at = excluded.due_at,
				item_text = excluded.item_text, created_at = excluded.created_at`,
			c.ID, taskID, string(source), dueAt, text, nowStamp()); err != nil {
			return "", nil, err
		}
		if err := markTaskRecordTx(ctx, tx, SyncKindBoardTask, c.ID, SyncBoardTaskGroup(taskID), taskID); err != nil {
			return "", nil, err
		}
		return boardBumpOnly, nil, nil
	})
}

// BoardCaseOfTask returns the case the task was made of (the newest
// link); "" when none.
func (s *Store) BoardCaseOfTask(ctx context.Context, taskID string) (string, error) {
	var id string
	err := s.db.QueryRowContext(ctx, `SELECT bt.case_id FROM board_case_tasks bt JOIN board_cases c ON c.id = bt.case_id
		WHERE bt.task_id = ? ORDER BY bt.created_at DESC, bt.case_id LIMIT 1`, taskID).Scan(&id)
	if errors.Is(err, sql.ErrNoRows) {
		return "", nil
	}
	if err != nil {
		return "", fmt.Errorf("board case of task: %w", err)
	}
	return id, nil
}

// TouchBoardTasks is told that tasks changed: the links to tasks that are
// gone go, and every case that links one of taskIDs or a gone task gets a
// new version (it shows whether the task is done). Returns the accounts
// of the cases.
func (s *Store) TouchBoardTasks(ctx context.Context, taskIDs []string) ([]string, error) {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return nil, fmt.Errorf("touch board tasks: %w", err)
	}
	defer tx.Rollback()
	cases, err := stringColumn(ctx, tx, `SELECT DISTINCT case_id FROM board_case_tasks
		WHERE NOT EXISTS (SELECT 1 FROM tasks t WHERE t.id = board_case_tasks.task_id)`)
	if err != nil {
		return nil, fmt.Errorf("touch board tasks: %w", err)
	}
	for _, chunk := range chunkStrings(dedupeStrings(taskIDs), 500) {
		more, err := stringColumn(ctx, tx, `SELECT DISTINCT case_id FROM board_case_tasks WHERE task_id IN (`+
			inPlaceholders(len(chunk))+`)`, toAny(chunk)...)
		if err != nil {
			return nil, fmt.Errorf("touch board tasks: %w", err)
		}
		cases = append(cases, more...)
	}
	if len(cases) == 0 {
		return nil, nil
	}
	if _, err := tx.ExecContext(ctx, `DELETE FROM board_case_tasks
		WHERE NOT EXISTS (SELECT 1 FROM tasks t WHERE t.id = board_case_tasks.task_id)`); err != nil {
		return nil, fmt.Errorf("touch board tasks: %w", err)
	}
	accounts, err := bumpBoardCasesTx(ctx, tx, dedupeStrings(cases))
	if err != nil {
		return nil, err
	}
	if err := tx.Commit(); err != nil {
		return nil, fmt.Errorf("touch board tasks: %w", err)
	}
	return accounts, nil
}

// dropGoneBoardTasksTx removes the board's links to tasks no longer
// stored and bumps their cases' versions (accounts collects theirs when
// not nil).
func dropGoneBoardTasksTx(ctx context.Context, tx *sql.Tx, accounts *[]string) error {
	cases, err := stringColumn(ctx, tx, `SELECT DISTINCT case_id FROM board_case_tasks
		WHERE NOT EXISTS (SELECT 1 FROM tasks t WHERE t.id = board_case_tasks.task_id)`)
	if err != nil || len(cases) == 0 {
		if err != nil {
			return fmt.Errorf("drop gone board tasks: %w", err)
		}
		return nil
	}
	if _, err := tx.ExecContext(ctx, `DELETE FROM board_case_tasks
		WHERE NOT EXISTS (SELECT 1 FROM tasks t WHERE t.id = board_case_tasks.task_id)`); err != nil {
		return fmt.Errorf("drop gone board tasks: %w", err)
	}
	acc, err := bumpBoardCasesTx(ctx, tx, cases)
	if accounts != nil {
		*accounts = append(*accounts, acc...)
	}
	return err
}

// bumpBoardCasesTx raises the version of the cases and returns their
// accounts, each once.
func bumpBoardCasesTx(ctx context.Context, tx *sql.Tx, cases []string) ([]string, error) {
	seen := map[string]bool{}
	var accounts []string
	now := nowStamp()
	for _, id := range cases {
		var account string
		err := tx.QueryRowContext(ctx, `UPDATE board_cases SET version = version + 1, updated_at = ? WHERE id = ?
			RETURNING account_id`, now, id).Scan(&account)
		if errors.Is(err, sql.ErrNoRows) {
			continue
		}
		if err != nil {
			return nil, fmt.Errorf("bump board case: %w", err)
		}
		if !seen[account] {
			seen[account] = true
			accounts = append(accounts, account)
		}
	}
	return accounts, nil
}

// BoardTasksOfLists returns the tasks of the lists that a board case
// links (a pass changed the lists).
func (s *Store) BoardTasksOfLists(ctx context.Context, listIDs []string) ([]string, error) {
	var out []string
	for _, chunk := range chunkStrings(dedupeStrings(listIDs), 500) {
		ids, err := stringColumn(ctx, s.db, `SELECT DISTINCT bt.task_id FROM board_case_tasks bt JOIN tasks t ON t.id = bt.task_id
			WHERE t.list_id IN (`+inPlaceholders(len(chunk))+`)`, toAny(chunk)...)
		if err != nil {
			return nil, fmt.Errorf("board tasks of lists: %w", err)
		}
		out = append(out, ids...)
	}
	return out, nil
}

// TaskLinkAccountsOfLists returns the mail accounts of the messages the
// tasks of the lists link.
func (s *Store) TaskLinkAccountsOfLists(ctx context.Context, listIDs []string) ([]string, error) {
	var out []string
	for _, chunk := range chunkStrings(dedupeStrings(listIDs), 500) {
		ids, err := stringColumn(ctx, s.db, `SELECT DISTINCT k.account_id FROM task_links k JOIN tasks t ON t.id = k.task_id
			WHERE t.list_id IN (`+inPlaceholders(len(chunk))+`)`, toAny(chunk)...)
		if err != nil {
			return nil, fmt.Errorf("task link accounts: %w", err)
		}
		out = append(out, ids...)
	}
	return dedupeStrings(out), nil
}
