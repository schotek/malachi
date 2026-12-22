// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package syncgroup

import (
	"encoding/json"
	"sort"
)

// MaxHistory caps the stamps an Entry remembers.
const MaxHistory = 32

// Entry is the reading instance's record of one field group of one
// entity: the stamp and value of the version in force and the stamps it
// descends from (newest last, at most MaxHistory). The caller keeps it
// (sync_stamps).
type Entry struct {
	Current HLC             `json:"current"`
	History []HLC           `json:"history,omitempty"`
	Value   json.RawMessage `json:"value,omitempty"`
}

// Policy is how concurrent versions of a field group are settled.
type Policy int

const (
	// Ask: concurrent different values are a conflict for the user (the
	// user's decisions).
	Ask Policy = iota
	// Newest: the later stamp wins (an assistant's annotation, runs).
	Newest
)

// Decision is what to do with an op.
type Decision int

const (
	// Apply the op's value; then e.With(op).
	Apply Decision = iota
	// Ignore it: seen, or older than what is in force.
	Ignore
	// Conflict: concurrent with the version in force and different; keep
	// the version in force until the user decides (Resolve).
	Conflict
)

func (d Decision) String() string {
	return [...]string{"apply", "ignore", "conflict"}[d]
}

// Decide settles op against e.
//
// An op descends from the version in force when one of its parents is
// that version, or when the same instance wrote both and the op is later
// (an instance always builds on what it holds, and a snapshot may have
// dropped the versions between). A known stamp, or an earlier one of the
// instance that wrote the version in force, is ignored. Anything else
// is concurrent: the same value takes the later stamp, otherwise Newest
// takes the later stamp and Ask is a conflict.
func Decide(e Entry, op Op, p Policy) Decision {
	if e.Current.IsZero() {
		return Apply
	}
	if op.HLC == e.Current || e.knows(op.HLC) {
		return Ignore
	}
	for _, par := range op.Parents {
		if par == e.Current {
			return Apply
		}
	}
	if op.HLC.Device == e.Current.Device {
		if op.HLC.After(e.Current) {
			return Apply
		}
		return Ignore
	}
	if sameValue(op.Value, e.Value) || p == Newest {
		if op.HLC.After(e.Current) {
			return Apply
		}
		return Ignore
	}
	return Conflict
}

// Concurrent reports an op that neither descends from the version in
// force nor is known to it, nor of the instance that wrote it: the case
// Decide settles by its policy.
func Concurrent(e Entry, op Op) bool {
	if e.Current.IsZero() || op.HLC == e.Current || e.knows(op.HLC) || op.HLC.Device == e.Current.Device {
		return false
	}
	for _, par := range op.Parents {
		if par == e.Current {
			return false
		}
	}
	return true
}

func (e Entry) knows(h HLC) bool {
	for _, x := range e.History {
		if x == h {
			return true
		}
	}
	return false
}

// With is e after op was applied: op's version in force, the former one
// and op's parents remembered.
func (e Entry) With(op Op) Entry {
	hist := make([]HLC, 0, len(e.History)+len(op.Parents)+1)
	hist = append(hist, e.History...)
	add := func(h HLC) {
		if !h.IsZero() && h != op.HLC {
			for _, x := range hist {
				if x == h {
					return
				}
			}
			hist = append(hist, h)
		}
	}
	add(e.Current)
	for _, p := range op.Parents {
		add(p)
	}
	sort.Slice(hist, func(i, j int) bool { return hist[j].After(hist[i]) })
	if len(hist) > MaxHistory {
		hist = hist[len(hist)-MaxHistory:]
	}
	return Entry{Current: op.HLC, History: hist, Value: op.Value}
}

// Local is the op of a change made here: stamped now, replacing the
// version in force. The caller fills Seq (Writer.Append), Kind, Entity,
// Case and Group.
func Local(e Entry, now HLC, value json.RawMessage) Op {
	op := Op{HLC: now, Value: value}
	if !e.Current.IsZero() {
		op.Parents = []HLC{e.Current}
	}
	return op
}

// Resolve is the op that settles a conflict between the version in
// force (e) and other: the value the user chose, replacing both, so
// every instance takes it (each holds one of the two as its parent).
func Resolve(e Entry, other Op, now HLC, value json.RawMessage) Op {
	op := Local(e, now, value)
	if !other.HLC.IsZero() && other.HLC != e.Current {
		op.Parents = append(op.Parents, other.HLC)
	}
	return op
}

// Settles reports that op ends a conflict recorded against e with the
// remote version other: op replaces other (or is it).
func Settles(op Op, other HLC) bool {
	if op.HLC == other {
		return true
	}
	for _, p := range op.Parents {
		if p == other {
			return true
		}
	}
	return false
}

// SortOps orders ops of several instances by stamp, the order to Decide
// them in (a parent comes before its child).
func SortOps(ops []Op) {
	sort.SliceStable(ops, func(i, j int) bool { return ops[j].HLC.After(ops[i].HLC) })
}

// Compact is ops with only the newest op per (Kind, Entity, Group), in
// sequence order: what a snapshot keeps. The parents of a dropped op
// join the kept one (up to MaxParents), so a reader that never saw the
// dropped versions still finds a parent it knows.
func Compact(ops []Op) []Op {
	type key struct{ kind, entity, group string }
	last := map[key]int{}
	for i, o := range ops {
		k := key{o.Kind, o.Entity, o.Group}
		if j, ok := last[k]; !ok || o.Seq > ops[j].Seq {
			last[k] = i
		}
	}
	extra := map[key][]HLC{}
	for i, o := range ops {
		k := key{o.Kind, o.Entity, o.Group}
		if last[k] != i {
			extra[k] = append(extra[k], o.HLC)
			extra[k] = append(extra[k], o.Parents...)
		}
	}
	out := make([]Op, 0, len(last))
	for k, i := range last {
		o := ops[i]
		ps := append([]HLC(nil), o.Parents...)
		ex := extra[k]
		for j := len(ex) - 1; j >= 0 && len(ps) < MaxParents; j-- {
			if h := ex[j]; o.HLC.After(h) && !containsHLC(ps, h) {
				ps = append(ps, h)
			}
		}
		o.Parents = ps
		out = append(out, o)
	}
	sort.Slice(out, func(i, j int) bool { return out[i].Seq < out[j].Seq })
	return out
}

func containsHLC(hs []HLC, h HLC) bool {
	for _, x := range hs {
		if x == h {
			return true
		}
	}
	return false
}
