// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package syncgroup

import (
	"bytes"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"
)

// Kinds of ops of the board (phase 1, docs/plans/instance-sync.md §2.2).
// An op of a kind the reader does not know is skipped by the caller, so a
// newer instance can add kinds.
const (
	KindBoardState      = "board.state"      // the user's state of a case
	KindBoardDone       = "board.done"       // done / back on the board
	KindBoardRemind     = "board.remind"     // remind until, or none
	KindBoardAnnotation = "board.annotation" // an assistant's annotation
	KindBoardCommitment = "board.commitment" // a commitment and its state
	KindBoardEvent      = "board.event"      // a deadline's calendar event
	KindBoardRun        = "board.run"        // a triage run (cap, usage)
)

// CaseKey names a case across instances: the account's tag
// (Key.AccountTag) and either the Message-IDs of its newest members the
// author saw or, for an issue tracker, the issue's id.
type CaseKey struct {
	Account    string   `json:"acct"`
	MessageIDs []string `json:"mids,omitempty"`
	IssueID    string   `json:"issue,omitempty"`
}

// Op is one change in an instance's journal. The instance is HLC.Device.
type Op struct {
	// Seq numbers the instance's ops from 1, without gaps.
	Seq uint64 `json:"seq"`
	HLC HLC    `json:"hlc"`
	// Parents are the stamps of the versions this one replaces in the
	// author's view (none for the first version; two after a conflict was
	// resolved).
	Parents []HLC  `json:"parents,omitempty"`
	Kind    string `json:"kind"`
	// Entity is the author's own id of what changed (a case id): with
	// Kind and Group the key a snapshot keeps one op per. Other instances
	// find their entity through Case.
	Entity string   `json:"entity"`
	Case   *CaseKey `json:"case,omitempty"`
	// Group is the field group changed: "state", "done", "remind",
	// "annotation", "commitment:<key>", "event:<key>", "run:<id>".
	Group string          `json:"group"`
	Value json.RawMessage `json:"value,omitempty"`
}

// Validate checks an op read from another instance's journal (device:
// whose journal; now: the reader's time).
func (o *Op) Validate(device string, now time.Time) error {
	bad := func(what string) error { return fmt.Errorf("%w: op %d: %s", ErrCorrupt, o.Seq, what) }
	if o.Seq == 0 {
		return bad("no sequence number")
	}
	if o.HLC.Device != device || o.HLC.Wall <= 0 {
		return bad("stamp")
	}
	if o.HLC.Wall > now.Add(MaxClockSkew).UnixMilli() {
		return bad("stamp in the future")
	}
	if len(o.Parents) > MaxParents {
		return bad("parents")
	}
	for _, p := range o.Parents {
		if !validID(p.Device) || p.Wall <= 0 || !p.After(HLC{}) || !o.HLC.After(p) {
			return bad("parent")
		}
	}
	if !validKind(o.Kind) || !validToken(o.Entity) || !validToken(o.Group) {
		return bad("kind, entity or group")
	}
	if len(o.Value) > MaxValueBytes || (len(o.Value) > 0 && !json.Valid(o.Value)) {
		return bad("value")
	}
	if o.Case != nil {
		if err := o.Case.validate(); err != nil {
			return bad(err.Error())
		}
	}
	return nil
}

func (k *CaseKey) validate() error {
	if !validID(k.Account) {
		return fmt.Errorf("case account")
	}
	if (k.IssueID == "") == (len(k.MessageIDs) == 0) {
		return fmt.Errorf("a case is either messages or an issue")
	}
	if k.IssueID != "" && !validToken(k.IssueID) {
		return fmt.Errorf("case issue")
	}
	if len(k.MessageIDs) > MaxCaseMessageIDs {
		return fmt.Errorf("case messages")
	}
	for _, m := range k.MessageIDs {
		if NormalizeMessageID(m) != m || m == "" {
			return fmt.Errorf("case message id")
		}
	}
	return nil
}

// NormalizeMessageID is a Message-ID as a CaseKey holds it: bare (no
// angle brackets or spaces around), "" when it is unusable (empty, over
// MaxMessageIDBytes, not UTF-8, with spaces or control characters).
func NormalizeMessageID(s string) string {
	s = strings.TrimSpace(s)
	if strings.HasPrefix(s, "<") && strings.HasSuffix(s, ">") {
		s = s[1 : len(s)-1]
	}
	if s == "" || len(s) > MaxMessageIDBytes || !utf8.ValidString(s) {
		return ""
	}
	for _, r := range s {
		if unicode.IsSpace(r) || unicode.IsControl(r) || r == '<' || r == '>' {
			return ""
		}
	}
	return s
}

// LocalCase is a case of the reading instance, for Match: its id, its
// account's tag and the Message-IDs of its members (or its issue).
type LocalCase struct {
	ID         string
	Account    string
	MessageIDs []string
	IssueID    string
}

// Match finds the local case of k: the one of k's account with k's issue,
// or sharing the most Message-IDs with k. No overlap, or two cases
// sharing as many, is no match (the op waits; the caller tries again
// when mail arrives).
func Match(k CaseKey, cands []LocalCase) (string, bool) {
	want := make(map[string]bool, len(k.MessageIDs))
	for _, m := range k.MessageIDs {
		want[m] = true
	}
	best, bestN, tie := "", 0, false
	for _, c := range cands {
		if c.Account != k.Account {
			continue
		}
		if k.IssueID != "" {
			if c.IssueID == k.IssueID {
				return c.ID, true
			}
			continue
		}
		n := 0
		for _, m := range c.MessageIDs {
			if want[NormalizeMessageID(m)] {
				n++
			}
		}
		switch {
		case n == 0:
		case n > bestN:
			best, bestN, tie = c.ID, n, false
		case n == bestN && c.ID != best:
			tie = true
		}
	}
	if bestN == 0 || tie {
		return "", false
	}
	return best, true
}

// NewDeviceID is a new instance's id.
func NewDeviceID(r io.Reader) (string, error) { return randomID(r) }

func randomID(r io.Reader) (string, error) {
	if r == nil {
		r = rand.Reader
	}
	b := make([]byte, 16)
	if _, err := io.ReadFull(r, b); err != nil {
		return "", err
	}
	return hex.EncodeToString(b), nil
}

// validID is 32 lower-case hex (a group, an instance, an account tag).
func validID(s string) bool {
	if len(s) != 32 {
		return false
	}
	for i := 0; i < len(s); i++ {
		c := s[i]
		if (c < '0' || c > '9') && (c < 'a' || c > 'f') {
			return false
		}
	}
	return true
}

func validKind(s string) bool {
	if s == "" || len(s) > 40 {
		return false
	}
	for i := 0; i < len(s); i++ {
		c := s[i]
		if (c < 'a' || c > 'z') && c != '.' {
			return false
		}
	}
	return true
}

// validToken is printable ASCII without spaces, 1..MaxNameBytes.
func validToken(s string) bool {
	if s == "" || len(s) > MaxNameBytes {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] <= ' ' || s[i] > '~' {
			return false
		}
	}
	return true
}

// sameValue compares two JSON values byte for byte after compaction.
func sameValue(a, b json.RawMessage) bool {
	var x, y bytes.Buffer
	if len(a) == 0 || len(b) == 0 {
		return len(a) == len(b)
	}
	if json.Compact(&x, a) != nil || json.Compact(&y, b) != nil {
		return false
	}
	return bytes.Equal(x.Bytes(), y.Bytes())
}

func seqName(n uint64) string { return fmt.Sprintf("%020d", n) }
