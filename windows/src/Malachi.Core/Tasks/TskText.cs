// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasks/text.go (ViewTitle, ListsHeading,
// LocalListName, LocalGroupTitle, LocalListNote, FlaggedEmailsName,
// UntitledList, ListName, Capsule, ListWithCapsule, UntitledTask,
// cleanTitle, CleanNotes, NewTask, EditTask, QuickAddPlaceholder,
// CreateTaskFromMessage, AddToTasks, DeadlineToTasks, InTasks, InTasksDone,
// TaskPill, ShowInMail, PreviewOnly, ErrorText, ConflictText, Reload,
// ToggleFailed, readOnlyReasonOf, ReadOnlyText, SyncTasksTitle,
// DefaultBadge, ConsentBanner, AllowTasks, ConsentOnline, UnavailableText,
// StatusText, EmptyKind, EmptyTitle, EmptyBody, SearchTasks,
// NoSearchResults); no Swift counterpart yet.
//
// The tasks' general texts: the view, the lists' names and capsules, the
// buttons, the errors by code, the read-only reasons and the states of W5.
//
// Windows: Go's (string, bool) of ErrorText is a string or null; Go's
// *api.Error is RpcError, whose data is JSON (Go's decoded map), so
// readOnlyReasonOf reads its "reason" member.

using System;
using System.Text.Json;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.I18n;

namespace Malachi.Core.Tasks;

public static partial class Tsk
{
    /// <summary>ViewTitle: the Tasks view's segment, the sidebar's group heading and the window's title in the view.</summary>
    public static string ViewTitle =>
        // TRANSLATORS: the Calendar's fifth view beside Day, Week, Month and
        // Agenda, and its sidebar group: the to-dos of the task lists.
        L10n.C("tasks", "Tasks");

    /// <summary>ListsHeading: heads the sidebar's task lists under the smart groups.</summary>
    public static string ListsHeading =>
        // TRANSLATORS: the Calendar sidebar's heading over the task lists.
        L10n.T("Task Lists");

    /// <summary>LocalListName: the name of the local list, which the daemon leaves to the client.</summary>
    public static string LocalListName =>
        // TRANSLATORS: the name of the one task list that lives only on this
        // computer.
        L10n.T("My Tasks");

    /// <summary>LocalGroupTitle: heads the local list's group in Preferences → Calendar (W5).</summary>
    public static string LocalGroupTitle =>
        // TRANSLATORS: Preferences → Calendar: the group of the task list kept
        // only on this computer, after the accounts' groups.
        L10n.T("This Computer");

    /// <summary>LocalListNote: the local list's line in Preferences (W5).</summary>
    public static string LocalListNote => L10n.T("Only on this computer, never sent anywhere.");

    /// <summary>FlaggedEmailsName: Microsoft To Do's flagged e-mails list when the server gave it no name.</summary>
    public static string FlaggedEmailsName =>
        // TRANSLATORS: Microsoft To Do's built-in list of the messages flagged
        // in Outlook.
        L10n.T("Flagged E-mails");

    /// <summary>UntitledList: a list without a name.</summary>
    public static string UntitledList => L10n.T("Untitled List");

    /// <summary>
    /// ListName: a list's name for display: the local list's own name, else
    /// the server's cleaned, FlaggedEmailsName or UntitledList when empty.
    /// </summary>
    public static string ListName(TaskList l)
    {
        ArgumentNullException.ThrowIfNull(l);
        if (IsLocal(l))
        {
            return LocalListName;
        }
        var n = Board.CleanLine(l.Name, API.Limits.MaxTaskListNameBytes);
        if (n.Length > 0)
        {
            return n;
        }
        return l.WellKnown?.Value == TaskListWellKnown.FlaggedEmails ? FlaggedEmailsName : UntitledList;
    }

    // The local list: its kind or its id (Go's l.Kind == local || l.ID == local).
    internal static bool IsLocal(TaskList l) => l.Kind.Value == TaskListKind.Local || l.Id == TaskListId.Local;

