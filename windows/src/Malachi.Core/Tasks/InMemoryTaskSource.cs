// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksdata/memory.go (Write, InMemorySource,
// NewInMemorySource, NewSampleSource, cloneSamples, and its methods,
// apply, checked); no Swift counterpart yet.
//
// The in-memory source: the sample tasks of MALACHI_TASKS_SAMPLES (Sample)
// and the controllers' tests. Reads answer from the data the daemon's way
// (Tsk.Filter, Tsk.CountsOf); writes answer TaskData.Preview, unless a test
// turns EmulatesWrites on: then each write is recorded in Writes, fails
// with the error a test put in Failures (by method name), answers
// taskConflict with the stored task when the version does not match, or
// changes the data the simplest way. The lists' visibility always works.
// Every answer comes through the post (null: at once), after the data
// changed and the observers heard of it.
//
// Windows: Go's loop is the post an application gives (the UI thread's
// dispatcher), null to answer at once as Go's nil loop does; Go's clock is
// a Func of the instant.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text.Json;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;

namespace Malachi.Core.Tasks;

/// <summary>Go <c>tasksdata.Write</c>: a write as the in-memory source received it.</summary>
/// <param name="Method">The method's name.</param>
/// <param name="Params">Its params.</param>
public sealed record TaskSourceWrite(string Method, object Params);

/// <summary>The tasks over invented data (Go <c>tasksdata.InMemorySource</c>).</summary>
public sealed class InMemoryTaskSource : ITaskDataSource
{
    // Windows-only strings: the messages of the errors below are technical
    // English, as the daemon's are, never shown.
    private readonly Action<Action>? post;
    private readonly Cal.Env env;
    private readonly Func<DateTimeOffset> now;
    private readonly TaskObservers observers = new();
    private readonly List<TaskSourceWrite> writes = [];
    private readonly List<string> reads = [];
    private Tsk.Samples data;
    private int next;

    /// <summary>A source holding <paramref name="data"/>; <paramref name="now"/> is the clock of the groups; answers go through <paramref name="post"/> (null: at once).</summary>
    public InMemoryTaskSource(Tsk.Samples data, TimeZoneInfo? zone = null, Func<DateTimeOffset>? now = null, Action<Action>? post = null)
    {
        ArgumentNullException.ThrowIfNull(data);
        this.post = post;
        env = Cal.Env.English(zone ?? TimeZoneInfo.Local);
        this.now = now ?? (() => DateTimeOffset.Now);
        this.data = data;
        Snapshot = SnapshotOf(Cal.Phase.Ready);
    }

    /// <summary>NewSampleSource: the sample tasks of <paramref name="now"/> in <paramref name="zone"/>.</summary>
    public static InMemoryTaskSource Sample(DateTimeOffset now, TimeZoneInfo? zone = null, Action<Action>? post = null)
    {
        var z = zone ?? TimeZoneInfo.Local;
        return new InMemoryTaskSource(Tsk.SampleData(now, z), z, () => now, post);
    }

    /// <inheritdoc/>
    public TaskSnapshot Snapshot { get; private set; }

    /// <summary>Writes change the data instead of answering <see cref="TaskData.Preview"/>.</summary>
    public bool EmulatesWrites { get; set; }

    /// <summary>The error a method answers, by its name.</summary>
    public Dictionary<string, RpcError?> Failures { get; } = new(StringComparer.Ordinal);

    /// <summary>The data held now.</summary>
    public Tsk.Samples Data => data;

    /// <summary>The writes received, in order.</summary>
    public IReadOnlyList<TaskSourceWrite> Writes => writes;

    /// <summary>The methods of the reads received, in order.</summary>
    public IReadOnlyList<string> Reads => reads;

    /// <summary>The number of observers installed (tests).</summary>
    public int Observers => observers.Count;

    /// <inheritdoc/>
    public BoardObserverToken Observe(Action<TaskSourceChange> handler) => observers.Add(handler);

    /// <inheritdoc/>
    public void Refresh()
    {
        // Nothing to ask.
    }

    private void Answer(Action f)
    {
        if (post is null)
        {
            f();
        }
        else
        {
            post(f);
        }
    }

