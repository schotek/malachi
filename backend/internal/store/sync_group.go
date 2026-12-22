// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package store

import (
	"context"
	"crypto/sha256"
	"database/sql"
	"encoding/hex"
	"errors"
	"fmt"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
)

// The sync of instances (migration 0033, docs/plans/instance-sync.md).
// The store keeps what core needs between rounds; the ops, stamps and
// entries are internal/syncgroup's types, stored here as JSON that the
// store does not read.
//
// A change of the user's on the board marks its record dirty (sync_dirty)
// in the transaction that makes it, when the instance is in a group. A
// change applied from another instance runs with FromSync(ctx) and marks
// nothing: it is not published back.

type fromSyncKey struct{}

// FromSync marks ctx as applying another instance's change: the board's
// writes under it mark no record dirty and count in no triage run.
func FromSync(ctx context.Context) context.Context {
	return context.WithValue(ctx, fromSyncKey{}, true)
}

func isFromSync(ctx context.Context) bool {
	v, _ := ctx.Value(fromSyncKey{}).(bool)
	return v
}

// IsFromSync says whether ctx applies another instance's change
// (FromSync).
func IsFromSync(ctx context.Context) bool { return isFromSync(ctx) }

// Kinds and field groups of the board's records (syncgroup.Kind*).
const (
	SyncKindBoardState      = "board.state"
	SyncKindBoardDone       = "board.done"
	SyncKindBoardRemind     = "board.remind"
	SyncKindBoardAnnotation = "board.annotation"
	// SyncKindBoardCommitment is a commitment of a case: its group is
	// SyncCommitmentGroup of its message and quote.
	SyncKindBoardCommitment = "board.commitment"
	// SyncKindBoardEvent is the calendar event the user made of a case's
	// deadline.
	SyncKindBoardEvent = "board.event"
	// SyncKindBoardRun is a triage run (no case: its entity is the run's
	// id), for the group's daily cap and usage.
	SyncKindBoardRun = "board.run"
	// SyncKindSettings is a shared setting (no case: its entity is the
	// setting's key, its group SyncSettingsGroup).
	SyncKindSettings  = "settings"
	SyncSettingsGroup = "value"
)

// syncCommitmentPrefix starts the group of a commitment record.
const syncCommitmentPrefix = "commitment:"

// SyncGroupOf is the field group of a board kind ("commitment:" for a
// commitment, whose group names the commitment).
func SyncGroupOf(kind string) string {
	switch kind {
	case SyncKindBoardCommitment:
		return syncCommitmentPrefix
	case SyncKindSettings:
		return SyncSettingsGroup
	}
	_, g, _ := strings.Cut(kind, ".")
	return g
}

// SyncCommitmentGroup names a commitment for every instance: by the
// Message-ID of its message and its quote (cleaned the same way
// everywhere). Empty when the message has no usable Message-ID.
func SyncCommitmentGroup(rfc, quote string) string {
	rfc = strings.TrimSpace(rfc)
	rfc = strings.TrimSuffix(strings.TrimPrefix(rfc, "<"), ">")
	if rfc == "" || strings.ContainsAny(rfc, " \t\r\n<>") {
		return ""
	}
	sum := sha256.Sum256([]byte(rfc + "\x00" + quote))
	return syncCommitmentPrefix + hex.EncodeToString(sum[:16])
}

// IsSyncCommitmentGroup reports a group SyncCommitmentGroup could make.
func IsSyncCommitmentGroup(g string) bool {
	h, ok := strings.CutPrefix(g, syncCommitmentPrefix)
	if !ok || len(h) != 32 {
		return false
	}
	_, err := hex.DecodeString(h)
	return err == nil && strings.ToLower(h) == h
}

// markCommitmentSyncTx marks a commitment's record dirty.
func markCommitmentSyncTx(ctx context.Context, tx *sql.Tx, k BoardCommitment) error {
	if isFromSync(ctx) {
		return nil
	}
	var rfc string
	if err := tx.QueryRowContext(ctx, `SELECT rfc_message_id FROM messages WHERE id = ?`, k.MessageID).Scan(&rfc); err != nil {
		if errors.Is(err, sql.ErrNoRows) {
			return nil
		}
		return fmt.Errorf("mark sync record: %w", err)
	}
	g := SyncCommitmentGroup(rfc, k.Quote)
	if g == "" {
		return nil
	}
	return markSyncDirtyTx(ctx, tx, SyncKindBoardCommitment, k.CaseID, g)
}

