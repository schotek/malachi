// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package store

import (
	"context"
	"database/sql"
	"errors"
	"fmt"
	"slices"
	"sort"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
)

// The board shared by the instances of a sync group (migration 0034,
// docs/plans/instance-sync.md §2.7): what a verdict of the rules or an
// annotation was made over travels with it as its inputs, the bare
// Message-IDs of the members that counted and the time of the newest of
// them. It holds on an instance while that instance counts no member that
// is outside the inputs and newer than their newest: a message that
// arrived since. An older message only this instance holds (a longer mail
// window), a row stored anew or a body fetched change nothing.

// SyncKindBoardVerdict is the rules' verdict on a case (state and reason)
// with its inputs; the newest of the group is in force on every instance
// it covers.
const SyncKindBoardVerdict = "board.verdict"

// BoardSharedVerdict is a verdict of the rules with what it was made over.
type BoardSharedVerdict struct {
	State  api.BoardState
	Reason api.BoardReason
	Inputs []string // bare Message-IDs, sorted
	Newest time.Time
}

func bareMessageID(s string) string {
	s = strings.TrimSpace(s)
	if strings.HasPrefix(s, "<") && strings.HasSuffix(s, ">") {
		s = s[1 : len(s)-1]
	}
	if strings.ContainsAny(s, "\n\r") {
		return ""
	}
	return s
}

// boardMemberWhen orders a member among inputs: the time no sender
// chooses where there is one (a Jira item's, the server's arrival), the
// same on every instance.
func boardMemberWhen(m BoardMember) time.Time {
	switch {
	case !m.ItemAt.IsZero():
		return m.ItemAt
	case !m.InternalDate.IsZero():
		return m.InternalDate
	}
	return m.Date
}

// boardInputsOf is the inputs of the members that count.
func boardInputsOf(members []BoardMember) ([]string, time.Time) {
	ids := []string{}
	var newest time.Time
	for _, m := range members {
		if !m.Counts {
			continue
		}
		if id := bareMessageID(m.RFCMessageID); id != "" {
			ids = append(ids, id)
		}
		if w := boardMemberWhen(m); w.After(newest) {
			newest = w
		}
	}
	sort.Strings(ids)
	return slices.Compact(ids), newest
}

// boardCovered reports that the inputs cover the members: none that
// counts is outside them and newer than newest.
func boardCovered(members []BoardMember, inputs []string, newest time.Time) bool {
	in := make(map[string]bool, len(inputs))
	for _, id := range inputs {
		in[id] = true
	}
	for _, m := range members {
		if !m.Counts {
			continue
		}
		if id := bareMessageID(m.RFCMessageID); id != "" && in[id] {
			continue
		}
		if boardMemberWhen(m).After(newest) {
			return false
		}
	}
	return true
}

func splitInputs(s string) []string {
	if s == "" {
		return nil
	}
	return strings.Split(s, "\n")
}

func joinInputs(ids []string) string { return strings.Join(ids, "\n") }

// annotationInputsTx is what the case's annotation was made over; one of
// before migration 0034 has no list, and holds until a message arrives
// that is newer than the annotation itself.
func annotationInputsTx(ctx context.Context, tx *sql.Tx, caseID string) ([]string, time.Time, bool, error) {
	var inputs, newest, created string
	err := tx.QueryRowContext(ctx, `SELECT inputs, inputs_newest, created_at FROM board_annotations WHERE case_id = ?`, caseID).
		Scan(&inputs, &newest, &created)
	if errors.Is(err, sql.ErrNoRows) {
		return nil, time.Time{}, false, nil
	}
	if err != nil {
		return nil, time.Time{}, false, fmt.Errorf("board: annotation inputs: %w", err)
	}
	if inputs == "" {
		return nil, parseStamp(created), true, nil
	}
	return splitInputs(inputs), parseStamp(newest), true, nil
}

// annotationCoversTx reports that the case's annotation covers members.
func annotationCoversTx(ctx context.Context, tx *sql.Tx, caseID string, members []BoardMember) (bool, error) {
	inputs, newest, ok, err := annotationInputsTx(ctx, tx, caseID)
	if err != nil || !ok {
		return false, err
	}
	return boardCovered(members, inputs, newest), nil
}

