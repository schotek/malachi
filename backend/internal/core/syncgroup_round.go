// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package core

import (
	"bytes"
	"context"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"errors"
	"runtime"
	"slices"
	"sort"
	"strconv"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/internal/board"
	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/internal/syncgroup"
	"github.com/schotek/malachi/backend/pkg/api"
)

// One round of the sync (docs/plans/instance-sync.md §2.5, §7): publish
// this instance's changes (dirty records and the conflicts the user
// decided) to its journal, then read the other instances' journals and
// apply what they changed, then write the head with what was applied.
//
// A record is (kind, entity, group): a field group of a board case, the
// entity being this instance's case id. Ops name their case by
// syncgroup.CaseKey; this instance finds its own case with
// syncgroup.Match. An op whose case is not here yet (no mail of it), or
// whose record changed here since the round's publish, waits in
// sync_pending and is tried again every round.

var syncGroupPlatform = runtime.GOOS

// The values of the board's records (Op.Value).
type (
	syncStateValue struct {
		State api.BoardState `json:"state,omitempty"`
	}
	syncDoneValue struct {
		Done bool `json:"done"`
	}
	syncRemindValue struct {
		Until time.Time `json:"until,omitzero"`
	}
	syncAnnotationValue struct {
		// Inputs are the Message-IDs of the members that counted, sorted:
		// another instance takes the annotation only for the same ones.
		Inputs  []string       `json:"inputs"`
		State   api.BoardState `json:"state,omitempty"`
		Title   string         `json:"title,omitempty"`
		Summary string         `json:"summary,omitempty"`
		Why     string         `json:"why,omitempty"`
		Tasks   []string       `json:"tasks,omitempty"`
		Due     *syncDueValue  `json:"due,omitempty"`
		Source  string         `json:"source,omitempty"`
		At      time.Time      `json:"at"`
		// Newest is the time of the newest of Inputs: the annotation
		// holds on an instance until it counts a message outside Inputs
		// that is newer (zero from an instance of before: only Inputs).
		Newest time.Time `json:"newest,omitzero"`
	}
	// syncVerdictValue is the rules' verdict on a case with what it was
	// made over (store.BoardSharedVerdict).
	syncVerdictValue struct {
		Inputs []string        `json:"inputs"`
		Newest time.Time       `json:"newest,omitzero"`
		State  api.BoardState  `json:"state"`
		Reason api.BoardReason `json:"reason"`
	}
	// syncCommitmentValue is a commitment: its message and quote name it
	// (the record's group is store.SyncCommitmentGroup of them).
	syncCommitmentValue struct {
		MessageID string                   `json:"mid"`
		Quote     string                   `json:"quote"`
		Text      string                   `json:"text"`
		Due       time.Time                `json:"due,omitzero"`
		State     api.BoardCommitmentState `json:"state"`
	}
	// syncEventValue is the event made of the case's deadline Due.
	syncEventValue struct {
		UID string    `json:"uid"`
		Due time.Time `json:"due"`
	}
	// syncRunValue is an ended triage run.
	syncRunValue struct {
		Trigger   api.BoardTrigger `json:"trigger"`
		Started   time.Time        `json:"started"`
		Ended     time.Time        `json:"ended"`
		Annotated int              `json:"annotated,omitempty"`
		Usage     *api.BoardUsage  `json:"usage,omitempty"`
	}
	syncDueValue struct {
		At     time.Time `json:"at"`
		AllDay bool      `json:"allDay,omitempty"`
		Starts bool      `json:"starts,omitempty"`
		Quote  string    `json:"quote,omitempty"`
		// MessageID is the Message-ID of the member quoted.
		MessageID string `json:"mid,omitempty"`
	}
)

func syncKnownKind(kind string) bool {
	switch kind {
	case store.SyncKindBoardState, store.SyncKindBoardDone, store.SyncKindBoardRemind, store.SyncKindBoardAnnotation,
		store.SyncKindBoardCommitment, store.SyncKindBoardEvent, store.SyncKindBoardRun, store.SyncKindSettings,
		store.SyncKindBoardVerdict, store.SyncKindTask, store.SyncKindBoardTask:
		return true
	}
	return false
}

// syncGroupFits reports the group a record of the kind has.
func syncGroupFits(kind, grp string) bool {
	switch kind {
	case store.SyncKindBoardCommitment:
		return store.IsSyncCommitmentGroup(grp)
	case store.SyncKindTask, store.SyncKindBoardTask:
		return syncTaskFits(kind, grp)
	}
	return grp == store.SyncGroupOf(kind)
}

// syncPolicy: the user's own decisions on a case, and a setting, are
// asked about when two instances made them concurrently; the assistant's
// output, a commitment's tick, an event link and a run go by the newest.
func syncPolicy(kind string) syncgroup.Policy {
	switch kind {
	case store.SyncKindBoardState, store.SyncKindBoardDone, store.SyncKindBoardRemind, store.SyncKindSettings:
		return syncgroup.Ask
	}
	return syncgroup.Newest
}

// syncPublishSame: a dirty record of the user's decision on a case goes
// out even with the value its last op had. Its record is the last op,
// not the case: the rules change done and the user's state without an op
// (new mail reopens a done case on every instance that has it), so the
// user's done after that is the same value as the record and must still
// reach the instances that reopened the case. An unchanged op is harmless
// (it descends from the version in force and changes nothing there).
func syncPublishSame(kind string) bool {
	switch kind {
	case store.SyncKindBoardState, store.SyncKindBoardDone, store.SyncKindBoardRemind:
		return true
	case store.SyncKindBoardVerdict:
		// marked again when another instance's verdict does not cover the
		// mail here: the same verdict must reach that instance anew
		return true
	}
	return false
}

// syncRunMax is how long a run counts for the group (its day's cap and
// the usage of the last 24 hours) before its record is dropped.
const syncRunMax = 48 * time.Hour

const (
	syncMaxUIDBytes = 1024  // an event's UID in an op
	syncMaxRunCases = 10000 // the cases one run can have annotated
)

func sameJSON(a, b json.RawMessage) bool {
	var x, y bytes.Buffer
	if json.Compact(&x, a) != nil || json.Compact(&y, b) != nil {
		return false
	}
	return bytes.Equal(x.Bytes(), y.Bytes())
}

// syncRound is the state of one round.
type syncRound struct {
	b       *Backend
	key     *syncgroup.Key
	g       store.SyncGroup
	clock   *syncgroup.Clock
	cases   map[string]store.BoardSyncCase // by id
	byTag   map[string][]syncgroup.LocalCase
	tags    map[string]string // account id → tag
	byTagID map[string]string // tag → account id
	touched map[string]bool   // accounts whose board changed
	chose   bool              // a conflict was decided in this round
	pulled  bool              // the others' ops of this round are read
	runs    bool              // another instance's run arrived
	scopes  api.SyncGroupScopes
	ids     *syncSettingsMapper // ids of settings (mapper)
	// settings are the client settings another instance changed here
	settings map[string]bool
	// tasks are the local tasks another instance changed here, labels
	// the message links whose label may have changed
	tasks  []string
	labels []*store.TaskMessageLink
	// linkTags are the account tags of the links of tasks read this
	// round, by task id ("" for none): a task linked to mail of an
	// account this instance lacks is not made here (createTask).
	linkTags map[string]string
	// changed is when the dirty record being published was changed
	changed time.Time
}

type syncOutcome int

const (
	syncApplied syncOutcome = iota
	syncIgnored
	syncWaiting
	syncConflicted
)

