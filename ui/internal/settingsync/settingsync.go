// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Package settingsync keeps the client's preferences in step with the
// daemon's settings document (docs/api.md §4.25, Settings; the design is
// docs/plans/instance-sync.md §4): the shared keys of the gschema that
// every computer of the user should have alike.
//
// The client has no table of its own: it sends what it holds of the keys
// syncGroup.settingsGet names in shared, and the daemon decides what is
// shared and how. At start the document comes first: its values are
// written to the client's store (the daemon holds the newest state, also
// of the time the client did not run), then every shared key the client
// holds is put (a value the daemon already has changes nothing). A change
// by the user is put 300 ms after the last one (Debounce), keys of a
// burst together; notify.syncSettingsChanged reads the document again and
// writes the keys it names. What a write of this package makes the store
// report is never put back (the value is the one the daemon holds), so
// two instances never echo a value between them.
//
// A daemon without the methods (methodNotFound) leaves the client as it
// is, without a word. Every method must be called, and every callback
// runs, on the main loop (Env.Post).
package settingsync

import (
	"context"
	"encoding/json"
	"errors"
	"log/slog"
	"reflect"
	"slices"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
)

// Debounce is how long a change waits for the next before it is put.
const Debounce = 300 * time.Millisecond

// callTimeout bounds every call.
const callTimeout = 20 * time.Second

// Values is the client's store of preferences by the gschema's key names,
// a value as JSON in the daemon's words (docs/api.md §4.25: a bool, an
// integer, a string — an enum's nick —, a list of strings).
type Values interface {
	// Get is a key's value; false for a key the client does not hold.
	Get(key string) (json.RawMessage, bool)
	// Set writes a key's value; false when the client does not take it
	// (a key it does not hold, a value of the wrong type).
	Set(key string, value json.RawMessage) bool
	// Watch calls f with a key whose value changed, by the user or by
	// Set (now or later, on the main loop); stop ends it.
	Watch(f func(key string)) (stop func())
}

// Caller is the one thing the syncer needs of the daemon: a call.
type Caller interface {
	Call(ctx context.Context, method string, params any, result any) error
}

// Env is what the syncer runs with besides the daemon and the store.
type Env struct {
	// Post runs f on the main loop.
	Post func(f func())
	// After runs f on the main loop after d; stop cancels it (nil:
	// time.AfterFunc through Post).
	After func(d time.Duration, f func()) (stop func())
	// Log (nil: discarded) gets the keys the client could not take, never
	// a value.
	Log *slog.Logger
}

// Syncer keeps one store in step with the daemon.
type Syncer struct {
	caller Caller
	values Values
	post   func(func())
	after  func(time.Duration, func()) func()
	log    *slog.Logger

	gen       int
	watching  func()
	stopped   bool
	starting  bool
	started   bool
	refetch   []string // keys named while the start ran
	early     map[string]bool
	shared    map[string]bool
	known     map[string]json.RawMessage // what the daemon holds
	pending   map[string]bool            // changed here, not put yet
	timer     func()
	putting   bool
	again     bool
	supported bool
}

// New makes the syncer; nothing runs before Start.
func New(c Caller, v Values, env Env) *Syncer {
	s := &Syncer{caller: c, values: v, post: env.Post, after: env.After, log: env.Log, supported: true}
	if s.after == nil {
		s.after = func(d time.Duration, f func()) func() {
			t := time.AfterFunc(d, func() { s.post(f) })
			return func() { t.Stop() }
		}
	}
	if s.log == nil {
		s.log = slog.New(slog.DiscardHandler)
	}
	return s
}

// Start reads the document and puts the client's values; again after the
// connection to the daemon came back (another daemon may hold others).
func (s *Syncer) Start() {
	if s.stopped {
		return
	}
	if s.watching == nil {
		s.watching = s.values.Watch(s.local)
	}
	s.gen++
	s.cancelTimer()
	s.starting, s.started, s.putting, s.again = true, false, false, false
	s.supported = true
	s.refetch = nil
	s.early = map[string]bool{}
	s.pending = map[string]bool{}
	gen := s.gen
	var res api.SyncGroupSettingsGetResult
	s.call(gen, api.MethodSyncGroupSettingsGet, api.SyncGroupSettingsGetParams{}, &res, func(err error) {
		s.starting = false
		if err != nil {
			s.failed(err)
			return
		}
		s.begin(gen, res)
	})
}

