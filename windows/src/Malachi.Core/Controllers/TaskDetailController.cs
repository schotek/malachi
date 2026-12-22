// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksctl/detail.go (DetailController,
// NewDetailController, Start, load, Close, notify, Detail, Failed, Toggle,
// Edit, ShowInMail, Delete); no Swift counterpart yet.
//
// A task's detail (W3, left): task.get with the notes and the link, kept
// current while it is open, closed when the task is gone.
//
// Windows: Go's hooks are events (Changed, CloseRequested, QuestionAsked,
// ErrorRaised, OpenEditorRequested, ShowMessageRequested); Go's (Detail,
// bool) is a Detail or null.

using System;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Controllers.Infrastructure;
using Malachi.Core.Tasks;

namespace Malachi.Core.Controllers;

/// <summary>The controller of one task's detail (Go <c>tasksctl.DetailController</c>). Every method runs on the UI thread.</summary>
public sealed class TaskDetailController : IDisposable
{
    private readonly ITaskDataSource source;
    private readonly TaskOptions options;
    private readonly PendingWork pending;
    private BoardObserverToken? token;
    private TaskItem? task;
    private RpcError? error;

    /// <summary>The detail of <paramref name="id"/> over <paramref name="source"/>; <see cref="Start"/> loads it.</summary>
    public TaskDetailController(ITaskDataSource source, TaskOptions options, TaskId id)
    {
        ArgumentNullException.ThrowIfNull(source);
        ArgumentNullException.ThrowIfNull(options);
        this.source = source;
        this.options = options;
        pending = options.Pending ?? new PendingWork();
        Id = id;
    }

    /// <summary>The detail changed (Go <c>OnChange</c>).</summary>
    public event EventHandler? Changed;

    /// <summary>The task is gone, or the detail was closed (Go <c>OnClose</c>).</summary>
    public event EventHandler? CloseRequested;

    /// <summary>Asks a question (Delete; Go <c>OnQuestion</c>).</summary>
    public event EventHandler<TaskQuestion>? QuestionAsked;

    /// <summary>Shows a refused write (Go <c>OnError</c>).</summary>
    public event EventHandler<TaskMessage>? ErrorRaised;

    /// <summary>Opens the editor (Go <c>OnOpenEditor</c>).</summary>
    public event EventHandler<TaskEditorRequest>? OpenEditorRequested;

    /// <summary>Shows a message in Mail (Go <c>OnShowMessage</c>).</summary>
    public event EventHandler<MessageRef>? ShowMessageRequested;

    /// <summary>The task.</summary>
    public TaskId Id { get; }

    /// <summary>Whether the detail was closed.</summary>
    public bool IsClosed { get; private set; }

    /// <summary>Start: loads the task and follows its changes.</summary>
    public void Start()
    {
        if (token is not null)
        {
            return;
        }
        if (source.CachedTask(Id) is { } t)
        {
            task = t;
        }
        token = source.Observe(ch =>
        {
            if (ch.Kind == TaskChangeKind.Task && ch.Task == Id)
            {
                if (source.CachedTask(Id) is { } c)
                {
                    task = c;
                    Notify();
                }
            }
            else if (ch.Kind == TaskChangeKind.Tasks)
            {
                Load();
            }
        });
        Load();
    }

    private void Load() => source.GetTask(Id, true, (t, e) =>
    {
        if (IsClosed)
        {
            return;
        }
        if (e is not null)
        {
            if (e.Code.Value == ErrorCode.TaskNotFound)
            {
                Close();
                return;
            }
            error = e;
            Notify();
            return;
        }
        task = t;
        error = null;
        Notify();
    });

    /// <summary>Close: stops following the task and tells <see cref="CloseRequested"/>.</summary>
    public void Close()
    {
        if (IsClosed)
        {
            return;
        }
        IsClosed = true;
        token?.Cancel();
        TaskEvents.Raise(pending, CloseRequested, this);
    }

    /// <inheritdoc/>
    public void Dispose() => Close();

    private void Notify()
    {
        if (!IsClosed)
        {
            TaskEvents.Raise(pending, Changed, this);
        }
    }

    /// <summary>Detail: the detail's content; null before the task arrived.</summary>
    public Tsk.Detail? Detail => task is null ? null : Tsk.DetailOf(task, source.Snapshot.Lists, options.Clock(), options.Env);

    /// <summary>Failed: the load's error ("" none).</summary>
    public string Failed => options.ErrorMessage(error);

    /// <summary>Toggle: the check box (Space).</summary>
    public void Toggle()
    {
        if (task is null || !Tsk.CanToggle(task))
        {
            return;
        }
        source.Complete(task, !Tsk.IsClosed(task), (t, e) =>
        {
            if (e is not null)
            {
                TaskEvents.Raise(pending, ErrorRaised, this, new TaskMessage(Tsk.ToggleFailed(e), e.Code.Value == ErrorCode.TaskConflict));
                Notify();
                return;
            }
            if (t is not null && !IsClosed)
            {
                var keep = task;
                var nt = t;
                if (keep is not null && string.IsNullOrEmpty(nt.Notes) && nt.Links is not { Count: > 0 })
                {
                    nt = nt with { Notes = keep.Notes, Links = keep.Links };
                }
                task = nt;
                Notify();
            }
        });
    }

    /// <summary>Edit: opens the editor (e).</summary>
    public void Edit()
    {
        if (task is null || !Tsk.CanEdit(task))
        {
            return;
        }
        TaskEvents.Raise(pending, OpenEditorRequested, this, new TaskEditorRequest(Id, null));
    }

    /// <summary>ShowInMail: shows the message the task was made from (m).</summary>
    public void ShowInMail()
    {
        if (task?.Link is not { MessageId: { Value.Length: > 0 } message } link)
        {
            return;
        }
        TaskEvents.Raise(pending, ShowMessageRequested, this, new MessageRef { AccountId = link.AccountId ?? new AccountId(""), MessageId = message });
    }

    /// <summary>Delete: asks and deletes the task; the detail closes after.</summary>
    public void Delete()
    {
        if (task is null || !Tsk.CanDelete(task))
        {
            return;
        }
        TasksController.DeleteTask(source, options, pending, task, QuestionAsked, ErrorRaised, this, Close);
    }
}