// MarkSyncDirty marks a record dirty outside a write of the board (a
// triage run that ended).
func (s *Store) MarkSyncDirty(ctx context.Context, kind, entity, grp string) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return fmt.Errorf("mark sync record: %w", err)
	}
	defer tx.Rollback()
	if err := markSyncDirtyTx(ctx, tx, kind, entity, grp); err != nil {
		return err
	}
	return tx.Commit()
}

// SyncGroup is this instance's membership of a sync group.
type SyncGroup struct {
	GroupID          string
	StorageAccountID string
	DeviceID         string
	DeviceName       string
	Clock            string // the last HLC, JSON
	Initial          string // the join's choice until the first round ended
	KeyExpires       time.Time
	LastSync         time.Time
	LastError        string
	CreatedAt        time.Time
}

// GetSyncGroup is the group this instance is in; ErrNotFound when none.
func (s *Store) GetSyncGroup(ctx context.Context) (SyncGroup, error) {
	var g SyncGroup
	var expires, last, created string
	err := s.db.QueryRowContext(ctx, `SELECT group_id, storage_account_id, device_id, device_name, clock, initial,
		key_expires, last_sync, last_error, created_at FROM sync_group WHERE id = 1`).Scan(&g.GroupID, &g.StorageAccountID,
		&g.DeviceID, &g.DeviceName, &g.Clock, &g.Initial, &expires, &last, &g.LastError, &created)
	if errors.Is(err, sql.ErrNoRows) {
		return SyncGroup{}, ErrNotFound
	}
	if err != nil {
		return SyncGroup{}, fmt.Errorf("sync group: %w", err)
	}
	g.KeyExpires, g.LastSync, g.CreatedAt = parseStamp(expires), parseStamp(last), parseStamp(created)
	return g, nil
}

// SaveSyncGroup writes the group's row (inserting it the first time).
func (s *Store) SaveSyncGroup(ctx context.Context, g SyncGroup) error {
	if g.CreatedAt.IsZero() {
		g.CreatedAt = time.Now()
	}
	_, err := s.db.ExecContext(ctx, `INSERT INTO sync_group (id, group_id, storage_account_id, device_id, device_name, clock,
			initial, key_expires, last_sync, last_error, created_at)
		VALUES (1, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
		ON CONFLICT (id) DO UPDATE SET group_id = excluded.group_id, storage_account_id = excluded.storage_account_id,
			device_id = excluded.device_id, device_name = excluded.device_name, clock = excluded.clock,
			initial = excluded.initial, key_expires = excluded.key_expires, last_sync = excluded.last_sync,
			last_error = excluded.last_error`,
		g.GroupID, g.StorageAccountID, g.DeviceID, g.DeviceName, g.Clock, g.Initial, optStamp(g.KeyExpires),
		optStamp(g.LastSync), g.LastError, stamp(g.CreatedAt))
	if err != nil {
		return fmt.Errorf("save sync group: %w", err)
	}
	return nil
}

// LeaveSyncGroup deletes everything of the group (the board keeps its
// state).
func (s *Store) LeaveSyncGroup(ctx context.Context) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return fmt.Errorf("leave sync group: %w", err)
	}
	defer tx.Rollback()
	for _, t := range []string{"sync_group", "sync_peers", "sync_dirty", "sync_records", "sync_pending", "sync_conflicts"} {
		if _, err := tx.ExecContext(ctx, `DELETE FROM `+t); err != nil {
			return fmt.Errorf("leave sync group: %w", err)
		}
	}
	return tx.Commit()
}

// --- dirty records -------------------------------------------------------------

// SyncDirty is a record changed here and not published yet.
type SyncDirty struct {
	Kind, Entity, Group string
	Rev                 int64
	// ChangedAt is when the record was last changed here (zero: marked
	// before migration 0035).
	ChangedAt time.Time
}