// settleVerdictTx decides which verdict an evaluated case has in force:
// state and reason are what this instance's rules say now ("" when they
// make no case). Another instance's verdict stays in force while the
// rules here say what they said when it was taken and it covers the
// members; otherwise the instance's own is in force, and goes to the
// group when it changed or replaces the other.
func settleVerdictTx(ctx context.Context, tx *sql.Tx, cur *BoardCase, members []BoardMember, state, reason string, d *boardDerived) error {
	var ls, lr, vin, vnew string
	if err := tx.QueryRowContext(ctx, `SELECT local_state, local_reason, verdict_inputs, verdict_newest FROM board_cases WHERE id = ?`, cur.ID).
		Scan(&ls, &lr, &vin, &vnew); err != nil {
		return fmt.Errorf("board: verdict: %w", err)
	}
	foreign, changed := vin != "", state != ls || reason != lr
	if state != "" && foreign && !changed && boardCovered(members, splitInputs(vin), parseStamp(vnew)) {
		d.ruleState, d.ruleReason = string(cur.RuleState), string(cur.RuleReason)
		return nil
	}
	if !foreign && !changed {
		return nil
	}
	if _, err := tx.ExecContext(ctx, `UPDATE board_cases SET local_state = ?, local_reason = ?, verdict_inputs = '', verdict_newest = '' WHERE id = ?`,
		state, reason, cur.ID); err != nil {
		return fmt.Errorf("board: verdict: %w", err)
	}
	if state == "" {
		return nil
	}
	return markSyncDirtyTx(ctx, tx, SyncKindBoardVerdict, cur.ID, SyncGroupOf(SyncKindBoardVerdict))
}

func verdictColumnsTx(ctx context.Context, tx *sql.Tx, caseID string) (ls, lr, vin string, err error) {
	err = tx.QueryRowContext(ctx, `SELECT local_state, local_reason, verdict_inputs FROM board_cases WHERE id = ?`, caseID).Scan(&ls, &lr, &vin)
	if errors.Is(err, sql.ErrNoRows) {
		return "", "", "", ErrNotFound
	}
	if err != nil {
		return "", "", "", fmt.Errorf("board verdict: %w", err)
	}
	return ls, lr, vin, nil
}

// BoardOwnVerdict is the verdict of this instance's rules on a case with
// its inputs, for the group; false when the rules make no case of it or
// another instance's verdict is in force. ErrNotFound for an unknown
// case.
func (s *Store) BoardOwnVerdict(ctx context.Context, caseID string) (BoardSharedVerdict, bool, error) {
	tx, err := s.db.BeginTx(ctx, &sql.TxOptions{ReadOnly: true})
	if err != nil {
		return BoardSharedVerdict{}, false, fmt.Errorf("board verdict: %w", err)
	}
	defer tx.Rollback()
	c, err := boardCaseWhere(ctx, tx, `c.id = ?`, caseID)
	if err != nil {
		return BoardSharedVerdict{}, false, err
	}
	ls, lr, vin, err := verdictColumnsTx(ctx, tx, caseID)
	if err != nil {
		return BoardSharedVerdict{}, false, err
	}
	if ls == "" || vin != "" || !c.OrphanedAt.IsZero() {
		return BoardSharedVerdict{}, false, nil
	}
	_, members, err := boardInputKeyTx(ctx, tx, c.AccountID, c.ThreadID)
	if err != nil {
		return BoardSharedVerdict{}, false, err
	}
	v := BoardSharedVerdict{State: api.BoardState(ls), Reason: api.BoardReason(lr)}
	v.Inputs, v.Newest = boardInputsOf(members)
	return v, len(v.Inputs) > 0, nil
}

