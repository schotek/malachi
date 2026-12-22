// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksctl/editor.go (EditorController, NewEditor,
// EditEditor, Start, take, notify, Editing, Title, Ready, LoadFailed, Form,
// Lists, ReminderChoices, KeepsTime, Repeat, edit, SetTitle, SetList,
// SetDueDate, SetDueTime, SetReminder, SetImportance, SetNotes,
// RemoveMessage, Dirty, Problems, validLists, CanSave, Saving, Conflict,
// Save, save, saved, Reload, reloadFrom, Close, close); no Swift
// counterpart yet.
//
// The New Task / Edit Task window (W3, right): the form and what the user
// changed in it, Save (task.create and then board.linkTask for a task made
// from a case; task.update with only the changed fields), a conflict that
// Reload resolves by taking the server's task and putting the user's
// changed fields back over it, and the question when the window closes
// with changes.
//
// Windows: Go's NewEditor and EditEditor are ForNew and ForTask; Go's hooks
// are events (Changed, QuestionAsked, ErrorRaised, Saved, CloseRequested);
// Close takes the callback that says whether the window goes, as Go's.

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Calendars;
using Malachi.Core.Controllers.Infrastructure;
using Malachi.Core.Tasks;

namespace Malachi.Core.Controllers;

/// <summary>The controller of one editor window (Go <c>tasksctl.EditorController</c>). Every method runs on the UI thread.</summary>
public sealed class TaskEditorController
{
    private readonly ITaskDataSource source;
    private readonly TaskOptions options;
    private readonly PendingWork pending;
    private readonly TaskId? id;
    private TaskItem? task;
    private Tsk.Form orig;
    private Tsk.Field changed;
    private RpcError? loadError;
    private bool closed;

    private TaskEditorController(ITaskDataSource source, TaskOptions options, TaskId? id, Tsk.Form form)
    {
        ArgumentNullException.ThrowIfNull(source);
        ArgumentNullException.ThrowIfNull(options);
        this.source = source;
        this.options = options;
        this.id = id;
        pending = options.Pending ?? new PendingWork();
        orig = form;
        Form = form;
    }

    /// <summary>NewEditor: New Task with <paramref name="form"/> (Tsk.NewForm, FromMessage, …).</summary>
    public static TaskEditorController ForNew(ITaskDataSource source, TaskOptions options, Tsk.Form form)
    {
        ArgumentNullException.ThrowIfNull(form);
        return new TaskEditorController(source, options, null, form);
    }

    /// <summary>EditEditor: Edit Task of <paramref name="taskId"/>; <see cref="Start"/> loads it.</summary>
    public static TaskEditorController ForTask(ITaskDataSource source, TaskOptions options, TaskId taskId) =>
        new(source, options, taskId, Tsk.NewForm(null));

    /// <summary>The form or a state changed (Go <c>OnChange</c>).</summary>
    public event EventHandler? Changed;

    /// <summary>Asks a question (closing with changes; Go <c>OnQuestion</c>); without a handler the window closes.</summary>
    public event EventHandler<TaskQuestion>? QuestionAsked;

    /// <summary>Shows a refused write (Go <c>OnError</c>).</summary>
    public event EventHandler<TaskMessage>? ErrorRaised;

    /// <summary>The saved task (Go <c>OnSaved</c>).</summary>
    public event EventHandler<TaskItem>? Saved;

    /// <summary>Closes the window (Go <c>OnClose</c>).</summary>
    public event EventHandler? CloseRequested;

    /// <summary>The form now.</summary>
    public Tsk.Form Form { get; private set; }

    /// <summary>A Save on its way.</summary>
    public bool Saving { get; private set; }

    /// <summary>A Save refused because the task changed elsewhere; Reload resolves it.</summary>
    public bool Conflict { get; private set; }

    /// <summary>Start: loads the task being edited (nothing for a new one).</summary>
    public void Start()
    {
        if (id is not { } taskId)
        {
            return;
        }
        // A cached task without its notes (from a list) is not enough.
        if (source.CachedTask(taskId) is { } t && (!string.IsNullOrEmpty(t.Notes) || t.HasNotes != true))
        {
            Take(t);
        }
        source.GetTask(taskId, true, (r, e) =>
        {
            if (closed)
            {
                return;
            }
            if (e is not null || r is null)
            {
                loadError = e;
                Notify();
                return;
            }
            if (changed == Tsk.Field.None)
            {
                Take(r);
            }
            else
            {
                task = r;
            }
            Notify();
        });
    }

