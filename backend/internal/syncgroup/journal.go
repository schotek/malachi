// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package syncgroup

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"io"
	"sort"
	"time"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/internal/webstore"
)

// Head is an instance's head file: who it is and where its journal is.
type Head struct {
	Format   int    `json:"format"`
	Device   string `json:"device"`
	Name     string `json:"name"`     // the instance's name, untrusted display text
	Platform string `json:"platform"` // "linux", "macos", "windows", …
	// LastSeq is the newest op of the journal (0: none yet).
	LastSeq  uint64       `json:"lastSeq"`
	Segments []SegmentRef `json:"segments,omitempty"`
	Snapshot *SnapshotRef `json:"snapshot,omitempty"`
	// Seen is the newest op of each other instance this one applied.
	Seen map[string]uint64 `json:"seen,omitempty"`
	// TriagingUntil: this instance runs automatic triage until then;
	// the others do not start theirs meanwhile.
	TriagingUntil time.Time `json:"triagingUntil,omitzero"`
	Written       time.Time `json:"written"`
}

// SegmentRef is a segment of a journal: ops First..Last.
type SegmentRef struct {
	First uint64 `json:"first"`
	Last  uint64 `json:"last"`
}

// SnapshotRef is a snapshot: number N, the compacted ops 1..UpTo.
type SnapshotRef struct {
	N    uint64 `json:"n"`
	UpTo uint64 `json:"upTo"`
}

type segment struct {
	Format int    `json:"format"`
	Device string `json:"device"`
	Ops    []Op   `json:"ops"`
}

type snapshot struct {
	Format int    `json:"format"`
	Device string `json:"device"`
	UpTo   uint64 `json:"upTo"`
	Ops    []Op   `json:"ops"`
}

func (h *Head) check(device string) error {
	bad := func(what string) error { return fmt.Errorf("%w: head of %s: %s", ErrCorrupt, device, what) }
	if h.Format > Format {
		return ErrFormat
	}
	if h.Format != Format || h.Device != device {
		return bad("format or device")
	}
	if len(h.Name) > MaxNameBytes || len(h.Platform) > MaxNameBytes || len(h.Segments) > MaxSegments || len(h.Seen) > MaxDevices {
		return bad("size")
	}
	for id := range h.Seen {
		if !validID(id) {
			return bad("seen")
		}
	}
	// Segments are in order, without overlap, ending at LastSeq, and
	// with the snapshot they cover the journal without a gap.
	next := uint64(1)
	if h.Snapshot != nil {
		if h.Snapshot.N == 0 || h.Snapshot.UpTo == 0 || h.Snapshot.UpTo > h.LastSeq {
			return bad("snapshot")
		}
		next = h.Snapshot.UpTo + 1
	}
	for _, s := range h.Segments {
		if s.First != next || s.Last < s.First || s.Last-s.First >= MaxOpsPerSegment {
			return bad("segments")
		}
		next = s.Last + 1
	}
	if next != h.LastSeq+1 {
		return bad("journal ends elsewhere")
	}
	return nil
}

// CheckProgress reports a head that went back: an older head served
// again (a rollback of the storage) or a journal that lost ops.
func CheckProgress(prev, next Head) error {
	if next.LastSeq < prev.LastSeq {
		return ErrRollback
	}
	return nil
}

// --- reading ----------------------------------------------------------------

// ListDevices is the ids of the group's instances (at most MaxDevices;
// other names in devices/ are ignored).
func ListDevices(ctx context.Context, files Files) ([]string, error) {
	es, _, err := files.List(ctx, devicesDir(), MaxDevices*2)
	if err != nil {
		if webstore.IsNotFound(err) {
			return nil, ErrNoGroup
		}
		return nil, err
	}
	var ids []string
	for _, e := range es {
		if e.Dir && validID(e.Name) && len(ids) < MaxDevices {
			ids = append(ids, e.Name)
		}
	}
	sort.Strings(ids)
	return ids, nil
}

