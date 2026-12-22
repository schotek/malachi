// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksctl/preferences.go (AccountGroup,
// PreferencesController, NewPreferencesController, Start, Close, Groups,
// SetSync, fail, SetVisible, SetDefault, SignIn, TasksInCalendar,
// SetTasksInCalendar, HideDoneDays, HideDoneChoices, SetHideDoneDays); no
// Swift counterpart yet.
//
// The tasks' part of Preferences → Calendar (W5): per account the switch
// "Synchronize tasks" and its lists (the checkbox shows a list, the
// default list is marked; Enter makes the chosen list the default), the
// local list's group last, and the two display settings.
//
// Windows: Go's hooks are events (Changed, ErrorRaised, SignInRequested);
// Go's (days, texts) of HideDoneChoices is a list of pairs.

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Controllers.Infrastructure;
using Malachi.Core.Tasks;

namespace Malachi.Core.Controllers;

/// <summary>Go <c>tasksctl.AccountGroup</c>: an account's group of the tasks.</summary>
public sealed record TaskAccountGroup
{
    /// <summary>The account; null for the local group.</summary>
    public AccountId? AccountId { get; init; }

    /// <summary>The account's address (else its name); the local group's <see cref="Tsk.LocalGroupTitle"/>.</summary>
    public string Title { get; init; } = "";

    /// <summary>The kind capsule.</summary>
    public string Capsule { get; init; } = "";

    /// <summary>The switch.</summary>
    public bool Sync { get; init; }

    /// <summary>The switch's row ("" for the local group).</summary>
    public string SyncTitle { get; init; } = "";

    /// <summary>The account's state sentence ("" none).</summary>
    public string Status { get; init; } = "";

    /// <summary>Allow Tasks… is offered.</summary>
    public bool Consent { get; init; }

    /// <summary>The lists.</summary>
    public IReadOnlyList<Tsk.ListRow> Lists { get; init; } = [];

    /// <summary>The local list's line ("" for an account).</summary>
    public string Note { get; init; } = "";

    /// <summary>The local group.</summary>
    public bool Local { get; init; }
}

/// <summary>The tasks' part of Preferences (Go <c>tasksctl.PreferencesController</c>). Every method runs on the UI thread.</summary>
public sealed class TaskPreferencesController : IDisposable
{
    private readonly ITaskDataSource source;
    private readonly TaskOptions options;
    private readonly PendingWork pending;
    private BoardObserverToken? token;

    /// <summary>The part over <paramref name="source"/>.</summary>
    public TaskPreferencesController(ITaskDataSource source, TaskOptions options)
    {
        ArgumentNullException.ThrowIfNull(source);
        ArgumentNullException.ThrowIfNull(options);
        this.source = source;
        this.options = options;
        pending = options.Pending ?? new PendingWork();
    }

    /// <summary>The groups changed (Go <c>OnChange</c>).</summary>
    public event EventHandler? Changed;

    /// <summary>Shows a refused write (Go <c>OnError</c>).</summary>
    public event EventHandler<TaskMessage>? ErrorRaised;

    /// <summary>Starts the tasks' sign-in of an account (Go <c>OnSignIn</c>).</summary>
    public event EventHandler<AccountId>? SignInRequested;

    /// <summary>Start: follows the source.</summary>
    public void Start()
    {
        token ??= source.Observe(ch =>
        {
            if (ch.Kind == TaskChangeKind.Snapshot)
            {
                TaskEvents.Raise(pending, Changed, this);
            }
        });
    }

    /// <summary>Close: stops following it.</summary>
    public void Close()
    {
        token?.Cancel();
        token = null;
    }

    /// <inheritdoc/>
    public void Dispose() => Close();

    /// <summary>Groups: the accounts' groups in the daemon's order, the local group last.</summary>
    public IReadOnlyList<TaskAccountGroup> Groups
    {
        get
        {
            var snap = source.Snapshot;
            var output = new List<TaskAccountGroup>();
            foreach (var a in snap.Accounts)
            {
                output.Add(new TaskAccountGroup
                {
                    AccountId = a.AccountId,
                    Title = snap.AccountLabel(a.AccountId),
                    Capsule = Tsk.Capsule(a.Kind),
                    Sync = a.Sync,
                    SyncTitle = Tsk.SyncTasksTitle,
                    Status = Tsk.StatusText(a),
                    Consent = a.Status.Value == TaskSyncStatus.ConsentRequired,
                    Lists = [.. snap.Lists.Where(l => l.AccountId == a.AccountId && l.Kind.Value != TaskListKind.Local).Select(Tsk.ListRowOf)],
                });
            }
            foreach (var l in snap.Lists.Where(l => l.Kind.Value == TaskListKind.Local || l.Id == TaskListId.Local))
            {
                output.Add(new TaskAccountGroup
                {
                    Title = Tsk.LocalGroupTitle,
                    Capsule = Tsk.Capsule(TaskListKind.Local),
                    Lists = [Tsk.ListRowOf(l)],
                    Note = Tsk.LocalListNote,
                    Local = true,
                });
            }
            return output;
        }
    }

    /// <summary>SetSync: an account's switch: account.update with the tasks' part of its configuration (the credentials stay).</summary>
    public void SetSync(AccountId id, bool on)
    {
        if (source.Snapshot.MailAccount(id) is not { } account)
        {
            return;
        }
        source.UpdateAccount(new AccountUpdateParams { AccountId = id, Config = account.Config with { Tasks = new TasksConfig { Sync = on } } }, Fail);
    }

    private void Fail(RpcError? e)
    {
        if (e is not null)
        {
            TaskEvents.Raise(pending, ErrorRaised, this, options.Message(e));
        }
    }

    /// <summary>SetVisible: a list's checkbox (Space).</summary>
    public void SetVisible(TaskListId id, bool on) => source.SetVisible(id, on);

    /// <summary>SetDefault: makes a list the default (Enter); a read-only list or the flagged e-mails cannot be.</summary>
    public void SetDefault(TaskListId id)
    {
        if (Tsk.ListOf(Tsk.WritableLists(source.Snapshot.Lists), id) is null)
        {
            return;
        }
        source.SetDefault(id, Fail);
    }

    /// <summary>SignIn: Allow Tasks… of a group.</summary>
    public void SignIn(AccountId id) => TaskEvents.Raise(pending, SignInRequested, this, id);

    /// <summary>TasksInCalendar: "Tasks in week and month".</summary>
    public bool TasksInCalendar
    {
        get => options.InCalendar;
        set => options.SetTasksInCalendar?.Invoke(value);
    }

    /// <summary>HideDoneDays: "Hide done tasks" in days (Tsk.HideDoneNever keeps).</summary>
    public int HideDoneDays => options.HideDone;

    /// <summary>
    /// HideDoneChoices: its choices and their texts; the current value is
    /// among them even when it is none of Tsk.HideDoneChoices.
    /// </summary>
    public IReadOnlyList<(int Days, string Text)> HideDoneChoices
    {
        get
        {
            var days = Tsk.HideDoneChoices.ToList();
            var cur = HideDoneDays;
            if (!days.Contains(cur) && cur > 0)
            {
                days.Insert(0, cur);
            }
            return [.. days.Select(d => (d, Tsk.HideDoneChoice(d)))];
        }
    }

    /// <summary>SetHideDoneDays: changes it (a negative value is ignored).</summary>
    public void SetHideDoneDays(int days)
    {
        if (days >= 0)
        {
            options.SetHideDoneDays?.Invoke(days);
        }
    }
}
