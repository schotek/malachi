// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Windows mirror of the tasks contract, written before a Swift mirror; Go:
// backend/pkg/api/tasks.go (all of it), the task parts of types.go
// (AccountConfig.Tasks, AccountOAuthStartParams.Tasks,
// MessageSummary.HasTask, ThreadSummary.TaskCount) and board.go
// (BoardAnnotation.TaskLinks, BoardDue.TaskID/TaskDone); contract:
// docs/api.md §4.23, §4.13 (board.linkTask), §4.18 (task proposals), §2, §5;
// design: docs/plans/tasks.md.
//
// Task lists and tasks: the Microsoft To Do lists of a graph account, the
// VTODO collections of a caldav account, and the one local list. Every
// string of a list or a task that comes from a server (list names, titles,
// notes) is untrusted display text the daemon cleaned, shown as plain text.
//
// Windows: Go's Task is TaskItem and Go's TaskStatus TaskItemStatus,
// because System.Threading.Tasks.Task and TaskStatus are in scope wherever
// a file awaits anything. Go's TaskAlertState is an alias of
// EventAlertState, which TaskAlert takes as it is. The limits of tasks.go
// are in API.Limits.

using System;
using System.Collections.Generic;
using System.Text.Json.Serialization;

namespace Malachi.Core.Api;

// ----------------------------------------------------------------------
// Identifiers and enumerations
// ----------------------------------------------------------------------

