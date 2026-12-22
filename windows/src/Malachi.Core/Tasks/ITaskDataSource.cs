// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksdata/source.go (SamplesEnv, Phase, ErrPreview,
// IsPreview, AsError, Snapshot, EmptySnapshot, Snapshot.Equal, List,
// Account, MailAccount, AccountLabel, ChangeKind, Change, DataSource,
// IsTasksNotification, QueryKey, ConflictTask, ConsentData, observers); no
// Swift counterpart yet.
//
// The clients' tasks data seam, like the calendar's: where the tasks'
// controllers get the task lists with their accounts and the smart groups'
// counts, the tasks of a query and single tasks, and where every write of
// the tasks contract (docs/api.md §4.23) goes. Two implementations:
// DaemonTaskSource over the daemon and InMemoryTaskSource over Tsk.SampleData
// (MALACHI_TASKS_SAMPLES and the controllers' tests). Everything runs on the
// UI thread: a source delivers every answer there, never before the call
// that asked for it returns (InMemoryTaskSource without a post at once).
// Texts are not made here: a refused write carries its RpcError, the
// controllers turn it into a sentence (Tsk.ErrorText).
//
// Windows: Go's callback seam is kept, with RpcError for Go's *api.Error
// (the controllers' generation guards and their tests depend on answers
// that arrive as Go's do); the calendar's source is Swift's async one. Go's
// Phase is Cal.Phase; the change kinds are TaskChangeKind; Go's methods
// Task and Tasks are GetTask and Tasks (a member Task would hide the type);
// Go's (T, bool) lookups return null for none.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.Transport;

namespace Malachi.Core.Tasks;

/// <summary>The tasks' data and their writes (Go <c>tasksdata.DataSource</c>).</summary>
public interface ITaskDataSource
{
    /// <summary>What the sidebar and Preferences show.</summary>
    TaskSnapshot Snapshot { get; }

    /// <summary>Calls <paramref name="handler"/> after every change; the token removes it.</summary>
    BoardObserverToken Observe(Action<TaskSourceChange> handler);

    /// <summary>Asks for the snapshot anew.</summary>
    void Refresh();

    /// <summary>
    /// A notification of the daemon: the tasks' (<see cref="DaemonNotification.TasksChanged"/>,
    /// <see cref="DaemonNotification.TaskAlert"/>) are acted on; true when it was one of them.
    /// </summary>
    bool Handle(DaemonNotification notification);

    /// <summary>A task.list query (every page; the source adds the zone), with the check marks pending.</summary>
    void Tasks(TaskListParams q, Action<IReadOnlyList<TaskItem>?, RpcError?> done);

    /// <summary>The last answer to <paramref name="q"/>, with the check marks pending; null none.</summary>
    IReadOnlyList<TaskItem>? CachedTasks(TaskListParams q);

    /// <summary>task.get (from the cache unless <paramref name="reload"/>).</summary>
    void GetTask(TaskId id, bool reload, Action<TaskItem?, RpcError?>? done);

    /// <summary>The last task.get or write of <paramref name="id"/>; null none.</summary>
    TaskItem? CachedTask(TaskId id);

    /// <summary>task.search.</summary>
    void Search(TaskSearchParams p, Action<TaskSearchResult?, RpcError?>? done);

    /// <summary>Shows or hides a list at once and puts it back when the daemon refuses (<see cref="TaskChangeKind.Error"/>).</summary>
    void SetVisible(TaskListId id, bool visible);

    /// <summary>taskList.set isDefault.</summary>
    void SetDefault(TaskListId id, Action<RpcError?>? done);

    /// <summary>task.create.</summary>
    void Create(TaskCreateParams p, Action<TaskItem?, RpcError?>? done);

    /// <summary>task.update; the server's task of a conflict is stored (<see cref="TaskChangeKind.Task"/>) before done gets the error.</summary>
    void Update(TaskUpdateParams p, Action<TaskItem?, RpcError?>? done);

    /// <summary>
    /// Checks or unchecks <paramref name="t"/> at once (<see cref="TaskChangeKind.Tasks"/>)
    /// and puts the mark back when the daemon refuses (Tasks, then
    /// <see cref="TaskChangeKind.Error"/> with the task when done is null).
    /// </summary>
    void Complete(TaskItem t, bool isDone, Action<TaskItem?, RpcError?>? done);

    /// <summary>task.delete.</summary>
    void Delete(TaskDeleteParams p, Action<RpcError?>? done);

    /// <summary>task.snoozeAlert.</summary>
    void SnoozeAlert(TaskSnoozeAlertParams p, Action<RpcError?>? done);

    /// <summary>task.dismissAlert.</summary>
    void DismissAlert(TaskDismissAlertParams p, Action<RpcError?>? done);

    /// <summary>board.linkTask after a task was made from a case.</summary>
    void LinkCase(BoardLinkTaskParams p, Action<RpcError?>? done);