    /// <summary>Capsule: the kind capsule of a list or an account: LOCAL, M365, CALDAV; "" for an unknown kind.</summary>
    public static string Capsule(TaskListKind k) => k.Value switch
    {
        // TRANSLATORS: the capsule beside the task list kept only on this
        // computer; short, upper case like the other capsules (M365, CALDAV).
        TaskListKind.Local => L10n.T("LOCAL"),
        TaskListKind.Graph => "M365",
        TaskListKind.CalDAV => "CALDAV",
        _ => "",
    };

    /// <summary>ListWithCapsule: a list in one line, "Tasks (M365)" (the notification, the detail's List row).</summary>
    public static string ListWithCapsule(TaskList l)
    {
        var name = ListName(l);
        var c = Capsule(l.Kind);
        return c.Length == 0
            ? name
            // TRANSLATORS: a task list with its kind, e.g. "Tasks (M365)".
            : L10n.T("%s (%s)", name, c);
    }

    /// <summary>UntitledTask: a task without a title.</summary>
    public static string UntitledTask =>
        // TRANSLATORS: a task without a title.
        L10n.T("Untitled Task");

    // cleanTitle: a task's title for display, cleaned, UntitledTask when empty.
    internal static string CleanTitle(string? s)
    {
        var t = Board.CleanLine(s, API.Limits.MaxTaskTitleBytes);
        return t.Length == 0 ? UntitledTask : t;
    }

    /// <summary>CleanNotes: a task's notes for display, plain text with its line breaks, cleaned and capped.</summary>
    public static string CleanNotes(string? s) => Board.CleanBlock(s, API.Limits.MaxTaskNotesBytes);

    /// <summary>NewTask: the toolbar's +, the menu item and the editor window's title for a new task.</summary>
    public static string NewTask => L10n.T("New Task");

    /// <summary>EditTask: the editor window's title for an existing task.</summary>
    public static string EditTask => L10n.T("Edit Task");

    /// <summary>QuickAddPlaceholder: the placeholder of the row under the list that adds a task by its title (W1).</summary>
    public static string QuickAddPlaceholder =>
        // TRANSLATORS: the placeholder of the field under the task list: type
        // a title and press Enter.
        L10n.T("New Task…");

    /// <summary>CreateTaskFromMessage: the message menu's item (U15, W4).</summary>
    public static string CreateTaskFromMessage =>
        // TRANSLATORS: an item of a message's menu: opens New Task with the
        // message's subject.
        L10n.T("Create Task…");

    /// <summary>AddToTasks: the button beside a to-do the assistant wrote on a board case (U16, W4).</summary>
    public static string AddToTasks =>
        // TRANSLATORS: the button beside a to-do the assistant noted on a board
        // case: opens New Task with it.
        L10n.T("Add to Tasks…");

    /// <summary>DeadlineToTasks: the button beside a case's deadline, next to Add to Calendar… (W4).</summary>
    public static string DeadlineToTasks =>
        // TRANSLATORS: the button beside a deadline on the board, next to "Add
        // to Calendar…": opens New Task with the deadline.
        L10n.T("To Tasks…");

    /// <summary>InTasks: marks a to-do or a deadline of a case the user made a task of.</summary>
    public static string InTasks =>
        // TRANSLATORS: next to a to-do or deadline on the board: the user made
        // a task of it.
        L10n.T("In Tasks");

    /// <summary>InTasksDone: <see cref="InTasks"/> when that task is done.</summary>
    public static string InTasksDone =>
        // TRANSLATORS: next to a to-do or deadline on the board: the user made
        // a task of it and the task is done.
        L10n.T("In Tasks, done");

    /// <summary>TaskPill: the pill of a message with an open linked task in the message list (U19).</summary>
    public static string TaskPill =>
        // TRANSLATORS: the pill in the message list of a message that has an
        // open task.
        L10n.C("message list", "Task");

    /// <summary>ShowInMail: the detail's button to the linked message (the key m).</summary>
    public static string ShowInMail => L10n.T("Show in Mail");

    /// <summary>PreviewOnly: what a write says over the sample data (the calendar's sentence).</summary>
    public static string PreviewOnly => Cal.Text.PreviewOnly;

