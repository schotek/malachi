// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksctl/view.go (EditorRequest, Consent,
// TasksController, NewTasksController, Start, Close, changed, notify,
// load, cached, rebuild, Scope, SetScope, Sidebar, SetVisible, Title,
// Sections, Empty, Failed, Consents, SignIn, Selected, Select,
// MoveSelection, row, Toggle, Delete, deleteTask, OpenDetail, Edit,
// ShowInMail, NewForm, NewTask, QuickAdd, HandleKey, Rebuild); no Swift
// counterpart yet.
//
// The Tasks view (W1): the sidebar's group, the list's sections for the
// chosen scope, the selection (kept across every refresh by id, else the
// next row), the check boxes, the quick-add row, the keys, and what opens
// from here (the detail, the editor, the message in Mail).
//
// Windows: Go's hooks are events (Changed, QuestionAsked, ErrorRaised,
// OpenDetailRequested, OpenEditorRequested, ShowMessageRequested,
// SignInRequested); Go's (kind, title, body, empty) of Empty is a
// TaskEmpty or null; Go's "" ids are null.

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.Controllers.Infrastructure;
using Malachi.Core.Tasks;

namespace Malachi.Core.Controllers;

/// <summary>Go <c>tasksctl.EditorRequest</c>: what the view asks the client to open in the editor.</summary>
/// <param name="TaskId">The task to edit; null for a new task with <paramref name="Form"/>.</param>
/// <param name="Form">The new task's form.</param>
/// <param name="Focus">The field the editor opens at (Due for the key d).</param>
public sealed record TaskEditorRequest(TaskId? TaskId, Tsk.Form? Form, Tsk.FieldLabel Focus = Tsk.FieldLabel.Title);

/// <summary>Go <c>tasksctl.Consent</c>: a Microsoft account whose tasks need a new permission (W5).</summary>
/// <param name="AccountId">The account.</param>
/// <param name="Text">The banner's sentence.</param>
/// <param name="Button">Allow Tasks… ("" when the sign-in is not the daemon's).</param>
/// <param name="SignIn">The daemon's sign-in can fix it; else <paramref name="Advice"/> says where.</param>
/// <param name="Advice">Where to allow it otherwise ("" with SignIn).</param>
public sealed record TaskConsent(AccountId AccountId, string Text, string Button, bool SignIn, string Advice = "");

/// <summary>Why the Tasks view has no rows (Go Empty's results).</summary>
/// <param name="Kind">Why.</param>
/// <param name="Title">The heading.</param>
/// <param name="Body">The explanation ("" none).</param>
public sealed record TaskEmpty(Tsk.EmptyKind Kind, string Title, string Body);

/// <summary>The Tasks view's controller (Go <c>tasksctl.TasksController</c>). Every method runs on the UI thread.</summary>
public sealed class TasksController : IDisposable
{
    private readonly ITaskDataSource source;
    private readonly TaskOptions options;
    private readonly PendingWork pending;
    private BoardObserverToken? token;
    private IReadOnlyList<TaskItem> tasks = [];
    private bool loaded;
    private RpcError? failed;
    private IReadOnlyList<TaskId> order = [];
    private int generation;

    /// <summary>The view's controller over <paramref name="source"/> showing <paramref name="scope"/>; <see cref="Start"/> begins.</summary>
    public TasksController(ITaskDataSource source, TaskOptions options, Tsk.Scope? scope = null)
    {
        ArgumentNullException.ThrowIfNull(source);
        ArgumentNullException.ThrowIfNull(options);
        this.source = source;
        this.options = options;
        pending = options.Pending ?? new PendingWork();
        Scope = scope ?? Tsk.DefaultScope;
    }

    /// <summary>The sidebar, the sections, the selection or the state changed (Go <c>OnChange</c>).</summary>
    public event EventHandler? Changed;

    /// <summary>Asks a question (Delete; Go <c>OnQuestion</c>); without a handler nothing is deleted.</summary>
    public event EventHandler<TaskQuestion>? QuestionAsked;

    /// <summary>Shows a refused write (Go <c>OnError</c>).</summary>
    public event EventHandler<TaskMessage>? ErrorRaised;

    /// <summary>Opens a task's detail (Go <c>OnOpenDetail</c>).</summary>
    public event EventHandler<TaskId>? OpenDetailRequested;

    /// <summary>Opens the editor (Go <c>OnOpenEditor</c>).</summary>
    public event EventHandler<TaskEditorRequest>? OpenEditorRequested;

    /// <summary>Shows a message in Mail (Go <c>OnShowMessage</c>).</summary>
    public event EventHandler<MessageRef>? ShowMessageRequested;

