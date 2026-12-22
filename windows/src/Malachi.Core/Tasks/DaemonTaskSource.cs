// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksdata/daemon.go (maxTasks, DaemonOptions,
// DaemonSource, NewDaemonSource, Start, Stop, AccountsChanged,
// ConnectionChanged, Refresh, Handle, errSuperseded, Superseded,
// dropQueries, load, apply, phaseOf, armRetry, cancelRetry, publish,
// overlay, checked, Tasks, CachedTasks, Task, CachedTask, Search, changed,
// store, SetVisible, replaceList, SetDefault, Create, Update, Complete,
// Delete, SnoozeAlert, DismissAlert, LinkCase, UpdateAccount, saveTimeout,
// later, call); no Swift counterpart yet.
//
// The daemon's source: taskList.list (with account.list) for the snapshot,
// reloaded on notify.tasksChanged and on demand, one load at a time (a
// request while one runs makes one more after it), retried with a growing
// delay after a failure; task.list queries cached by their key and asked
// again after any change of the tasks; writes with their answers on the UI
// thread. A check mark and a list's visibility change at once and go back
// when the daemon refuses.
//
// Windows: it subscribes to nothing itself: the application's fan-out
// (NotificationHub.AddTasks) calls Handle, AccountsChanged and
// ConnectionChanged. The calls run through a ControllerScope: reads with
// its lifetime, writes past a close (they are sent whatever the window
// does next, as Go's goroutines); the retry waits on the TimeProvider (Go's
// loop.After). Go's board.RetryDelay is DaemonBoardSource.RetryDelay; the
// phases are DaemonCalendarSource.PhaseOf's. Create it, and call it, on
// the UI thread.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.Controllers.Infrastructure;
using Malachi.Core.Platform;
using Malachi.Core.Transport;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace Malachi.Core.Tasks;

/// <summary>The tasks from the daemon (Go <c>tasksdata.DaemonSource</c>). Create it, and call it, on the UI thread.</summary>
public sealed partial class DaemonTaskSource : ITaskDataSource, IDisposable
{
    // maxTasks bounds the tasks a query reads (pages of MaxTaskListLimit).
    private const int MaxTasks = 4 * API.Limits.MaxTaskListLimit;

    private readonly RpcClient client;
    private readonly TimeZoneInfo zone;
    private readonly TimeProvider time;
    private readonly Func<int, TimeSpan> retryDelay;
    private readonly ControllerScope scope;
    private readonly ILogger logger;
    private readonly TaskObservers observers = new();
    private readonly Dictionary<TaskListId, (int Token, bool On)> pendingVisible = [];
    private readonly Dictionary<TaskId, (int Token, bool On)> pendingDone = [];
    private readonly Dictionary<TaskId, TaskItem> tasks = [];
    private Dictionary<string, IReadOnlyList<TaskItem>> queries = new(StringComparer.Ordinal);
    private Dictionary<string, List<Action<IReadOnlyList<TaskItem>?, RpcError?>>> queryCalls = new(StringComparer.Ordinal);
    private TaskSnapshot data = TaskSnapshot.Empty;
    private int nextToken;
    private int queryGeneration;
    private bool started;
    private bool loadInFlight;
    private bool loadAgain;
    private bool wantAccounts = true;
    private int connectionGeneration;
    private CancellationTokenSource? retryTimer;
    private int failures;
    private int calls;