// syncGroupRound runs one round and records its result.
func (b *Backend) syncGroupRound(ctx context.Context) error {
	b.sg.round.Lock()
	err := b.syncGroupRoundLocked(ctx)
	if g, gerr := b.store.GetSyncGroup(ctx); gerr == nil {
		if err != nil {
			g.LastError = syncGroupErr(err).Error()
		} else {
			g.LastError, g.LastSync, g.Initial = "", b.syncGroupNow(), ""
		}
		_ = b.store.SaveSyncGroup(ctx, g)
	}
	b.sg.round.Unlock()
	b.notifySyncGroup(ctx)
	if err != nil {
		return syncGroupErr(err)
	}
	return nil
}

func (b *Backend) syncGroupRoundLocked(ctx context.Context) error {
	g, err := b.store.GetSyncGroup(ctx)
	if errors.Is(err, store.ErrNotFound) {
		return nil
	}
	if err != nil {
		return err
	}
	key := b.sg.getKey()
	if key == nil {
		return api.NewError(api.CodeSyncGroupLocked, "the sync group is locked")
	}
	cctx, cancel := context.WithTimeout(ctx, syncGroupCall)
	defer cancel()
	files, err := b.syncGroupFiles(cctx, g.StorageAccountID)
	if err != nil {
		return err
	}
	ids, ended, err := b.syncGroupMembership(cctx, files, g)
	if err != nil {
		return err
	}
	if ended != "" {
		return b.syncGroupEnd(ctx, g, ended)
	}
	w, err := b.syncGroupWriter(cctx, files, key, g)
	if err != nil {
		return err
	}
	var last syncgroup.HLC
	if g.Clock != "" {
		_ = json.Unmarshal([]byte(g.Clock), &last)
	}
	x := &syncRound{b: b, key: key, g: g, clock: syncgroup.NewClock(g.DeviceID, last, b.syncGroupNow), touched: map[string]bool{},
		scopes: b.syncScopes(ctx)}
	if err := b.syncGroupTasksOnce(ctx, g.GroupID, x.scopes); err != nil {
		return err
	}
	if err := x.index(ctx); err != nil {
		return err
	}
	if err := x.publish(cctx, w); err != nil {
		return err
	}
	seen, err := x.pull(cctx, files, ids)
	if err != nil {
		return err
	}
	x.pulled = true
	if err := x.markUnsharedTasks(ctx); err != nil {
		return err
	}
	if x.chose || g.Initial != "" {
		if err := x.publish(cctx, w); err != nil {
			return err
		}
	}
	w.SetSeen(seen)
	w.SetTriaging(b.syncGroupTriagingUntil())
	if err := w.Flush(cctx); err != nil {
		return err
	}
	if w.NeedsSnapshot() {
		if err := x.snapshot(cctx, w); err != nil {
			b.log.Warn("sync group: snapshot", "err", err)
		}
	}
	if g2, err := b.store.GetSyncGroup(ctx); err == nil {
		raw, _ := json.Marshal(x.clock.Last())
		g2.Clock = string(raw)
		_ = b.store.SaveSyncGroup(ctx, g2)
	}
	if err := x.pruneRuns(ctx); err != nil {
		b.log.Warn("sync group: prune runs", "err", err)
	}
	if err := x.pruneTasks(ctx); err != nil {
		b.log.Warn("sync group: prune tasks", "err", err)
	}
	x.afterTasks(ctx)
	switch {
	case x.runs:
		b.notifyBoard(true) // the group's triage figures
	case len(x.touched) > 0:
		b.notifyBoard(false, slices.Collect(mapKeys(x.touched))...)
	}
	b.notifySyncSettings(sortedKeys(x.settings))
	return nil
}

// syncGroupMembership lists the instances' folders and tells whether this
// instance is still in its group: ended "replaced" when the folder holds
// another group, "removed" when the group is gone or this instance's
// folder was deleted after it had one.
func (b *Backend) syncGroupMembership(ctx context.Context, files syncgroup.Files, g store.SyncGroup) ([]string, api.SyncGroupEnded, error) {
	gf, err := syncgroup.LoadGroup(ctx, files)
	switch {
	case errors.Is(err, syncgroup.ErrNoGroup):
		return nil, api.SyncGroupRemoved, nil
	case err != nil:
		return nil, "", err
	case gf.GroupID != g.GroupID:
		return nil, api.SyncGroupReplaced, nil
	}
	ids, err := syncgroup.ListDevices(ctx, files)
	switch {
	case errors.Is(err, syncgroup.ErrNoGroup):
		return nil, api.SyncGroupRemoved, nil
	case err != nil:
		return nil, "", err
	}
	if !slices.Contains(ids, g.DeviceID) {
		b.sg.mu.Lock()
		wrote := b.sg.w != nil && b.sg.wDev == g.DeviceID
		b.sg.mu.Unlock()
		if wrote || !g.LastSync.IsZero() {
			return nil, api.SyncGroupRemoved, nil
		}
	}
	return ids, "", nil
}

func mapKeys(m map[string]bool) func(func(string) bool) {
	return func(yield func(string) bool) {
		for k := range m {
			if !yield(k) {
				return
			}
		}
	}
}

// syncGroupWriter is this instance's journal writer (kept between rounds).
func (b *Backend) syncGroupWriter(ctx context.Context, files syncgroup.Files, key *syncgroup.Key, g store.SyncGroup) (*syncgroup.Writer, error) {
	b.sg.mu.Lock()
	w := b.sg.w
	ok := w != nil && b.sg.wDev == g.DeviceID
	b.sg.mu.Unlock()
	if ok {
		return w, nil
	}
	w, err := syncgroup.NewWriter(ctx, files, key, rand.Reader, g.DeviceID, g.DeviceName, syncGroupPlatform, b.syncGroupNow)
	if err != nil {
		return nil, err
	}
	b.sg.mu.Lock()
	b.sg.w, b.sg.wDev = w, g.DeviceID
	b.sg.mu.Unlock()
	return w, nil
}

// index reads the cases and the accounts' tags.
func (x *syncRound) index(ctx context.Context) error {
	tags, err := x.b.syncAccountTags(ctx, x.key)
	if err != nil {
		return err
	}
	x.tags = tags
	x.byTagID = make(map[string]string, len(tags))
	for id, tag := range tags {
		x.byTagID[tag] = id
	}
	cs, err := x.b.store.BoardSyncCases(ctx)
	if err != nil {
		return err
	}
	x.cases, x.byTag = map[string]store.BoardSyncCase{}, map[string][]syncgroup.LocalCase{}
	for _, c := range cs {
		x.cases[c.ID] = c
		tag := x.tags[c.AccountID]
		if tag == "" {
			continue
		}
		lc := syncgroup.LocalCase{ID: c.ID, Account: tag}
		if issue, ok := strings.CutPrefix(c.ThreadID, "jira:"); ok {
			lc.IssueID = issue
		} else {
			lc.MessageIDs = c.MessageIDs
		}
		x.byTag[tag] = append(x.byTag[tag], lc)
	}
	return nil
}

// caseKey names a case of this instance for the others.
func (x *syncRound) caseKey(caseID string) (*syncgroup.CaseKey, bool) {
	c, ok := x.cases[caseID]
	tag := x.tags[c.AccountID]
	if !ok || tag == "" {
		return nil, false
	}
	k := &syncgroup.CaseKey{Account: tag}
	if issue, ok := strings.CutPrefix(c.ThreadID, "jira:"); ok {
		k.IssueID = issue
		return k, issue != ""
	}
	for _, m := range c.MessageIDs {
		if m = syncgroup.NormalizeMessageID(m); m != "" && len(k.MessageIDs) < syncgroup.MaxCaseMessageIDs {
			k.MessageIDs = append(k.MessageIDs, m)
		}
	}
	return k, len(k.MessageIDs) > 0
}