/// <summary>api.TaskListID: a task list (<c>tl_…</c>), opaque; <see cref="Local"/> is the local list.</summary>
[JsonConverter(typeof(StringWireValueConverter<TaskListId>))]
public readonly record struct TaskListId(string Value) : IOpaqueId<TaskListId>
{
    /// <summary>
    /// api.TaskListLocal: the local list ("My Tasks"), which always exists,
    /// belongs to no account, never goes to the network and cannot be renamed
    /// or removed.
    /// </summary>
    public static readonly TaskListId Local = new("local");

    /// <summary>The identifier of a wire string.</summary>
    public static implicit operator TaskListId(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.TaskID: a task (<c>tk_…</c>), the daemon's own id, opaque.</summary>
[JsonConverter(typeof(StringWireValueConverter<TaskId>))]
public readonly record struct TaskId(string Value) : IOpaqueId<TaskId>
{
    /// <summary>The identifier of a wire string.</summary>
    public static implicit operator TaskId(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.TaskAlertID: one fired reminder of a task (<c>ta_…</c>), opaque.</summary>
[JsonConverter(typeof(StringWireValueConverter<TaskAlertId>))]
public readonly record struct TaskAlertId(string Value) : IOpaqueId<TaskAlertId>
{
    /// <summary>The identifier of a wire string.</summary>
    public static implicit operator TaskAlertId(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.TaskListKind: where a task list comes from; an unknown value is a read-only list of an unknown source.</summary>
[JsonConverter(typeof(StringWireValueConverter<TaskListKind>))]
public readonly record struct TaskListKind(string Value) : IWireEnumeration<TaskListKind>
{
    /// <summary>The local list.</summary>
    public const string Local = "local";

    /// <summary>A Microsoft To Do list of a graph account.</summary>
    public const string Graph = "graph";

    /// <summary>A VTODO collection of a caldav account.</summary>
    public const string CalDAV = "caldav";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator TaskListKind(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.TaskListWellKnown: a Microsoft To Do built-in list ("" none); an unknown value is "".</summary>
[JsonConverter(typeof(StringWireValueConverter<TaskListWellKnown>))]
public readonly record struct TaskListWellKnown(string Value) : IWireEnumeration<TaskListWellKnown>
{
    /// <summary>No built-in list.</summary>
    public const string None = "";

    /// <summary>To Do's "Tasks".</summary>
    public const string Default = "default";

    /// <summary>Outlook's flagged messages; read only, hidden by default.</summary>
    public const string FlaggedEmails = "flaggedEmails";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator TaskListWellKnown(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.TaskStatus: where a task stands; an unknown value is open.</summary>
[JsonConverter(typeof(StringWireValueConverter<TaskItemStatus>))]
public readonly record struct TaskItemStatus(string Value) : IWireEnumeration<TaskItemStatus>
{
    /// <summary>Not done.</summary>
    public const string Open = "open";

    /// <summary>Done.</summary>
    public const string Done = "done";

    /// <summary>Closed without being done; read only.</summary>
    public const string Cancelled = "cancelled";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator TaskItemStatus(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.TaskImportance: Graph importance; VTODO PRIORITY 1–4 high, 5 and 0 normal, 6–9 low.</summary>
[JsonConverter(typeof(StringWireValueConverter<TaskImportance>))]
public readonly record struct TaskImportance(string Value) : IWireEnumeration<TaskImportance>
{
    /// <summary>Low.</summary>
    public const string Low = "low";

    /// <summary>Normal.</summary>
    public const string Normal = "normal";

    /// <summary>High.</summary>
    public const string High = "high";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator TaskImportance(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.TaskReadOnlyReason: why a task cannot be changed; an unknown value is a reason the client does not know.</summary>
[JsonConverter(typeof(StringWireValueConverter<TaskReadOnlyReason>))]
public readonly record struct TaskReadOnlyReason(string Value) : IWireEnumeration<TaskReadOnlyReason>
{
    /// <summary>The list is read only.</summary>
    public const string List = "list";

    /// <summary>The task repeats; recurring tasks are read only in this version.</summary>
    public const string Recurring = "recurring";

    /// <summary>A VTODO assigned by someone else.</summary>
    public const string Assigned = "assigned";

    /// <summary>The task is cancelled.</summary>
    public const string Cancelled = "cancelled";

    /// <summary>A task of Microsoft To Do's flagged e-mails list.</summary>
    public const string FlaggedEmails = "flaggedEmails";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator TaskReadOnlyReason(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.TaskGroup: a smart group of <c>task.list</c> across the visible lists.</summary>
[JsonConverter(typeof(StringWireValueConverter<TaskGroup>))]
public readonly record struct TaskGroup(string Value) : IWireEnumeration<TaskGroup>
{
    /// <summary>Due today or earlier (overdue included).</summary>
    public const string Today = "today";

    /// <summary>Due before today.</summary>
    public const string Overdue = "overdue";

    /// <summary>Due after today.</summary>
    public const string Upcoming = "upcoming";

    /// <summary>No due date.</summary>
    public const string NoDate = "noDate";

    /// <summary>Every open task.</summary>
    public const string Open = "open";

    /// <summary>Done and cancelled tasks, the most recently completed first.</summary>
    public const string Done = "done";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator TaskGroup(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.TaskSyncStatus: the state of an account's task synchronisation.</summary>
[JsonConverter(typeof(StringWireValueConverter<TaskSyncStatus>))]
public readonly record struct TaskSyncStatus(string Value) : IWireEnumeration<TaskSyncStatus>
{
    /// <summary>Idle.</summary>
    public const string Idle = "idle";

    /// <summary>Synchronising.</summary>
    public const string Syncing = "syncing";

    /// <summary>Offline.</summary>
    public const string Offline = "offline";

    /// <summary>Needs a new sign-in.</summary>
    public const string AuthRequired = "authRequired";

    /// <summary>Graph only: the sign-in lacks Tasks.ReadWrite.</summary>
    public const string ConsentRequired = "consentRequired";

    /// <summary>The account cannot have tasks; not an error of the account.</summary>
    public const string Unavailable = "unavailable";

    /// <summary>An error.</summary>
    public const string Error = "error";

    /// <summary><see cref="TasksConfig.Sync"/> off.</summary>
    public const string Disabled = "disabled";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator TaskSyncStatus(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.BoardTaskSource: what of a board case a task was made from (<c>board.linkTask</c>).</summary>
[JsonConverter(typeof(StringWireValueConverter<BoardTaskSource>))]
public readonly record struct BoardTaskSource(string Value) : IWireEnumeration<BoardTaskSource>
{
    /// <summary>The annotation's deadline.</summary>
    public const string Due = "due";

    /// <summary>One of the annotation's to-dos.</summary>
    public const string Task = "task";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator BoardTaskSource(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

// ----------------------------------------------------------------------
// Accounts and error data
// ----------------------------------------------------------------------

/// <summary>api.TasksConfig: the tasks part of a graph or caldav account (<see cref="AccountConfig.Tasks"/>).</summary>
public sealed record TasksConfig
{
    /// <summary>Synchronise the account's task lists.</summary>
    [JsonPropertyName("sync")]
    public bool Sync { get; init; }

    /// <summary>
    /// api.TasksConfig.TasksOn: <paramref name="config"/> resolved for an
    /// account of <paramref name="kind"/>: absent is off for graph, on for caldav.
    /// </summary>
    public static bool TasksOn(TasksConfig? config, AccountKind kind) => config?.Sync ?? kind.Value == AccountKind.CalDAV;
}

/// <summary>api.TasksConsentRequiredData: the <c>data</c> of tasksConsentRequired.</summary>
public sealed record TasksConsentRequiredData
{
    /// <summary>The account.</summary>
    [JsonPropertyName("accountId")]
    public required AccountId AccountId { get; init; }

    /// <summary><c>account.oauthStart</c> with <see cref="AccountOAuthStartParams.Tasks"/> can fix it.</summary>
    [JsonPropertyName("signIn")]
    public bool SignIn { get; init; }
}

/// <summary>api.TaskConflictData: the <c>data</c> of taskConflict, the server's current task.</summary>
public sealed record TaskConflictData
{
    /// <summary>The server's task, as <c>task.get</c> returns it.</summary>
    [JsonPropertyName("server")]
    public required TaskItem Server { get; init; }
}

/// <summary>api.TaskListReadOnlyData: the <c>data</c> of taskListReadOnly.</summary>
public sealed record TaskListReadOnlyData
{
    /// <summary>Why.</summary>
    [JsonPropertyName("reason")]
    public TaskReadOnlyReason Reason { get; init; } = new("");
}

// ----------------------------------------------------------------------
// Common types
// ----------------------------------------------------------------------

/// <summary>api.TaskList: one task list.</summary>
public sealed record TaskList
{
    /// <summary>The list.</summary>
    [JsonPropertyName("id")]
    public required TaskListId Id { get; init; }

    /// <summary>Its account; null for the local list.</summary>
    [JsonPropertyName("accountId")]
    public AccountId? AccountId { get; init; }

    /// <summary>Where it comes from.</summary>
    [JsonPropertyName("kind")]
    public required TaskListKind Kind { get; init; }

    /// <summary>The server's name; "" for the local list (the client names it).</summary>
    [JsonPropertyName("name")]
    public string Name { get; init => field = value ?? ""; } = "";

    /// <summary><c>#rrggbb</c>, lower case, always valid.</summary>
    [JsonPropertyName("color")]
    public string Color { get; init => field = value ?? ""; } = "";

    /// <summary>The list cannot be changed.</summary>
    [JsonPropertyName("readOnly")]
    public bool ReadOnly { get; init; }

    /// <summary>A Microsoft To Do built-in list; null none.</summary>
    [JsonPropertyName("wellKnown")]
    public TaskListWellKnown? WellKnown { get; init; }

    /// <summary>The user's choice; hidden lists are left out of the smart groups and the calendar's rows.</summary>
    [JsonPropertyName("visible")]
    public bool Visible { get; init; }

    /// <summary>The list new tasks go to when none is named; left out when false.</summary>
    [JsonPropertyName("isDefault")]
    public bool? IsDefault { get; init; }

    /// <summary>The open tasks stored.</summary>
    [JsonPropertyName("openCount")]
    public int OpenCount { get; init; }

    /// <summary>The last pass.</summary>
    [JsonPropertyName("lastSyncAt")]
    public DateTimeOffset? LastSyncAt { get; init; }
}

/// <summary>api.TaskAccount: an account with the tasks capability (<c>taskList.list</c>).</summary>
public sealed record TaskAccount
{
    /// <summary>The account.</summary>
    [JsonPropertyName("accountId")]
    public required AccountId AccountId { get; init; }

    /// <summary>graph or caldav.</summary>
    [JsonPropertyName("kind")]
    public required TaskListKind Kind { get; init; }

    /// <summary><see cref="TasksConfig"/> resolved.</summary>
    [JsonPropertyName("sync")]
    public bool Sync { get; init; }

    /// <summary>The state of its synchronisation.</summary>
    [JsonPropertyName("status")]
    public required TaskSyncStatus Status { get; init; }

    /// <summary>The last pass.</summary>
    [JsonPropertyName("lastSync")]
    public DateTimeOffset? LastSync { get; init; }

    /// <summary>The last error.</summary>
    [JsonPropertyName("error")]
    public RpcError? Error { get; init; }
}

/// <summary>api.TaskGroupCounts: the open tasks of the visible lists in the smart groups.</summary>
public sealed record TaskGroupCounts
{
    /// <summary>Due today or earlier.</summary>
    [JsonPropertyName("today")]
    public int Today { get; init; }

    /// <summary>Due before today.</summary>
    [JsonPropertyName("overdue")]
    public int Overdue { get; init; }

    /// <summary>Due after today.</summary>
    [JsonPropertyName("upcoming")]
    public int Upcoming { get; init; }

    /// <summary>Without a due date.</summary>
    [JsonPropertyName("noDate")]
    public int NoDate { get; init; }
}

/// <summary>
/// api.TaskDue: a task's due date, a day with a time only where the source
/// keeps one. As input, an empty <see cref="Date"/> removes the due date.
/// </summary>
public sealed record TaskDue
{
    /// <summary>The day.</summary>
    [JsonPropertyName("date")]
    public CalendarDate Date { get; init; } = new("");

    /// <summary>The wall-clock time on <see cref="Date"/>, <c>HH:MM</c>; null the day.</summary>
    [JsonPropertyName("time")]
    public string? Time { get; init; }

    /// <summary>The zone of <see cref="Time"/>; null floating.</summary>
    [JsonPropertyName("timeZone")]
    public TimeZoneName? TimeZone { get; init; }
}

/// <summary>api.TaskReminder: a task's reminder as input; a null <see cref="At"/> removes it.</summary>
public sealed record TaskReminder
{
    /// <summary>When it fires.</summary>
    [JsonPropertyName("at")]
    public DateTimeOffset? At { get; init; }
}

/// <summary>api.TaskLink: the message and the board case a task was made from (the daemon's links).</summary>
public sealed record TaskLink
{
    /// <summary>The account of the message and of the case.</summary>
    [JsonPropertyName("accountId")]
    public AccountId? AccountId { get; init; }

    /// <summary>The linked message's Message-ID header.</summary>
    [JsonPropertyName("rfcMessageId")]
    public string? RfcMessageId { get; init; }

    /// <summary>A stored copy of that message; null when none is stored.</summary>
    [JsonPropertyName("messageId")]
    public MessageId? MessageId { get; init; }

    /// <summary>The message's subject, cleaned.</summary>
    [JsonPropertyName("subject")]
    public string? Subject { get; init; }

    /// <summary>The message's sender.</summary>
    [JsonPropertyName("from")]
    public Address? From { get; init; }

    /// <summary>The board case the task was made from, while it exists.</summary>
    [JsonPropertyName("caseId")]
    public BoardCaseId? CaseId { get; init; }

    /// <summary>The state the case shows.</summary>
    [JsonPropertyName("caseState")]
    public BoardState? CaseState { get; init; }

    /// <summary>The case is done; left out when false.</summary>
    [JsonPropertyName("caseDone")]
    public bool? CaseDone { get; init; }
}

/// <summary>
/// api.Task: one task. In <c>task.list</c> and <c>task.search</c> the notes
/// and links are absent (<see cref="HasNotes"/> says whether there are notes).
/// </summary>
public sealed record TaskItem
{
    /// <summary>The task.</summary>
    [JsonPropertyName("id")]
    public required TaskId Id { get; init; }

    /// <summary>Its list.</summary>
    [JsonPropertyName("listId")]
    public required TaskListId ListId { get; init; }

    /// <summary>Its account; null for a task of the local list.</summary>
    [JsonPropertyName("accountId")]
    public AccountId? AccountId { get; init; }

    /// <summary>The title, display text.</summary>
    [JsonPropertyName("title")]
    public string Title { get; init => field = value ?? ""; } = "";

    /// <summary>Plain text.</summary>
    [JsonPropertyName("notes")]
    public string? Notes { get; init; }

    /// <summary>The http(s) links found in the notes.</summary>
    [JsonPropertyName("links")]
    public IReadOnlyList<string>? Links { get; init; }

    /// <summary>Lists only: there are notes; left out when false.</summary>
    [JsonPropertyName("hasNotes")]
    public bool? HasNotes { get; init; }

    /// <summary>Where it stands.</summary>
    [JsonPropertyName("status")]
    public TaskItemStatus Status { get; init; } = new(TaskItemStatus.Open);

    /// <summary>When it was done.</summary>
    [JsonPropertyName("completedAt")]
    public DateTimeOffset? CompletedAt { get; init; }

    /// <summary>The due date.</summary>
    [JsonPropertyName("due")]
    public TaskDue? Due { get; init; }

    /// <summary>The reminder.</summary>
    [JsonPropertyName("remindAt")]
    public DateTimeOffset? RemindAt { get; init; }

    /// <summary>The importance.</summary>
    [JsonPropertyName("importance")]
    public TaskImportance Importance { get; init; } = new(TaskImportance.Normal);

    /// <summary>A repeating task's rule, read only.</summary>
    [JsonPropertyName("recurrence")]
    public Recurrence? Recurrence { get; init; }

    /// <summary>The subtasks, kept and only counted; left out when 0.</summary>
    [JsonPropertyName("subtaskCount")]
    public int? SubtaskCount { get; init; }

    /// <summary>The task cannot be changed.</summary>
    [JsonPropertyName("readOnly")]
    public bool ReadOnly { get; init; }

    /// <summary>Why it cannot be changed.</summary>
    [JsonPropertyName("readOnlyReason")]
    public TaskReadOnlyReason? ReadOnlyReason { get; init; }

    /// <summary>The server's version, opaque; the writes send it back.</summary>
    [JsonPropertyName("version")]
    public string Version { get; init => field = value ?? ""; } = "";

    /// <summary>When it was made.</summary>
    [JsonPropertyName("created")]
    public DateTimeOffset? Created { get; init; }

    /// <summary>When it was last changed.</summary>
    [JsonPropertyName("modified")]
    public DateTimeOffset? Modified { get; init; }

    /// <summary>What it was made from.</summary>
    [JsonPropertyName("link")]
    public TaskLink? Link { get; init; }
}

/// <summary>
/// api.TaskInput: a task as <c>task.create</c> and <c>task.update</c> take
/// it. A null member is not given: <c>task.create</c> leaves it empty and
/// <c>task.update</c> keeps its value.
/// </summary>
public sealed record TaskInput
{
    /// <summary>Required by <c>task.create</c>, never "".</summary>
    [JsonPropertyName("title")]
    public string? Title { get; init; }

    /// <summary>Plain text; "" removes.</summary>
    [JsonPropertyName("notes")]
    public string? Notes { get; init; }

    /// <summary>An empty <see cref="TaskDue.Date"/> removes it.</summary>
    [JsonPropertyName("due")]
    public TaskDue? Due { get; init; }

    /// <summary>A reminder without <see cref="TaskReminder.At"/> removes it.</summary>
    [JsonPropertyName("reminder")]
    public TaskReminder? Reminder { get; init; }

    /// <summary>The importance.</summary>
    [JsonPropertyName("importance")]
    public TaskImportance? Importance { get; init; }
}

/// <summary>api.TaskAlert: a task reminder <c>notify.taskAlert</c> announces.</summary>
public sealed record TaskAlert
{
    /// <summary>The alert.</summary>
    [JsonPropertyName("alertId")]
    public required TaskAlertId AlertId { get; init; }

    /// <summary>Due or dismissed (Go's TaskAlertState, an alias of EventAlertState).</summary>
    [JsonPropertyName("state")]
    public required EventAlertState State { get; init; }

    /// <summary>The task.</summary>
    [JsonPropertyName("taskId")]
    public required TaskId TaskId { get; init; }

    /// <summary>Its list.</summary>
    [JsonPropertyName("listId")]
    public required TaskListId ListId { get; init; }

    /// <summary>Its account; null for the local list.</summary>
    [JsonPropertyName("accountId")]
    public AccountId? AccountId { get; init; }

    /// <summary>Display text.</summary>
    [JsonPropertyName("title")]
    public string Title { get; init => field = value ?? ""; } = "";

    /// <summary>The due date.</summary>
    [JsonPropertyName("due")]
    public TaskDue? Due { get; init; }

    /// <summary>When it fired.</summary>
    [JsonPropertyName("remindAt")]
    public required DateTimeOffset RemindAt { get; init; }

    /// <summary>The importance.</summary>
    [JsonPropertyName("importance")]
    public TaskImportance Importance { get; init; } = new(TaskImportance.Normal);

    /// <summary>Done may complete the task (it is not read only).</summary>
    [JsonPropertyName("canComplete")]
    public bool CanComplete { get; init; }
}

// ----------------------------------------------------------------------
// taskList.* and task.*
// ----------------------------------------------------------------------

/// <summary>The params of <c>taskList.list</c>; the zone names "today" for the counts.</summary>
public sealed record TaskListListParams
{
    /// <summary>Null: the local list and every account.</summary>
    [JsonPropertyName("accountId")]
    public AccountId? AccountId { get; init; }

    /// <summary>Null: the daemon's zone.</summary>
    [JsonPropertyName("timeZone")]
    public TimeZoneName? TimeZone { get; init; }
}

/// <summary>The result of <c>taskList.list</c>.</summary>
public sealed record TaskListListResult
{
    /// <summary>The local list first, then per account.</summary>
    [JsonPropertyName("lists")]
    [JsonConverter(typeof(NullAsEmptyListConverter<TaskList>))]
    public IReadOnlyList<TaskList> Lists { get; init => field = value ?? []; } = [];

    /// <summary>The accounts with the tasks capability.</summary>
    [JsonPropertyName("accounts")]
    [JsonConverter(typeof(NullAsEmptyListConverter<TaskAccount>))]
    public IReadOnlyList<TaskAccount> Accounts { get; init => field = value ?? []; } = [];

    /// <summary>The smart groups' counts.</summary>
    [JsonPropertyName("counts")]
    public TaskGroupCounts Counts { get; init => field = value ?? new(); } = new();
}

/// <summary>The params of <c>taskList.set</c>: a null member keeps its value; <see cref="IsDefault"/> takes true only.</summary>
public sealed record TaskListSetParams
{
    /// <summary>The list.</summary>
    [JsonPropertyName("listId")]
    public required TaskListId ListId { get; init; }

    /// <summary>Show or hide it.</summary>
    [JsonPropertyName("visible")]
    public bool? Visible { get; init; }

    /// <summary>Make it the default.</summary>
    [JsonPropertyName("isDefault")]
    public bool? IsDefault { get; init; }
}

/// <summary>The result of <c>taskList.set</c>.</summary>
public sealed record TaskListSetResult
{
    /// <summary>The list after it.</summary>
    [JsonPropertyName("list")]
    public required TaskList List { get; init; }
}

/// <summary>
/// The params of <c>task.list</c>: a <see cref="Group"/>, or a range of due
/// dates <see cref="From"/>–<see cref="To"/> (To exclusive).
/// </summary>
public sealed record TaskListParams
{
    /// <summary>A smart group.</summary>
    [JsonPropertyName("group")]
    public TaskGroup? Group { get; init; }

    /// <summary>The first day of a range.</summary>
    [JsonPropertyName("from")]
    public CalendarDate? From { get; init; }

    /// <summary>The day after the range.</summary>
    [JsonPropertyName("to")]
    public CalendarDate? To { get; init; }

    /// <summary>These lists only (null: every visible list).</summary>
    [JsonPropertyName("listIds")]
    public IReadOnlyList<TaskListId>? ListIds { get; init; }

    /// <summary>The hidden lists too; left out when false.</summary>
    [JsonPropertyName("includeHidden")]
    public bool? IncludeHidden { get; init; }

    /// <summary>Null: the daemon's zone.</summary>
    [JsonPropertyName("timeZone")]
    public TimeZoneName? TimeZone { get; init; }

    /// <summary>The slice.</summary>
    [JsonPropertyName("page")]
    public Page Page { get; init => field = value ?? new(); } = new();
}

/// <summary>The result of <c>task.list</c>.</summary>
public sealed record TaskListResult
{
    /// <summary>The tasks, without notes and links.</summary>
    [JsonPropertyName("tasks")]
    [JsonConverter(typeof(NullAsEmptyListConverter<TaskItem>))]
    public IReadOnlyList<TaskItem> Tasks { get; init => field = value ?? []; } = [];

    /// <summary>The paging.</summary>
    [JsonPropertyName("page")]
    public PageInfo Page { get; init => field = value ?? new() { Total = -1 }; } = new() { Total = -1 };
}

/// <summary>The params of <c>task.get</c>.</summary>
public sealed record TaskGetParams
{
    /// <summary>The task.</summary>
    [JsonPropertyName("taskId")]
    public required TaskId TaskId { get; init; }
}

/// <summary>The result of <c>task.get</c>.</summary>
public sealed record TaskGetResult
{
    /// <summary>The task with its notes and link.</summary>
    [JsonPropertyName("task")]
    public required TaskItem Task { get; init; }
}

/// <summary>The params of <c>task.create</c>; a null list is the default list.</summary>
public sealed record TaskCreateParams
{
    /// <summary>The list; null the default one.</summary>
    [JsonPropertyName("listId")]
    public TaskListId? ListId { get; init; }

    /// <summary>The task.</summary>
    [JsonPropertyName("task")]
    public required TaskInput Task { get; init; }

    /// <summary>Links the task to a stored message.</summary>
    [JsonPropertyName("message")]
    public MessageRef? Message { get; init; }
}

/// <summary>The result of <c>task.create</c>.</summary>
public sealed record TaskCreateResult
{
    /// <summary>The task made.</summary>
    [JsonPropertyName("task")]
    public required TaskItem Task { get; init; }
}

/// <summary>The params of <c>task.update</c>.</summary>
public sealed record TaskUpdateParams
{
    /// <summary>The task.</summary>
    [JsonPropertyName("taskId")]
    public required TaskId TaskId { get; init; }

    /// <summary>The version the change is made against.</summary>
    [JsonPropertyName("version")]
    public string Version { get; init => field = value ?? ""; } = "";

    /// <summary>The patch.</summary>
    [JsonPropertyName("task")]
    public required TaskInput Task { get; init; }
}

/// <summary>The result of <c>task.update</c>.</summary>
public sealed record TaskUpdateResult
{
    /// <summary>The task after it.</summary>
    [JsonPropertyName("task")]
    public required TaskItem Task { get; init; }
}

/// <summary>The params of <c>task.complete</c>: Done false opens it again; a null version is no check.</summary>
public sealed record TaskCompleteParams
{
    /// <summary>The task.</summary>
    [JsonPropertyName("taskId")]
    public required TaskId TaskId { get; init; }

    /// <summary>Done or open again.</summary>
    [JsonPropertyName("done")]
    public bool Done { get; init; }

    /// <summary>The version; null no check.</summary>
    [JsonPropertyName("version")]
    public string? Version { get; init; }
}

/// <summary>The result of <c>task.complete</c>.</summary>
public sealed record TaskCompleteResult
{
    /// <summary>The task after it.</summary>
    [JsonPropertyName("task")]
    public required TaskItem Task { get; init; }
}

/// <summary>The params of <c>task.delete</c>.</summary>
public sealed record TaskDeleteParams
{
    /// <summary>The task.</summary>
    [JsonPropertyName("taskId")]
    public required TaskId TaskId { get; init; }

    /// <summary>The version.</summary>
    [JsonPropertyName("version")]
    public string Version { get; init => field = value ?? ""; } = "";
}

/// <summary>The params of <c>task.search</c>.</summary>
public sealed record TaskSearchParams
{
    /// <summary>1 to 256 bytes.</summary>
    [JsonPropertyName("query")]
    public required string Query { get; init; }

    /// <summary>These lists only.</summary>
    [JsonPropertyName("listIds")]
    public IReadOnlyList<TaskListId>? ListIds { get; init; }

    /// <summary>Done tasks too; left out when false.</summary>
    [JsonPropertyName("includeDone")]
    public bool? IncludeDone { get; init; }

    /// <summary>Null: the default.</summary>
    [JsonPropertyName("limit")]
    public int? Limit { get; init; }
}

/// <summary>The result of <c>task.search</c>.</summary>
public sealed record TaskSearchResult
{
    /// <summary>The tasks found.</summary>
    [JsonPropertyName("tasks")]
    [JsonConverter(typeof(NullAsEmptyListConverter<TaskItem>))]
    public IReadOnlyList<TaskItem> Tasks { get; init => field = value ?? []; } = [];

    /// <summary>How many there are (≤ 1000).</summary>
    [JsonPropertyName("total")]
    public int Total { get; init; }
}

/// <summary>The params of <c>task.snoozeAlert</c>: 1 to 1440 minutes.</summary>
public sealed record TaskSnoozeAlertParams
{
    /// <summary>The alert.</summary>
    [JsonPropertyName("alertId")]
    public required TaskAlertId AlertId { get; init; }

    /// <summary>How long.</summary>
    [JsonPropertyName("minutes")]
    public required int Minutes { get; init; }
}

/// <summary>The params of <c>task.dismissAlert</c>.</summary>
public sealed record TaskDismissAlertParams
{
    /// <summary>The alert.</summary>
    [JsonPropertyName("alertId")]
    public required TaskAlertId AlertId { get; init; }
}

// ----------------------------------------------------------------------
// board.linkTask
// ----------------------------------------------------------------------

/// <summary>api.BoardTaskLink: a task made of one of an annotation's to-dos; Item indexes <see cref="BoardAnnotation.Tasks"/>.</summary>
public sealed record BoardTaskLink
{
    /// <summary>The to-do's index.</summary>
    [JsonPropertyName("item")]
    public int Item { get; init; }

    /// <summary>The task.</summary>
    [JsonPropertyName("taskId")]
    public required TaskId TaskId { get; init; }

    /// <summary>The task is done (or cancelled); left out when false.</summary>
    [JsonPropertyName("done")]
    public bool? Done { get; init; }
}

/// <summary>api.BoardLinkTaskParams: the user made a task of the case's deadline or of its to-do number Item.</summary>
public sealed record BoardLinkTaskParams
{
    /// <summary>The case.</summary>
    [JsonPropertyName("caseId")]
    public required BoardCaseId CaseId { get; init; }

    /// <summary>The task.</summary>
    [JsonPropertyName("taskId")]
    public required TaskId TaskId { get; init; }

    /// <summary>What it was made of.</summary>
    [JsonPropertyName("source")]
    public required BoardTaskSource Source { get; init; }

    /// <summary>With <see cref="BoardTaskSource.Task"/>: the to-do's index; left out when 0.</summary>
    [JsonPropertyName("item")]
    public int? Item { get; init; }
}

/// <summary>The result of <c>board.linkTask</c>.</summary>
public sealed record BoardLinkTaskResult
{
    /// <summary>The case after it.</summary>
    [JsonPropertyName("case")]
    public required BoardCase Case { get; init; }
}

// ----------------------------------------------------------------------
// Tasks an assistant proposed
// ----------------------------------------------------------------------

/// <summary>api.TaskProposalInput: one task the assistant proposes, with the quote its date comes from.</summary>
public sealed record TaskProposalInput
{
    /// <summary>The task.</summary>
    [JsonPropertyName("task")]
    public required TaskInput Task { get; init; }

    /// <summary>The sentence of the message the due date comes from.</summary>
    [JsonPropertyName("quote")]
    public string? Quote { get; init; }

    /// <summary>The message.</summary>
    [JsonPropertyName("message")]
    public MessageRef? Message { get; init; }
}

/// <summary>api.TaskProposalItem: one task of a proposal; its state and actions are the event proposals'.</summary>
public sealed record TaskProposalItem
{
    /// <summary>The task, its texts cleaned.</summary>
    [JsonPropertyName("task")]
    public required TaskInput Task { get; init; }

    /// <summary>The sentence the due date comes from.</summary>
    [JsonPropertyName("quote")]
    public string? Quote { get; init; }

    /// <summary>The message the quote is of.</summary>
    [JsonPropertyName("message")]
    public MessageRef? Message { get; init; }

    /// <summary>Where it stands.</summary>
    [JsonPropertyName("state")]
    public EventProposalItemState State { get; init; } = EventProposalItemState.Pending;

    /// <summary>Created: the task.</summary>
    [JsonPropertyName("taskId")]
    public TaskId? TaskId { get; init; }

    /// <summary>Failed: why.</summary>
    [JsonPropertyName("error")]
    public EventProposalError? Error { get; init; }
}

/// <summary>api.TaskProposal: 1 to <see cref="API.Limits.MaxTaskProposalItems"/> tasks into one list.</summary>
public sealed record TaskProposal
{
    /// <summary>The proposal (<c>tp_…</c>).</summary>
    [JsonPropertyName("id")]
    public required string Id { get; init; }

    /// <summary>When the bridge stored it.</summary>
    [JsonPropertyName("createdAt")]
    public DateTimeOffset? CreatedAt { get; init; }

    /// <summary>When the daemon forgets it.</summary>
    [JsonPropertyName("expiresAt")]
    public DateTimeOffset? ExpiresAt { get; init; }

    /// <summary>The list the tasks go to.</summary>
    [JsonPropertyName("listId")]
    public required TaskListId ListId { get; init; }

    /// <summary>The assistant's sentence of what this is.</summary>
    [JsonPropertyName("note")]
    public string? Note { get; init; }

    /// <summary>The tasks.</summary>
    [JsonPropertyName("items")]
    [JsonConverter(typeof(NullAsEmptyListConverter<TaskProposalItem>))]
    public IReadOnlyList<TaskProposalItem> Items { get; init => field = value ?? []; } = [];
}

/// <summary>The params of <c>assistant.taskPropose</c> (the bridge's; clients do not call it).</summary>
public sealed record AssistantTaskProposeParams
{
    /// <summary>The list; null the default one.</summary>
    [JsonPropertyName("listId")]
    public TaskListId? ListId { get; init; }

    /// <summary>The assistant's sentence.</summary>
    [JsonPropertyName("note")]
    public string? Note { get; init; }

    /// <summary>The tasks.</summary>
    [JsonPropertyName("items")]
    [JsonConverter(typeof(NullAsEmptyListConverter<TaskProposalInput>))]
    public IReadOnlyList<TaskProposalInput> Items { get; init => field = value ?? []; } = [];
}

/// <summary>The result of <c>assistant.taskPropose</c>.</summary>
public sealed record AssistantTaskProposeResult
{
    /// <summary>The stored proposal.</summary>
    [JsonPropertyName("proposal")]
    public required TaskProposal Proposal { get; init; }
}

/// <summary>The params of <c>assistant.taskProposalGet</c>.</summary>
public sealed record AssistantTaskProposalGetParams
{
    /// <summary>The proposal.</summary>
    [JsonPropertyName("id")]
    public required string Id { get; init; }
}

/// <summary>The result of <c>assistant.taskProposalGet</c>.</summary>
public sealed record AssistantTaskProposalGetResult
{
    /// <summary>The proposal.</summary>
    [JsonPropertyName("proposal")]
    public required TaskProposal Proposal { get; init; }
}

/// <summary>
/// The params of <c>assistant.taskProposalResolve</c>: Items are indexes
/// (null: every item the action applies to); ListId, with accept, is the
/// list the user chose on the card.
/// </summary>
public sealed record AssistantTaskProposalResolveParams
{
    /// <summary>The proposal.</summary>
    [JsonPropertyName("id")]
    public required string Id { get; init; }

    /// <summary>What to do.</summary>
    [JsonPropertyName("action")]
    public required EventProposalAction Action { get; init; }

    /// <summary>The items it applies to; null: all.</summary>
    [JsonPropertyName("items")]
    public IReadOnlyList<int>? Items { get; init; }

    /// <summary>With accept: the list chosen on the card.</summary>
    [JsonPropertyName("listId")]
    public TaskListId? ListId { get; init; }
}

/// <summary>The result of <c>assistant.taskProposalResolve</c>.</summary>
public sealed record AssistantTaskProposalResolveResult
{
    /// <summary>The proposal after it.</summary>
    [JsonPropertyName("proposal")]
    public required TaskProposal Proposal { get; init; }
}

// ----------------------------------------------------------------------
// Notifications
// ----------------------------------------------------------------------

/// <summary>
/// api.TasksChangedNotification: the lists or tasks of an account changed;
/// a null account is the local list, no lists any list of the account.
/// </summary>
public sealed record TasksChangedNotification
{
    /// <summary>The account; null the local list.</summary>
    [JsonPropertyName("accountId")]
    public AccountId? AccountId { get; init; }

    /// <summary>The lists; null any.</summary>
    [JsonPropertyName("listIds")]
    public IReadOnlyList<TaskListId>? ListIds { get; init; }
}

/// <summary>api.TaskAlertNotification.</summary>
public sealed record TaskAlertNotification
{
    /// <summary>The reminder, due or dismissed.</summary>
    [JsonPropertyName("alert")]
    public required TaskAlert Alert { get; init; }
}

/// <summary>api.TaskProposalChangedNotification: the proposal's items changed state.</summary>
public sealed record TaskProposalChangedNotification
{
    /// <summary>The proposal.</summary>
    [JsonPropertyName("id")]
    public string Id { get; init; } = "";
}