    /// <summary>account.update (the tasks' sync switch).</summary>
    void UpdateAccount(AccountUpdateParams p, Action<RpcError?>? done);
}

/// <summary>Go <c>tasksdata.ChangeKind</c>: what changed.</summary>
public enum TaskChangeKind
{
    /// <summary>The snapshot changed.</summary>
    Snapshot,

    /// <summary>The tasks of the queries changed (a notification, a write, a check mark put in or back); ask again.</summary>
    Tasks,

    /// <summary>One task changed (<see cref="TaskSourceChange.Task"/>).</summary>
    Task,

    /// <summary>A reminder (<see cref="TaskSourceChange.Alert"/>).</summary>
    Alert,

    /// <summary>A write without its own callback failed (Error; Task for a check mark that was put back).</summary>
    Error,
}

/// <summary>Go <c>tasksdata.Change</c>: what a source tells its observers.</summary>
/// <param name="Kind">What changed.</param>
/// <param name="Task">The task of <see cref="TaskChangeKind.Task"/>, and of an Error whose check mark was put back.</param>
/// <param name="Alert">The reminder of <see cref="TaskChangeKind.Alert"/>.</param>
/// <param name="Error">The error of <see cref="TaskChangeKind.Error"/>.</param>
public readonly record struct TaskSourceChange(TaskChangeKind Kind, TaskId? Task = null, TaskAlert? Alert = null, RpcError? Error = null);

/// <summary>Go <c>tasksdata.Snapshot</c>: what the sidebar and Preferences show.</summary>
public sealed record TaskSnapshot
{
    /// <summary>Nothing yet: <see cref="Cal.Phase.Loading"/> (Go <c>EmptySnapshot</c>).</summary>
    public static TaskSnapshot Empty { get; } = new();

    /// <summary>How far the data is.</summary>
    public Cal.Phase Phase { get; init; } = Cal.Phase.Loading;

    /// <summary>taskList.list's lists, in its order, with the visibility a pending SetVisible asked for.</summary>
    public IReadOnlyList<TaskList> Lists { get; init => field = value ?? []; } = [];

    /// <summary>The accounts with tasks.</summary>
    public IReadOnlyList<TaskAccount> Accounts { get; init => field = value ?? []; } = [];

    /// <summary>The smart groups' counts.</summary>
    public TaskGroupCounts Counts { get; init => field = value ?? new(); } = new();

    /// <summary>account.list's accounts (names and addresses for Preferences' groups and the consent banner).</summary>
    public IReadOnlyList<Account> MailAccounts { get; init => field = value ?? []; } = [];

    /// <summary>List: the list of <paramref name="id"/>; null none.</summary>
    public TaskList? List(TaskListId? id) => Tsk.ListOf(Lists, id);

    /// <summary>Account: the tasks' state of an account; null none.</summary>
    public TaskAccount? Account(AccountId? id) => id is { } a ? Accounts.FirstOrDefault(x => x.AccountId == a) : null;

    /// <summary>MailAccount: account.list's account of <paramref name="id"/>; null none.</summary>
    public Account? MailAccount(AccountId? id) => id is { } a ? MailAccounts.FirstOrDefault(x => x.Id == a) : null;

    /// <summary>AccountLabel: an account's address, else its name, cleaned; "" for an unknown one.</summary>
    public string AccountLabel(AccountId? id)
    {
        var a = MailAccount(id);
        var e = Board.CleanLine(a?.Config.Email, 256);
        return e.Length > 0 ? e : Board.CleanLine(a?.Config.Name, 256);
    }

    /// <summary>Go <c>Snapshot.Equal</c>: the same snapshot, the lists compared by their content.</summary>
    public bool Equals(TaskSnapshot? other) =>
        other is not null && Phase == other.Phase && Lists.SequenceEqual(other.Lists) && Accounts.SequenceEqual(other.Accounts)
        && Counts == other.Counts
        && string.Equals(
            JsonCoding.EncodeToString(new AccountListResult { Accounts = MailAccounts }),
            JsonCoding.EncodeToString(new AccountListResult { Accounts = other.MailAccounts }),
            StringComparison.Ordinal);

    /// <inheritdoc/>
    public override int GetHashCode() => HashCode.Combine(Phase, Lists.Count, Accounts.Count, MailAccounts.Count);
}

/// <summary>Go <c>tasksdata</c>'s helpers of the seam.</summary>
public static class TaskData
{
    // Windows-only strings: the messages of the errors below are technical
    // English, never shown.
    /// <summary>
    /// SamplesEnv: the switch of the sample tasks, read once at start like
    /// MALACHI_CALENDAR_SAMPLES: "1" gives a window
    /// <see cref="InMemoryTaskSource.Sample"/> instead of the daemon's source.
    /// A development aid, never the user's data.
    /// </summary>
    public const string SamplesEnv = "MALACHI_TASKS_SAMPLES";