// AdoptBoardVerdict puts another instance's verdict in force on a case
// when it covers the case's members here, and reports whether the case
// changed. One that does not cover them (this instance has a newer
// message) is left, and this instance's own verdict is marked to go to
// the group, so that the others take it. A case the rules here make none
// of (kept for the user's decision) takes no verdict. ErrNotFound for an
// unknown case.
func (s *Store) AdoptBoardVerdict(ctx context.Context, caseID string, v BoardSharedVerdict) (BoardCase, bool, error) {
	if !v.State.Valid() {
		return BoardCase{}, false, fmt.Errorf("adopt board verdict: unknown state %q", v.State)
	}
	tx, err := s.db.BeginTx(ctx, nil)
	if err != nil {
		return BoardCase{}, false, fmt.Errorf("adopt board verdict: %w", err)
	}
	defer tx.Rollback()
	c, err := boardCaseWhere(ctx, tx, `c.id = ?`, caseID)
	if err != nil {
		return BoardCase{}, false, err
	}
	ls, lr, vin, err := verdictColumnsTx(ctx, tx, caseID)
	if err != nil {
		return BoardCase{}, false, err
	}
	if ls == "" || !c.OrphanedAt.IsZero() {
		return c, false, nil
	}
	_, members, err := boardInputKeyTx(ctx, tx, c.AccountID, c.ThreadID)
	if err != nil {
		return BoardCase{}, false, err
	}
	if !boardCovered(members, v.Inputs, v.Newest) {
		if err := markSyncDirtyTx(ctx, tx, SyncKindBoardVerdict, c.ID, SyncGroupOf(SyncKindBoardVerdict)); err != nil {
			return BoardCase{}, false, err
		}
		if err := tx.Commit(); err != nil {
			return BoardCase{}, false, fmt.Errorf("adopt board verdict: %w", err)
		}
		return c, false, nil
	}
	inputs, newest := joinInputs(v.Inputs), optStamp(v.Newest)
	if string(v.State) == ls && string(v.Reason) == lr || inputs == "" {
		// what the rules say here as well: the instance's own
		inputs, newest = "", ""
		v.State, v.Reason = api.BoardState(ls), api.BoardReason(lr)
	}
	if c.RuleState == v.State && c.RuleReason == v.Reason && vin == inputs {
		return c, false, nil
	}
	if _, err := tx.ExecContext(ctx, `UPDATE board_cases SET rule_state = ?, rule_reason = ?, verdict_inputs = ?, verdict_newest = ?,
			version = version + 1, updated_at = ? WHERE id = ?`,
		string(v.State), string(v.Reason), inputs, newest, nowStamp(), c.ID); err != nil {
		return BoardCase{}, false, fmt.Errorf("adopt board verdict: %w", err)
	}
	changed := c.RuleState != v.State || c.RuleReason != v.Reason
	if c, err = boardCaseWhere(ctx, tx, `c.id = ?`, c.ID); err != nil {
		return BoardCase{}, false, err
	}
	if err := tx.Commit(); err != nil {
		return BoardCase{}, false, fmt.Errorf("adopt board verdict: %w", err)
	}
	return c, changed, nil
}

// BoardAnnotationInputs is what the case's annotation was made over: as
// stored, or for one of before migration 0034 the members that count now.
// ErrNotFound for an unknown case or one without an annotation.
func (s *Store) BoardAnnotationInputs(ctx context.Context, caseID string) ([]string, time.Time, error) {
	tx, err := s.db.BeginTx(ctx, &sql.TxOptions{ReadOnly: true})
	if err != nil {
		return nil, time.Time{}, fmt.Errorf("board annotation inputs: %w", err)
	}
	defer tx.Rollback()
	c, err := boardCaseWhere(ctx, tx, `c.id = ?`, caseID)
	if err != nil {
		return nil, time.Time{}, err
	}
	inputs, newest, ok, err := annotationInputsTx(ctx, tx, caseID)
	if err != nil {
		return nil, time.Time{}, err
	}
	if !ok {
		return nil, time.Time{}, ErrNotFound
	}
	if len(inputs) > 0 {
		return inputs, newest, nil
	}
	_, members, err := boardInputKeyTx(ctx, tx, c.AccountID, c.ThreadID)
	if err != nil {
		return nil, time.Time{}, err
	}
	inputs, newest = boardInputsOf(members)
	return inputs, newest, nil
}

// BoardCaseCovered is the case's current input key and whether inputs
// (with the time of their newest) cover the members that count here
// (never when none counts: mail in the trash takes no annotation).
// ErrNotFound for an unknown case.
func (s *Store) BoardCaseCovered(ctx context.Context, caseID string, inputs []string, newest time.Time) (string, bool, error) {
	tx, err := s.db.BeginTx(ctx, &sql.TxOptions{ReadOnly: true})
	if err != nil {
		return "", false, fmt.Errorf("board case covered: %w", err)
	}
	defer tx.Rollback()
	c, err := boardCaseWhere(ctx, tx, `c.id = ?`, caseID)
	if err != nil {
		return "", false, err
	}
	key, members, err := boardInputKeyTx(ctx, tx, c.AccountID, c.ThreadID)
	if err != nil {
		return "", false, err
	}
	counts := slices.ContainsFunc(members, func(m BoardMember) bool { return m.Counts })
	return key, counts && boardCovered(members, inputs, newest), nil
}