// Stop ends it: no answer is taken and no change is put any more.
func (s *Syncer) Stop() {
	if s.stopped {
		return
	}
	s.stopped = true
	s.gen++
	s.cancelTimer()
	if s.watching != nil {
		s.watching()
		s.watching = nil
	}
}

// Active reports whether the document is read and changes are put.
func (s *Syncer) Active() bool { return s.started && !s.stopped }

// Notify takes notify.syncSettingsChanged (any other method: false).
func (s *Syncer) Notify(method string, params json.RawMessage) bool {
	if method != api.NotifySyncSettingsChanged {
		return false
	}
	var n api.SyncSettingsChangedNotification
	if json.Unmarshal(params, &n) == nil {
		s.Changed(n.Keys)
	}
	return true
}

// Changed reads the keys another instance changed and writes them to the
// store.
func (s *Syncer) Changed(keys []string) {
	if s.stopped || !s.supported || len(keys) == 0 {
		return
	}
	if s.starting {
		s.refetch = append(s.refetch, keys...)
		return
	}
	if !s.started {
		return
	}
	s.fetch(keys)
}

func (s *Syncer) fetch(keys []string) {
	gen := s.gen
	var res api.SyncGroupSettingsGetResult
	s.call(gen, api.MethodSyncGroupSettingsGet, api.SyncGroupSettingsGetParams{}, &res, func(err error) {
		if err != nil {
			s.failed(err)
			return
		}
		s.takeShared(res.Shared)
		for _, k := range uniq(keys) {
			v, ok := res.Values[k]
			if !ok || !s.shared[k] {
				continue
			}
			s.known[k] = v
			if s.pending[k] {
				// Changed here meanwhile: this computer's newer value goes
				// out (the daemon makes a conflict of it if need be).
				continue
			}
			s.apply(k, v)
		}
	})
}

// begin is the document at start: its values into the store, then every
// shared key the client holds to the daemon.
func (s *Syncer) begin(gen int, res api.SyncGroupSettingsGetResult) {
	s.takeShared(res.Shared)
	s.known = map[string]json.RawMessage{}
	refused := map[string]bool{}
	for _, k := range sortedKeys(s.shared) {
		v, ok := res.Values[k]
		if !ok {
			continue
		}
		s.known[k] = v
		if s.early[k] {
			continue
		}
		if !s.apply(k, v) {
			refused[k] = true
		}
	}
	s.started = true
	s.early = nil
	values := map[string]json.RawMessage{}
	for _, k := range sortedKeys(s.shared) {
		if refused[k] {
			continue
		}
		if v, ok := s.values.Get(k); ok {
			values[k] = v
		}
	}
	keys := s.refetch
	s.refetch = nil
	s.put(gen, values, func() {
		if len(keys) > 0 {
			s.fetch(keys)
		}
	})
}

// apply writes the daemon's value of k unless the store holds it already;
// false when the store holds k and could not take the value.
func (s *Syncer) apply(k string, v json.RawMessage) bool {
	cur, ok := s.values.Get(k)
	if !ok {
		return true
	}
	if Same(cur, v) {
		return true
	}
	s.values.Set(k, v)
	if now, ok := s.values.Get(k); ok && !Same(now, v) {
		s.log.Info("settingsync: the client did not take a shared value", "key", k)
		return false
	}
	return true
}

func (s *Syncer) takeShared(keys []string) {
	if keys == nil && s.shared != nil {
		return
	}
	s.shared = map[string]bool{}
	for _, k := range keys {
		s.shared[k] = true
	}
}