    // take: t is the task being edited, its form the original.
    private void Take(TaskItem t)
    {
        task = t;
        orig = Tsk.FormOf(t, options.Clock(), options.Env);
        Form = orig;
    }

    private void Notify()
    {
        if (!closed)
        {
            TaskEvents.Raise(pending, Changed, this);
        }
    }

    /// <summary>Editing: Edit Task (else New Task).</summary>
    public bool Editing => id is not null;

    /// <summary>Title: the window's title.</summary>
    public string Title => Editing ? Tsk.EditTask : Tsk.NewTask;

    /// <summary>Ready: the form can be shown (a task being edited arrived).</summary>
    public bool Ready => !Editing || task is not null;

    /// <summary>LoadFailed: the load's error ("" none).</summary>
    public string LoadFailed => options.ErrorMessage(loadError);

    /// <summary>Lists: the List field's choices.</summary>
    public IReadOnlyList<TaskList> Lists => Tsk.ListChoices(Form, source.Snapshot.Lists, Editing);

    /// <summary>ReminderChoices: the Remind field's choices with their texts.</summary>
    public IReadOnlyList<(Tsk.ReminderChoice Choice, string Text)> ReminderChoices =>
        [.. Tsk.ReminderChoices(Form).Select(c => (c, Tsk.ReminderChoiceTitle(c, Form, options.Clock(), options.Env)))];

    /// <summary>KeepsTime: a list that keeps a due time (else the time field is off).</summary>
    public bool KeepsTime => source.Snapshot.List(Form.ListId) is not { } l || Tsk.KeepsTime(l);

    /// <summary>Repeat: the read-only Repeat field and its note ("" none).</summary>
    public (string Text, string Note) Repeat => task is null
        ? (Tsk.NoRepeat, "")
        : (Tsk.RepeatText(task, options.Clock(), options.Env), task.Recurrence is null ? "" : Tsk.RepeatFieldNote);

    private void Edit(Tsk.Field f, Func<Tsk.Form, Tsk.Form> change)
    {
        if (Saving)
        {
            return;
        }
        Form = change(Form);
        changed |= f;
        Notify();
    }

    /// <summary>SetTitle.</summary>
    public void SetTitle(string s) => Edit(Tsk.Field.Title, f => f with { Title = s ?? "" });

    /// <summary>SetList: the list of a new task; a list that keeps no time drops the due time.</summary>
    public void SetList(TaskListId listId)
    {
        if (Editing)
        {
            return;
        }
        Edit(Tsk.Field.None, f =>
        {
            f = f with { ListId = listId };
            return source.Snapshot.List(listId) is { } l && !Tsk.KeepsTime(l) ? f.WithDueTime("") : f;
        });
    }

    /// <summary>SetDueDate: the due date (null none).</summary>
    public void SetDueDate(CalendarDate? d) => Edit(Tsk.Field.Due | Tsk.Field.Reminder, f => f.WithDueDate(d));

    /// <summary>SetDueTime: the due time ("" the day).</summary>
    public void SetDueTime(string t) => Edit(Tsk.Field.Due | Tsk.Field.Reminder, f => f.WithDueTime(t));

    /// <summary>SetReminder.</summary>
    public void SetReminder(Tsk.ReminderChoice r) => Edit(Tsk.Field.Reminder, f => f with { Reminder = r });

    /// <summary>SetImportance.</summary>
    public void SetImportance(TaskImportance i) => Edit(Tsk.Field.Importance, f => f with { Importance = i });

    /// <summary>SetNotes.</summary>
    public void SetNotes(string s) => Edit(Tsk.Field.Notes, f => f with { Notes = s ?? "" });

    /// <summary>RemoveMessage: the ✕ of "From message".</summary>
    public void RemoveMessage() => Edit(Tsk.Field.Message, f => f.WithoutMessage());

    /// <summary>Dirty: changes Save would send.</summary>
    public bool Dirty => !Editing
        ? changed != Tsk.Field.None
        : task is not null && !Tsk.EmptyPatch(Form.Patch(orig, options.Clock(), options.Env));

    /// <summary>Problems: what Save refuses, as sentences.</summary>
    public IReadOnlyList<string> Problems => [.. Tsk.Validate(Form, ValidLists()).Select(Tsk.ProblemText)];