    /// <summary>Starts the tasks' sign-in of an account (Allow Tasks…; Go <c>OnSignIn</c>).</summary>
    public event EventHandler<AccountId>? SignInRequested;

    /// <summary>What the view shows.</summary>
    public Tsk.Scope Scope { get; private set; }

    /// <summary>The list's sections.</summary>
    public IReadOnlyList<Tsk.Section> Sections { get; private set; } = [];

    /// <summary>The selected task; null none.</summary>
    public TaskId? Selected { get; private set; }

    /// <summary>Observes the source and loads the scope.</summary>
    public void Start()
    {
        if (token is not null)
        {
            return;
        }
        token = source.Observe(OnSourceChanged);
        Load();
    }

    /// <summary>Stops observing.</summary>
    public void Close()
    {
        token?.Cancel();
        token = null;
        generation++;
    }

    /// <inheritdoc/>
    public void Dispose() => Close();

    private void OnSourceChanged(TaskSourceChange ch)
    {
        switch (ch.Kind)
        {
            case TaskChangeKind.Snapshot:
                RebuildSections();
                Notify();
                if (!loaded && source.Snapshot.Phase == Cal.Phase.Ready)
                {
                    Load();
                }
                break;
            case TaskChangeKind.Tasks:
                Load();
                break;
            case TaskChangeKind.Error:
                if (ch.Task is not null)
                {
                    TaskEvents.Raise(pending, ErrorRaised, this, new TaskMessage(Tsk.ToggleFailed(ch.Error), ch.Error?.Code.Value == ErrorCode.TaskConflict));
                }
                break;
        }
    }

    private void Notify() => TaskEvents.Raise(pending, Changed, this);

    // load: asks the scope's queries: the cached answers at once, then the source's.
    private void Load()
    {
        generation++;
        var gen = generation;
        var qs = Tsk.Queries(Scope);
        if (Cached(qs) is { } all)
        {
            tasks = all;
            loaded = true;
            failed = null;
            RebuildSections();
            Notify();
        }
        var results = new IReadOnlyList<TaskItem>?[qs.Count];
        var left = qs.Count;
        RpcError? firstFailure = null;
        for (var i = 0; i < qs.Count; i++)
        {
            var index = i;
            source.Tasks(qs[i], (ts, e) =>
            {
                if (gen != generation || TaskData.IsSuperseded(e))
                {
                    return;
                }
                results[index] = ts;
                if (e is not null && firstFailure is null)
                {
                    firstFailure = e;
                }
                if (--left > 0)
                {
                    return;
                }
                if (firstFailure is not null)
                {
                    failed = firstFailure;
                    if (!loaded)
                    {
                        Notify();
                    }
                    return;
                }
                tasks = [.. results.SelectMany(r => r ?? [])];
                loaded = true;
                failed = null;
                RebuildSections();
                Notify();
            });
        }
    }

    private List<TaskItem>? Cached(IReadOnlyList<TaskListParams> qs)
    {
        var all = new List<TaskItem>();
        foreach (var q in qs)
        {
            if (source.CachedTasks(q) is not { } ts)
            {
                return null;
            }
            all.AddRange(ts);
        }
        return all;
    }

    // rebuild: the sections, the selection reconciled.
    private void RebuildSections()
    {
        Sections = Tsk.Sections(tasks, Scope, new Tsk.SectionOptions
        {
            Now = options.Clock(),
            Env = options.Env,
            WeekStart = options.WeekStart,
            HideDoneDays = options.HideDone,
            Lists = source.Snapshot.Lists,
        });
        var now = Tsk.RowOrder(Sections);
        Selected = Tsk.Reconcile(order, now, Selected);
        order = now;
    }

    /// <summary>SetScope: shows a smart group or a list (the sidebar); the selection is dropped.</summary>
    public void SetScope(Tsk.Scope s)
    {
        if (s == Scope)
        {
            return;
        }
        Scope = s;
        Selected = null;
        order = [];
        tasks = [];
        loaded = false;
        failed = null;
        Sections = [];
        Notify();
        Load();
    }

    /// <summary>Sidebar: the sidebar's Tasks group.</summary>
    public Tsk.Sidebar Sidebar
    {
        get
        {
            var snap = source.Snapshot;
            return Tsk.SidebarOf(snap.Lists, snap.Counts, Scope);
        }
    }

    /// <summary>SetVisible: a list's checkbox in the sidebar.</summary>
    public void SetVisible(TaskListId id, bool visible) => source.SetVisible(id, visible);

    /// <summary>Title: the view's heading, the group's or the list's name.</summary>
    public string Title => Scope.List is { } l && source.Snapshot.List(l) is { } list ? Tsk.ListName(list) : Tsk.GroupTitle(Scope.Group);

