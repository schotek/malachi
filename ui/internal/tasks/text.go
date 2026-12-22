// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"fmt"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// The tasks' general texts: the view, the smart groups, the sections, the
// lists' names and capsules, the buttons, the errors by code, the
// read-only reasons and the states of W5.

// ViewTitle is the Tasks view's segment in the Calendar's toolbar, the
// sidebar's group heading and the window's title in the view.
func ViewTitle(tr Translator) string {
	// TRANSLATORS: the Calendar's fifth view beside Day, Week, Month and
	// Agenda, and its sidebar group: the to-dos of the task lists.
	return tr.C("tasks", "Tasks")
}

// ListsHeading heads the sidebar's task lists under the smart groups.
func ListsHeading(tr Translator) string {
	// TRANSLATORS: the Calendar sidebar's heading over the task lists.
	return tr.T("Task Lists")
}

// LocalListName is the name of the local list (api.TaskListLocal), which
// the daemon leaves to the client.
func LocalListName(tr Translator) string {
	// TRANSLATORS: the name of the one task list that lives only on this
	// computer.
	return tr.T("My Tasks")
}

// LocalGroupTitle heads the local list's group in Preferences → Calendar
// (W5), where the accounts are listed by address.
func LocalGroupTitle(tr Translator) string {
	// TRANSLATORS: Preferences → Calendar: the group of the task list kept
	// only on this computer, after the accounts' groups.
	return tr.T("This Computer")
}

// LocalListNote is the local list's line in Preferences (W5).
func LocalListNote(tr Translator) string {
	return tr.T("Only on this computer, never sent anywhere.")
}

// FlaggedEmailsName stands for Microsoft To Do's flagged e-mails list when
// the server gave it no name.
func FlaggedEmailsName(tr Translator) string {
	// TRANSLATORS: Microsoft To Do's built-in list of the messages flagged
	// in Outlook.
	return tr.T("Flagged E-mails")
}

// UntitledList stands for a list without a name.
func UntitledList(tr Translator) string { return tr.T("Untitled List") }

// ListName is a list's name for display: the local list's own name, else
// the server's cleaned, FlaggedEmailsName or UntitledList when empty.
func ListName(l api.TaskList, tr Translator) string {
	if l.Kind == api.TaskListKindLocal || l.ID == api.TaskListLocal {
		return LocalListName(tr)
	}
	if n := board.CleanLine(l.Name, api.MaxTaskListNameBytes); n != "" {
		return n
	}
	if l.WellKnown == api.TaskListWellKnownFlaggedEmails {
		return FlaggedEmailsName(tr)
	}
	return UntitledList(tr)
}

// Capsule is the kind capsule of a list or an account: LOCAL, M365,
// CALDAV; "" for an unknown kind.
func Capsule(k api.TaskListKind, tr Translator) string {
	switch k {
	case api.TaskListKindLocal:
		// TRANSLATORS: the capsule beside the task list kept only on this
		// computer; short, upper case like the other capsules (M365, CALDAV).
		return tr.T("LOCAL")
	case api.TaskListKindGraph:
		return "M365"
	case api.TaskListKindCalDAV:
		return "CALDAV"
	}
	return ""
}

// ListWithCapsule is a list in one line, "Tasks (M365)" (the
// notification, the detail's List row).
func ListWithCapsule(l api.TaskList, tr Translator) string {
	name := ListName(l, tr)
	c := Capsule(l.Kind, tr)
	if c == "" {
		return name
	}
	// TRANSLATORS: a task list with its kind, e.g. "Tasks (M365)".
	return fmt.Sprintf(tr.T("%s (%s)"), name, c)
}

// UntitledTask stands for a task without a title.
func UntitledTask(tr Translator) string {
	// TRANSLATORS: a task without a title.
	return tr.T("Untitled Task")
}

// cleanTitle is a task's title for display: cleaned, UntitledTask when
// empty.
func cleanTitle(s string, tr Translator) string {
	if s = board.CleanLine(s, api.MaxTaskTitleBytes); s == "" {
		return UntitledTask(tr)
	}
	return s
}

// CleanNotes are a task's notes for display: plain text with its line
// breaks, cleaned and capped.
func CleanNotes(s string) string { return board.CleanBlock(s, api.MaxTaskNotesBytes) }

// NewTask is the toolbar's +, the File menu item and the editor window's
// title for a new task.
func NewTask(tr Translator) string { return tr.T("New Task") }

// EditTask is the editor window's title for an existing task.
func EditTask(tr Translator) string { return tr.T("Edit Task") }

// QuickAddPlaceholder is the placeholder of the row under the list that
// adds a task by its title (W1): the words are never read for a date.
func QuickAddPlaceholder(tr Translator) string {
	// TRANSLATORS: the placeholder of the field under the task list: type
	// a title and press Enter.
	return tr.T("New Task…")
}

// CreateTaskFromMessage is the message menu's item (U15, W4).
func CreateTaskFromMessage(tr Translator) string {
	// TRANSLATORS: an item of a message's menu: opens New Task with the
	// message's subject.
	return tr.T("Create Task…")
}