// keyFor is the case key of a record's ops; a run and a setting have
// none.
func (x *syncRound) keyFor(kind, entity string) (*syncgroup.CaseKey, bool) {
	if kind == store.SyncKindBoardRun || kind == store.SyncKindSettings || kind == store.SyncKindTask {
		return nil, true
	}
	return x.caseKey(entity)
}

// localValue is the current value of a record here; false when there is
// nothing to publish (an annotation that is stale or none).
func (x *syncRound) localValue(ctx context.Context, kind, caseID, grp string) (json.RawMessage, bool, error) {
	switch kind {
	case store.SyncKindSettings:
		return x.localSetting(ctx, caseID)
	case store.SyncKindBoardRun:
		return x.localRun(ctx, caseID)
	case store.SyncKindTask:
		return x.localTask(ctx, caseID, grp, x.changed)
	case store.SyncKindBoardTask:
		return x.localBoardTask(ctx, caseID, grp)
	case store.SyncKindBoardCommitment:
		return x.localCommitment(ctx, caseID, grp)
	case store.SyncKindBoardVerdict:
		v, ok, err := x.b.store.BoardOwnVerdict(ctx, caseID)
		if err != nil || !ok {
			return nil, false, err
		}
		raw, err := json.Marshal(syncVerdictValue{Inputs: syncMessageIDs(v.Inputs), Newest: v.Newest.UTC(), State: v.State, Reason: v.Reason})
		return raw, err == nil, err
	}
	c, err := x.b.store.GetBoardCase(ctx, caseID)
	if err != nil {
		return nil, false, err
	}
	var v any
	switch kind {
	case store.SyncKindBoardState:
		v = syncStateValue{State: c.UserState}
	case store.SyncKindBoardDone:
		v = syncDoneValue{Done: !c.DoneAt.IsZero()}
	case store.SyncKindBoardRemind:
		v = syncRemindValue{Until: c.RemindAt.UTC()}
	case store.SyncKindBoardAnnotation:
		a := c.Annotation
		if a == nil || a.Stale {
			return nil, false, nil
		}
		key, _, err := x.b.store.BoardCaseCounted(ctx, caseID)
		if err != nil {
			return nil, false, err
		}
		if key != a.InputKey {
			return nil, false, nil
		}
		inputs, newest, err := x.b.store.BoardAnnotationInputs(ctx, caseID)
		if err != nil {
			return nil, false, err
		}
		av := syncAnnotationValue{Inputs: syncMessageIDs(inputs), State: a.State, Title: a.Title, Summary: a.Summary,
			Why: a.Why, Tasks: a.Tasks, Source: a.Source, At: a.At.UTC(), Newest: newest.UTC()}
		if a.Due != nil {
			d := &syncDueValue{At: a.Due.At.UTC(), AllDay: a.Due.AllDay, Starts: a.Due.Starts, Quote: a.Due.Quote}
			if a.Due.MessageID != "" {
				rfc, err := x.b.store.MessageRFCID(ctx, a.Due.MessageID)
				if err == nil {
					d.MessageID = syncgroup.NormalizeMessageID(rfc)
				}
			}
			av.Due = d
		}
		v = av
	case store.SyncKindBoardEvent:
		a := c.Annotation
		if a == nil || a.Stale || a.Due == nil || a.Due.EventID == "" {
			return nil, false, nil
		}
		uid, err := x.b.store.CalEventUID(ctx, a.Due.EventID)
		if errors.Is(err, store.ErrNotFound) || (err == nil && uid == "") {
			return nil, false, nil
		}
		if err != nil {
			return nil, false, err
		}
		v = syncEventValue{UID: uid, Due: a.Due.At.UTC()}
	default:
		return nil, false, nil
	}
	raw, err := json.Marshal(v)
	if err != nil {
		return nil, false, err
	}
	return raw, true, nil
}

// localRun is an ended run of this instance's.
func (x *syncRound) localRun(ctx context.Context, id string) (json.RawMessage, bool, error) {
	r, err := x.b.store.GetBoardRun(ctx, id)
	if err != nil {
		return nil, false, err
	}
	if r.EndedAt.IsZero() || r.Trigger == api.TriggerExternal {
		return nil, false, nil
	}
	raw, err := json.Marshal(syncRunValue{Trigger: r.Trigger, Started: r.StartedAt.UTC(), Ended: r.EndedAt.UTC(),
		Annotated: r.Annotated, Usage: r.Usage})
	return raw, err == nil, err
}

// localCommitment is the commitment of the case the group names.
func (x *syncRound) localCommitment(ctx context.Context, caseID, grp string) (json.RawMessage, bool, error) {
	ks, err := x.b.store.BoardCommitments(ctx, caseID)
	if err != nil {
		return nil, false, err
	}
	for _, k := range ks {
		rfc, err := x.b.store.MessageRFCID(ctx, k.MessageID)
		if err != nil || store.SyncCommitmentGroup(rfc, k.Quote) != grp {
			continue
		}
		raw, err := json.Marshal(syncCommitmentValue{MessageID: syncgroup.NormalizeMessageID(rfc), Quote: k.Quote,
			Text: k.Text, Due: k.Due.UTC(), State: k.State})
		return raw, err == nil, err
	}
	return nil, false, nil
}

// syncMessageIDs normalises, de-duplicates and sorts Message-IDs.
func syncMessageIDs(ids []string) []string {
	out := make([]string, 0, len(ids))
	for _, m := range ids {
		if m = syncgroup.NormalizeMessageID(m); m != "" {
			out = append(out, m)
		}
	}
	sort.Strings(out)
	return slices.Compact(out)
}

func readEntry(r store.SyncRecord) syncgroup.Entry {
	var e syncgroup.Entry
	if r.Entry != "" {
		_ = json.Unmarshal([]byte(r.Entry), &e)
	}
	return e
}

// published is what an op written in publish settles here.
type published struct {
	entry    syncgroup.Entry
	dirty    *store.SyncDirty
	conflict string
}

