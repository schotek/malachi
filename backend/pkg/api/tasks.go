// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package api

import (
	"context"
	"time"
)

// Tasks (docs/api.md §4.23; the design is docs/plans/tasks.md). The daemon
// keeps a cache of the task lists of connected services (Microsoft To Do
// lists of a graph account, VTODO collections of a caldav account) and
// one local list that lives on this computer only and belongs to no
// account. Writes to a server's list go to the server first and change
// the cache only after it accepted them; the local list is written to the
// store directly and works offline. Every string of a list or a task that
// comes from a server (list names, titles, notes) is untrusted display
// text: cleaned by the daemon and shown as plain text.

// ---------------------------------------------------------------------------
// Limits. Exceeding an input limit is invalidArgument; a server's data over
// a stored limit is truncated or skipped.
// ---------------------------------------------------------------------------

const (
	MaxTaskTitleBytes       = 1024     // Task.Title, after cleaning
	MaxTaskNotesBytes       = 32 << 10 // Task.Notes, plain text
	MaxTaskListNameBytes    = 256
	MaxTaskListsPerAccount  = 200
	MaxTasksPerList         = 50000
	DefaultTaskListLimit    = 100 // task.list page.limit 0
	MaxTaskListLimit        = 500 // task.list page.limit, clamped
	MaxTaskListDays         = 400 // task.list To − From
	DefaultTaskSearchLimit  = 50
	MaxTaskSearchResults    = 200
	MaxTaskSearchQueryBytes = 256
	// MaxTaskLinkSubjectBytes bounds TaskLink.Subject and the display
	// name the daemon writes to a Microsoft To Do task's linkedResource.
	MaxTaskLinkSubjectBytes = 256
	MaxTaskSnoozeMinutes    = 1440 // task.snoozeAlert, from 1

	// Tasks an assistant proposed (assistant.taskPropose).
	MaxTaskProposalItems = 10  // TaskProposal.Items
	MaxTaskProposals     = 20  // kept proposals; the oldest goes
	MaxTaskProposalNote  = 300 // TaskProposal.Note, characters after cleaning
)

// TaskProposalLifetime is how long a task proposal is kept.
const TaskProposalLifetime = 24 * time.Hour

// ---------------------------------------------------------------------------
// Identifiers and enumerations
// ---------------------------------------------------------------------------

// TaskListID names a task list ("tl_…"), opaque; TaskListLocal is the
// local list.
type TaskListID string

// TaskID names a task ("tk_…"), opaque. It is the daemon's own id: it
// stays the same when the source changes its id (a Microsoft To Do task
// moved to another list by another client and found again by its
// linkedResource), so links and alerts survive.
type TaskID string

// TaskAlertID names one fired reminder of a task ("ta_…"), opaque.
type TaskAlertID string

// TaskListLocal is the id of the local list ("My Tasks"): it always
// exists, belongs to no account, never goes to the network, and cannot be
// renamed or removed.
const TaskListLocal TaskListID = "local"

// TaskListKind is where a task list comes from. Open enum: an unknown
// value is a read-only list of an unknown source.
type TaskListKind string

const (
	TaskListKindLocal  TaskListKind = "local"  // TaskListLocal
	TaskListKindGraph  TaskListKind = "graph"  // a Microsoft To Do list of a graph account
	TaskListKindCalDAV TaskListKind = "caldav" // a VTODO collection of a caldav account
)

// TaskListWellKnown is a Microsoft To Do built-in list ("" = none). Open
// enum: an unknown value is "".
type TaskListWellKnown string

const (
	TaskListWellKnownNone          TaskListWellKnown = ""
	TaskListWellKnownDefault       TaskListWellKnown = "default"       // To Do's "Tasks"
	TaskListWellKnownFlaggedEmails TaskListWellKnown = "flaggedEmails" // Outlook's flagged messages; read only, hidden by default
)

// TaskStatus is where a task stands. A Microsoft To Do task's five states
// collapse to open (notStarted, inProgress, waitingOnOthers, deferred) and
// done (completed); the daemon keeps the original one and restores it
// when the task is opened again. A VTODO is done with COMPLETED or
// STATUS:COMPLETED and cancelled with STATUS:CANCELLED. Open enum: an
// unknown value is open.
type TaskStatus string

const (
	TaskOpen      TaskStatus = "open"
	TaskDone      TaskStatus = "done"
	TaskCancelled TaskStatus = "cancelled" // closed without being done; read only
)