    /// <summary>The code of <see cref="Preview"/>: no code of the contract (Go calendardata.PreviewCode).</summary>
    public const int PreviewCode = -1;

    /// <summary>ErrPreview: the error of a write over the samples.</summary>
    public static RpcError Preview { get; } = new() { Code = PreviewCode, Message = "the preview cannot write" };

    /// <summary>IsPreview: <paramref name="e"/> is <see cref="Preview"/>.</summary>
    public static bool IsPreview(RpcError? e) => e?.Code.Value == PreviewCode;

    /// <summary>The error a query on its way gets when the tasks changed under it (Go errSuperseded).</summary>
    public static RpcError Superseded { get; } = new() { Code = ErrorCode.Cancelled, Message = "superseded" };

    /// <summary>
    /// Superseded: a query answered with <see cref="Superseded"/> (or
    /// cancelled otherwise): nothing to show, the caller asks again on
    /// <see cref="TaskChangeKind.Tasks"/>.
    /// </summary>
    public static bool IsSuperseded(RpcError? e) => e?.Code.Value == ErrorCode.Cancelled;

    /// <summary>
    /// AsError: a failure as the tasks' error: the daemon's RpcError as it
    /// is, a call without a connection unavailable, one that ran out of time
    /// or was cancelled cancelled, anything else internalError; null for
    /// null. The messages are technical English, never shown.
    /// </summary>
    public static RpcError? AsError(Exception? error) => error switch
    {
        null => null,
        RpcException r => r.Error,
        RpcClientException { Error.Kind: ClientErrorKind.Timeout } => new RpcError { Code = ErrorCode.Cancelled, Message = "timed out" },
        RpcClientException => new RpcError { Code = ErrorCode.Unavailable, Message = "not connected" },
        OperationCanceledException or TimeoutException => new RpcError { Code = ErrorCode.Cancelled, Message = "timed out" },
        _ => new RpcError { Code = ErrorCode.InternalError, Message = "call failed" },
    };

    /// <summary>IsTasksNotification: a notification of the tasks.</summary>
    public static bool IsTasksNotification(DaemonNotification? n) => n is DaemonNotification.TasksChanged or DaemonNotification.TaskAlert;

    /// <summary>QueryKey: a query as one string (the cache's key), without its page and zone.</summary>
    public static string QueryKey(TaskListParams q)
    {
        ArgumentNullException.ThrowIfNull(q);
        return JsonCoding.EncodeToString(q with { Page = new Page(), TimeZone = null });
    }

    /// <summary>ConflictTask: the server's task in a conflict's data; null for another error or one without it.</summary>
    public static TaskItem? ConflictTask(RpcError? e)
    {
        if (e is not { Code.Value: ErrorCode.TaskConflict, Data: { ValueKind: JsonValueKind.Object } data })
        {
            return null;
        }
        try
        {
            var c = data.Deserialize(ApiJsonContext.Wire.TaskConflictData);
            return c?.Server is { Id.Value.Length: > 0 } t ? t : null;
        }
        catch (JsonException)
        {
            return null;
        }
    }

    /// <summary>ConsentData: a tasksConsentRequired's data (empty without data); null for another error.</summary>
    public static TasksConsentRequiredData? ConsentData(RpcError? e)
    {
        if (e is not { Code.Value: ErrorCode.TasksConsentRequired })
        {
            return null;
        }
        var empty = new TasksConsentRequiredData { AccountId = new AccountId("") };
        if (e.Data is not { ValueKind: JsonValueKind.Object } data)
        {
            return empty;
        }
        try
        {
            var accountId = data.TryGetProperty("accountId", out var a) && a.ValueKind == JsonValueKind.String ? a.GetString() ?? "" : "";
            var signIn = data.TryGetProperty("signIn", out var s) && s.ValueKind == JsonValueKind.True;
            return new TasksConsentRequiredData { AccountId = new AccountId(accountId), SignIn = signIn };
        }
        catch (InvalidOperationException)
        {
            return empty;
        }
    }
}

/// <summary>The observers of a tasks source, called in the order they were added (Go <c>tasksdata.observers</c>).</summary>
public sealed class TaskObservers
{
    private readonly SortedDictionary<int, Action<TaskSourceChange>> handlers = [];
    private int next;

    /// <summary>The handlers installed.</summary>
    public int Count => handlers.Count;

    /// <summary>Installs <paramref name="handler"/>; the token removes it.</summary>
    public BoardObserverToken Add(Action<TaskSourceChange> handler)
    {
        ArgumentNullException.ThrowIfNull(handler);
        var id = next++;
        handlers[id] = handler;
        return new BoardObserverToken(() => handlers.Remove(id));
    }

    /// <summary>Calls every handler with <paramref name="change"/>; one removed during the round is not called.</summary>
    public void Notify(TaskSourceChange change)
    {
        foreach (var id in handlers.Keys.ToList())
        {
            if (handlers.TryGetValue(id, out var f))
            {
                f(change);
            }
        }
    }
}