// publish writes this instance's changes to its journal.
func (x *syncRound) publish(ctx context.Context, w *syncgroup.Writer) error {
	st := x.b.store
	var ops []syncgroup.Op
	var pubs []published
	pending := map[string]bool{} // records with a conflict to decide
	conflicts, err := st.SyncConflicts(ctx)
	if err != nil {
		return err
	}
	for _, c := range conflicts {
		rk := c.Kind + "|" + c.Entity + "|" + c.Group
		if c.Choice == "" && syncGroupWins(c.Kind, c.Entity) {
			// of before these were the group's to decide: no question
			c.Choice = x.groupChoice(ctx, c)
		}
		if c.Choice == "" || !syncScopeOn(x.scopes, c.Kind) {
			// undecided, or of a scope this instance does not share now
			pending[rk] = true
			continue
		}
		var other syncgroup.Op
		if err := json.Unmarshal([]byte(c.Op), &other); err != nil {
			_ = st.DeleteSyncConflict(ctx, c.ID)
			continue
		}
		ck, ok := x.keyFor(c.Kind, c.Entity)
		if !ok {
			_ = st.DeleteSyncConflict(ctx, c.ID)
			continue
		}
		rec, err := st.GetSyncRecord(ctx, c.Kind, c.Entity, c.Group)
		if err != nil {
			return err
		}
		entry := readEntry(rec)
		value := other.Value
		if c.Choice == "remote" {
			if _, err := x.applyValue(ctx, other.Kind, c.Entity, other); err != nil {
				return err
			}
		} else {
			v, ok, err := x.localValue(ctx, c.Kind, c.Entity, c.Group)
			if err != nil && !errors.Is(err, store.ErrNotFound) {
				return err
			}
			if ok {
				value = v
			}
		}
		op := syncgroup.Resolve(entry, other, x.clock.Now(), value)
		op.Kind, op.Entity, op.Group, op.Case = c.Kind, c.Entity, c.Group, ck
		ops, pubs = append(ops, op), append(pubs, published{entry: entry, conflict: c.ID})
		pending[rk] = true // its dirty row goes with the resolution
	}
	dirty, err := st.SyncDirtyRecords(ctx)
	if err != nil {
		return err
	}
	for i := range dirty {
		d := dirty[i]
		if pending[d.Kind+"|"+d.Entity+"|"+d.Group] || !syncScopeOn(x.scopes, d.Kind) {
			continue // a scope not shared now: it waits here
		}
		x.changed = d.ChangedAt
		value, ok, err := x.localValue(ctx, d.Kind, d.Entity, d.Group)
		x.changed = time.Time{}
		if errors.Is(err, store.ErrNotFound) {
			ok, err = false, nil
		}
		if err != nil {
			return err
		}
		rec, err := st.GetSyncRecord(ctx, d.Kind, d.Entity, d.Group)
		if err != nil {
			return err
		}
		entry := readEntry(rec)
		if ok && syncGroupWins(d.Kind, d.Entity) {
			if entry.Current.IsZero() && x.g.Initial != "" && !x.pulled {
				continue // a new instance reads the group's value first
			}
			if d.Entity == syncgroup.BoardPrefsKey && !entry.Current.IsZero() {
				hold, v, err := x.keepAssistant(ctx, entry.Value, value, pending)
				if err != nil {
					return err
				}
				if hold {
					continue
				}
				value = v
			}
		}
		ck, keyed := x.keyFor(d.Kind, d.Entity)
		if !ok || !keyed || (!entry.Current.IsZero() && sameJSON(entry.Value, value) && !syncPublishSame(d.Kind)) {
			if err := st.ClearSyncDirty(ctx, d); err != nil {
				return err
			}
			continue
		}
		op := syncgroup.Local(entry, x.clock.Now(), value)
		op.Kind, op.Entity, op.Group, op.Case = d.Kind, d.Entity, d.Group, ck
		ops, pubs = append(ops, op), append(pubs, published{entry: entry, dirty: &d})
	}
	if len(ops) == 0 {
		return nil
	}
	written, err := w.Append(ctx, ops)
	if err != nil {
		return err
	}
	for i, op := range written {
		p := pubs[i]
		raw, _ := json.Marshal(p.entry.With(op))
		own, _ := json.Marshal(op)
		if err := st.PutSyncRecord(ctx, store.SyncRecord{Kind: op.Kind, Entity: op.Entity, Group: op.Group,
			Entry: string(raw), OwnOp: string(own)}); err != nil {
			return err
		}
		if p.dirty != nil {
			if err := st.ClearSyncDirty(ctx, *p.dirty); err != nil {
				return err
			}
		}
		if p.conflict != "" {
			if err := st.DeleteSyncConflict(ctx, p.conflict); err != nil {
				return err
			}
			// a change made here meanwhile went out with the resolution
			for _, d := range dirty {
				if d.Kind == op.Kind && d.Entity == op.Entity && d.Group == op.Group {
					_ = st.ClearSyncDirty(ctx, d)
				}
			}
		}
	}
	return nil
}

// incoming is another instance's op to apply, and whether it waited.
type incoming struct {
	op     syncgroup.Op
	waited bool
	again  bool // a task's group tried a second time in the round
}

// pull reads and applies the other instances' ops, returning how many
// of each this instance has applied.
func (x *syncRound) pull(ctx context.Context, files syncgroup.Files, ids []string) (map[string]uint64, error) {
	st := x.b.store
	now := x.b.syncGroupNow()
	peers, err := st.SyncPeers(ctx)
	if err != nil {
		return nil, err
	}
	known := map[string]store.SyncPeer{}
	for _, p := range peers {
		known[p.DeviceID] = p
	}
	var in []incoming
	waiting, err := st.SyncPendingOps(ctx)
	if err != nil {
		return nil, err
	}
	for _, p := range waiting {
		var op syncgroup.Op
		// a task's ops wait for the account of its mail however long
		// (createTask); the others are dropped after syncGroupPendingTTL
		if json.Unmarshal([]byte(p.Op), &op) != nil || (op.Kind != store.SyncKindTask && now.Sub(p.ReceivedAt) > syncGroupPendingTTL) {
			_ = st.DeleteSyncPending(ctx, p.DeviceID, p.Seq)
			continue
		}
		in = append(in, incoming{op: op, waited: true})
	}
	seen := map[string]uint64{}
	var next []store.SyncPeer
	listed := map[string]bool{}
	for _, d := range ids {
		if d == x.g.DeviceID {
			continue
		}
		listed[d] = true
		h, err := syncgroup.ReadHead(ctx, files, x.key, d)
		if syncgroup.IsMissing(err) {
			continue
		}
		if err != nil {
			return nil, err
		}
		p := known[d]
		var prev syncgroup.Head
		if p.Head != "" {
			_ = json.Unmarshal([]byte(p.Head), &prev)
		}
		if err := syncgroup.CheckProgress(prev, h); err != nil {
			return nil, err
		}
		if h.LastSeq > p.Applied {
			ops, err := syncgroup.ReadOps(ctx, files, x.key, h, p.Applied, now)
			if err != nil {
				return nil, err
			}
			for _, op := range ops {
				in = append(in, incoming{op: op})
			}
		}
		raw, _ := json.Marshal(h)
		next = append(next, store.SyncPeer{DeviceID: d, Name: h.Name, Platform: h.Platform, Head: string(raw),
			Applied: h.LastSeq, LastSeen: h.Written})
		seen[d] = h.LastSeq
	}
	sort.SliceStable(in, func(i, j int) bool { return in[j].op.HLC.After(in[i].op.HLC) })
	// A new task's groups go out in one batch with its text last: a group
	// that waited for the text is tried again once the batch was read.
	var again []incoming
	for _, o := range in {
		if o.op.Kind == store.SyncKindTask {
			o.again = true
			again = append(again, o)
		}
	}
	in = append(in, again...)
	tried := map[string]bool{} // device and seq of the ops applied
	for _, o := range in {
		id := o.op.HLC.Device + "/" + strconv.FormatUint(o.op.Seq, 10)
		if tried[id] {
			continue
		}
		x.clock.Observe(o.op.HLC)
		out, err := x.apply(ctx, o.op)
		if err != nil {
			return nil, err
		}
		if out == syncWaiting && o.op.Kind == store.SyncKindTask && !o.again {
			continue // its second try decides
		}
		tried[id] = true
		switch {
		case o.waited && out != syncWaiting:
			err = st.DeleteSyncPending(ctx, o.op.HLC.Device, o.op.Seq)
		case !o.waited && out == syncWaiting:
			raw, _ := json.Marshal(o.op)
			err = st.AddSyncPending(ctx, store.SyncPending{DeviceID: o.op.HLC.Device, Seq: o.op.Seq, Op: string(raw), ReceivedAt: now})
		}
		if err != nil {
			return nil, err
		}
	}
	for _, p := range next {
		if err := st.PutSyncPeer(ctx, p); err != nil {
			return nil, err
		}
	}
	for d := range known {
		if !listed[d] {
			_ = st.DeleteSyncPeer(ctx, d)
		}
	}
	return seen, nil
}