// TaskImportance is a task's importance: Graph importance; VTODO PRIORITY
// 1–4 high, 5 and 0 normal, 6–9 low.
type TaskImportance string

const (
	TaskImportanceLow    TaskImportance = "low"
	TaskImportanceNormal TaskImportance = "normal"
	TaskImportanceHigh   TaskImportance = "high"
)

// TaskReadOnlyReason says why a task cannot be changed (Task.ReadOnly) or
// why a write was refused (TaskListReadOnlyData). Open enum: an unknown
// value is read only for a reason the client does not know.
type TaskReadOnlyReason string

const (
	// TaskReadOnlyList: the list is read only (a server's read-only
	// collection or a shared list the user cannot write).
	TaskReadOnlyList TaskReadOnlyReason = "list"
	// TaskReadOnlyRecurring: the task repeats; recurring tasks are read
	// only in this version (no completion either). A write of one is
	// recurrenceUnsupported, not taskListReadOnly.
	TaskReadOnlyRecurring TaskReadOnlyReason = "recurring"
	// TaskReadOnlyAssigned: a VTODO with ORGANIZER or ATTENDEE, assigned
	// by someone else.
	TaskReadOnlyAssigned TaskReadOnlyReason = "assigned"
	// TaskReadOnlyCancelled: the task is cancelled (TaskCancelled).
	TaskReadOnlyCancelled TaskReadOnlyReason = "cancelled"
	// TaskReadOnlyFlaggedEmails: a task of Microsoft To Do's flagged
	// e-mails list.
	TaskReadOnlyFlaggedEmails TaskReadOnlyReason = "flaggedEmails"
)

// TaskGroup is a smart group of task.list across the visible lists, by
// the due date in the request's zone. Open tasks only, except done.
type TaskGroup string

const (
	TaskGroupToday    TaskGroup = "today"    // due today or earlier (overdue included)
	TaskGroupOverdue  TaskGroup = "overdue"  // due before today
	TaskGroupUpcoming TaskGroup = "upcoming" // due after today
	TaskGroupNoDate   TaskGroup = "noDate"   // no due date
	TaskGroupOpen     TaskGroup = "open"     // every open task
	TaskGroupDone     TaskGroup = "done"     // done and cancelled tasks, the most recently completed first
)

// TaskSyncStatus is the state of an account's task synchronisation.
type TaskSyncStatus string

const (
	TaskSyncIdle            TaskSyncStatus = "idle"
	TaskSyncSyncing         TaskSyncStatus = "syncing"
	TaskSyncOffline         TaskSyncStatus = "offline"
	TaskSyncAuthRequired    TaskSyncStatus = "authRequired"
	TaskSyncConsentRequired TaskSyncStatus = "consentRequired" // graph only: the sign-in lacks Tasks.ReadWrite
	// TaskSyncUnavailable: the account cannot have tasks (a Microsoft
	// mailbox outside Exchange Online, a GNOME Online Accounts sign-in);
	// not an error of the account.
	TaskSyncUnavailable TaskSyncStatus = "unavailable"
	TaskSyncError       TaskSyncStatus = "error"
	TaskSyncDisabled    TaskSyncStatus = "disabled" // TasksConfig.Sync off
)

// BoardTaskSource is what of a board case a task was made from
// (board.linkTask).
type BoardTaskSource string

const (
	BoardTaskFromDue  BoardTaskSource = "due"  // the annotation's deadline
	BoardTaskFromTask BoardTaskSource = "task" // one of the annotation's to-dos (BoardAnnotation.Tasks)
)

// CapabilityTasks: the account can have task lists: a graph account
// signed in by the daemon, a caldav account with a VTODO collection. It
// does not change with consent or sync state.
const CapabilityTasks AccountCapability = "tasks"

// ---------------------------------------------------------------------------
// Accounts
// ---------------------------------------------------------------------------

// TasksConfig is the tasks part of a graph or caldav account
// (AccountConfig.Tasks).
type TasksConfig struct {
	// Sync: synchronise the account's task lists. A graph account: nil
	// TasksConfig = off. A caldav account: nil = on (its VTODO
	// collections are synchronised), false switches it off.
	Sync bool `json:"sync"`
}

// TasksOn resolves AccountConfig.Tasks for an account of kind k.
func (c *TasksConfig) TasksOn(k AccountKind) bool {
	if c == nil {
		return k == AccountCalDAV
	}
	return c.Sync
}

// ---------------------------------------------------------------------------
// Error data
// ---------------------------------------------------------------------------