// IsMissing reports a file that is not there: an instance's folder
// without a head yet (skip it), a segment deleted under a reader (read
// the head again).
func IsMissing(err error) bool { return webstore.IsNotFound(err) }

// HeadTag is the ETag of device's head ("" when the server gives none):
// unchanged, nothing new was written.
func HeadTag(ctx context.Context, files Files, device string) (string, error) {
	e, err := files.Stat(ctx, headPath(device))
	if err != nil {
		return "", err
	}
	return e.ETag, nil
}

func getSealed(ctx context.Context, files Files, path string, limit int64) ([]byte, error) {
	var buf bytes.Buffer
	if _, err := files.Get(ctx, path, &buf, limit); err != nil {
		return nil, err
	}
	return buf.Bytes(), nil
}

// ReadHead reads and checks device's head.
func ReadHead(ctx context.Context, files Files, k *Key, device string) (Head, error) {
	if !validID(device) {
		return Head{}, fmt.Errorf("%w: device id", ErrCorrupt)
	}
	b, err := getSealed(ctx, files, headPath(device), MaxHeadSealed)
	if err != nil {
		return Head{}, err
	}
	plain, err := k.Open(device, headPath(device), 0, b, MaxHeadPlain)
	if err != nil {
		return Head{}, err
	}
	var h Head
	if err := json.Unmarshal(plain, &h); err != nil {
		return Head{}, fmt.Errorf("%w: head: %v", ErrCorrupt, err)
	}
	return h, h.check(device)
}

// ReadOps is h's ops after since, in sequence order: from the snapshot
// when the segments no longer reach back to since, then the segments.
// Every op is validated (now: the reader's time).
func ReadOps(ctx context.Context, files Files, k *Key, h Head, since uint64, now time.Time) ([]Op, error) {
	if since >= h.LastSeq {
		return nil, nil
	}
	var out []Op
	from := since // ops ≤ from are had
	segStart := h.LastSeq + 1
	if len(h.Segments) > 0 {
		segStart = h.Segments[0].First
	}
	if segStart > since+1 {
		if h.Snapshot == nil {
			return nil, fmt.Errorf("%w: journal of %s has a gap", ErrCorrupt, h.Device)
		}
		ops, err := readSnapshot(ctx, files, k, h.Device, *h.Snapshot, now)
		if err != nil {
			return nil, err
		}
		for _, o := range ops {
			if o.Seq > since {
				out = append(out, o)
			}
		}
		from = h.Snapshot.UpTo
	}
	for _, s := range h.Segments {
		if s.Last <= from {
			continue
		}
		ops, err := readSegment(ctx, files, k, h.Device, s, now)
		if err != nil {
			return nil, err
		}
		for _, o := range ops {
			if o.Seq > from {
				out = append(out, o)
			}
		}
	}
	return out, nil
}

func readSegment(ctx context.Context, files Files, k *Key, device string, s SegmentRef, now time.Time) ([]Op, error) {
	p := segmentPath(device, s.First)
	b, err := getSealed(ctx, files, p, MaxSegmentSealed)
	if err != nil {
		return nil, err
	}
	plain, err := k.Open(device, p, s.First, b, MaxSegmentPlain)
	if err != nil {
		return nil, err
	}
	var seg segment
	if err := json.Unmarshal(plain, &seg); err != nil {
		return nil, fmt.Errorf("%w: segment: %v", ErrCorrupt, err)
	}
	if seg.Format != Format || seg.Device != device || uint64(len(seg.Ops)) != s.Last-s.First+1 {
		return nil, fmt.Errorf("%w: segment %d of %s", ErrCorrupt, s.First, device)
	}
	for i := range seg.Ops {
		if seg.Ops[i].Seq != s.First+uint64(i) {
			return nil, fmt.Errorf("%w: segment %d of %s: sequence", ErrCorrupt, s.First, device)
		}
		if err := seg.Ops[i].Validate(device, now); err != nil {
			return nil, err
		}
	}
	return seg.Ops, nil
}