// apply decides and applies one op of another instance.
func (x *syncRound) apply(ctx context.Context, op syncgroup.Op) (syncOutcome, error) {
	st := x.b.store
	if !syncKnownKind(op.Kind) || !syncGroupFits(op.Kind, op.Group) || !syncScopeOn(x.scopes, op.Kind) {
		return syncIgnored, nil
	}
	if op.Kind == store.SyncKindBoardRun {
		return x.applyRun(ctx, op)
	}
	var caseID string // the record's entity: a case, or a setting's key
	if op.Kind == store.SyncKindSettings {
		// a value the table does not allow is dropped before anything
		if _, _, _, ok := syncgroup.FromWire(op.Entity, op.Value, x.mapper(ctx)); !ok || op.Case != nil {
			return syncIgnored, nil
		}
		caseID = op.Entity
	} else if op.Kind == store.SyncKindTask {
		// a task keeps its id on every instance
		if !store.IsLocalTaskID(op.Entity) || op.Case != nil {
			return syncIgnored, nil
		}
		caseID = op.Entity
	} else {
		if op.Case == nil {
			return syncIgnored, nil
		}
		var ok bool
		if caseID, ok = syncgroup.Match(*op.Case, x.byTag[op.Case.Account]); !ok {
			// No case here. Its mail deleted here (every message of the
			// key in the trash or junk: the user trashed it, the case went
			// with it) never makes one: the op is settled, not waiting.
			if acct := x.byTagID[op.Case.Account]; acct != "" && op.Case.IssueID == "" {
				gone, err := st.MessagesDeletedHere(ctx, acct, op.Case.MessageIDs)
				if err != nil {
					return 0, err
				}
				if gone {
					return syncIgnored, nil
				}
			}
			return syncWaiting, nil
		}
	}
	rec, err := st.GetSyncRecord(ctx, op.Kind, caseID, op.Group)
	if err != nil {
		return 0, err
	}
	entry := readEntry(rec)
	policy, wins := syncPolicy(op.Kind), syncGroupWins(op.Kind, caseID)
	if wins {
		policy = syncgroup.Newest
		if len(op.Parents) == 0 && len(entry.History) > 0 {
			// an instance's first word on what the group has decided
			// since: a new instance takes the group's, never the reverse
			return syncIgnored, nil
		}
	}
	dirty, err := st.IsSyncDirty(ctx, op.Kind, caseID, op.Group)
	if err != nil {
		return 0, err
	}
	// take: what the group decides and this instance never exchanged with
	// it is the group's, whatever this instance holds.
	take := wins && dirty && entry.Current.IsZero()
	if dirty && !take {
		// changed here since the publish: decided against that next round
		return syncWaiting, nil
	}
	decision := syncgroup.Decide(entry, op, policy)
	if op.Kind == store.SyncKindTask && syncgroup.Concurrent(entry, op) {
		// a task goes by the newest change, not the newest publish
		decision = syncgroup.Ignore
		if taskNewer(op.Value, op.HLC, entry.Value, entry.Current) {
			decision = syncgroup.Apply
		}
	}
	switch decision {
	case syncgroup.Ignore:
		return syncIgnored, nil
	case syncgroup.Conflict:
		raw, _ := json.Marshal(op)
		id := make([]byte, 8)
		_, _ = rand.Read(id)
		c := store.SyncConflictRow{ID: "sc_" + hex.EncodeToString(id), Kind: op.Kind, Entity: caseID, Group: op.Group,
			Op: string(raw), CreatedAt: x.b.syncGroupNow()}
		if err := st.PutSyncConflict(ctx, c); err != nil {
			return 0, err
		}
		// The first round's choice settles only this instance's own
		// version against the group's; two other instances' versions
		// are the user's to decide.
		var choice string
		if entry.Current.Device == x.g.DeviceID {
			switch api.SyncGroupInitial(x.g.Initial) {
			case api.SyncGroupTakeGroup:
				choice = "remote"
			case api.SyncGroupKeepLocal:
				choice = "local"
			}
		}
		if choice != "" {
			stored, err := st.SyncConflictOf(ctx, op.Kind, caseID, op.Group)
			if err == nil {
				err = st.ChooseSyncConflict(ctx, stored.ID, choice)
			}
			if err != nil {
				return 0, err
			}
			x.chose = true
		}
		return syncConflicted, nil
	}
	applied, err := x.applyValue(ctx, op.Kind, caseID, op)
	if err != nil {
		return 0, err
	}
	if !applied.done && applied.wait {
		return syncWaiting, nil
	}
	if take {
		if err := st.DropSyncDirty(ctx, op.Kind, caseID, op.Group); err != nil {
			return 0, err
		}
	}
	raw, _ := json.Marshal(entry.With(op))
	if err := st.PutSyncRecord(ctx, store.SyncRecord{Kind: op.Kind, Entity: caseID, Group: op.Group, Entry: string(raw)}); err != nil {
		return 0, err
	}
	if c, err := st.SyncConflictOf(ctx, op.Kind, caseID, op.Group); err == nil {
		var other syncgroup.Op
		if json.Unmarshal([]byte(c.Op), &other) != nil || syncgroup.Settles(op, other.HLC) {
			_ = st.DeleteSyncConflict(ctx, c.ID)
		}
	}
	if !applied.done {
		return syncIgnored, nil
	}
	return syncApplied, nil
}

type applyResult struct {
	done bool // the board changed
	wait bool // not yet: try again later
}

// applyValue writes another instance's value of a record to the case.
func (x *syncRound) applyValue(ctx context.Context, kind, caseID string, op syncgroup.Op) (applyResult, error) {
	st := x.b.store
	sctx := store.FromSync(ctx)
	at := time.UnixMilli(op.HLC.Wall).UTC()
	var c store.BoardCase
	var err error
	switch kind {
	case store.SyncKindSettings:
		return x.applySetting(ctx, caseID, op)
	case store.SyncKindTask:
		return x.applyTask(ctx, caseID, op)
	case store.SyncKindBoardTask:
		return x.applyBoardTask(ctx, caseID, op)
	case store.SyncKindBoardState:
		var v syncStateValue
		if json.Unmarshal(op.Value, &v) != nil || (v.State != "" && !v.State.Valid()) {
			return applyResult{}, nil
		}
		c, err = st.SetBoardUserState(sctx, caseID, v.State, at)
	case store.SyncKindBoardDone:
		var v syncDoneValue
		if json.Unmarshal(op.Value, &v) != nil {
			return applyResult{}, nil
		}
		c, err = st.SetBoardDone(sctx, caseID, v.Done, at)
	case store.SyncKindBoardRemind:
		var v syncRemindValue
		if json.Unmarshal(op.Value, &v) != nil {
			return applyResult{}, nil
		}
		c, err = st.SetBoardRemind(sctx, caseID, v.Until)
	case store.SyncKindBoardAnnotation:
		return x.applyAnnotation(ctx, caseID, op.Value)
	case store.SyncKindBoardCommitment:
		return x.applyCommitment(ctx, caseID, op.Group, op.Value)
	case store.SyncKindBoardVerdict:
		var v syncVerdictValue
		if json.Unmarshal(op.Value, &v) != nil || !v.State.Valid() || !syncReasonFits(v.Reason) {
			return applyResult{}, nil
		}
		// not under FromSync: a verdict that does not cover the mail here
		// marks this instance's own to go out
		var changed bool
		c, changed, err = st.AdoptBoardVerdict(ctx, caseID, store.BoardSharedVerdict{State: v.State, Reason: v.Reason,
			Inputs: syncMessageIDs(v.Inputs), Newest: v.Newest})
		if err == nil && !changed {
			return applyResult{}, nil
		}
	case store.SyncKindBoardEvent:
		var v syncEventValue
		if json.Unmarshal(op.Value, &v) != nil || v.UID == "" || len(v.UID) > syncMaxUIDBytes {
			return applyResult{}, nil
		}
		cur, err := st.GetBoardCase(ctx, caseID)
		if err != nil {
			return applyResult{wait: true}, nil
		}
		a := cur.Annotation
		if a == nil || a.Stale || a.Due == nil || !a.Due.At.Equal(v.Due) {
			return applyResult{wait: true}, nil // its deadline has not arrived here
		}
		eventID, err := st.CalEventByUID(ctx, v.UID)
		if errors.Is(err, store.ErrNotFound) {
			return applyResult{wait: true}, nil // the calendar has not synced it here
		}
		if err != nil {
			return applyResult{}, err
		}
		if a.Due.EventID == eventID {
			return applyResult{}, nil
		}
		c, err = st.LinkBoardEvent(sctx, caseID, eventID)
		if errors.Is(err, store.ErrBoardNoDeadline) {
			return applyResult{wait: true}, nil
		}
	default:
		return applyResult{}, nil
	}
	if errors.Is(err, store.ErrNotFound) {
		return applyResult{wait: true}, nil
	}
	if err != nil {
		return applyResult{}, err
	}
	x.touched[c.AccountID] = true
	x.b.boardMarkDirty(ctx, c)
	return applyResult{done: true}, nil
}