    /// <summary>A source over <paramref name="client"/>, on the calling (UI) thread; it asks for nothing before <see cref="Start"/>.</summary>
    /// <param name="client">The daemon.</param>
    /// <param name="zone">The zone of the queries; the local one when null.</param>
    /// <param name="time">The clock of the retry and of a pending check mark's completedAt.</param>
    /// <param name="retryDelay">The delay of the n-th retry after a failed load; DaemonBoardSource.RetryDelay when null.</param>
    /// <param name="logger">Receives method names and error codes, never a task's text.</param>
    /// <param name="pending">Counts the background work; one of its own when null.</param>
    public DaemonTaskSource(
        RpcClient client,
        TimeZoneInfo? zone = null,
        TimeProvider? time = null,
        Func<int, TimeSpan>? retryDelay = null,
        ILogger<DaemonTaskSource>? logger = null,
        PendingWork? pending = null)
    {
        ArgumentNullException.ThrowIfNull(client);
        this.client = client;
        this.zone = zone ?? TimeZoneInfo.Local;
        this.time = time ?? TimeProvider.System;
        this.retryDelay = retryDelay ?? DaemonBoardSource.RetryDelay;
        this.logger = (ILogger?)logger ?? NullLogger.Instance;
        scope = new ControllerScope(pending);
    }

    /// <inheritdoc/>
    public TaskSnapshot Snapshot { get; private set; } = TaskSnapshot.Empty;

    /// <summary>Nothing is on its way (a load, a call): what the tests wait for (Go <c>idle</c>).</summary>
    public bool IsIdle => calls == 0 && !loadInFlight;

    /// <summary>A retry is armed (tests).</summary>
    public bool RetryArmed => retryTimer is not null;

    /// <inheritdoc/>
    public BoardObserverToken Observe(Action<TaskSourceChange> handler)
    {
        scope.VerifyAccess();
        return observers.Add(handler);
    }

    // The zone of the queries, its IANA name (Go zonename.Of).
    private TimeZoneName Zone => new(Cal.IanaZoneName(zone));

    /// <summary>Begins loading.</summary>
    public void Start()
    {
        scope.VerifyAccess();
        started = true;
        Refresh();
    }

    /// <summary>Forgets every running call and the retry.</summary>
    public void Stop()
    {
        scope.VerifyAccess();
        started = false;
        connectionGeneration++;
        loadInFlight = false;
        loadAgain = false;
        CancelRetry();
        DropQueries();
    }

    /// <summary>Stops for good: the calls under way are dropped.</summary>
    public void Dispose()
    {
        if (scope.IsClosed)
        {
            return;
        }
        Stop();
        scope.Close();
    }

    /// <summary>notify.accountsChanged: the snapshot again with the accounts.</summary>
    public void AccountsChanged()
    {
        scope.VerifyAccess();
        if (!started)
        {
            return;
        }
        wantAccounts = true;
        Load();
    }

    /// <summary>Follows the daemon's connection: everything again when it came, the snapshot unavailable when it went.</summary>
    public void ConnectionChanged(bool connected)
    {
        scope.VerifyAccess();
        if (!started)
        {
            return;
        }
        connectionGeneration++;
        loadInFlight = false;
        loadAgain = false;
        CancelRetry();
        failures = 0;
        if (connected)
        {
            DropQueries();
            observers.Notify(new TaskSourceChange(TaskChangeKind.Tasks));
            Refresh();
            return;
        }
        data = data with { Phase = Cal.Phase.Unavailable };
        Publish();
    }

    /// <inheritdoc/>
    public void Refresh()
    {
        scope.VerifyAccess();
        if (!started)
        {
            return;
        }
        wantAccounts = true;
        Load();
    }

    /// <inheritdoc/>
    public bool Handle(DaemonNotification notification)
    {
        scope.VerifyAccess();
        if (!TaskData.IsTasksNotification(notification))
        {
            return false;
        }
        if (!started)
        {
            return true;
        }
        switch (notification)
        {
            case DaemonNotification.TasksChanged:
                DropQueries();
                observers.Notify(new TaskSourceChange(TaskChangeKind.Tasks));
                Load();
                break;
            case DaemonNotification.TaskAlert a:
                observers.Notify(new TaskSourceChange(TaskChangeKind.Alert, Alert: a.Payload.Alert));
                break;
        }
        return true;
    }