// markSyncDirtyTx marks a record dirty when the instance is in a group and
// ctx is not applying another instance's change.
func markSyncDirtyTx(ctx context.Context, tx *sql.Tx, kind, entity, grp string) error {
	if isFromSync(ctx) {
		return nil
	}
	_, err := tx.ExecContext(ctx, `INSERT INTO sync_dirty (kind, entity, grp, changed_at)
		SELECT ?, ?, ?, ? WHERE EXISTS (SELECT 1 FROM sync_group)
		ON CONFLICT (kind, entity, grp) DO UPDATE SET rev = rev + 1, changed_at = excluded.changed_at`,
		kind, entity, grp, nowStamp())
	if err != nil {
		return fmt.Errorf("mark sync record: %w", err)
	}
	return nil
}

// markBoardSyncTx marks the board's records of a case that a write of the
// user's changed (before → after).
func markBoardSyncTx(ctx context.Context, tx *sql.Tx, before, after BoardCase) error {
	type mark struct {
		kind    string
		changed bool
	}
	for _, m := range []mark{
		{SyncKindBoardState, before.UserState != after.UserState},
		{SyncKindBoardDone, before.DoneAt.IsZero() != after.DoneAt.IsZero()},
		{SyncKindBoardRemind, !before.RemindAt.Equal(after.RemindAt)},
		{SyncKindBoardEvent, boardEventOf(before) != boardEventOf(after) && boardEventOf(after) != ""},
	} {
		if m.changed {
			if err := markSyncDirtyTx(ctx, tx, m.kind, after.ID, SyncGroupOf(m.kind)); err != nil {
				return err
			}
		}
	}
	return nil
}

// boardEventOf is the event linked to a case's deadline ("" none).
func boardEventOf(c BoardCase) string {
	if c.Annotation == nil || c.Annotation.Due == nil {
		return ""
	}
	return c.Annotation.Due.EventID
}