// applyAnnotation takes another instance's annotation when it is of the
// same members that count here; of fewer (this instance has newer mail)
// it is stale and dropped; else it waits for the mail.
func (x *syncRound) applyAnnotation(ctx context.Context, caseID string, raw json.RawMessage) (applyResult, error) {
	st := x.b.store
	var v syncAnnotationValue
	if json.Unmarshal(raw, &v) != nil || (v.State != "" && !v.State.Valid()) {
		return applyResult{}, nil
	}
	theirs := syncMessageIDs(v.Inputs)
	key, covered, err := st.BoardCaseCovered(ctx, caseID, theirs, v.Newest)
	if errors.Is(err, store.ErrNotFound) {
		return applyResult{wait: true}, nil
	}
	if err != nil {
		return applyResult{}, err
	}
	if !covered {
		return applyResult{}, nil // a message arrived here since: stale here
	}
	// As board.annotate checks an assistant's: an annotation over a limit
	// is dropped, a deadline whose quote is not in its message here is
	// left out.
	in := store.BoardAnnotationInput{CaseID: caseID, InputKey: key, State: v.State, Now: v.At, Inputs: theirs, InputsNewest: v.Newest}
	var fits [5]bool
	in.Title, fits[0] = board.CleanLine(v.Title, api.MaxBoardTitleBytes)
	in.Why, fits[1] = board.CleanLine(v.Why, api.MaxBoardWhyBytes)
	in.Summary, fits[2] = board.CleanBlock(v.Summary, api.MaxBoardSummaryBytes)
	in.Tasks, fits[3] = board.CleanTasks(v.Tasks)
	in.Source, fits[4] = board.CleanLine(v.Source, api.MaxBoardSourceBytes)
	for _, f := range fits {
		if !f {
			return applyResult{}, nil
		}
	}
	if in.Now.IsZero() || in.Now.After(x.b.syncGroupNow()) {
		in.Now = x.b.syncGroupNow()
	}
	if due, ok := x.syncDue(ctx, caseID, v.Due); ok {
		in.Due = due
	}
	c, _, err := st.AnnotateBoardCase(store.FromSync(ctx), in)
	switch {
	case errors.Is(err, store.ErrBoardConflict), errors.Is(err, store.ErrNotFound):
		return applyResult{wait: true}, nil
	case err != nil:
		return applyResult{}, err
	}
	x.touched[c.AccountID] = true
	x.b.boardMarkDirty(ctx, c)
	return applyResult{done: true}, nil
}

// syncDue is another instance's deadline when it holds here: its message
// is a counted member, its quote is in that message's text and its time
// within the range board.annotate allows.
func (x *syncRound) syncDue(ctx context.Context, caseID string, d *syncDueValue) (*store.BoardDue, bool) {
	st := x.b.store
	if d == nil || d.At.IsZero() || d.MessageID == "" {
		return nil, false
	}
	quote, ok := board.CleanQuote(d.Quote)
	if !ok {
		return nil, false
	}
	id, err := st.BoardCaseMessageByRFC(ctx, caseID, d.MessageID)
	if err != nil {
		return nil, false
	}
	c, err := st.GetBoardCase(ctx, caseID)
	if err != nil {
		return nil, false
	}
	if counts, _, err := st.BoardMemberOf(ctx, caseID, id); err != nil || !counts {
		return nil, false
	}
	m, err := st.GetMessage(ctx, c.AccountID, id)
	if err != nil {
		return nil, false
	}
	arrived := board.Arrival(board.Member{Date: m.Date, InternalDate: m.InternalDate, StoredAt: m.CreatedAt}, x.b.boardNow())
	if !board.DueInRange(d.At, arrived) {
		return nil, false
	}
	text, _, _, err := st.GetMessageText(ctx, c.AccountID, id)
	if err != nil || !board.QuoteIn(text, d.Quote) {
		return nil, false
	}
	due := &store.BoardDue{At: d.At.UTC(), Quote: quote, MessageID: id, AllDay: d.AllDay, Starts: d.Starts && !d.AllDay}
	if d.AllDay && !due.At.Equal(due.At.Truncate(24*time.Hour).Add(12*time.Hour)) {
		return nil, false
	}
	return due, true
}

// applyCommitment takes another instance's commitment when its message
// is here, the user's and counting, and its quote is in the message's own
// text, as board.commit checks the assistant's; a tick (done, or open
// again after done) follows. A commitment the rules closed here stays so.
func (x *syncRound) applyCommitment(ctx context.Context, caseID, grp string, raw json.RawMessage) (applyResult, error) {
	st := x.b.store
	var v syncCommitmentValue
	if json.Unmarshal(raw, &v) != nil {
		return applyResult{}, nil
	}
	text, fits := board.CleanLine(v.Text, api.MaxBoardCommitmentTextBytes)
	quote, ok := board.CleanQuote(v.Quote)
	if text == "" || !fits || !ok || quote != v.Quote || store.SyncCommitmentGroup(v.MessageID, quote) != grp {
		return applyResult{}, nil
	}
	msg, err := st.BoardCaseMessageByRFC(ctx, caseID, v.MessageID)
	if errors.Is(err, store.ErrNotFound) {
		return applyResult{wait: true}, nil
	}
	if err != nil {
		return applyResult{}, err
	}
	var k *store.BoardCommitment
	ks, err := st.BoardCommitments(ctx, caseID)
	if err != nil {
		return applyResult{}, err
	}
	for i := range ks {
		if ks[i].MessageID == msg && board.SameCommitment(ks[i].Quote, quote) {
			k = &ks[i]
			break
		}
	}
	c, err := st.GetBoardCase(ctx, caseID)
	if err != nil {
		return applyResult{wait: true}, nil
	}
	changed := false
	if k == nil {
		counts, mine, err := st.BoardMemberOf(ctx, caseID, msg)
		if err != nil {
			return applyResult{}, err
		}
		if !mine {
			return applyResult{}, nil // never the user's promise
		}
		if !counts {
			return applyResult{wait: true}, nil
		}
		body, _, _, err := st.GetMessageText(ctx, c.AccountID, msg)
		if err != nil && !errors.Is(err, store.ErrNotFound) {
			return applyResult{}, err
		}
		member := board.Member{Text: body}
		member.OwnText, member.OwnTextSet = x.b.boardOwnText(ctx, c.AccountID, msg)
		if !board.QuoteInOwnText(member, quote) {
			return applyResult{}, nil
		}
		key, _, err := st.BoardCaseCounted(ctx, caseID)
		if err != nil {
			return applyResult{wait: true}, nil
		}
		in := store.BoardCommitmentInput{CaseID: caseID, InputKey: key, MessageID: msg, Text: text, Quote: quote,
			Now: x.b.syncGroupNow(), SameQuote: board.SameCommitment}
		if !v.Due.IsZero() {
			m, err := st.GetMessage(ctx, c.AccountID, msg)
			if err == nil && board.DueInRange(v.Due, board.Arrival(board.Member{Date: m.Date, InternalDate: m.InternalDate,
				StoredAt: m.CreatedAt}, x.b.boardNow())) {
				in.Due = v.Due.UTC()
			}
		}
		added, _, err := st.AddBoardCommitment(store.FromSync(ctx), in)
		switch {
		case errors.Is(err, store.ErrBoardConflict), errors.Is(err, store.ErrBoardNotMine), errors.Is(err, store.ErrNotFound):
			return applyResult{wait: true}, nil
		case err != nil:
			return applyResult{}, err
		}
		k, changed = &added, true
	}
	switch {
	case v.State == api.CommitmentDone && k.State != api.CommitmentDone:
		if _, err := st.SetBoardCommitment(store.FromSync(ctx), k.ID, true, x.b.syncGroupNow()); err != nil {
			return applyResult{}, err
		}
		changed = true
	case v.State == api.CommitmentOpen && k.State == api.CommitmentDone:
		if _, err := st.SetBoardCommitment(store.FromSync(ctx), k.ID, false, x.b.syncGroupNow()); err != nil {
			return applyResult{}, err
		}
		changed = true
	}
	if !changed {
		return applyResult{}, nil
	}
	x.touched[c.AccountID] = true
	x.b.boardMarkDirty(ctx, c)
	return applyResult{done: true}, nil
}