// TasksConsentRequiredData is Error.Data of tasksConsentRequired. SignIn:
// account.oauthStart with Tasks can fix it (source daemon).
type TasksConsentRequiredData struct {
	AccountID AccountID `json:"accountId"`
	SignIn    bool      `json:"signIn"`
}

// TaskConflictData is Error.Data of taskConflict: the server's current
// version of the task, as task.get returns it.
type TaskConflictData struct {
	Server Task `json:"server"`
}

// TaskListReadOnlyData is Error.Data of taskListReadOnly.
type TaskListReadOnlyData struct {
	Reason TaskReadOnlyReason `json:"reason"`
}

// ---------------------------------------------------------------------------
// Common types
// ---------------------------------------------------------------------------

// TaskList is one task list.
type TaskList struct {
	ID TaskListID `json:"id"`
	// AccountID is empty for the local list.
	AccountID AccountID    `json:"accountId,omitempty"`
	Kind      TaskListKind `json:"kind"`
	// Name is the server's name; "" for the local list (clients name it
	// from its kind).
	Name string `json:"name"`
	// Color is the server's colour, else a palette colour by id;
	// "#rrggbb", lower case, always valid.
	Color     string            `json:"color"`
	ReadOnly  bool              `json:"readOnly"`
	WellKnown TaskListWellKnown `json:"wellKnown,omitempty"`
	// Visible: the user's choice (taskList.set); hidden lists are left
	// out of the smart groups and the calendar's rows.
	Visible bool `json:"visible"`
	// IsDefault: the list new tasks go to when none is named; exactly one
	// list is, the local list until the user chooses another.
	IsDefault  bool       `json:"isDefault,omitempty"`
	OpenCount  int        `json:"openCount"` // open tasks stored
	LastSyncAt *time.Time `json:"lastSyncAt,omitempty"`
}

// TaskAccount is an account with CapabilityTasks (taskList.list).
type TaskAccount struct {
	AccountID AccountID      `json:"accountId"`
	Kind      TaskListKind   `json:"kind"` // graph or caldav
	Sync      bool           `json:"sync"` // TasksConfig resolved
	Status    TaskSyncStatus `json:"status"`
	LastSync  *time.Time     `json:"lastSync,omitempty"`
	Error     *Error         `json:"error,omitempty"`
}

// TaskGroupCounts counts the open tasks of the visible lists in the smart
// groups (taskList.list), by the request's zone.
type TaskGroupCounts struct {
	Today    int `json:"today"`
	Overdue  int `json:"overdue"`
	Upcoming int `json:"upcoming"`
	NoDate   int `json:"noDate"`
}

// TaskDue is a task's due date: a day, with a time only where the source
// carries one (a VTODO DUE with a time, the local list). Microsoft To Do
// keeps the day only. As input, Date "" removes the due date.
type TaskDue struct {
	Date Date `json:"date"`
	// Time is the wall-clock time on Date, "HH:MM", in TimeZone ("" =
	// floating); absent = the day.
	Time     string   `json:"time,omitempty"`
	TimeZone TimeZone `json:"timeZone,omitempty"`
}

// TaskReminder is a task's reminder as input: At nil removes it.
type TaskReminder struct {
	At *time.Time `json:"at,omitempty"`
}

// TaskLink is what a task is linked to: the message it was made from
// (task.create Message) and the board case it was made from
// (board.linkTask). Links are the daemon's, never the server's; only a
// Microsoft To Do task carries the message's Message-ID and subject in
// its linkedResource.
type TaskLink struct {
	// AccountID is the account of the message and of the case.
	AccountID AccountID `json:"accountId,omitempty"`
	// RFCMessageID is the linked message's Message-ID header: every
	// copy of the message carries the link.
	RFCMessageID string `json:"rfcMessageId,omitempty"`
	// MessageID is a stored copy of that message, which the daemon looks
	// up when it reads the task; absent when none is stored.
	MessageID MessageID `json:"messageId,omitempty"`
	// Subject and From are the message's, for display (cleaned, Subject
	// ≤ MaxTaskLinkSubjectBytes).
	Subject string   `json:"subject,omitempty"`
	From    *Address `json:"from,omitempty"`
	// CaseID is the board case the task was made from, while the case
	// exists; CaseState is the state it shows, CaseDone whether it is
	// done.
	CaseID    BoardCaseID `json:"caseId,omitempty"`
	CaseState BoardState  `json:"caseState,omitempty"`
	CaseDone  bool        `json:"caseDone,omitempty"`
}