// SyncDirtyRecords lists the dirty records, oldest kinds first.
func (s *Store) SyncDirtyRecords(ctx context.Context) ([]SyncDirty, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT kind, entity, grp, rev, changed_at FROM sync_dirty ORDER BY kind, entity, grp`)
	if err != nil {
		return nil, fmt.Errorf("sync dirty: %w", err)
	}
	defer rows.Close()
	var out []SyncDirty
	for rows.Next() {
		var d SyncDirty
		var changed string
		if err := rows.Scan(&d.Kind, &d.Entity, &d.Group, &d.Rev, &changed); err != nil {
			return nil, fmt.Errorf("sync dirty: %w", err)
		}
		d.ChangedAt = parseStamp(changed)
		out = append(out, d)
	}
	return out, rows.Err()
}

// ClearSyncDirty forgets a published record unless it changed again since
// it was read (its rev went up).
func (s *Store) ClearSyncDirty(ctx context.Context, d SyncDirty) error {
	_, err := s.db.ExecContext(ctx, `DELETE FROM sync_dirty WHERE kind = ? AND entity = ? AND grp = ? AND rev = ?`,
		d.Kind, d.Entity, d.Group, d.Rev)
	if err != nil {
		return fmt.Errorf("clear sync dirty: %w", err)
	}
	return nil
}

// DropSyncDirty forgets that a record changed here, whatever its
// revision: the group's value replaced it.
func (s *Store) DropSyncDirty(ctx context.Context, kind, entity, grp string) error {
	if _, err := s.db.ExecContext(ctx, `DELETE FROM sync_dirty WHERE kind = ? AND entity = ? AND grp = ?`, kind, entity, grp); err != nil {
		return fmt.Errorf("drop sync dirty: %w", err)
	}
	return nil
}

// IsSyncDirty reports whether a record has a change not published yet.
func (s *Store) IsSyncDirty(ctx context.Context, kind, entity, grp string) (bool, error) {
	var n int
	err := s.db.QueryRowContext(ctx, `SELECT COUNT(*) FROM sync_dirty WHERE kind = ? AND entity = ? AND grp = ?`,
		kind, entity, grp).Scan(&n)
	if err != nil {
		return false, fmt.Errorf("sync dirty: %w", err)
	}
	return n > 0, nil
}

// MarkBoardSyncAll marks every board decision of the user's and every
// annotation dirty, to publish what this instance has (creating or
// joining a group).
func (s *Store) MarkBoardSyncAll(ctx context.Context) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return fmt.Errorf("mark board sync: %w", err)
	}
	defer tx.Rollback()
	for _, q := range []struct{ kind, where string }{
		{SyncKindBoardState, `user_state != ''`},
		{SyncKindBoardDone, `done_at != ''`},
		{SyncKindBoardRemind, `remind_at != ''`},
		{SyncKindBoardAnnotation, `id IN (SELECT case_id FROM board_annotations)`},
		{SyncKindBoardEvent, `id IN (SELECT case_id FROM board_case_events)`},
		{SyncKindBoardVerdict, `local_state != '' AND verdict_inputs = ''`},
	} {
		if _, err := tx.ExecContext(ctx, `INSERT INTO sync_dirty (kind, entity, grp)
			SELECT ?, id, ? FROM board_cases WHERE `+q.where+` AND orphaned_at = ''
			ON CONFLICT (kind, entity, grp) DO UPDATE SET rev = rev + 1`, q.kind, SyncGroupOf(q.kind)); err != nil {
			return fmt.Errorf("mark board sync: %w", err)
		}
	}
	ks, err := tx.QueryContext(ctx, `SELECT k.case_id, m.rfc_message_id, k.quote FROM board_commitments k
		JOIN board_cases c ON c.id = k.case_id AND c.orphaned_at = ''
		JOIN messages m ON m.id = k.message_id`)
	if err != nil {
		return fmt.Errorf("mark board sync: %w", err)
	}
	type mark struct{ caseID, grp string }
	var marks []mark
	for ks.Next() {
		var caseID, rfc, quote string
		if err := ks.Scan(&caseID, &rfc, &quote); err != nil {
			ks.Close()
			return fmt.Errorf("mark board sync: %w", err)
		}
		if g := SyncCommitmentGroup(rfc, quote); g != "" {
			marks = append(marks, mark{caseID, g})
		}
	}
	ks.Close()
	if err := ks.Err(); err != nil {
		return fmt.Errorf("mark board sync: %w", err)
	}
	for _, m := range marks {
		if _, err := tx.ExecContext(ctx, `INSERT INTO sync_dirty (kind, entity, grp) VALUES (?, ?, ?)
			ON CONFLICT (kind, entity, grp) DO UPDATE SET rev = rev + 1`, SyncKindBoardCommitment, m.caseID, m.grp); err != nil {
			return fmt.Errorf("mark board sync: %w", err)
		}
	}
	// the runs of the last two days count in the group's cap and usage
	if _, err := tx.ExecContext(ctx, `INSERT INTO sync_dirty (kind, entity, grp)
		SELECT ?, id, 'run' FROM board_runs WHERE ended_at != '' AND trigger != 'external' AND started_at >= ?
		ON CONFLICT (kind, entity, grp) DO UPDATE SET rev = rev + 1`, SyncKindBoardRun, stamp(time.Now().Add(-48*time.Hour))); err != nil {
		return fmt.Errorf("mark board sync: %w", err)
	}
	return tx.Commit()
}

// --- records ---------------------------------------------------------------------

// SyncRecord is a record's entry (syncgroup.Entry JSON) and the op this
// instance wrote for it last ("" none).
type SyncRecord struct {
	Kind, Entity, Group string
	Entry, OwnOp        string
}

// GetSyncRecord is a record; a zero Entry when it has none.
func (s *Store) GetSyncRecord(ctx context.Context, kind, entity, grp string) (SyncRecord, error) {
	r := SyncRecord{Kind: kind, Entity: entity, Group: grp}
	err := s.db.QueryRowContext(ctx, `SELECT entry, own_op FROM sync_records WHERE kind = ? AND entity = ? AND grp = ?`,
		kind, entity, grp).Scan(&r.Entry, &r.OwnOp)
	if err != nil && !errors.Is(err, sql.ErrNoRows) {
		return r, fmt.Errorf("sync record: %w", err)
	}
	return r, nil
}

// PutSyncRecord writes a record; an empty OwnOp keeps the one stored.
func (s *Store) PutSyncRecord(ctx context.Context, r SyncRecord) error {
	_, err := s.db.ExecContext(ctx, `INSERT INTO sync_records (kind, entity, grp, entry, own_op) VALUES (?, ?, ?, ?, ?)
		ON CONFLICT (kind, entity, grp) DO UPDATE SET entry = excluded.entry,
			own_op = CASE WHEN excluded.own_op = '' THEN own_op ELSE excluded.own_op END`,
		r.Kind, r.Entity, r.Group, r.Entry, r.OwnOp)
	if err != nil {
		return fmt.Errorf("put sync record: %w", err)
	}
	return nil
}

// SyncOwnOps lists the op this instance wrote last for each record.
func (s *Store) SyncOwnOps(ctx context.Context) ([]string, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT own_op FROM sync_records WHERE own_op != ''`)
	if err != nil {
		return nil, fmt.Errorf("sync own ops: %w", err)
	}
	defer rows.Close()
	var out []string
	for rows.Next() {
		var op string
		if err := rows.Scan(&op); err != nil {
			return nil, fmt.Errorf("sync own ops: %w", err)
		}
		out = append(out, op)
	}
	return out, rows.Err()
}