// AddToTasks is the button beside a to-do the assistant wrote on a board
// case (U16, W4).
func AddToTasks(tr Translator) string {
	// TRANSLATORS: the button beside a to-do the assistant noted on a board
	// case: opens New Task with it.
	return tr.T("Add to Tasks…")
}

// DeadlineToTasks is the button beside a case's deadline, next to Add to
// Calendar… (W4).
func DeadlineToTasks(tr Translator) string {
	// TRANSLATORS: the button beside a deadline on the board, next to "Add
	// to Calendar…": opens New Task with the deadline.
	return tr.T("To Tasks…")
}

// InTasks marks a to-do or a deadline of a case the user made a task of.
func InTasks(tr Translator) string {
	// TRANSLATORS: next to a to-do or deadline on the board: the user made
	// a task of it.
	return tr.T("In Tasks")
}

// InTasksDone is InTasks when that task is done.
func InTasksDone(tr Translator) string {
	// TRANSLATORS: next to a to-do or deadline on the board: the user made
	// a task of it and the task is done.
	return tr.T("In Tasks, done")
}

// TaskPill is the pill of a message with an open linked task in the
// message list (U19).
func TaskPill(tr Translator) string {
	// TRANSLATORS: the pill in the message list of a message that has an
	// open task.
	return tr.C("message list", "Task")
}

// ShowInMail is the detail's button to the linked message (the key m).
func ShowInMail(tr Translator) string { return tr.T("Show in Mail") }

// PreviewOnly is what a write says over the sample data
// (MALACHI_TASKS_SAMPLES): the calendar's sentence.
func PreviewOnly(tr Translator) string { return calendar.PreviewOnly(tr) }

// ErrorText is the sentence of an error code of the tasks; false for a
// code the tasks have no sentence of (the caller's usual RPC text then).
// taskListReadOnly carries a reason (ReadOnlyText); data may be nil.
func ErrorText(e *api.Error, tr Translator) (string, bool) {
	if e == nil {
		return "", false
	}
	switch e.Code {
	case api.CodeTaskNotFound:
		return tr.T("The task no longer exists."), true
	case api.CodeTaskListNotFound:
		return tr.T("The task list no longer exists."), true
	case api.CodeTaskConflict:
		return ConflictText(tr), true
	case api.CodeTasksConsentRequired:
		return tr.T("Tasks need a new permission from Microsoft."), true
	case api.CodeTaskListReadOnly:
		return ReadOnlyText(readOnlyReasonOf(e), tr), true
	case api.CodeRecurrenceUnsupported:
		return ReadOnlyText(api.TaskReadOnlyRecurring, tr), true
	case api.CodeOffline, api.CodeUnavailable, api.CodeNetworkError:
		return tr.T("The task could not be saved: the server is not reachable."), true
	}
	return "", false
}

// ConflictText is a conflict's sentence (W5); the view offers Reload.
func ConflictText(tr Translator) string {
	return tr.T("The task was changed elsewhere meanwhile.")
}

// Reload is the button of a conflict: the task as the server has it.
func Reload(tr Translator) string {
	// TRANSLATORS: the button after a task was changed elsewhere: show the
	// task as the server has it (the editor keeps what the user changed).
	return tr.C("tasks", "Reload")
}

// ToggleFailed is the sentence of a refused check mark (W5): the reason,
// then that the mark was put back.
func ToggleFailed(e *api.Error, tr Translator) string {
	if e != nil {
		switch e.Code {
		case api.CodeOffline, api.CodeUnavailable, api.CodeNetworkError:
			// TRANSLATORS: a task's check mark was refused because the
			// server cannot be reached; the client unchecked it again.
			return tr.T("The task could not be saved: the server is not reachable. The check mark was put back.")
		case api.CodeTaskConflict:
			return ConflictText(tr)
		}
		if t, ok := ErrorText(e, tr); ok {
			return t
		}
	}
	// TRANSLATORS: a task's check mark was refused; the client unchecked it
	// again.
	return tr.T("The task could not be saved. The check mark was put back.")
}

// readOnlyReasonOf is the reason of a taskListReadOnly's data.
func readOnlyReasonOf(e *api.Error) api.TaskReadOnlyReason {
	switch d := e.Data.(type) {
	case api.TaskListReadOnlyData:
		return d.Reason
	case *api.TaskListReadOnlyData:
		if d != nil {
			return d.Reason
		}
	case map[string]any:
		if s, ok := d["reason"].(string); ok {
			return api.TaskReadOnlyReason(s)
		}
	}
	return ""
}

// ReadOnlyText explains why a task cannot be changed.
func ReadOnlyText(r api.TaskReadOnlyReason, tr Translator) string {
	switch r {
	case api.TaskReadOnlyList:
		return tr.T("This task list cannot be changed.")
	case api.TaskReadOnlyRecurring:
		return tr.T("Repeating tasks can only be read in Malachi Mail for now. Change or complete them where they were made.")
	case api.TaskReadOnlyAssigned:
		return tr.T("Someone else assigned this task; it can be changed only where it was assigned.")
	case api.TaskReadOnlyCancelled:
		return tr.T("This task was cancelled.")
	case api.TaskReadOnlyFlaggedEmails:
		return tr.T("Flagged e-mails can only be read here; change them in Outlook.")
	}
	return tr.T("This task cannot be changed.")
}