// applyRun keeps another instance's ended run for the group's cap and
// usage (not a run of this instance's: nothing in board_runs).
func (x *syncRound) applyRun(ctx context.Context, op syncgroup.Op) (syncOutcome, error) {
	st := x.b.store
	var v syncRunValue
	if json.Unmarshal(op.Value, &v) != nil || (v.Trigger != api.TriggerManual && v.Trigger != api.TriggerAuto) ||
		v.Annotated < 0 || v.Annotated > syncMaxRunCases || (v.Usage != nil && !v.Usage.Valid()) ||
		v.Ended.Before(v.Started) || x.b.syncGroupNow().Sub(v.Ended) > syncRunMax {
		return syncIgnored, nil
	}
	entity := op.HLC.Device + "/" + op.Entity
	if len(entity) > syncgroup.MaxNameBytes {
		return syncIgnored, nil
	}
	rec, err := st.GetSyncRecord(ctx, op.Kind, entity, op.Group)
	if err != nil {
		return 0, err
	}
	entry := readEntry(rec)
	if syncgroup.Decide(entry, op, syncgroup.Newest) != syncgroup.Apply {
		return syncIgnored, nil
	}
	raw, _ := json.Marshal(entry.With(op))
	if err := st.PutSyncRecord(ctx, store.SyncRecord{Kind: op.Kind, Entity: entity, Group: op.Group, Entry: string(raw)}); err != nil {
		return 0, err
	}
	x.runs = true
	return syncApplied, nil
}

// pruneRuns drops the run records past syncRunMax.
func (x *syncRound) pruneRuns(ctx context.Context) error {
	recs, err := x.b.store.SyncRecordsOfKind(ctx, store.SyncKindBoardRun)
	if err != nil {
		return err
	}
	now := x.b.syncGroupNow()
	for _, r := range recs {
		var v syncRunValue
		e := readEntry(r)
		if json.Unmarshal(e.Value, &v) != nil || now.Sub(v.Ended) > syncRunMax {
			if err := x.b.store.DeleteSyncRecord(ctx, r.Kind, r.Entity, r.Group); err != nil {
				return err
			}
		}
	}
	return nil
}

// syncGroupWins: the board's preferences and the consents are the
// group's to decide, with no question: the newest value is in force on
// every instance and a new instance takes the group's
// (docs/plans/instance-sync.md §4).
func syncGroupWins(kind, entity string) bool {
	if kind != store.SyncKindSettings {
		return false
	}
	switch entity {
	case syncgroup.BoardPrefsKey, syncKeyAssistantConsent, syncKeyBoardConsent, syncKeyChatGPTConsent, syncKeyBoardChatGPTConsent:
		return true
	}
	return false
}

const (
	syncKeyAssistantConsent    = "assistant-consent"
	syncKeyBoardConsent        = "board-triage-consent"
	syncKeyChatGPTConsent      = "assistant-chatgpt-consent-version"
	syncKeyBoardChatGPTConsent = "board-triage-chatgpt-consent-version"

	// syncAssistantRepair is how often the round turns the board's
	// assistant preference back on (keepAssistant).
	syncAssistantRepair = 10 * time.Minute
)

// syncReasonFits: a rule's reason code as the rules write them.
func syncReasonFits(r api.BoardReason) bool {
	if r == "" || r == api.BoardReasonKept || len(r) > 64 {
		return false
	}
	for _, c := range string(r) {
		if (c < 'a' || c > 'z') && (c < 'A' || c > 'Z') && (c < '0' || c > '9') && c != '.' {
			return false
		}
	}
	return true
}

// groupChoice settles a conflict of a record the group decides: the first
// word of an instance never beats what the group built since, and this
// instance's own first word gives way to it; otherwise the newer.
func (x *syncRound) groupChoice(ctx context.Context, c store.SyncConflictRow) string {
	var other syncgroup.Op
	if json.Unmarshal([]byte(c.Op), &other) != nil {
		return "local"
	}
	rec, err := x.b.store.GetSyncRecord(ctx, c.Kind, c.Entity, c.Group)
	if err != nil {
		return ""
	}
	entry := readEntry(rec)
	var own syncgroup.Op
	ownFirst := entry.Current.Device == x.g.DeviceID && len(entry.History) == 0 &&
		(rec.OwnOp == "" || (json.Unmarshal([]byte(rec.OwnOp), &own) == nil && len(own.Parents) == 0))
	switch {
	case len(other.Parents) == 0 && !ownFirst:
		return "local"
	case ownFirst && len(other.Parents) > 0:
		return "remote"
	case other.HLC.After(entry.Current):
		return "remote"
	}
	return "local"
}

// keepAssistant guards the board's assistant preference of the group. A
// client turns it off in its daemon whenever its own store holds no
// consent for the board, which on an instance new to the group is only
// the time until the group's consent reaches the client. So the
// preference goes off for the group only with the consent: while this
// instance holds the group's consent (or it is still being decided), a
// local "off" against the group's "on" is not published; the round turns
// it back on here, at most every syncAssistantRepair (a client that never
// takes the consent would otherwise make a round of every answer), and
// between that it waits.
func (x *syncRound) keepAssistant(ctx context.Context, group, local json.RawMessage, pending map[string]bool) (bool, json.RawMessage, error) {
	var g, l struct {
		Assistant bool `json:"assistant"`
	}
	if json.Unmarshal(group, &g) != nil || json.Unmarshal(local, &l) != nil || !g.Assistant || l.Assistant {
		return false, local, nil
	}
	b := x.b
	undecided := pending[store.SyncKindSettings+"|"+syncKeyBoardConsent+"|"+store.SyncSettingsGroup]
	if !undecided && !b.syncBoardConsent(ctx) {
		return false, local, nil // withdrawn: for every instance
	}
	now := b.syncGroupNow()
	b.sg.mu.Lock()
	recent := !b.sg.repaired.IsZero() && now.Sub(b.sg.repaired) < syncAssistantRepair
	if !recent {
		b.sg.repaired = now
	}
	b.sg.mu.Unlock()
	if recent {
		return true, nil, nil
	}
	p, err := b.boardPrefs(ctx)
	if err != nil {
		return false, nil, err
	}
	p.Assistant = true
	if _, _, err := b.putBoardPrefs(ctx, p, true); err != nil {
		return false, nil, err
	}
	b.log.Info("sync group: the board's assistant stays on, as the group has it")
	v, ok, err := x.localSetting(ctx, syncgroup.BoardPrefsKey)
	if err != nil || !ok {
		return true, nil, err
	}
	return false, v, nil
}

