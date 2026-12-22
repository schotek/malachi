// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

// Package tasksync is the task engine (docs/plans/tasks.md §4.2): one
// syncer per account whose tasks are on, keeping the store's cache of the
// server's task lists (task_lists, tasks) up to date, the Provider
// interface every source (CalDAV VTODO, Microsoft To Do) implements, and
// the scheduler of task reminders, which also serves the local list (it
// has no account). Like contactsync it never imports a provider's
// package; core wires them.
//
// The server is the authority of its lists. A pass lists the lists
// (keeping the user's visible and default), synchronises the visible ones
// and empties the hidden ones; it never writes to the server. Writes
// (task.create, update, complete, delete) are core's, through the
// provider, followed by StoreTask / the store's removal.
package tasksync

import (
	"context"
	"errors"
	"time"

	"github.com/schotek/malachi/backend/internal/store"
	"github.com/schotek/malachi/backend/pkg/api"
)

// RemoteList is a task list as the server lists it. Every string is
// untrusted; the engine cleans it before storing.
type RemoteList struct {
	// RemoteID is the CalDAV collection URL (absolute) or the Graph
	// todoTaskList id.
	RemoteID  string
	Name      string
	Color     string // "#rrggbb" or ""; anything else is dropped
	ReadOnly  bool
	WellKnown api.TaskListWellKnown
	// Hidden: a list the user did not choose to see starts hidden (To
	// Do's flagged e-mails). Only a new list reads it.
	Hidden bool
}

// RemoteTask is one task as the server has it, mapped by the provider.
// Every string is untrusted; the engine cleans it (Row).
type RemoteTask struct {
	// RemoteID is the CalDAV object URL or the Graph todoTask id; ETag
	// the CalDAV ETag or the Graph @odata.etag.
	RemoteID string
	ETag     string
	// Raw is the VTODO object or the Graph JSON as received (≤ 1 MiB);
	// RawKind "ics" or "graph". Kept so that a write changes only what
	// the user changed.
	Raw     []byte
	RawKind string
	// MatchKey finds the task again after another client moved it (a
	// VTODO UID, the Graph linkedResource externalId); "" none.
	MatchKey string

	Title string
	Notes string // plain text (a provider turns HTML into text)
	// Status: open, done or cancelled; SourceStatus the source's own
	// value (Graph's five), restored when the task is opened again.
	Status       api.TaskStatus
	SourceStatus string
	CompletedAt  time.Time
	Due          *api.TaskDue
	RemindAt     time.Time
	Importance   api.TaskImportance
	Recurrence   *api.Recurrence
	SubtaskCount int
	// ReadOnly: why the source does not let the task be changed ("" it
	// does); the list's read-only flag is added by the engine.
	ReadOnly api.TaskReadOnlyReason
	Created  time.Time
	Modified time.Time
	// Link is the message the server says the task was made from (To
	// Do's linkedResource); nil none. Stored only when the task has no
	// link of the daemon's.
	Link *LinkedMessage
}

// LinkedMessage is a message a task is linked to, as a server keeps it.
type LinkedMessage struct {
	// AccountID is the mail account the message is of (core sets it; a
	// provider leaves it "" for its own account).
	AccountID    string
	RFCMessageID string
	Subject      string
}

// Features is what a list keeps of a task.
type Features struct {
	// DueTime: a due date may carry a time (VTODO DUE with a time; To Do
	// keeps the day only).
	DueTime bool
}

// Sink receives the changes of one Sync, in order. An error ends the
// pass.
type Sink interface {
	// Upsert stores or replaces one task by its remote id.
	Upsert(t RemoteTask) error
	// Remove deletes the stored task with that remote id; an unknown id
	// is not an error.
	Remove(remoteID string) error
	// Seen marks a task the server still has unchanged (a Full pass keeps
	// it).
	Seen(remoteID string)
}

// SyncState is what a provider needs to continue incrementally; the
// engine stores it with the list and passes it back in StoredList.
type SyncState struct {
	Token     string // CalDAV sync-token
	CTag      string // CalDAV getctag
	DeltaLink string // Graph delta link
	// Full: the pass named every task of the list (Upsert or Seen), so
	// the engine removes every stored one it did not name.
	Full bool
}

// StoredList is the stored list row (sync state, remote id, name).
type StoredList = store.TaskList

// StoredTask is the stored task row (raw, etag, model).
type StoredTask = store.StoredTask

// Provider is one account's task source. Every method may block on the
// network and must honour ctx; errors are *api.Error, or ErrGone and
// *ConflictError.
type Provider interface {
	// Lists lists the account's task lists as the server has them.
	Lists(ctx context.Context) ([]RemoteList, error)
	// Sync brings one list up to date given its stored state and the
	// ETags of its stored tasks (remote id → etag); it calls sink for
	// every change and returns the new state.
	Sync(ctx context.Context, list StoredList, known map[string]string, sink Sink) (SyncState, error)
	// Create stores a new task in the list: in, a cleaned task.create
	// input (Title set); link, the message it is made from (nil none).
	Create(ctx context.Context, list StoredList, in api.TaskInput, link *LinkedMessage) (RemoteTask, error)
	// Update changes the stored task: patch names only what the user
	// changed (a nil field is kept). A server version other than the
	// stored one is a *ConflictError; ErrGone when it is no longer there.
	Update(ctx context.Context, list StoredList, stored StoredTask, patch api.TaskInput) (RemoteTask, error)
	// Complete marks the stored task done, or open again (restoring its
	// source status). Errors as Update.
	Complete(ctx context.Context, list StoredList, stored StoredTask, done bool) (RemoteTask, error)
	// Delete removes the stored task (its version only). ErrGone when it
	// is already gone.
	Delete(ctx context.Context, list StoredList, stored StoredTask) error
	// Features says what the list keeps of a task.
	Features(list StoredList) Features
}

// Versioned is an optional interface of a Provider: the version of how it
// maps the server's data. A list stored with another version is listed
// again whole (its stored tasks are dropped first).
type Versioned interface {
	DataVersion() int
}

// ErrGone: the task (or list) is no longer on the server.
var ErrGone = errors.New("tasksync: the task is no longer on the server")

// ConflictError: the task changed on the server; Server is its current
// version (Server.RemoteID "" when it could not be read).
type ConflictError struct {
	Server RemoteTask
}

func (e *ConflictError) Error() string { return "tasksync: the task changed on the server" }