    /// <summary>Empty: why the view has no rows; null when it has some.</summary>
    public TaskEmpty? Empty
    {
        get
        {
            if (Sections.Count > 0)
            {
                return null;
            }
            // The load failed: Failed says why there is no row, and nothing is loading any more.
            if (!loaded && failed is not null)
            {
                return null;
            }
            var snap = source.Snapshot;
            var kind = Tsk.EmptyKind.Nothing;
            if (snap.Phase == Cal.Phase.Unavailable)
            {
                kind = Tsk.EmptyKind.NoBackend;
            }
            else if (!loaded)
            {
                kind = Tsk.EmptyKind.Loading;
            }
            else if (Scope.List is { } l && snap.List(l) is { Visible: false })
            {
                kind = Tsk.EmptyKind.Hidden;
            }
            // No key in the text, as on macOS and unlike GTK and Omarchy: New
            // Task is the bar's + and Ctrl+Shift+T (ShortcutMap).
            return new TaskEmpty(kind, Tsk.EmptyTitle(kind, Scope), Tsk.EmptyBody(kind, ""));
        }
    }

    /// <summary>Failed: the error of the last load that failed ("" none).</summary>
    public string Failed => failed is null ? "" : options.ErrorMessage(failed);

    /// <summary>Consents: the banners of the accounts whose tasks need a permission.</summary>
    public IReadOnlyList<TaskConsent> Consents
    {
        get
        {
            var snap = source.Snapshot;
            var output = new List<TaskConsent>();
            foreach (var a in snap.Accounts.Where(a => a.Status.Value == TaskSyncStatus.ConsentRequired))
            {
                var text = Tsk.ConsentBanner(snap.AccountLabel(a.AccountId));
                if (snap.MailAccount(a.AccountId) is { Config.Graph.Source.Value: GraphSource.Goa })
                {
                    output.Add(new TaskConsent(a.AccountId, text, "", false, Tsk.ConsentOnline));
                }
                else
                {
                    output.Add(new TaskConsent(a.AccountId, text, Tsk.AllowTasks, true));
                }
            }
            return output;
        }
    }

    /// <summary>SignIn: a consent banner's button.</summary>
    public void SignIn(AccountId id) => TaskEvents.Raise(pending, SignInRequested, this, id);

    /// <summary>Select: selects a row (null none).</summary>
    public void Select(TaskId? id)
    {
        if (id is not null && Tsk.FindRow(Sections, id) is null)
        {
            return;
        }
        if (id == Selected)
        {
            return;
        }
        Selected = id;
        Notify();
    }

    /// <summary>MoveSelection: ↑/↓ (and k/j).</summary>
    public void MoveSelection(int delta) => Select(Tsk.MoveSelection(order, Selected, delta));

    /// <summary>Toggle: a row's check box: done or not done at once, back with a sentence when the daemon refuses.</summary>
    public void Toggle(TaskId? id)
    {
        if (Tsk.FindRow(Sections, id) is not { CanToggle: true } r)
        {
            return;
        }
        source.Complete(r.Task, !r.Checked, null);
    }

    /// <summary>Delete: asks and deletes a task.</summary>
    public void Delete(TaskId? id)
    {
        if (Tsk.FindRow(Sections, id) is not { } r || !Tsk.CanDelete(r.Task))
        {
            return;
        }
        DeleteTask(source, options, pending, r.Task, QuestionAsked, ErrorRaised, this, null);
    }

    // deleteTask: asks the question and deletes t; after runs once it is gone.
    internal static void DeleteTask(
        ITaskDataSource source, TaskOptions options, PendingWork pending, TaskItem t,
        EventHandler<TaskQuestion>? ask, EventHandler<TaskMessage>? fail, object sender, Action? after)
    {
        if (ask is null)
        {
            return;
        }
        var q = Tsk.DeleteQuestion(t, source.Snapshot.Lists);
        void Run(Cal.Answer a)
        {
            if (a != Cal.Answer.Confirm)
            {
                return;
            }
            source.Delete(new TaskDeleteParams { TaskId = t.Id, Version = t.Version }, e =>
            {
                if (e is not null && e.Code.Value != ErrorCode.TaskNotFound)
                {
                    TaskEvents.Raise(pending, fail, sender, options.Message(e));
                    return;
                }
                after?.Invoke();
            });
        }
        TaskEvents.Raise(pending, ask, sender, new TaskQuestion(q, Run));
    }