// --- peers -----------------------------------------------------------------------

// SyncPeer is another instance as this one knows it.
type SyncPeer struct {
	DeviceID, Name, Platform string
	Head                     string // the head read last, JSON
	Applied                  uint64 // its ops applied here
	LastSeen                 time.Time
}

// SyncPeers lists the other instances.
func (s *Store) SyncPeers(ctx context.Context) ([]SyncPeer, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT device_id, name, platform, head, applied, last_seen FROM sync_peers ORDER BY name, device_id`)
	if err != nil {
		return nil, fmt.Errorf("sync peers: %w", err)
	}
	defer rows.Close()
	var out []SyncPeer
	for rows.Next() {
		var p SyncPeer
		var seen string
		var applied int64
		if err := rows.Scan(&p.DeviceID, &p.Name, &p.Platform, &p.Head, &applied, &seen); err != nil {
			return nil, fmt.Errorf("sync peers: %w", err)
		}
		p.Applied, p.LastSeen = uint64(applied), parseStamp(seen)
		out = append(out, p)
	}
	return out, rows.Err()
}

// PutSyncPeer writes what this instance knows of another.
func (s *Store) PutSyncPeer(ctx context.Context, p SyncPeer) error {
	_, err := s.db.ExecContext(ctx, `INSERT INTO sync_peers (device_id, name, platform, head, applied, last_seen)
		VALUES (?, ?, ?, ?, ?, ?)
		ON CONFLICT (device_id) DO UPDATE SET name = excluded.name, platform = excluded.platform, head = excluded.head,
			applied = excluded.applied, last_seen = excluded.last_seen`,
		p.DeviceID, p.Name, p.Platform, p.Head, int64(p.Applied), optStamp(p.LastSeen))
	if err != nil {
		return fmt.Errorf("put sync peer: %w", err)
	}
	return nil
}

// RereadSyncPeers makes the next round read every other instance's journal
// from its start (a scope of the sync was turned on: what was not taken
// while it was off is read again).
func (s *Store) RereadSyncPeers(ctx context.Context) error {
	if _, err := s.db.ExecContext(ctx, `UPDATE sync_peers SET applied = 0`); err != nil {
		return fmt.Errorf("reread sync peers: %w", err)
	}
	return nil
}

// DeleteSyncPeer forgets an instance that left the group.
func (s *Store) DeleteSyncPeer(ctx context.Context, device string) error {
	if _, err := s.db.ExecContext(ctx, `DELETE FROM sync_peers WHERE device_id = ?`, device); err != nil {
		return fmt.Errorf("delete sync peer: %w", err)
	}
	return nil
}

// --- pending ops -------------------------------------------------------------------

// SyncPending is another instance's op that waits.
type SyncPending struct {
	DeviceID   string
	Seq        uint64
	Op         string
	ReceivedAt time.Time
}

// AddSyncPending keeps an op for a later round (once per device and seq).
func (s *Store) AddSyncPending(ctx context.Context, p SyncPending) error {
	_, err := s.db.ExecContext(ctx, `INSERT INTO sync_pending (device_id, seq, op, received_at) VALUES (?, ?, ?, ?)
		ON CONFLICT (device_id, seq) DO NOTHING`, p.DeviceID, int64(p.Seq), p.Op, stamp(p.ReceivedAt))
	if err != nil {
		return fmt.Errorf("add sync pending: %w", err)
	}
	return nil
}

// SyncPendingOps lists the waiting ops.
func (s *Store) SyncPendingOps(ctx context.Context) ([]SyncPending, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT device_id, seq, op, received_at FROM sync_pending ORDER BY received_at, device_id, seq`)
	if err != nil {
		return nil, fmt.Errorf("sync pending: %w", err)
	}
	defer rows.Close()
	var out []SyncPending
	for rows.Next() {
		var p SyncPending
		var seq int64
		var at string
		if err := rows.Scan(&p.DeviceID, &seq, &p.Op, &at); err != nil {
			return nil, fmt.Errorf("sync pending: %w", err)
		}
		p.Seq, p.ReceivedAt = uint64(seq), parseStamp(at)
		out = append(out, p)
	}
	return out, rows.Err()
}