    // snapshotOf: the data's snapshot with recounted lists and groups.
    private TaskSnapshot SnapshotOf(Cal.Phase phase)
    {
        var lists = data.Lists.Select(l => l with { OpenCount = data.Tasks.Count(t => t.ListId == l.Id && !Tsk.IsClosed(t)) }).ToList();
        return new TaskSnapshot
        {
            Phase = phase,
            Lists = lists,
            Accounts = [.. data.Accounts],
            Counts = Tsk.CountsOf(data.Tasks, lists, now(), env),
            MailAccounts = [.. data.MailAccounts],
        };
    }

    /// <summary>Replace: replaces the data in a phase.</summary>
    public void Replace(Tsk.Samples samples, Cal.Phase phase)
    {
        ArgumentNullException.ThrowIfNull(samples);
        data = samples;
        Republish(phase);
        observers.Notify(new TaskSourceChange(TaskChangeKind.Tasks));
    }

    private void Republish(Cal.Phase phase)
    {
        var s = SnapshotOf(phase);
        if (s.Equals(Snapshot))
        {
            return;
        }
        Snapshot = s;
        observers.Notify(new TaskSourceChange(TaskChangeKind.Snapshot));
    }

    /// <inheritdoc/>
    public bool Handle(DaemonNotification notification)
    {
        switch (notification)
        {
            case DaemonNotification.TasksChanged:
                observers.Notify(new TaskSourceChange(TaskChangeKind.Tasks));
                return true;
            case DaemonNotification.TaskAlert a:
                observers.Notify(new TaskSourceChange(TaskChangeKind.Alert, Alert: a.Payload.Alert));
                return true;
        }
        return false;
    }

    /// <inheritdoc/>
    public void Tasks(TaskListParams q, Action<IReadOnlyList<TaskItem>?, RpcError?> done)
    {
        ArgumentNullException.ThrowIfNull(done);
        reads.Add(API.TaskList.Name);
        if (Failures.GetValueOrDefault(API.TaskList.Name) is { } e)
        {
            Answer(() => done(null, e));
            return;
        }
        var ts = CachedTasks(q);
        Answer(() => done(ts, null));
    }

    /// <inheritdoc/>
    public IReadOnlyList<TaskItem> CachedTasks(TaskListParams q) => Tsk.Filter(data.Tasks, Snapshot.Lists, q, now(), env);

    /// <inheritdoc/>
    public void GetTask(TaskId id, bool reload, Action<TaskItem?, RpcError?>? done)
    {
        reads.Add(API.TaskGet.Name);
        var t = CachedTask(id);
        Answer(() =>
        {
            if (Failures.GetValueOrDefault(API.TaskGet.Name) is { } e)
            {
                done?.Invoke(null, e);
            }
            else if (t is null)
            {
                done?.Invoke(null, new RpcError { Code = ErrorCode.TaskNotFound, Message = "no task" });
            }
            else
            {
                done?.Invoke(t, null);
            }
        });
    }

    /// <inheritdoc/>
    public TaskItem? CachedTask(TaskId id) => data.Tasks.FirstOrDefault(t => t.Id == id);

    private int Index(TaskId id)
    {
        for (var i = 0; i < data.Tasks.Count; i++)
        {
            if (data.Tasks[i].Id == id)
            {
                return i;
            }
        }
        return -1;
    }

    /// <inheritdoc/>
    public void Search(TaskSearchParams p, Action<TaskSearchResult?, RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        reads.Add(API.TaskSearch.Name);
        var q = Cal.TrimSpace(p.Query).ToLowerInvariant();
        var found = new List<TaskItem>();
        foreach (var t in data.Tasks)
        {
            if (q.Length == 0 || (p.IncludeDone != true && Tsk.IsClosed(t)) || (p.ListIds is { Count: > 0 } ids && !ids.Contains(t.ListId)))
            {
                continue;
            }
            if (t.Title.Contains(q, StringComparison.OrdinalIgnoreCase) || (t.Notes ?? "").Contains(q, StringComparison.OrdinalIgnoreCase))
            {
                found.Add(t with { Notes = null, Links = null });
            }
        }
        var r = new TaskSearchResult { Tasks = found, Total = found.Count };
        Answer(() => done?.Invoke(r, null));
    }

    /// <inheritdoc/>
    public void SetVisible(TaskListId id, bool visible)
    {
        writes.Add(new TaskSourceWrite(API.TaskListSet.Name, new TaskListSetParams { ListId = id, Visible = visible }));
        data = data with { Lists = [.. data.Lists.Select(l => l.Id == id ? l with { Visible = visible } : l)] };
        Republish(Snapshot.Phase);
        observers.Notify(new TaskSourceChange(TaskChangeKind.Tasks));
    }