    /// <summary>
    /// ErrorText: the sentence of an error code of the tasks; null for a code
    /// the tasks have no sentence of (the caller's usual RPC text then).
    /// taskListReadOnly carries a reason (<see cref="ReadOnlyText"/>).
    /// </summary>
    public static string? ErrorText(RpcError? e) => e is null ? null : e.Code.Value switch
    {
        ErrorCode.TaskNotFound => L10n.T("The task no longer exists."),
        ErrorCode.TaskListNotFound => L10n.T("The task list no longer exists."),
        ErrorCode.TaskConflict => ConflictText,
        ErrorCode.TasksConsentRequired => L10n.T("Tasks need a new permission from Microsoft."),
        ErrorCode.TaskListReadOnly => ReadOnlyText(ReadOnlyReasonOf(e)),
        ErrorCode.RecurrenceUnsupported => ReadOnlyText(TaskReadOnlyReason.Recurring),
        ErrorCode.Offline or ErrorCode.Unavailable or ErrorCode.NetworkError =>
            L10n.T("The task could not be saved: the server is not reachable."),
        _ => null,
    };

    /// <summary>ConflictText: a conflict's sentence (W5); the view offers Reload.</summary>
    public static string ConflictText => L10n.T("The task was changed elsewhere meanwhile.");

    /// <summary>Reload: the button of a conflict, the task as the server has it.</summary>
    public static string Reload =>
        // TRANSLATORS: the button after a task was changed elsewhere: show the
        // task as the server has it (the editor keeps what the user changed).
        L10n.C("tasks", "Reload");

    /// <summary>ToggleFailed: the sentence of a refused check mark (W5): the reason, then that the mark was put back.</summary>
    public static string ToggleFailed(RpcError? e)
    {
        if (e is not null)
        {
            switch (e.Code.Value)
            {
                case ErrorCode.Offline or ErrorCode.Unavailable or ErrorCode.NetworkError:
                    // TRANSLATORS: a task's check mark was refused because the
                    // server cannot be reached; the client unchecked it again.
                    return L10n.T("The task could not be saved: the server is not reachable. The check mark was put back.");
                case ErrorCode.TaskConflict:
                    return ConflictText;
            }
            if (ErrorText(e) is { } t)
            {
                return t;
            }
        }
        // TRANSLATORS: a task's check mark was refused; the client unchecked it
        // again.
        return L10n.T("The task could not be saved. The check mark was put back.");
    }

    // readOnlyReasonOf: the reason of a taskListReadOnly's data.
    private static TaskReadOnlyReason ReadOnlyReasonOf(RpcError e) =>
        e.Data is { ValueKind: JsonValueKind.Object } d && d.TryGetProperty("reason", out var r) && r.ValueKind == JsonValueKind.String
            ? new TaskReadOnlyReason(r.GetString() ?? "")
            : new TaskReadOnlyReason("");

    /// <summary>ReadOnlyText: explains why a task cannot be changed.</summary>
    public static string ReadOnlyText(TaskReadOnlyReason r) => r.Value switch
    {
        TaskReadOnlyReason.List => L10n.T("This task list cannot be changed."),
        TaskReadOnlyReason.Recurring => L10n.T("Repeating tasks can only be read in Malachi Mail for now. Change or complete them where they were made."),
        TaskReadOnlyReason.Assigned => L10n.T("Someone else assigned this task; it can be changed only where it was assigned."),
        TaskReadOnlyReason.Cancelled => L10n.T("This task was cancelled."),
        TaskReadOnlyReason.FlaggedEmails => L10n.T("Flagged e-mails can only be read here; change them in Outlook."),
        _ => L10n.T("This task cannot be changed."),
    };

    /// <summary>SyncTasksTitle: the switch's row.</summary>
    public static string SyncTasksTitle =>
        // TRANSLATORS: Preferences → Calendar: the switch of an account that
        // synchronizes its task lists.
        L10n.T("Synchronize Tasks");

    /// <summary>DefaultBadge: marks the default list in Preferences.</summary>
    public static string DefaultBadge =>
        // TRANSLATORS: Preferences → Calendar: beside the task list new tasks
        // go to.
        L10n.C("task list", "default");

    // ------------------------------------------------------------------
    // States (W5)
    // ------------------------------------------------------------------