    // dropQueries: forgets the cached queries and every query on its way.
    private void DropQueries()
    {
        queries = new(StringComparer.Ordinal);
        queryGeneration++;
        var waiting = queryCalls;
        queryCalls = new(StringComparer.Ordinal);
        foreach (var w in waiting.Values.SelectMany(ws => ws))
        {
            w(null, TaskData.Superseded);
        }
    }

    // ------------------------------------------------------------------
    // The snapshot
    // ------------------------------------------------------------------

    private sealed class Loaded
    {
        public IReadOnlyList<Account>? Accounts { get; set; }

        public TaskListListResult? Lists { get; set; }

        public Exception? Error { get; set; }
    }

    private void Load()
    {
        if (!started)
        {
            return;
        }
        if (loadInFlight)
        {
            loadAgain = true;
            return;
        }
        CancelRetry();
        loadInFlight = true;
        var accounts = wantAccounts || data.MailAccounts.Count == 0;
        wantAccounts = false;
        var generation = connectionGeneration;
        var z = Zone;
        scope.Perform(
            ct => LoadAsync(accounts, z, ct),
            outcome =>
            {
                if (generation != connectionGeneration || !started)
                {
                    return;
                }
                loadInFlight = false;
                Apply(outcome.TryGetValue(out var o, out var error) ? o : new Loaded { Error = error }, accounts);
                if (loadAgain)
                {
                    loadAgain = false;
                    Load();
                }
            });
    }

    private async Task<Loaded> LoadAsync(bool accounts, TimeZoneName z, CancellationToken ct)
    {
        var o = new Loaded();
        try
        {
            if (accounts)
            {
                o.Accounts = (await client.CallAsync(API.AccountList, new EmptyParams(), ct)).Accounts;
            }
            o.Lists = await client.CallAsync(API.TaskListList, new TaskListListParams { TimeZone = z }, ct);
        }
        catch (Exception e) when (e is RpcException or RpcClientException or OperationCanceledException or TimeoutException)
        {
            o.Error = e;
        }
        return o;
    }

    private void Apply(Loaded o, bool askedAccounts)
    {
        if (o.Accounts is { } a)
        {
            data = data with { MailAccounts = a };
        }
        if (o.Lists is { } l)
        {
            data = data with { Lists = l.Lists, Accounts = l.Accounts, Counts = l.Counts };
        }
        if (o.Error is null)
        {
            failures = 0;
            data = data with { Phase = Cal.Phase.Ready };
            Publish();
            return;
        }
        LogFailure(API.TaskListList.Name, o.Error);
        wantAccounts = wantAccounts || (askedAccounts && o.Accounts is null);
        data = data with { Phase = DaemonCalendarSource.PhaseOf(o.Error) };
        Publish();
        if (data.Phase == Cal.Phase.Failed)
        {
            ArmRetry();
        }
    }

    private void ArmRetry()
    {
        if (retryTimer is not null)
        {
            return;
        }
        failures++;
        var cts = new CancellationTokenSource();
        retryTimer = cts;
        var delay = retryDelay(failures);
        scope.RunDetached(async lifetime =>
        {
            try
            {
                using var linked = CancellationTokenSource.CreateLinkedTokenSource(lifetime, cts.Token);
                await Task.Delay(delay, time, linked.Token);
            }
            catch (OperationCanceledException)
            {
                cts.Dispose();
                return;
            }
            if (retryTimer != cts)
            {
                cts.Dispose();
                return;
            }
            retryTimer = null;
            cts.Dispose();
            Load();
        });
    }

    private void CancelRetry()
    {
        retryTimer?.Cancel();
        retryTimer = null;
    }

    // publish: the snapshot from data and the pending visibility; the
    // observers hear of it when it changed.
    private void Publish()
    {
        var s = data;
        if (pendingVisible.Count > 0)
        {
            s = s with { Lists = [.. s.Lists.Select(l => pendingVisible.TryGetValue(l.Id, out var p) ? l with { Visible = p.On } : l)] };
        }
        if (s.Equals(Snapshot))
        {
            return;
        }
        Snapshot = s;
        observers.Notify(new TaskSourceChange(TaskChangeKind.Snapshot));
    }