    // write: the common start of a write: recorded, refused over the samples
    // or by a failure; null to go on.
    private RpcError? Write(string method, object parameters)
    {
        if (!EmulatesWrites)
        {
            return TaskData.Preview;
        }
        writes.Add(new TaskSourceWrite(method, parameters));
        return Failures.GetValueOrDefault(method);
    }

    // bump: a new version and modification time.
    private TaskItem Bump(TaskItem t)
    {
        _ = int.TryParse(t.Version, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v);
        return t with { Version = (v + 1).ToString(CultureInfo.InvariantCulture), Modified = now().ToUniversalTime() };
    }

    // conflict: taskConflict with the stored task when version is not its.
    private RpcError? Conflict(int i, string? version)
    {
        if (string.IsNullOrEmpty(version) || version == data.Tasks[i].Version)
        {
            return null;
        }
        return new RpcError
        {
            Code = ErrorCode.TaskConflict,
            Message = "version",
            Data = JsonSerializer.SerializeToElement(new TaskConflictData { Server = data.Tasks[i] }, ApiJsonContext.Wire.TaskConflictData),
        };
    }

    private void Changed()
    {
        Republish(Snapshot.Phase);
        observers.Notify(new TaskSourceChange(TaskChangeKind.Tasks));
    }

    private void SetTask(int i, TaskItem t) => data = data with { Tasks = [.. data.Tasks.Select((x, j) => j == i ? t : x)] };

    /// <inheritdoc/>
    public void SetDefault(TaskListId id, Action<RpcError?>? done)
    {
        if (Write(API.TaskListSet.Name, new TaskListSetParams { ListId = id, IsDefault = true }) is { } e)
        {
            Answer(() => done?.Invoke(e));
            return;
        }
        data = data with { Lists = [.. data.Lists.Select(l => l with { IsDefault = l.Id == id ? true : null })] };
        Republish(Snapshot.Phase);
        Answer(() => done?.Invoke(null));
    }

    /// <inheritdoc/>
    public void Create(TaskCreateParams p, Action<TaskItem?, RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        if (Write(API.TaskCreate.Name, p) is { } e)
        {
            Answer(() => done?.Invoke(null, e));
            return;
        }
        if (Snapshot.List(p.ListId) is not { ReadOnly: false } l)
        {
            var refused = new RpcError
            {
                Code = ErrorCode.TaskListReadOnly,
                Message = "list",
                Data = JsonSerializer.SerializeToElement(new TaskListReadOnlyData { Reason = TaskReadOnlyReason.List }, ApiJsonContext.Wire.TaskListReadOnlyData),
            };
            Answer(() => done?.Invoke(null, refused));
            return;
        }
        next++;
        var at = now().ToUniversalTime();
        var t = Apply(
            new TaskItem
            {
                Id = Tsk.SampleId(next),
                ListId = l.Id,
                AccountId = l.AccountId,
                Status = TaskItemStatus.Open,
                Importance = TaskImportance.Normal,
                Version = "1",
                Created = at,
                Modified = at,
            },
            p.Task);
        if (p.Message is { } m)
        {
            t = t with { Link = new TaskLink { AccountId = m.AccountId, MessageId = m.MessageId, RfcMessageId = "sample@example.invalid" } };
        }
        data = data with { Tasks = [.. data.Tasks, t] };
        Changed();
        Answer(() => done?.Invoke(t, null));
    }

    // apply: t changed by the patch in.
    internal static TaskItem Apply(TaskItem t, TaskInput i)
    {
        if (i.Title is { } title)
        {
            t = t with { Title = title };
        }
        if (i.Notes is { } notes)
        {
            t = t with { Notes = notes, HasNotes = notes.Length > 0 ? true : null };
        }
        if (i.Due is { } due)
        {
            t = t with { Due = string.IsNullOrEmpty(due.Date.Value) ? null : due };
        }
        if (i.Reminder is { } r)
        {
            t = t with { RemindAt = r.At };
        }
        if (i.Importance is { } imp)
        {
            t = t with { Importance = imp };
        }
        return t;
    }

