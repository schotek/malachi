// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"
)

// hostValues are the window's preferences (malachi::Settings through
// Host.Setting) as the settings' syncer sees them (settingsync.Values): a
// value as JSON by the key's type. A key the window does not hold is not
// one of them, and a value of another JSON type than the held one is not
// written; ranges and choices the window's Settings checks itself
// (a number clamped, an unknown choice ignored), and the syncer reads
// the value back.
type hostValues struct {
	host     Host
	watchers map[int]func(string)
	next     int
}

func (v *hostValues) Get(key string) (json.RawMessage, bool) {
	raw := v.host.Setting(key, nil)
	if len(raw) == 0 {
		return nil, false
	}
	return json.RawMessage(raw), true
}

func (v *hostValues) Set(key string, value json.RawMessage) bool {
	held, ok := v.Get(key)
	if !ok || jsonKind(held) != jsonKind(value) {
		return false
	}
	v.host.Setting(key, value)
	return true
}

func (v *hostValues) Watch(f func(string)) (stop func()) {
	v.next++
	id := v.next
	v.watchers[id] = f
	return func() { delete(v.watchers, id) }
}

// changed reports a changed key to the watchers.
func (v *hostValues) changed(key string) {
	for _, f := range v.watchers {
		f(key)
	}
}

// jsonKind is a value's JSON type: a list and null are one (an empty
// list).
func jsonKind(raw json.RawMessage) string {
	var x any
	if json.Unmarshal(raw, &x) != nil {
		return "invalid"
	}
	switch x.(type) {
	case bool:
		return "bool"
	case float64:
		return "number"
	case string:
		return "string"
	case []any, nil:
		return "list"
	}
	return "object"
}