    // ------------------------------------------------------------------
    // Reads
    // ------------------------------------------------------------------

    // overlay: ts with the pending check marks.
    private List<TaskItem> Overlay(IEnumerable<TaskItem> ts)
    {
        var now = time.GetUtcNow();
        return [.. ts.Select(t => pendingDone.TryGetValue(t.Id, out var p) ? InMemoryTaskSource.Checked(t, p.On, now) : t)];
    }

    /// <inheritdoc/>
    public void Tasks(TaskListParams q, Action<IReadOnlyList<TaskItem>?, RpcError?> done)
    {
        ArgumentNullException.ThrowIfNull(q);
        ArgumentNullException.ThrowIfNull(done);
        scope.VerifyAccess();
        var key = TaskData.QueryKey(q);
        if (queryCalls.TryGetValue(key, out var waiting))
        {
            waiting.Add(done);
            return;
        }
        queryCalls[key] = [done];
        var generation = queryGeneration;
        var all = new List<TaskItem>();
        var p = q with { TimeZone = Zone, Page = new Page { Limit = API.Limits.MaxTaskListLimit } };
        void Next()
        {
            Call(API.TaskList, p, (r, e) =>
            {
                if (generation != queryGeneration)
                {
                    return;
                }
                if (e is null && r is not null)
                {
                    all.AddRange(r.Tasks);
                    if (r.Page.NextCursor is { Length: > 0 } cursor && all.Count < MaxTasks)
                    {
                        p = p with { Page = p.Page with { Cursor = cursor } };
                        Next();
                        return;
                    }
                }
                queryCalls.Remove(key, out var ws);
                if (e is null)
                {
                    queries[key] = all;
                }
                else
                {
                    LogFailure(API.TaskList.Name, e);
                }
                foreach (var w in ws ?? [])
                {
                    if (e is not null)
                    {
                        w(null, e);
                    }
                    else
                    {
                        w(Overlay(all), null);
                    }
                }
            }, write: false);
        }
        Next();
    }

    /// <inheritdoc/>
    public IReadOnlyList<TaskItem>? CachedTasks(TaskListParams q)
    {
        ArgumentNullException.ThrowIfNull(q);
        return queries.TryGetValue(TaskData.QueryKey(q), out var ts) ? Overlay(ts) : null;
    }

    /// <inheritdoc/>
    public void GetTask(TaskId id, bool reload, Action<TaskItem?, RpcError?>? done)
    {
        scope.VerifyAccess();
        if (!reload && tasks.TryGetValue(id, out var cached))
        {
            var t = Overlay([cached])[0];
            Later(() => done?.Invoke(t, null));
            return;
        }
        Call(API.TaskGet, new TaskGetParams { TaskId = id }, (r, e) =>
        {
            if (e is not null || r is null)
            {
                if (e?.Code.Value == ErrorCode.TaskNotFound)
                {
                    tasks.Remove(id);
                }
                done?.Invoke(null, e);
                return;
            }
            tasks[id] = r.Task;
            done?.Invoke(Overlay([r.Task])[0], null);
        }, write: false);
    }

    /// <inheritdoc/>
    public TaskItem? CachedTask(TaskId id) => tasks.TryGetValue(id, out var t) ? Overlay([t])[0] : null;

    /// <inheritdoc/>
    public void Search(TaskSearchParams p, Action<TaskSearchResult?, RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        scope.VerifyAccess();
        Call(API.TaskSearch, p, (r, e) =>
        {
            if (e is not null)
            {
                LogFailure(API.TaskSearch.Name, e);
            }
            done?.Invoke(r, e);
        }, write: false);
    }

    // ------------------------------------------------------------------
    // Writes
    // ------------------------------------------------------------------