// Task is one task. In task.list and task.search Notes and Links are
// absent (HasNotes says whether there are notes); task.get and the writes
// return them.
type Task struct {
	ID     TaskID     `json:"id"`
	ListID TaskListID `json:"listId"`
	// AccountID is empty for a task of the local list.
	AccountID   AccountID      `json:"accountId,omitempty"`
	Title       string         `json:"title"`
	Notes       string         `json:"notes,omitempty"`    // plain text
	Links       []string       `json:"links,omitempty"`    // http(s) links found in Notes
	HasNotes    bool           `json:"hasNotes,omitempty"` // lists only
	Status      TaskStatus     `json:"status"`
	CompletedAt *time.Time     `json:"completedAt,omitempty"`
	Due         *TaskDue       `json:"due,omitempty"`
	RemindAt    *time.Time     `json:"remindAt,omitempty"`
	Importance  TaskImportance `json:"importance"`
	// Recurrence describes a repeating task, read only.
	Recurrence *Recurrence `json:"recurrence,omitempty"`
	// SubtaskCount: subtasks (VTODO RELATED-TO children, Graph
	// checklistItems), kept and only counted.
	SubtaskCount   int                `json:"subtaskCount,omitempty"`
	ReadOnly       bool               `json:"readOnly"`
	ReadOnlyReason TaskReadOnlyReason `json:"readOnlyReason,omitempty"`
	// Version is the server's version (CardDAV ETag, Graph @odata.etag,
	// the local list's own counter), opaque; the writes send it back.
	Version  string     `json:"version"`
	Created  *time.Time `json:"created,omitempty"`
	Modified *time.Time `json:"modified,omitempty"`
	Link     *TaskLink  `json:"link,omitempty"`
}

// TaskInput is a task as task.create and task.update take it. A nil field
// is not given: task.create leaves it empty (Importance normal), and
// task.update keeps its value. Status changes only through task.complete,
// recurrence not at all in this version.
type TaskInput struct {
	Title *string `json:"title,omitempty"` // required by task.create, never ""; ≤ MaxTaskTitleBytes
	Notes *string `json:"notes,omitempty"` // plain text, ≤ MaxTaskNotesBytes; "" removes
	// Due: Date "" removes it; a Time needs a list that keeps one.
	Due        *TaskDue        `json:"due,omitempty"`
	Reminder   *TaskReminder   `json:"reminder,omitempty"`
	Importance *TaskImportance `json:"importance,omitempty"`
}

// TaskAlertState is the state notify.taskAlert announces.
type TaskAlertState = EventAlertState

// TaskAlert is a task reminder notify.taskAlert announces.
type TaskAlert struct {
	AlertID    TaskAlertID    `json:"alertId"`
	State      TaskAlertState `json:"state"` // due or dismissed
	TaskID     TaskID         `json:"taskId"`
	ListID     TaskListID     `json:"listId"`
	AccountID  AccountID      `json:"accountId,omitempty"`
	Title      string         `json:"title"`
	Due        *TaskDue       `json:"due,omitempty"`
	RemindAt   time.Time      `json:"remindAt"`
	Importance TaskImportance `json:"importance"`
	// CanComplete: the alert's Done button may complete the task (it is
	// not read only).
	CanComplete bool `json:"canComplete"`
}

// ---------------------------------------------------------------------------
// taskList.* and task.* (docs/api.md §4.23)
// ---------------------------------------------------------------------------

// TaskListListParams: TimeZone names "today" for Counts; "" = the
// daemon's zone.
type TaskListListParams struct {
	AccountID AccountID `json:"accountId,omitempty"` // empty = the local list and every account
	TimeZone  TimeZone  `json:"timeZone,omitempty"`
}

type TaskListListResult struct {
	Lists    []TaskList      `json:"lists"`    // never null; the local list first, then per account
	Accounts []TaskAccount   `json:"accounts"` // never null
	Counts   TaskGroupCounts `json:"counts"`
}

// TaskListSetParams: a nil field keeps its value; IsDefault takes true
// only (choosing another list unsets the previous one).
type TaskListSetParams struct {
	ListID    TaskListID `json:"listId"`
	Visible   *bool      `json:"visible,omitempty"`
	IsDefault *bool      `json:"isDefault,omitempty"`
}

type TaskListSetResult struct {
	List TaskList `json:"list"`
}