    // validLists: the lists the form may name: an edited task's own list
    // counts as writable unless the task is read only.
    private IReadOnlyList<TaskList> ValidLists()
    {
        var lists = source.Snapshot.Lists;
        if (Editing && task is { ReadOnly: false } t)
        {
            return [.. lists.Select(l => l.Id == t.ListId ? l with { ReadOnly = false } : l)];
        }
        return lists;
    }

    /// <summary>CanSave: Save works.</summary>
    public bool CanSave => Ready && !Saving && !Conflict && Tsk.Validate(Form, ValidLists()).Count == 0 && (!Editing || task?.ReadOnly == false);

    /// <summary>Save: saves (Ctrl+Enter) and closes the window after a successful save.</summary>
    public void Save() => SaveThen(null);

    private void SaveThen(Action? after)
    {
        if (!CanSave)
        {
            return;
        }
        after ??= CloseNow;
        var now = options.Clock();
        if (Editing)
        {
            var patch = Form.Patch(orig, now, options.Env);
            if (Tsk.EmptyPatch(patch))
            {
                after();
                return;
            }
            Saving = true;
            Notify();
            source.Update(new TaskUpdateParams { TaskId = id!.Value, Version = task!.Version, Task = patch }, (t, e) => SavedThen(t, e, after));
            return;
        }
        Saving = true;
        Notify();
        var f = Form;
        source.Create(new TaskCreateParams { ListId = f.ListId, Task = f.Input(now, options.Env), Message = f.Message }, (t, e) =>
        {
            if (e is null && t is not null && f.Case is { } link)
            {
                source.LinkCase(link with { TaskId = t.Id }, le =>
                {
                    if (le is not null)
                    {
                        TaskEvents.Raise(pending, ErrorRaised, this, options.Message(le));
                    }
                });
            }
            SavedThen(t, e, after);
        });
    }

    private void SavedThen(TaskItem? t, RpcError? e, Action after)
    {
        Saving = false;
        if (e is not null)
        {
            if (e.Code.Value == ErrorCode.TaskConflict)
            {
                Conflict = true;
            }
            TaskEvents.Raise(pending, ErrorRaised, this, options.Message(e));
            Notify();
            return;
        }
        if (t is not null)
        {
            TaskEvents.Raise(pending, Saved, this, t);
        }
        changed = Tsk.Field.None;
        if (t is not null && Editing)
        {
            Take(t);
        }
        after();
    }

    /// <summary>
    /// Reload: resolves a conflict: the server's task, with the fields the
    /// user changed put back over it; Save then sends them against its version.
    /// </summary>
    public void Reload()
    {
        if (id is not { } taskId)
        {
            return;
        }
        if (source.CachedTask(taskId) is { } server)
        {
            ReloadFrom(server);
            return;
        }
        source.GetTask(taskId, true, (t, e) =>
        {
            if (e is not null || t is null)
            {
                TaskEvents.Raise(pending, ErrorRaised, this, options.Message(e));
                return;
            }
            ReloadFrom(t);
        });
    }

    private void ReloadFrom(TaskItem server)
    {
        var mine = Form;
        task = server;
        orig = Tsk.FormOf(server, options.Clock(), options.Env);
        Form = Tsk.Merge(orig, mine, changed);
        Conflict = false;
        Notify();
    }

    /// <summary>
    /// Close: Escape or the window's close button: with changes it asks Save,
    /// Discard or Cancel; <paramref name="closedCallback"/> tells whether the window goes.
    /// </summary>
    public void Close(Action<bool>? closedCallback = null)
    {
        void Report(bool b) => closedCallback?.Invoke(b);
        if (Saving)
        {
            Report(false);
            return;
        }
        if (!Dirty || QuestionAsked is null)
        {
            CloseNow();
            Report(true);
            return;
        }
        var q = Tsk.CloseQuestion(Editing);
        TaskEvents.Raise(pending, QuestionAsked, this, new TaskQuestion(q, a =>
        {
            switch (a)
            {
                case Cal.Answer.Confirm:
                    if (!CanSave)
                    {
                        Report(false);
                        return;
                    }
                    SaveThen(() =>
                    {
                        CloseNow();
                        Report(true);
                    });
                    break;
                case Cal.Answer.Alternative:
                    CloseNow();
                    Report(true);
                    break;
                default:
                    Report(false);
                    break;
            }
        }));
    }

    private void CloseNow()
    {
        if (closed)
        {
            return;
        }
        closed = true;
        TaskEvents.Raise(pending, CloseRequested, this);
    }
}
