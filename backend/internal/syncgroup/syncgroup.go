// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

// Package syncgroup is the format and the merge rules of a sync group:
// instances of Malachi Mail that share their board (and later their
// settings) through a folder of a web storage account
// (docs/plans/instance-sync.md). It is pure: no store, no API, no
// worker; the daemon's sync worker (core) uses it.
//
// Layout of the group's folder (GroupDir) in the storage account's
// folder:
//
//	group.json                     the KDF, its salt and the wrapped group key
//	devices/<id>/head.mse          an instance's head (sealed)
//	devices/<id>/log-<first>.mse   a segment of its journal (sealed)
//	devices/<id>/snap-<n>.mse      a snapshot of its journal (sealed)
//
// Every instance writes only under its own devices/<id>/, so writes of
// two instances never meet and no conditional write is needed; group.json
// is written when the group is made and when its password changes.
//
// What a file holds is the server's to tamper with: a sealed file is
// authenticated with its group, device, path and sequence number (Seal),
// every size is capped before it is read, every decoded field is checked
// (Op.Validate), and a head that goes back in time is reported
// (CheckProgress). The content is still the input of another instance,
// which may be older, broken or compromised: callers check what an op
// carries as they check the same values from a client.
package syncgroup

import (
	"context"
	"errors"
	"io"
	"time"

	"github.com/schotek/malachi/backend/internal/webstore"
)

// Format is the version of the group's files this package writes and
// reads; a group of a newer format is ErrFormat.
const Format = 1

// GroupDir is the group's folder in a storage account's folder.
const GroupDir = "Malachi Mail Sync"

// Limits of the format. Sealed sizes cap what is downloaded, plain sizes
// what a sealed file may decompress to.
const (
	MaxGroupFileBytes  = 16 << 10
	MaxHeadSealed      = 64 << 10
	MaxHeadPlain       = 256 << 10
	MaxSegmentSealed   = 1 << 20
	MaxSegmentPlain    = 8 << 20
	MaxSnapshotSealed  = 16 << 20
	MaxSnapshotPlain   = 64 << 20
	MaxDevices         = 32
	MaxSegments        = 256 // segments a head lists
	MaxOpsPerSegment   = 2000
	MaxOpsPerSnapshot  = 200_000
	MaxValueBytes      = 64 << 10
	MaxParents         = 8
	MaxCaseMessageIDs  = 20
	MaxMessageIDBytes  = 998
	MaxNameBytes       = 200 // an instance's name, an entity, a group
	MaxClockSkew       = 24 * time.Hour
	segmentTargetBytes = 512 << 10 // plain JSON per segment the writer aims at
	snapshotAfterSegs  = 64        // NeedsSnapshot
)

// Errors of the package. Callers map them to API errors.
var (
	// ErrWrongPassword: the password does not unwrap the group key.
	ErrWrongPassword = errors.New("syncgroup: wrong password")
	// ErrCorrupt: a file is not what the format allows (failed
	// authentication included).
	ErrCorrupt = errors.New("syncgroup: corrupt file")
	// ErrFormat: the group's format is newer than Format.
	ErrFormat = errors.New("syncgroup: unsupported format")
	// ErrTooLarge: a file is over its limit.
	ErrTooLarge = errors.New("syncgroup: file too large")
	// ErrRollback: an instance's head went back (an older head served
	// again, or its journal lost).
	ErrRollback = errors.New("syncgroup: an instance's journal went back")
	// ErrNoGroup: the folder holds no group.
	ErrNoGroup = errors.New("syncgroup: no group in the folder")
	// ErrGroupExists: CreateGroup found a group.
	ErrGroupExists = errors.New("syncgroup: a group already exists")
)

// Files is the storage account's folder: webstore.Store, narrowed to
// what the package uses.
type Files interface {
	Stat(ctx context.Context, path string) (webstore.Entry, error)
	List(ctx context.Context, path string, max int) ([]webstore.Entry, bool, error)
	MakeDirAll(ctx context.Context, path string) error
	Put(ctx context.Context, path string, r io.Reader, size int64) error
	Get(ctx context.Context, path string, w io.Writer, limit int64) (int64, error)
	Delete(ctx context.Context, path string) error
}

var _ Files = webstore.Store(nil)

func groupFilePath() string      { return GroupDir + "/group.json" }
func devicesDir() string         { return GroupDir + "/devices" }
func deviceDir(id string) string { return devicesDir() + "/" + id }
func headPath(id string) string  { return deviceDir(id) + "/head.mse" }
func segmentPath(id string, first uint64) string {
	return deviceDir(id) + "/log-" + seqName(first) + ".mse"
}
func snapshotPath(id string, n uint64) string {
	return deviceDir(id) + "/snap-" + seqName(n) + ".mse"
}