// SyncTasksTitle is the switch's row.
func SyncTasksTitle(tr Translator) string {
	// TRANSLATORS: Preferences → Calendar: the switch of an account that
	// synchronizes its task lists.
	return tr.T("Synchronize Tasks")
}

// DefaultBadge marks the default list in Preferences.
func DefaultBadge(tr Translator) string {
	// TRANSLATORS: Preferences → Calendar: beside the task list new tasks
	// go to.
	return tr.C("task list", "default")
}

// ---------------------------------------------------------------------------
// States (W5)
// ---------------------------------------------------------------------------

// ConsentBanner is the banner of a Microsoft account whose sign-in lacks
// the tasks' permission (TaskSyncConsentRequired); who is the account's
// address or name.
func ConsentBanner(who string, tr Translator) string {
	// TRANSLATORS: the Tasks view's banner; %s is an account's address.
	return fmt.Sprintf(tr.T("The tasks of the account %s need a new permission from Microsoft."), who)
}

// AllowTasks is the consent banner's button (account.oauthStart with
// tasks).
func AllowTasks(tr Translator) string { return tr.T("Allow Tasks…") }

// ConsentOnline is the advice for a sign-in the daemon does not own
// (TasksConsentRequiredData.SignIn false).
func ConsentOnline(tr Translator) string {
	return tr.T("Allow task access in the account’s own sign-in settings.")
}

// UnavailableText is an account's line in Preferences when its mailbox
// cannot have tasks (TaskSyncUnavailable).
func UnavailableText(tr Translator) string {
	return tr.T("Tasks are not available for this account.")
}

// StatusText is an account's state in Preferences → Calendar; "" when
// there is nothing to say (idle, syncing, disabled).
func StatusText(a api.TaskAccount, tr Translator) string {
	switch a.Status {
	case api.TaskSyncOffline:
		return tr.T("Tasks are offline.")
	case api.TaskSyncAuthRequired:
		return tr.T("Tasks need a new sign-in.")
	case api.TaskSyncConsentRequired:
		return tr.T("Tasks need a new permission from Microsoft.")
	case api.TaskSyncUnavailable:
		return UnavailableText(tr)
	case api.TaskSyncError:
		return tr.T("The tasks could not be synchronised.")
	}
	return ""
}

// EmptyKind is why the Tasks view has nothing to show.
type EmptyKind int

// The empty states.
const (
	// EmptyNothing: the scope has no task.
	EmptyNothing EmptyKind = iota
	// EmptyLoading: the first task.list has not answered.
	EmptyLoading
	// EmptyNoBackend: the daemon is not reachable.
	EmptyNoBackend
	// EmptyHidden: the list chosen in the sidebar is hidden.
	EmptyHidden
)

// EmptyTitle is an empty state's heading for the scope.
func EmptyTitle(k EmptyKind, s Scope, tr Translator) string {
	switch k {
	case EmptyLoading:
		return tr.T("Loading Tasks…")
	case EmptyNoBackend:
		return tr.T("Tasks Unavailable")
	case EmptyHidden:
		return tr.T("This List Is Hidden")
	}
	if s.List != "" {
		return tr.T("No Tasks in This List")
	}
	switch s.Group {
	case api.TaskGroupUpcoming:
		return tr.T("Nothing Upcoming")
	case api.TaskGroupNoDate:
		return tr.T("No Tasks without a Date")
	case api.TaskGroupDone:
		return tr.T("No Done Tasks")
	}
	// TRANSLATORS: the Tasks view's empty state of the Today group.
	return tr.T("Nothing for Today")
}

// EmptyBody is an empty state's explanation; key is the client's label of
// the New Task key ("n"), "" for a client without one.
func EmptyBody(k EmptyKind, key string, tr Translator) string {
	switch k {
	case EmptyLoading:
		return ""
	case EmptyNoBackend:
		return tr.T("The Malachi Mail backend is not running.")
	case EmptyHidden:
		return tr.T("Show it with its checkbox in the sidebar.")
	}
	if key == "" {
		return tr.T("New tasks go to the default list.")
	}
	// TRANSLATORS: the Tasks view's empty state; %s is a key, e.g. "n".
	return fmt.Sprintf(tr.T("%s adds a task to the default list."), key)
}

// SearchTasks is the placeholder of the Tasks view's search field.
func SearchTasks(tr Translator) string {
	// TRANSLATORS: the placeholder of the search field of the Tasks view
	// (Ctrl+F); it searches the titles and notes of the tasks.
	return tr.T("Search Tasks")
}

// NoSearchResults is the Tasks view's empty state when the search found
// no task.
func NoSearchResults(tr Translator) string {
	// TRANSLATORS: the Tasks view's empty state while a search found no
	// task.
	return tr.T("No tasks match the search.")
}