// TaskListParams is task.list: a Group, or a range of due dates From–To
// (To exclusive, ≤ MaxTaskListDays) for the calendar's rows, which lists
// open and done tasks due in it. ListIDs narrows to these lists (absent =
// every visible list; IncludeHidden adds the hidden ones).
type TaskListParams struct {
	Group         TaskGroup    `json:"group,omitempty"`
	From          Date         `json:"from,omitempty"`
	To            Date         `json:"to,omitempty"`
	ListIDs       []TaskListID `json:"listIds,omitempty"`
	IncludeHidden bool         `json:"includeHidden,omitempty"`
	TimeZone      TimeZone     `json:"timeZone,omitempty"` // "" = the daemon's zone
	Page          Page         `json:"page"`
}

type TaskListResult struct {
	Tasks []Task   `json:"tasks"` // never null
	Page  PageInfo `json:"page"`
}

type TaskGetParams struct {
	TaskID TaskID `json:"taskId"`
}

type TaskGetResult struct {
	Task Task `json:"task"`
}

// TaskCreateParams: ListID "" = the default list. Message links the task
// to a stored message (Create Task from a message).
type TaskCreateParams struct {
	ListID  TaskListID  `json:"listId,omitempty"`
	Task    TaskInput   `json:"task"`
	Message *MessageRef `json:"message,omitempty"`
}

type TaskCreateResult struct {
	Task Task `json:"task"`
}

type TaskUpdateParams struct {
	TaskID  TaskID    `json:"taskId"`
	Version string    `json:"version"`
	Task    TaskInput `json:"task"`
}

type TaskUpdateResult struct {
	Task Task `json:"task"`
}

// TaskCompleteParams: Done false opens a done task again. Version "" =
// no check against the cached version (a notification's Done button).
type TaskCompleteParams struct {
	TaskID  TaskID `json:"taskId"`
	Done    bool   `json:"done"`
	Version string `json:"version,omitempty"`
}

type TaskCompleteResult struct {
	Task Task `json:"task"`
}

type TaskDeleteParams struct {
	TaskID  TaskID `json:"taskId"`
	Version string `json:"version"`
}

type TaskDeleteResult struct{}

// TaskSearchParams: Query 1–MaxTaskSearchQueryBytes; Limit 0 =
// DefaultTaskSearchLimit, ≤ MaxTaskSearchResults.
type TaskSearchParams struct {
	Query       string       `json:"query"`
	ListIDs     []TaskListID `json:"listIds,omitempty"`
	IncludeDone bool         `json:"includeDone,omitempty"`
	Limit       int          `json:"limit,omitempty"`
}

type TaskSearchResult struct {
	Tasks []Task `json:"tasks"` // never null
	Total int    `json:"total"` // ≤ 1000
}

// TaskSnoozeAlertParams: Minutes 1–MaxTaskSnoozeMinutes.
type TaskSnoozeAlertParams struct {
	AlertID TaskAlertID `json:"alertId"`
	Minutes int         `json:"minutes"`
}

type TaskSnoozeAlertResult struct{}

type TaskDismissAlertParams struct {
	AlertID TaskAlertID `json:"alertId"`
}

type TaskDismissAlertResult struct{}

// ---------------------------------------------------------------------------
// board.linkTask (docs/api.md §4.13)
// ---------------------------------------------------------------------------

// BoardTaskLink is a task made of one of an annotation's to-dos
// (BoardAnnotation.TaskLinks): Item indexes BoardAnnotation.Tasks.
type BoardTaskLink struct {
	Item   int    `json:"item"`
	TaskID TaskID `json:"taskId"`
	Done   bool   `json:"done,omitempty"` // the task is done (or cancelled)
}

// BoardLinkTaskParams records that the user made a task of the case's
// deadline (Source due) or of its to-do number Item (Source task).
type BoardLinkTaskParams struct {
	CaseID BoardCaseID     `json:"caseId"`
	TaskID TaskID          `json:"taskId"`
	Source BoardTaskSource `json:"source"`
	Item   int             `json:"item,omitempty"`
}

type BoardLinkTaskResult struct {
	Case BoardCase `json:"case"`
}

// ---------------------------------------------------------------------------
// Tasks an assistant proposed (docs/api.md §4.18)
// ---------------------------------------------------------------------------

// TaskProposalInput is one task the assistant proposes. Quote, with
// MessageID, is the sentence of that stored message the due date comes
// from, verified verbatim by the daemon as a board deadline's quote.
type TaskProposalInput struct {
	Task    TaskInput   `json:"task"`
	Quote   string      `json:"quote,omitempty"`
	Message *MessageRef `json:"message,omitempty"`
}