    /// <summary>ConsentBanner: the banner of a Microsoft account whose sign-in lacks the tasks' permission; who is its address or name.</summary>
    public static string ConsentBanner(string who) =>
        // TRANSLATORS: the Tasks view's banner; %s is an account's address.
        L10n.T("The tasks of the account %s need a new permission from Microsoft.", who);

    /// <summary>AllowTasks: the consent banner's button (account.oauthStart with tasks).</summary>
    public static string AllowTasks => L10n.T("Allow Tasks…");

    /// <summary>ConsentOnline: the advice for a sign-in the daemon does not own.</summary>
    public static string ConsentOnline => L10n.T("Allow task access in the account’s own sign-in settings.");

    /// <summary>UnavailableText: an account's line in Preferences when its mailbox cannot have tasks.</summary>
    public static string UnavailableText => L10n.T("Tasks are not available for this account.");

    /// <summary>StatusText: an account's state in Preferences → Calendar; "" when there is nothing to say.</summary>
    public static string StatusText(TaskAccount a)
    {
        ArgumentNullException.ThrowIfNull(a);
        return a.Status.Value switch
        {
            TaskSyncStatus.Offline => L10n.T("Tasks are offline."),
            TaskSyncStatus.AuthRequired => L10n.T("Tasks need a new sign-in."),
            TaskSyncStatus.ConsentRequired => L10n.T("Tasks need a new permission from Microsoft."),
            TaskSyncStatus.Unavailable => UnavailableText,
            TaskSyncStatus.Error => L10n.T("The tasks could not be synchronised."),
            _ => "",
        };
    }

    /// <summary>EmptyKind: why the Tasks view has nothing to show.</summary>
    public enum EmptyKind
    {
        /// <summary>The scope has no task.</summary>
        Nothing,

        /// <summary>The first task.list has not answered.</summary>
        Loading,

        /// <summary>The daemon is not reachable.</summary>
        NoBackend,

        /// <summary>The list chosen in the sidebar is hidden.</summary>
        Hidden,
    }

    /// <summary>EmptyTitle: an empty state's heading for the scope.</summary>
    public static string EmptyTitle(EmptyKind k, Scope s)
    {
        switch (k)
        {
            case EmptyKind.Loading:
                return L10n.T("Loading Tasks…");
            case EmptyKind.NoBackend:
                return L10n.T("Tasks Unavailable");
            case EmptyKind.Hidden:
                return L10n.T("This List Is Hidden");
        }
        if (IsList(s))
        {
            return L10n.T("No Tasks in This List");
        }
        return s.Group.Value switch
        {
            TaskGroup.Upcoming => L10n.T("Nothing Upcoming"),
            TaskGroup.NoDate => L10n.T("No Tasks without a Date"),
            TaskGroup.Done => L10n.T("No Done Tasks"),
            // TRANSLATORS: the Tasks view's empty state of the Today group.
            _ => L10n.T("Nothing for Today"),
        };
    }

    /// <summary>EmptyBody: an empty state's explanation; key is the client's label of the New Task key ("n"), "" for none.</summary>
    public static string EmptyBody(EmptyKind k, string key)
    {
        ArgumentNullException.ThrowIfNull(key);
        return k switch
        {
            EmptyKind.Loading => "",
            EmptyKind.NoBackend => L10n.T("The Malachi Mail backend is not running."),
            EmptyKind.Hidden => L10n.T("Show it with its checkbox in the sidebar."),
            _ when key.Length == 0 => L10n.T("New tasks go to the default list."),
            // TRANSLATORS: the Tasks view's empty state; %s is a key, e.g. "n".
            _ => L10n.T("%s adds a task to the default list.", key),
        };
    }

    /// <summary>SearchTasks: the placeholder of the Tasks view's search field.</summary>
    public static string SearchTasks =>
        // TRANSLATORS: the placeholder of the search field of the Tasks view
        // (Ctrl+F); it searches the titles and notes of the tasks.
        L10n.T("Search Tasks");

    /// <summary>NoSearchResults: the Tasks view's empty state when the search found no task.</summary>
    public static string NoSearchResults =>
        // TRANSLATORS: the Tasks view's empty state while a search found no
        // task.
        L10n.T("No tasks match the search.");
}