// local is the store's report of a changed key.
func (s *Syncer) local(key string) {
	if s.stopped || !s.supported {
		return
	}
	if s.starting {
		s.early[key] = true
		return
	}
	if !s.started || !s.shared[key] {
		return
	}
	v, ok := s.values.Get(key)
	if !ok {
		return
	}
	if k, held := s.known[key]; held && Same(v, k) {
		// A value the daemon holds: a write of this package, or the
		// user's change taken back.
		delete(s.pending, key)
		return
	}
	s.pending[key] = true
	s.cancelTimer()
	gen := s.gen
	s.timer = s.after(Debounce, func() {
		if gen == s.gen {
			s.timer = nil
			s.flush()
		}
	})
}

// flush puts what changed here.
func (s *Syncer) flush() {
	if s.stopped || !s.started || len(s.pending) == 0 {
		return
	}
	if s.putting {
		s.again = true
		return
	}
	values := map[string]json.RawMessage{}
	for _, k := range sortedKeys(s.pending) {
		v, ok := s.values.Get(k)
		if !ok {
			continue
		}
		if known, held := s.known[k]; held && Same(v, known) {
			continue
		}
		values[k] = v
	}
	clear(s.pending)
	s.put(s.gen, values, nil)
}

// put sends values (none: nothing) and notes what the daemon took.
func (s *Syncer) put(gen int, values map[string]json.RawMessage, then func()) {
	if len(values) == 0 {
		if then != nil {
			then()
		}
		return
	}
	s.putting = true
	var res api.SyncGroupSettingsPutResult
	s.call(gen, api.MethodSyncGroupSettingsPut, api.SyncGroupSettingsPutParams{Values: values}, &res, func(err error) {
		s.putting = false
		if err != nil {
			s.failed(err)
		} else {
			for k, v := range values {
				if !slices.Contains(res.Ignored, k) {
					s.known[k] = v
				}
			}
			if len(res.Ignored) > 0 {
				s.log.Info("settingsync: the daemon did not take keys", "keys", res.Ignored)
			}
		}
		if then != nil {
			then()
		}
		if s.again {
			s.again = false
			s.flush()
		}
	})
}

// failed: a daemon without the methods ends it quietly; any other failure
// waits for the next Start (the connection back) or change.
func (s *Syncer) failed(err error) {
	var e *api.Error
	if errors.As(err, &e) && e.Code == api.CodeMethodNotFound {
		s.supported = false
		s.started = false
		s.cancelTimer()
		return
	}
	s.log.Info("settingsync", "err", err)
}

func (s *Syncer) cancelTimer() {
	if s.timer != nil {
		s.timer()
		s.timer = nil
	}
}

// call runs method off the main loop and done on it, unless Start or Stop
// came since.
func (s *Syncer) call(gen int, method string, params, result any, done func(error)) {
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), callTimeout)
		defer cancel()
		err := s.caller.Call(ctx, method, params, result)
		s.post(func() {
			if gen != s.gen || s.stopped {
				return
			}
			done(err)
		})
	}()
}

// Same reports whether two values are the same setting: equal JSON, lists
// of strings as sets (the daemon keeps them sorted, a client in its own
// order), null as an empty list.
func Same(a, b json.RawMessage) bool {
	var x, y any
	if json.Unmarshal(a, &x) != nil || json.Unmarshal(b, &y) != nil {
		return string(a) == string(b)
	}
	if xs, ok := stringSet(x); ok {
		if ys, ok := stringSet(y); ok {
			return slices.Equal(xs, ys)
		}
	}
	return reflect.DeepEqual(x, y)
}

// stringSet is a list of strings (or null) sorted without duplicates.
func stringSet(v any) ([]string, bool) {
	if v == nil {
		return []string{}, true
	}
	list, ok := v.([]any)
	if !ok {
		return nil, false
	}
	out := make([]string, 0, len(list))
	for _, e := range list {
		s, ok := e.(string)
		if !ok {
			return nil, false
		}
		out = append(out, s)
	}
	slices.Sort(out)
	return slices.Compact(out), true
}

func sortedKeys[V any](m map[string]V) []string {
	out := make([]string, 0, len(m))
	for k := range m {
		out = append(out, k)
	}
	slices.Sort(out)
	return out
}

func uniq(keys []string) []string {
	out := slices.Clone(keys)
	slices.Sort(out)
	return slices.Compact(out)
}