// DeleteSyncPending drops a waiting op (applied, decided or expired).
func (s *Store) DeleteSyncPending(ctx context.Context, device string, seq uint64) error {
	if _, err := s.db.ExecContext(ctx, `DELETE FROM sync_pending WHERE device_id = ? AND seq = ?`, device, int64(seq)); err != nil {
		return fmt.Errorf("delete sync pending: %w", err)
	}
	return nil
}

// --- conflicts ---------------------------------------------------------------------

// SyncConflictRow is a conflict for the user.
type SyncConflictRow struct {
	ID                  string
	Kind, Entity, Group string
	Op                  string // the other instance's op
	Choice              string // '' undecided, 'local', 'remote'
	CreatedAt           time.Time
}

// PutSyncConflict records a conflict of a record, replacing an earlier
// one of the same record (a newer op of the other instance) and its
// choice.
func (s *Store) PutSyncConflict(ctx context.Context, c SyncConflictRow) error {
	_, err := s.db.ExecContext(ctx, `INSERT INTO sync_conflicts (id, kind, entity, grp, op, choice, created_at)
		VALUES (?, ?, ?, ?, ?, '', ?)
		ON CONFLICT (kind, entity, grp) DO UPDATE SET op = excluded.op, choice = ''`,
		c.ID, c.Kind, c.Entity, c.Group, c.Op, stamp(c.CreatedAt))
	if err != nil {
		return fmt.Errorf("put sync conflict: %w", err)
	}
	return nil
}

// SyncConflicts lists the conflicts, oldest first.
func (s *Store) SyncConflicts(ctx context.Context) ([]SyncConflictRow, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT id, kind, entity, grp, op, choice, created_at FROM sync_conflicts ORDER BY created_at, id`)
	if err != nil {
		return nil, fmt.Errorf("sync conflicts: %w", err)
	}
	defer rows.Close()
	var out []SyncConflictRow
	for rows.Next() {
		var c SyncConflictRow
		var at string
		if err := rows.Scan(&c.ID, &c.Kind, &c.Entity, &c.Group, &c.Op, &c.Choice, &at); err != nil {
			return nil, fmt.Errorf("sync conflicts: %w", err)
		}
		c.CreatedAt = parseStamp(at)
		out = append(out, c)
	}
	return out, rows.Err()
}

// SyncConflictOf is the conflict of a record; ErrNotFound when none.
func (s *Store) SyncConflictOf(ctx context.Context, kind, entity, grp string) (SyncConflictRow, error) {
	c := SyncConflictRow{Kind: kind, Entity: entity, Group: grp}
	var at string
	err := s.db.QueryRowContext(ctx, `SELECT id, op, choice, created_at FROM sync_conflicts WHERE kind = ? AND entity = ? AND grp = ?`,
		kind, entity, grp).Scan(&c.ID, &c.Op, &c.Choice, &at)
	if errors.Is(err, sql.ErrNoRows) {
		return c, ErrNotFound
	}
	if err != nil {
		return c, fmt.Errorf("sync conflict: %w", err)
	}
	c.CreatedAt = parseStamp(at)
	return c, nil
}

// ChooseSyncConflict records the user's choice; ErrNotFound for an
// unknown id.
func (s *Store) ChooseSyncConflict(ctx context.Context, id, choice string) error {
	res, err := s.db.ExecContext(ctx, `UPDATE sync_conflicts SET choice = ? WHERE id = ?`, choice, id)
	if err != nil {
		return fmt.Errorf("choose sync conflict: %w", err)
	}
	if n, _ := res.RowsAffected(); n == 0 {
		return ErrNotFound
	}
	return nil
}

// DeleteSyncConflict drops a conflict (settled).
func (s *Store) DeleteSyncConflict(ctx context.Context, id string) error {
	if _, err := s.db.ExecContext(ctx, `DELETE FROM sync_conflicts WHERE id = ?`, id); err != nil {
		return fmt.Errorf("delete sync conflict: %w", err)
	}
	return nil
}

// --- the board's side ------------------------------------------------------------------

// BoardSyncCase is a case as the sync pairs it with other instances'.
type BoardSyncCase struct {
	ID, AccountID, ThreadID string
	MessageIDs              []string // member_ids: the newest members' Message-IDs
}

// BoardSyncCases lists every case with what pairs it.
func (s *Store) BoardSyncCases(ctx context.Context) ([]BoardSyncCase, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT id, account_id, thread_id, member_ids FROM board_cases`)
	if err != nil {
		return nil, fmt.Errorf("board sync cases: %w", err)
	}
	defer rows.Close()
	var out []BoardSyncCase
	for rows.Next() {
		var c BoardSyncCase
		var ids string
		if err := rows.Scan(&c.ID, &c.AccountID, &c.ThreadID, &ids); err != nil {
			return nil, fmt.Errorf("board sync cases: %w", err)
		}
		c.MessageIDs = splitSeen(ids)
		out = append(out, c)
	}
	return out, rows.Err()
}