func readSnapshot(ctx context.Context, files Files, k *Key, device string, s SnapshotRef, now time.Time) ([]Op, error) {
	p := snapshotPath(device, s.N)
	b, err := getSealed(ctx, files, p, MaxSnapshotSealed)
	if err != nil {
		return nil, err
	}
	plain, err := k.Open(device, p, s.N, b, MaxSnapshotPlain)
	if err != nil {
		return nil, err
	}
	var snap snapshot
	if err := json.Unmarshal(plain, &snap); err != nil {
		return nil, fmt.Errorf("%w: snapshot: %v", ErrCorrupt, err)
	}
	if snap.Format != Format || snap.Device != device || snap.UpTo != s.UpTo || len(snap.Ops) > MaxOpsPerSnapshot {
		return nil, fmt.Errorf("%w: snapshot %d of %s", ErrCorrupt, s.N, device)
	}
	var prev uint64
	for i := range snap.Ops {
		o := &snap.Ops[i]
		if o.Seq <= prev || o.Seq > s.UpTo {
			return nil, fmt.Errorf("%w: snapshot %d of %s: sequence", ErrCorrupt, s.N, device)
		}
		prev = o.Seq
		if err := o.Validate(device, now); err != nil {
			return nil, err
		}
	}
	return snap.Ops, nil
}

// --- writing ----------------------------------------------------------------

// Writer appends to this instance's journal. One per instance; not safe
// for concurrent use.
type Writer struct {
	files Files
	key   *Key
	rand  io.Reader
	now   func() time.Time
	head  Head
}

// NewWriter starts this instance's journal, or continues it from the
// head it wrote last (found on the storage). A head of this id that does
// not open is an error, not a fresh start: the journal would fork.
func NewWriter(ctx context.Context, files Files, k *Key, rand io.Reader, device, name, platform string, now func() time.Time) (*Writer, error) {
	if !validID(device) {
		return nil, fmt.Errorf("syncgroup: device id")
	}
	if now == nil {
		now = time.Now
	}
	w := &Writer{files: files, key: k, rand: rand, now: now}
	h, err := ReadHead(ctx, files, k, device)
	switch {
	case err == nil:
		w.head = h
	case webstore.IsNotFound(err):
		w.head = Head{Format: Format, Device: device}
		if err := files.MakeDirAll(ctx, deviceDir(device)); err != nil {
			return nil, err
		}
	default:
		return nil, err
	}
	w.head.Name, w.head.Platform = clip(name), clip(platform)
	if w.head.Written.IsZero() {
		// announce the new instance; a crash before this leaves a folder
		// without a head, which readers skip (IsMissing)
		if err := w.Flush(ctx); err != nil {
			return nil, err
		}
	}
	return w, nil
}

func clip(s string) string {
	for len(s) > MaxNameBytes {
		_, n := utf8.DecodeLastRuneInString(s)
		s = s[:len(s)-n]
	}
	return s
}

// Head is the head as written last (or to be written by Flush).
func (w *Writer) Head() Head { return w.head }

// SetSeen records what this instance applied of the others.
func (w *Writer) SetSeen(seen map[string]uint64) { w.head.Seen = seen }

// SetTriaging announces automatic triage here until t (zero: none).
func (w *Writer) SetTriaging(t time.Time) { w.head.TriagingUntil = t.UTC() }