    // changed: the tasks changed: the queries are asked again and the counts
    // reloaded.
    private void Changed()
    {
        DropQueries();
        observers.Notify(new TaskSourceChange(TaskChangeKind.Tasks));
        Load();
    }

    // store: keeps a task a write or a conflict returned.
    private void Store(TaskItem t)
    {
        if (string.IsNullOrEmpty(t.Id.Value))
        {
            return;
        }
        tasks[t.Id] = t;
        observers.Notify(new TaskSourceChange(TaskChangeKind.Task, Task: t.Id));
    }

    /// <inheritdoc/>
    public void SetVisible(TaskListId id, bool visible)
    {
        scope.VerifyAccess();
        if (Snapshot.List(id) is not { } l || l.Visible == visible)
        {
            return;
        }
        nextToken++;
        var token = nextToken;
        pendingVisible[id] = (token, visible);
        Publish();
        Call(API.TaskListSet, new TaskListSetParams { ListId = id, Visible = visible }, (r, e) =>
        {
            if (!pendingVisible.TryGetValue(id, out var p) || p.Token != token)
            {
                return;
            }
            pendingVisible.Remove(id);
            if (e is null && r is not null)
            {
                ReplaceList(r.List);
                Publish();
                Changed();
                return;
            }
            LogFailure(API.TaskListSet.Name, e);
            Publish();
            observers.Notify(new TaskSourceChange(TaskChangeKind.Error, Error: e));
        });
    }

    private void ReplaceList(TaskList l) =>
        data = data with { Lists = [.. data.Lists.Select(x => x.Id == l.Id ? l : x)] };

    /// <inheritdoc/>
    public void SetDefault(TaskListId id, Action<RpcError?>? done)
    {
        scope.VerifyAccess();
        Call(API.TaskListSet, new TaskListSetParams { ListId = id, IsDefault = true }, (r, e) =>
        {
            if (e is null && r is not null)
            {
                data = data with { Lists = [.. data.Lists.Select(l => l with { IsDefault = l.Id == id ? true : null })] };
                ReplaceList(r.List);
                Publish();
            }
            done?.Invoke(e);
        });
    }

    /// <inheritdoc/>
    public void Create(TaskCreateParams p, Action<TaskItem?, RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        scope.VerifyAccess();
        Call(API.TaskCreate, p, (r, e) =>
        {
            if (e is not null || r is null)
            {
                done?.Invoke(null, e);
                return;
            }
            Store(r.Task);
            Changed();
            done?.Invoke(r.Task, null);
        });
    }

    /// <inheritdoc/>
    public void Update(TaskUpdateParams p, Action<TaskItem?, RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        scope.VerifyAccess();
        Call(API.TaskUpdate, p, (r, e) =>
        {
            if (e is not null || r is null)
            {
                if (TaskData.ConflictTask(e) is { } server)
                {
                    Store(server);
                }
                done?.Invoke(null, e);
                return;
            }
            Store(r.Task);
            Changed();
            done?.Invoke(r.Task, null);
        });
    }

    /// <inheritdoc/>
    public void Complete(TaskItem t, bool isDone, Action<TaskItem?, RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(t);
        scope.VerifyAccess();
        nextToken++;
        var token = nextToken;
        pendingDone[t.Id] = (token, isDone);
        observers.Notify(new TaskSourceChange(TaskChangeKind.Tasks));
        Call(API.TaskComplete, new TaskCompleteParams { TaskId = t.Id, Done = isDone, Version = t.Version }, (r, e) =>
        {
            var mine = false;
            if (pendingDone.TryGetValue(t.Id, out var p) && p.Token == token)
            {
                pendingDone.Remove(t.Id);
                mine = true;
            }
            if (e is not null || r is null)
            {
                LogFailure(API.TaskComplete.Name, e);
                if (TaskData.ConflictTask(e) is { } server)
                {
                    Store(server);
                }
                if (mine)
                {
                    observers.Notify(new TaskSourceChange(TaskChangeKind.Tasks));
                    if (done is null)
                    {
                        observers.Notify(new TaskSourceChange(TaskChangeKind.Error, Task: t.Id, Error: e));
                    }
                }
                done?.Invoke(null, e);
                return;
            }
            Store(r.Task);
            if (mine)
            {
                Changed();
            }
            done?.Invoke(r.Task, null);
        });
    }