    /// <summary>checked: <paramref name="t"/> checked (done) or unchecked (open) at <paramref name="at"/>.</summary>
    internal static TaskItem Checked(TaskItem t, bool done, DateTimeOffset at) => done
        ? t with { Status = TaskItemStatus.Done, CompletedAt = at.ToUniversalTime() }
        : t with { Status = TaskItemStatus.Open, CompletedAt = null };

    /// <inheritdoc/>
    public void Update(TaskUpdateParams p, Action<TaskItem?, RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        if (Write(API.TaskUpdate.Name, p) is { } e)
        {
            Answer(() => done?.Invoke(null, e));
            return;
        }
        var i = Index(p.TaskId);
        if (i < 0)
        {
            Answer(() => done?.Invoke(null, new RpcError { Code = ErrorCode.TaskNotFound, Message = "no task" }));
            return;
        }
        if (Conflict(i, p.Version) is { } c)
        {
            observers.Notify(new TaskSourceChange(TaskChangeKind.Task, Task: p.TaskId));
            Answer(() => done?.Invoke(null, c));
            return;
        }
        var t = Bump(Apply(data.Tasks[i], p.Task));
        SetTask(i, t);
        observers.Notify(new TaskSourceChange(TaskChangeKind.Task, Task: t.Id));
        Changed();
        Answer(() => done?.Invoke(t, null));
    }

    /// <inheritdoc/>
    public void Complete(TaskItem t, bool isDone, Action<TaskItem?, RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(t);
        var e = Write(API.TaskComplete.Name, new TaskCompleteParams { TaskId = t.Id, Done = isDone, Version = t.Version });
        var i = Index(t.Id);
        if (e is null && i < 0)
        {
            e = new RpcError { Code = ErrorCode.TaskNotFound, Message = "no task" };
        }
        e ??= Conflict(i, t.Version);
        if (e is not null)
        {
            Answer(() =>
            {
                observers.Notify(new TaskSourceChange(TaskChangeKind.Tasks));
                if (done is null)
                {
                    observers.Notify(new TaskSourceChange(TaskChangeKind.Error, Task: t.Id, Error: e));
                }
                done?.Invoke(null, e);
            });
            return;
        }
        var s = Bump(Checked(data.Tasks[i], isDone, now()));
        SetTask(i, s);
        Changed();
        Answer(() => done?.Invoke(s, null));
    }

    /// <inheritdoc/>
    public void Delete(TaskDeleteParams p, Action<RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        if (Write(API.TaskDelete.Name, p) is { } e)
        {
            Answer(() => done?.Invoke(e));
            return;
        }
        var i = Index(p.TaskId);
        if (i >= 0)
        {
            if (Conflict(i, p.Version) is { } c)
            {
                Answer(() => done?.Invoke(c));
                return;
            }
            data = data with { Tasks = [.. data.Tasks.Where((_, j) => j != i)] };
        }
        Changed();
        Answer(() => done?.Invoke(null));
    }

    /// <inheritdoc/>
    public void SnoozeAlert(TaskSnoozeAlertParams p, Action<RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        var e = Write(API.TaskSnoozeAlert.Name, p);
        Answer(() => done?.Invoke(e));
    }

    /// <inheritdoc/>
    public void DismissAlert(TaskDismissAlertParams p, Action<RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        var e = Write(API.TaskDismissAlert.Name, p);
        Answer(() => done?.Invoke(e));
    }

    /// <inheritdoc/>
    public void LinkCase(BoardLinkTaskParams p, Action<RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        var e = Write(API.BoardLinkTask.Name, p);
        Answer(() => done?.Invoke(e));
    }

    /// <inheritdoc/>
    public void UpdateAccount(AccountUpdateParams p, Action<RpcError?>? done)
    {
        ArgumentNullException.ThrowIfNull(p);
        if (Write(API.AccountUpdate.Name, p) is { } e)
        {
            Answer(() => done?.Invoke(e));
            return;
        }
        if (p.Config.Tasks is { } tasks)
        {
            data = data with
            {
                Accounts =
                [
                    .. data.Accounts.Select(a => a.AccountId == p.AccountId
                        ? a with { Sync = tasks.Sync, Status = tasks.Sync ? TaskSyncStatus.Idle : TaskSyncStatus.Disabled }
                        : a),
                ],
            };
        }
        Changed();
        Answer(() => done?.Invoke(null));
    }
}