// Append numbers ops (Seq), writes them as new segments and then the
// head (a reader never sees a head pointing at a segment not written).
// Every op must be stamped by this instance. It returns the ops as
// written.
func (w *Writer) Append(ctx context.Context, ops []Op) ([]Op, error) {
	if len(ops) == 0 {
		return nil, nil
	}
	out := make([]Op, len(ops))
	seq := w.head.LastSeq
	for i, o := range ops {
		seq++
		o.Seq = seq
		if err := o.Validate(w.head.Device, w.now()); err != nil {
			return nil, err
		}
		out[i] = o
	}
	head := w.head
	head.Segments = append([]SegmentRef(nil), head.Segments...)
	for rest := out; len(rest) > 0; {
		n, size := 0, 0
		for n < len(rest) && n < MaxOpsPerSegment {
			b, _ := json.Marshal(rest[n])
			if n > 0 && size+len(b) > segmentTargetBytes {
				break
			}
			size += len(b)
			n++
		}
		chunk := rest[:n]
		rest = rest[n:]
		ref := SegmentRef{First: chunk[0].Seq, Last: chunk[n-1].Seq}
		if len(head.Segments) >= MaxSegments {
			return nil, fmt.Errorf("syncgroup: too many segments; write a snapshot first")
		}
		if err := w.put(ctx, segmentPath(head.Device, ref.First), ref.First, segment{Format: Format, Device: head.Device, Ops: chunk}); err != nil {
			return nil, err
		}
		head.Segments = append(head.Segments, ref)
	}
	head.LastSeq = seq
	if err := w.writeHead(ctx, head); err != nil {
		return nil, err
	}
	return out, nil
}

// Flush writes the head (after SetSeen, SetTriaging).
func (w *Writer) Flush(ctx context.Context) error { return w.writeHead(ctx, w.head) }

// NeedsSnapshot reports a journal long enough to compact.
func (w *Writer) NeedsSnapshot() bool { return len(w.head.Segments) >= snapshotAfterSegs }

// Snapshot writes ops — this instance's whole journal up to LastSeq,
// compacted (Compact) by the caller or not — as a new snapshot, then the
// head without the segments, then deletes the segments and the former
// snapshot (a failed delete leaves a stray file, nothing worse).
func (w *Writer) Snapshot(ctx context.Context, ops []Op) error {
	ops = Compact(ops)
	if len(ops) > MaxOpsPerSnapshot {
		return fmt.Errorf("syncgroup: snapshot over %d ops", MaxOpsPerSnapshot)
	}
	for i := range ops {
		if ops[i].Seq == 0 || ops[i].Seq > w.head.LastSeq || ops[i].HLC.Device != w.head.Device {
			return fmt.Errorf("syncgroup: a snapshot holds this instance's written ops only")
		}
	}
	n := uint64(1)
	if w.head.Snapshot != nil {
		n = w.head.Snapshot.N + 1
	}
	ref := SnapshotRef{N: n, UpTo: w.head.LastSeq}
	if ref.UpTo == 0 {
		return nil
	}
	if err := w.put(ctx, snapshotPath(w.head.Device, n), n, snapshot{Format: Format, Device: w.head.Device, UpTo: ref.UpTo, Ops: ops}); err != nil {
		return err
	}
	old, oldSnap := w.head.Segments, w.head.Snapshot
	head := w.head
	head.Snapshot, head.Segments = &ref, nil
	if err := w.writeHead(ctx, head); err != nil {
		return err
	}
	for _, s := range old {
		_ = w.files.Delete(ctx, segmentPath(head.Device, s.First))
	}
	if oldSnap != nil {
		_ = w.files.Delete(ctx, snapshotPath(head.Device, oldSnap.N))
	}
	return nil
}

func (w *Writer) writeHead(ctx context.Context, h Head) error {
	h.Written = w.now().UTC()
	if err := h.check(h.Device); err != nil {
		return err
	}
	if err := w.put(ctx, headPath(h.Device), 0, h); err != nil {
		return err
	}
	w.head = h
	return nil
}

func (w *Writer) put(ctx context.Context, path string, seq uint64, v any) error {
	plain, err := json.Marshal(v)
	if err != nil {
		return err
	}
	b, err := w.key.Seal(w.rand, w.head.Device, path, seq, plain)
	if err != nil {
		return err
	}
	return w.files.Put(ctx, path, bytes.NewReader(b), int64(len(b)))
}

// RemoveDevice deletes an instance's folder (its journal) from the group.
func RemoveDevice(ctx context.Context, files Files, device string) error {
	if !validID(device) {
		return fmt.Errorf("syncgroup: device id")
	}
	return files.Delete(ctx, deviceDir(device))
}