// TaskProposalItem is one task of a proposal; State, Error and the
// actions are those of event proposals.
type TaskProposalItem struct {
	Task    TaskInput              `json:"task"` // texts cleaned
	Quote   string                 `json:"quote,omitempty"`
	Message *MessageRef            `json:"message,omitempty"`
	State   EventProposalItemState `json:"state"`
	TaskID  TaskID                 `json:"taskId,omitempty"` // created
	Error   *EventProposalError    `json:"error,omitempty"`  // failed
}

// TaskProposal is a proposal of 1 to MaxTaskProposalItems tasks into one
// list.
type TaskProposal struct {
	ID        string             `json:"id"` // "tp_…"
	CreatedAt time.Time          `json:"createdAt"`
	ExpiresAt time.Time          `json:"expiresAt"`
	ListID    TaskListID         `json:"listId"`
	Note      string             `json:"note,omitempty"`
	Items     []TaskProposalItem `json:"items"`
}

// AssistantTaskProposeParams: ListID "" = the default list.
type AssistantTaskProposeParams struct {
	ListID TaskListID          `json:"listId,omitempty"`
	Note   string              `json:"note,omitempty"`
	Items  []TaskProposalInput `json:"items"`
}

type AssistantTaskProposeResult struct {
	Proposal TaskProposal `json:"proposal"`
}

type AssistantTaskProposalGetParams struct {
	ID string `json:"id"`
}

type AssistantTaskProposalGetResult struct {
	Proposal TaskProposal `json:"proposal"`
}

// AssistantTaskProposalResolveParams: Items are indexes into
// TaskProposal.Items (nil = every item the action applies to); ListID,
// with accept, is the list the user chose on the card.
type AssistantTaskProposalResolveParams struct {
	ID     string              `json:"id"`
	Action EventProposalAction `json:"action"`
	Items  []int               `json:"items,omitempty"`
	ListID TaskListID          `json:"listId,omitempty"`
}

type AssistantTaskProposalResolveResult struct {
	Proposal TaskProposal `json:"proposal"`
}

// ---------------------------------------------------------------------------
// Notifications (docs/api.md §5)
// ---------------------------------------------------------------------------

// TasksChangedNotification: the lists or tasks of an account changed (a
// pass, a write, a list added or removed, taskList.set). AccountID is
// empty for the local list; no ListIDs = any list of the account.
type TasksChangedNotification struct {
	AccountID AccountID    `json:"accountId,omitempty"`
	ListIDs   []TaskListID `json:"listIds,omitempty"`
}

type TaskAlertNotification struct {
	Alert TaskAlert `json:"alert"`
}

// TaskProposalChangedNotification: the proposal's items changed state;
// clients showing it run assistant.taskProposalGet.
type TaskProposalChangedNotification struct {
	ID string `json:"id"`
}

// TasksNotifier is the optional extension of Notifier for
// notify.tasksChanged, notify.taskAlert and notify.taskProposalChanged,
// asserted like BoardNotifier.
type TasksNotifier interface {
	TasksChanged(n TasksChangedNotification)
	TaskAlert(n TaskAlertNotification)
	TaskProposalChanged(n TaskProposalChangedNotification)
}

// TaskService is the tasks part of the contract (§4.23), Backend.Tasks.
type TaskService interface {
	ListLists(ctx context.Context, p TaskListListParams) (*TaskListListResult, error)
	SetList(ctx context.Context, p TaskListSetParams) (*TaskListSetResult, error)
	ListTasks(ctx context.Context, p TaskListParams) (*TaskListResult, error)
	GetTask(ctx context.Context, p TaskGetParams) (*TaskGetResult, error)
	CreateTask(ctx context.Context, p TaskCreateParams) (*TaskCreateResult, error)
	UpdateTask(ctx context.Context, p TaskUpdateParams) (*TaskUpdateResult, error)
	CompleteTask(ctx context.Context, p TaskCompleteParams) (*TaskCompleteResult, error)
	DeleteTask(ctx context.Context, p TaskDeleteParams) (*TaskDeleteResult, error)
	SearchTasks(ctx context.Context, p TaskSearchParams) (*TaskSearchResult, error)
	SnoozeAlert(ctx context.Context, p TaskSnoozeAlertParams) (*TaskSnoozeAlertResult, error)
	DismissAlert(ctx context.Context, p TaskDismissAlertParams) (*TaskDismissAlertResult, error)
}