// MemberIDs are the Message-IDs of the case's newest members (member_ids).
func (c BoardCase) MemberIDs() []string { return splitSeen(c.memberIDs) }

func splitSeen(s string) []string {
	var out []string
	for _, id := range strings.Split(s, "\n") {
		if id = strings.TrimSpace(id); id != "" {
			out = append(out, id)
		}
	}
	return out
}

// BoardCaseCounted is a case's current input key and the Message-IDs of
// its members that count (what an annotation is of).
func (s *Store) BoardCaseCounted(ctx context.Context, caseID string) (string, []string, error) {
	tx, err := s.db.BeginTx(ctx, &sql.TxOptions{ReadOnly: true})
	if err != nil {
		return "", nil, fmt.Errorf("board case members: %w", err)
	}
	defer tx.Rollback()
	c, err := boardCaseWhere(ctx, tx, `c.id = ?`, caseID)
	if err != nil {
		return "", nil, err
	}
	key, members, err := boardInputKeyTx(ctx, tx, c.AccountID, c.ThreadID)
	if err != nil {
		return "", nil, err
	}
	var ids []string
	for _, m := range members {
		if m.Counts && m.RFCMessageID != "" {
			ids = append(ids, m.RFCMessageID)
		}
	}
	return key, ids, nil
}

// BoardCaseMessageByRFC is the id of the case's member with the
// Message-ID; ErrNotFound when it has none.
func (s *Store) BoardCaseMessageByRFC(ctx context.Context, caseID, rfc string) (string, error) {
	var id string
	err := s.db.QueryRowContext(ctx, `SELECT m.id FROM messages m JOIN board_cases c
		ON c.id = ? AND m.account_id = c.account_id AND m.thread_id = c.thread_id
		WHERE m.rfc_message_id IN (?, ?) ORDER BY m.id LIMIT 1`, caseID, rfc, "<"+rfc+">").Scan(&id)
	if errors.Is(err, sql.ErrNoRows) {
		return "", ErrNotFound
	}
	if err != nil {
		return "", fmt.Errorf("board case message: %w", err)
	}
	return id, nil
}

// MessagesDeletedHere reports that every one of the Message-IDs is stored
// in the account and each of its copies lies in the trash or the junk
// folder: mail the user deleted here, which no op about it waits for.
// None is false.
func (s *Store) MessagesDeletedHere(ctx context.Context, accountID string, rfcIDs []string) (bool, error) {
	if len(rfcIDs) == 0 {
		return false, nil
	}
	for _, rfc := range rfcIDs {
		var all, deleted int
		if err := s.db.QueryRowContext(ctx, `SELECT count(*), coalesce(sum(f.role IN (?, ?)), 0)
			FROM messages m JOIN folders f ON f.id = m.folder_id
			WHERE m.account_id = ? AND m.rfc_message_id IN (?, ?)`,
			string(api.RoleTrash), string(api.RoleJunk), accountID, rfc, "<"+rfc+">").Scan(&all, &deleted); err != nil {
			return false, fmt.Errorf("messages deleted: %w", err)
		}
		if all == 0 || deleted != all {
			return false, nil
		}
	}
	return true, nil
}