// syncBoardConsent reports that this instance's settings hold a consent
// for the board's assistant (of either provider).
func (b *Backend) syncBoardConsent(ctx context.Context) bool {
	b.sg.settings.Lock()
	doc, err := b.syncSettingsDoc(ctx)
	b.sg.settings.Unlock()
	if err != nil {
		return false
	}
	var on bool
	var version int
	_ = json.Unmarshal(doc[syncKeyBoardConsent], &on)
	_ = json.Unmarshal(doc[syncKeyBoardChatGPTConsent], &version)
	return on || version > 0
}

// snapshot compacts this instance's journal from the ops it wrote last.
func (x *syncRound) snapshot(ctx context.Context, w *syncgroup.Writer) error {
	raws, err := x.b.store.SyncOwnOps(ctx)
	if err != nil {
		return err
	}
	var ops []syncgroup.Op
	for _, r := range raws {
		var op syncgroup.Op
		if json.Unmarshal([]byte(r), &op) == nil && op.HLC.Device == x.g.DeviceID {
			ops = append(ops, op)
		}
	}
	return w.Snapshot(ctx, ops)
}

// --- conflicts ----------------------------------------------------------------------

func (s *syncGroupService) Conflicts(ctx context.Context, _ api.SyncGroupConflictsParams) (*api.SyncGroupConflictsResult, error) {
	b := s.b
	if _, err := b.requireSyncGroup(ctx); err != nil {
		return nil, err
	}
	rows, err := b.store.SyncConflicts(ctx)
	if err != nil {
		return nil, api.NewError(api.CodeStorageError, "%v", err)
	}
	peers, _ := b.store.SyncPeers(ctx)
	names := map[string]string{}
	for _, p := range peers {
		names[p.DeviceID] = p.Name
	}
	x := &syncRound{b: b, key: b.sg.getKey()}
	if x.key != nil {
		x.tags, _ = b.syncAccountTags(ctx, x.key)
	}
	out := &api.SyncGroupConflictsResult{Conflicts: []api.SyncConflict{}}
	for _, r := range rows {
		if r.Choice != "" {
			continue
		}
		var op syncgroup.Op
		if json.Unmarshal([]byte(r.Op), &op) != nil {
			continue
		}
		if r.Kind == store.SyncKindSettings {
			c := b.settingConflict(ctx, x, r, op)
			if rec, err := b.store.GetSyncRecord(ctx, r.Kind, r.Entity, r.Group); err == nil {
				if e := readEntry(rec); !e.Current.IsZero() {
					c.Local.At = time.UnixMilli(e.Current.Wall).UTC()
				}
			}
			c.Remote.At = time.UnixMilli(op.HLC.Wall).UTC()
			c.RemoteDevice, c.RemoteName = op.HLC.Device, names[op.HLC.Device]
			out.Conflicts = append(out.Conflicts, c)
			continue
		}
		c, err := b.store.GetBoardCase(ctx, r.Entity)
		if err != nil {
			continue
		}
		local, _, _ := x.localValue(ctx, r.Kind, r.Entity, r.Group)
		rec, _ := b.store.GetSyncRecord(ctx, r.Kind, r.Entity, r.Group)
		lv := syncConflictVersion(r.Kind, local)
		if e := readEntry(rec); !e.Current.IsZero() {
			lv.At = time.UnixMilli(e.Current.Wall).UTC()
		}
		rv := syncConflictVersion(r.Kind, op.Value)
		rv.At = time.UnixMilli(op.HLC.Wall).UTC()
		out.Conflicts = append(out.Conflicts, api.SyncConflict{ID: r.ID, Kind: r.Group, CaseID: api.BoardCaseID(c.ID),
			AccountID: api.AccountID(c.AccountID), Subject: c.Subject, Local: lv, Remote: rv,
			RemoteDevice: op.HLC.Device, RemoteName: names[op.HLC.Device]})
	}
	return out, nil
}

func syncConflictVersion(kind string, raw json.RawMessage) api.SyncConflictVersion {
	var v api.SyncConflictVersion
	switch kind {
	case store.SyncKindBoardState:
		var s syncStateValue
		_ = json.Unmarshal(raw, &s)
		v.State = s.State
	case store.SyncKindBoardDone:
		var d syncDoneValue
		_ = json.Unmarshal(raw, &d)
		v.Done = d.Done
	case store.SyncKindBoardRemind:
		var r syncRemindValue
		_ = json.Unmarshal(raw, &r)
		v.Remind = r.Until
	}
	return v
}

func (s *syncGroupService) Resolve(ctx context.Context, p api.SyncGroupResolveParams) (*api.SyncGroupStatus, error) {
	b := s.b
	g, err := b.requireSyncGroup(ctx)
	if err != nil {
		return nil, err
	}
	if len(p.Choices) > api.MaxSyncGroupChoices {
		return nil, api.NewError(api.CodeInvalidArgument, "too many choices")
	}
	for _, c := range p.Choices {
		if c.Take != "local" && c.Take != "remote" {
			return nil, api.NewError(api.CodeInvalidArgument, "take must be local or remote")
		}
	}
	b.sg.round.Lock()
	for _, c := range p.Choices {
		err := b.store.ChooseSyncConflict(ctx, c.ID, c.Take)
		if errors.Is(err, store.ErrNotFound) {
			continue // settled meanwhile
		}
		if err != nil {
			b.sg.round.Unlock()
			return nil, api.NewError(api.CodeStorageError, "%v", err)
		}
	}
	if p.PreferDevice != "" {
		rows, err := b.store.SyncConflicts(ctx)
		if err != nil {
			b.sg.round.Unlock()
			return nil, api.NewError(api.CodeStorageError, "%v", err)
		}
		for _, r := range rows {
			var op syncgroup.Op
			if r.Choice != "" || json.Unmarshal([]byte(r.Op), &op) != nil {
				continue
			}
			take := ""
			switch {
			case p.PreferDevice == g.DeviceID:
				take = "local"
			case op.HLC.Device == p.PreferDevice:
				take = "remote"
			}
			if take != "" {
				_ = b.store.ChooseSyncConflict(ctx, r.ID, take)
			}
		}
	}
	b.sg.round.Unlock()
	if b.sg.getKey() != nil {
		_ = b.syncGroupRound(ctx) // a failure shows in the status
	} else {
		b.notifySyncGroup(ctx)
	}
	return b.syncGroupStatus(ctx)
}

// metaSyncTasksPublished holds the group whose round published every
// local task once (syncGroupTasksOnce).
const metaSyncTasksPublished = "syncGroup.tasks.published"

// syncGroupTasksOnce marks every local task to publish the first time a
// round of the group shares tasks: creating, joining and turning the
// scope on do so already, but an instance that was in the group before
// its daemon knew tasks would otherwise never publish the tasks it had.
func (b *Backend) syncGroupTasksOnce(ctx context.Context, groupID string, sc api.SyncGroupScopes) error {
	if !sc.TasksOn() {
		return nil
	}
	if v, ok, err := b.store.GetMeta(ctx, metaSyncTasksPublished); err == nil && ok && v == groupID {
		return nil
	}
	if err := b.store.MarkTaskSyncAll(ctx); err != nil {
		return err
	}
	return b.store.SetMeta(ctx, metaSyncTasksPublished, groupID)
}