    /// <summary>OpenDetail: opens a task's detail (Return).</summary>
    public void OpenDetail(TaskId? id)
    {
        if (id is { } i && Tsk.FindRow(Sections, i) is not null)
        {
            TaskEvents.Raise(pending, OpenDetailRequested, this, i);
        }
    }

    /// <summary>Edit: opens a task in the editor at <paramref name="focus"/> (e, d).</summary>
    public void Edit(TaskId? id, Tsk.FieldLabel focus = Tsk.FieldLabel.Title)
    {
        if (Tsk.FindRow(Sections, id) is not { } r || !Tsk.CanEdit(r.Task))
        {
            return;
        }
        TaskEvents.Raise(pending, OpenEditorRequested, this, new TaskEditorRequest(r.Id, null, focus));
    }

    /// <summary>ShowInMail: shows the task's message (m).</summary>
    public void ShowInMail(TaskId? id)
    {
        if (Tsk.FindRow(Sections, id) is not { Task.Link: { MessageId: { Value.Length: > 0 } message } link })
        {
            return;
        }
        TaskEvents.Raise(pending, ShowMessageRequested, this, new MessageRef { AccountId = link.AccountId ?? new AccountId(""), MessageId = message });
    }

    /// <summary>NewForm: New Task's form in the scope: the list's, else the default list; due today in the Today group.</summary>
    public Tsk.Form NewForm()
    {
        var lists = source.Snapshot.Lists;
        var writable = Tsk.WritableLists(lists);
        var id = Tsk.DefaultList(lists);
        if (Tsk.ListOf(writable, Scope.List) is not null)
        {
            id = Scope.List;
        }
        if (Tsk.ListOf(writable, id) is null)
        {
            id = writable.Count > 0 ? writable[0].Id : (TaskListId?)null;
        }
        var f = Tsk.NewForm(id);
        if (Scope.List is null && Scope.Group.Value == TaskGroup.Today)
        {
            f = f with { DueDate = Cal.DateOf(options.Clock(), options.Env.Zone) };
        }
        return f;
    }

    /// <summary>NewTask: opens New Task (n, +).</summary>
    public void NewTask() => TaskEvents.Raise(pending, OpenEditorRequested, this, new TaskEditorRequest(null, NewForm()));

    /// <summary>
    /// QuickAdd: creates a task with <paramref name="title"/> in the scope's
    /// list (the row under the list, W1): the words are never read for a
    /// date; <paramref name="done"/> gets the error (null after it was made).
    /// </summary>
    public void QuickAdd(string title, Action<RpcError?>? done = null)
    {
        var f = NewForm() with { Title = Cal.TrimSpace(title) };
        if (f.Title.Length == 0 || f.ListId is null)
        {
            return;
        }
        var input = f.Input(options.Clock(), options.Env);
        source.Create(new TaskCreateParams { ListId = f.ListId, Task = input }, (t, e) =>
        {
            if (e is not null)
            {
                TaskEvents.Raise(pending, ErrorRaised, this, options.Message(e));
            }
            if (e is null && t is not null)
            {
                Selected = t.Id;
            }
            done?.Invoke(e);
        });
    }

    /// <summary>HandleKey: acts on a key press of the view; <paramref name="inText"/>: the keyboard is in a text field. False when the key is not the view's.</summary>
    public bool HandleKey(Cal.Press p, bool inText)
    {
        if (Tsk.KeyFor(p, new Tsk.KeyContext(InTasks: true, InCalendar: true, InText: inText, Selected: Selected is not null)) is not { } a)
        {
            return false;
        }
        var id = Selected;
        switch (a)
        {
            case Tsk.KeyAction.TasksView:
            case Tsk.KeyAction.Escape:
                return false;
            case Tsk.KeyAction.New:
                NewTask();
                break;
            case Tsk.KeyAction.Toggle:
                Toggle(id);
                break;
            case Tsk.KeyAction.Detail:
                OpenDetail(id);
                break;
            case Tsk.KeyAction.Edit:
                Edit(id, Tsk.FieldLabel.Title);
                break;
            case Tsk.KeyAction.Due:
                Edit(id, Tsk.FieldLabel.Due);
                break;
            case Tsk.KeyAction.Delete:
                Delete(id);
                break;
            case Tsk.KeyAction.ShowInMail:
                ShowInMail(id);
                break;
            case Tsk.KeyAction.SelectPrevious:
                MoveSelection(-1);
                break;
            case Tsk.KeyAction.SelectNext:
                MoveSelection(1);
                break;
        }
        return true;
    }

    /// <summary>Rebuild: the sections again from the tasks it has (a display setting changed, as "Hide done tasks").</summary>
    public void Rebuild()
    {
        RebuildSections();
        Notify();
    }
}