// MessageRFCID is a stored message's Message-ID ("" none); ErrNotFound for
// an unknown id.
func (s *Store) MessageRFCID(ctx context.Context, id string) (string, error) {
	var rfc string
	err := s.db.QueryRowContext(ctx, `SELECT rfc_message_id FROM messages WHERE id = ?`, id).Scan(&rfc)
	if errors.Is(err, sql.ErrNoRows) {
		return "", ErrNotFound
	}
	if err != nil {
		return "", fmt.Errorf("message id: %w", err)
	}
	return rfc, nil
}

// SyncRecordsOfKind lists the records of a kind (OwnOp "" for those only
// another instance published).
func (s *Store) SyncRecordsOfKind(ctx context.Context, kind string) ([]SyncRecord, error) {
	rows, err := s.db.QueryContext(ctx, `SELECT entity, grp, entry, own_op FROM sync_records WHERE kind = ?`, kind)
	if err != nil {
		return nil, fmt.Errorf("sync records: %w", err)
	}
	defer rows.Close()
	var out []SyncRecord
	for rows.Next() {
		r := SyncRecord{Kind: kind}
		if err := rows.Scan(&r.Entity, &r.Group, &r.Entry, &r.OwnOp); err != nil {
			return nil, fmt.Errorf("sync records: %w", err)
		}
		out = append(out, r)
	}
	return out, rows.Err()
}

// DeleteSyncRecord forgets a record.
func (s *Store) DeleteSyncRecord(ctx context.Context, kind, entity, grp string) error {
	if _, err := s.db.ExecContext(ctx, `DELETE FROM sync_records WHERE kind = ? AND entity = ? AND grp = ?`, kind, entity, grp); err != nil {
		return fmt.Errorf("delete sync record: %w", err)
	}
	return nil
}

// ResetSyncGroup starts this instance over in a new group (the group was
// replaced): the membership is g, everything learnt of the old group goes.
func (s *Store) ResetSyncGroup(ctx context.Context, g SyncGroup) error {
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return fmt.Errorf("reset sync group: %w", err)
	}
	defer tx.Rollback()
	for _, t := range []string{"sync_peers", "sync_dirty", "sync_records", "sync_pending", "sync_conflicts"} {
		if _, err := tx.ExecContext(ctx, `DELETE FROM `+t); err != nil {
			return fmt.Errorf("reset sync group: %w", err)
		}
	}
	if err := tx.Commit(); err != nil {
		return fmt.Errorf("reset sync group: %w", err)
	}
	return s.SaveSyncGroup(ctx, g)
}

// CalEventByUID is the id of a stored calendar event with the iCalendar
// UID (any account); ErrNotFound when there is none.
func (s *Store) CalEventByUID(ctx context.Context, uid string) (string, error) {
	var id string
	err := s.db.QueryRowContext(ctx, `SELECT id FROM cal_events WHERE uid = ? AND uid != '' ORDER BY id LIMIT 1`, uid).Scan(&id)
	if errors.Is(err, sql.ErrNoRows) {
		return "", ErrNotFound
	}
	if err != nil {
		return "", fmt.Errorf("calendar event by uid: %w", err)
	}
	return id, nil
}

// CalEventUID is the iCalendar UID of a stored event ("" none);
// ErrNotFound for an unknown event.
func (s *Store) CalEventUID(ctx context.Context, id string) (string, error) {
	var uid string
	err := s.db.QueryRowContext(ctx, `SELECT uid FROM cal_events WHERE id = ?`, id).Scan(&uid)
	if errors.Is(err, sql.ErrNoRows) {
		return "", ErrNotFound
	}
	if err != nil {
		return "", fmt.Errorf("calendar event uid: %w", err)
	}
	return uid, nil
}