    /// <inheritdoc/>
    public void Delete(TaskDeleteParams p, Action<RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        scope.VerifyAccess();
        Call(API.TaskDelete, p, (_, e) =>
        {
            if (e is null)
            {
                tasks.Remove(p.TaskId);
                Changed();
            }
            else if (TaskData.ConflictTask(e) is { } server)
            {
                Store(server);
            }
            done?.Invoke(e);
        });
    }

    /// <inheritdoc/>
    public void SnoozeAlert(TaskSnoozeAlertParams p, Action<RpcError?>? done) => CallErr(API.TaskSnoozeAlert, p, done);

    /// <inheritdoc/>
    public void DismissAlert(TaskDismissAlertParams p, Action<RpcError?>? done) => CallErr(API.TaskDismissAlert, p, done);

    /// <inheritdoc/>
    public void LinkCase(BoardLinkTaskParams p, Action<RpcError?>? done) => CallErr(API.BoardLinkTask, p, done);

    /// <inheritdoc/>
    public void UpdateAccount(AccountUpdateParams p, Action<RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        scope.VerifyAccess();
        Call(API.AccountUpdate, p, (_, e) =>
        {
            if (e is null)
            {
                wantAccounts = true;
                Changed();
            }
            done?.Invoke(e);
        }, timeout: RpcTimeouts.Save);
    }

    // ------------------------------------------------------------------
    // Calls
    // ------------------------------------------------------------------

    // later: runs f on the UI thread after this turn, counted as a call.
    private void Later(Action f)
    {
        calls++;
        scope.Perform(_ => Task.FromResult(true), _ =>
        {
            calls--;
            f();
        });
    }

    // call: runs a call in the background and hands its answer, as Go's
    // (result, *api.Error), to done on the UI thread. A write is sent even
    // when the source is disposed right after (Go's goroutine).
    private void Call<TParams, TResult>(
        RpcMethod<TParams, TResult> method, TParams parameters, Action<TResult?, RpcError?> done, bool write = true, TimeSpan? timeout = null)
        where TResult : class
    {
        calls++;
        void Done(Outcome<TResult> outcome)
        {
            calls--;
            if (outcome.TryGetValue(out var r, out var error))
            {
                done(r, null);
            }
            else
            {
                done(null, TaskData.AsError(error));
            }
        }
        if (write)
        {
            scope.PerformPastClose(client, method, parameters, Done, timeout);
        }
        else
        {
            scope.Perform(client, method, parameters, Done, timeout);
        }
    }

    private void CallErr<TParams, TResult>(RpcMethod<TParams, TResult> method, TParams parameters, Action<RpcError?>? done)
        where TResult : class
    {
        ArgumentNullException.ThrowIfNull(parameters);
        scope.VerifyAccess();
        Call(method, parameters, (_, e) =>
        {
            if (e is not null)
            {
                LogFailure(method.Name, e);
            }
            done?.Invoke(e);
        });
    }

    private void LogFailure(string method, Exception? error) => LogFailure(method, TaskData.AsError(error));

    private void LogFailure(string method, RpcError? error)
    {
        if (logger.IsEnabled(LogLevel.Information))
        {
            LogCallFailed(logger, method, error?.Code.Value ?? 0);
        }
    }

    [LoggerMessage(Level = LogLevel.Information, Message = "{Method} failed (code {Code})")]
    private static partial void LogCallFailed(ILogger logger, string method, int code);
}
