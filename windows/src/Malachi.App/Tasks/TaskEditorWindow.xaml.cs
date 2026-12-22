// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/task_editor.go (newTaskEditor, setTexts, wire,
// taskClock, wireKeys, wireController, present, focusField, doSave, render,
// applyLists, applyReminders, writeDue, askClose, closeUnasked, teardown);
// the Omarchy client's TaskEditorWindow.qml is the reference of the
// behaviour; no Swift counterpart yet.
//
// The New Task / Edit Task window (docs/plans/tasks.md W3) over a
// TaskEditorController: one for the application (TaskEditorManager), 620×620,
// not modal. The fields are written from the controller's form when the
// window opens, when the task arrives and after a conflict's Reload; what is
// typed goes back through the controller's setters. Repeat shows the
// server's recurrence, read only. Nothing is stored before Save; closing
// with changes asks Save / Discard / Cancel (Tsk.CloseQuestion, Save the
// default). The lists come with the source: the List field follows its
// snapshot.
//
// Windows: the window is tracked as a compose window (WindowKind.Compose):
// its CommandRouter's Ctrl+Enter and Ctrl+S save, Escape and Ctrl+W are the
// close request (not while a popup of the form is open). As the event
// editor, AppWindow.Closing lets a close with nothing at stake go on and
// cancels only to ask. Quit asks the same question of a window with changes
// (IComposeWindowHandle, TaskEditorManager.ForQuit in QuitSteps.SaveDrafts):
// Cancel abandons the Quit.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Malachi.App.Shell;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.Controllers;
using Malachi.Core.I18n;
using Malachi.Core.Presentation;
using Malachi.Core.Tasks;
using Microsoft.UI.Composition.SystemBackdrops;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Windows.Graphics;
using Windows.Win32;
using Windows.Win32.Foundation;

namespace Malachi.App.Tasks;

/// <summary>The New Task / Edit Task window.</summary>
public sealed partial class TaskEditorWindow : Window, IComposeWindowHandle
{
    /// <summary>The window's width (task_editor.blp).</summary>
    public const int DefaultWidth = 620;

    /// <summary>The window's height.</summary>
    public const int DefaultHeight = 620;

    private readonly AppState state;
    private readonly TaskEditorManager manager;
    private readonly TaskEditorController controller;
    private readonly ITaskDataSource source;
    private readonly Tsk.FieldLabel focus;
    private readonly Action<TaskItem>? saved;
    private readonly BoardObserverToken sourceToken;

    // The form's fields are in the controls (the task arrived); the controls
    // are being set (their events are not edits); the window goes for good.
    private bool written;
    private bool syncing;
    private bool closing;

    // The last refused save's sentence ("" none).
    private string refused = "";

    // The close question while it is up; a second request waits for it.
    private Task<bool>? closeQuestion;

    private IReadOnlyList<TaskList> lists = [];
    private string listsKey = "";
    private IReadOnlyList<Tsk.ReminderChoice> reminders = [];
    private string remindKey = "";

    /// <summary>The window of <paramref name="editor"/>, not shown yet (the manager presents it).</summary>
    internal TaskEditorWindow(AppState state, TaskEditorManager manager, TaskEditorController editor, TaskId? taskId, Tsk.FieldLabel focus, Action<TaskItem>? saved)
    {
        ArgumentNullException.ThrowIfNull(state);
        ArgumentNullException.ThrowIfNull(manager);
        ArgumentNullException.ThrowIfNull(editor);
        this.state = state;
        this.manager = manager;
        controller = editor;
        source = state.TaskSource;
        TaskId = taskId;
        this.focus = focus;
        this.saved = saved;
        InitializeComponent();

        ExtendsContentIntoTitleBar = true;
        SetTitleBar(EditorTitleBar);
        var icon = Path.Combine(AppContext.BaseDirectory, "Assets", "Malachi.ico");
        if (File.Exists(icon))
        {
            AppWindow.SetIcon(icon);
        }
        if (!MicaController.IsSupported())
        {
            SolidBackground.Visibility = Visibility.Visible;
        }
        ApplySize();
        Tracked = state.Windows.Track(this, WindowKind.Compose, Root, ToastsHost);
        SetTexts();
        Wire();
        WireController();
        WireCommands();
        sourceToken = source.Observe(ch =>
        {
            if (ch.Kind == TaskChangeKind.Snapshot)
            {
                Render();
            }
        });
        AppWindow.Closing += OnClosing;
        Root.Loaded += OnRootLoaded;
        Closed += OnClosed;
    }

    /// <summary>The window as the shell tracks it.</summary>
    public TrackedWindow Tracked { get; }

    /// <summary>The task edited; null for New Task.</summary>
    internal TaskId? TaskId { get; }

    /// <summary>Whether the window has changes Quit would lose.</summary>
    internal bool HasChanges => !closing && controller.Dirty;

    // A popup of the form is open: Escape closes it, not the window.
    private bool PopupOpen => ListChoice.IsDropDownOpen || RemindChoice.IsDropDownOpen || ImportanceChoice.IsDropDownOpen || DuePicker.IsCalendarOpen;

    /// <summary>Shows the window and starts the controller (Go <c>present</c>).</summary>
    internal void Open()
    {
        WindowPresenter.Present(this);
        controller.Start();
        Render();
    }

    /// <summary>Brings the window to the front.</summary>
    public void Present() => WindowPresenter.Present(this);

    /// <inheritdoc/>
    public void Toast(string text)
    {
        ArgumentNullException.ThrowIfNull(text);
        ToastsHost.Show(text);
    }

    /// <inheritdoc/>
    void IComposeWindowHandle.SetAccounts(IReadOnlyList<Account> accounts, bool placeholder)
    {
        // A task editor has no From row.
    }

    /// <summary>Quit's save: nothing is stored without asking, so true only when there is nothing to lose.</summary>
    public Task<bool> SaveForQuitAsync() => Task.FromResult(!HasChanges);

    /// <summary>Quit and the window has changes: the close question; false (the Quit is abandoned) when the window stays.</summary>
    public Task<bool> CloseForQuitAsync() => CloseAsync();

    /// <summary>
    /// The close request of another editor that wants this window's place
    /// (the manager): asks when there are changes; true when it closed.
    /// </summary>
    internal Task<bool> CloseAsync()
    {
        if (closing)
        {
            return Task.FromResult(true);
        }
        if (!controller.Dirty)
        {
            CloseForGood();
            return Task.FromResult(true);
        }
        return closeQuestion ??= AskCloseAsync();
    }

    private async Task<bool> AskCloseAsync()
    {
        try
        {
            var done = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
            controller.Close(done.SetResult);
            return await done.Task;
        }
        finally
        {
            closeQuestion = null;
        }
    }

    // The window's size at its display's scale.
    private void ApplySize()
    {
        var dpi = PInvoke.GetDpiForWindow((HWND)WindowPresenter.Handle(this));
        var scale = dpi == 0 ? 1.0 : dpi / 96.0;
        AppWindow.Resize(new SizeInt32((int)Math.Round(DefaultWidth * scale), (int)Math.Round(DefaultHeight * scale)));
        if (AppWindow.Presenter is OverlappedPresenter overlapped)
        {
            overlapped.PreferredMinimumWidth = (int)Math.Round(460 * scale);
            overlapped.PreferredMinimumHeight = (int)Math.Round(420 * scale);
        }
    }

    // setTexts: every fixed text from Core's Tsk (Cancel the calendar's,
    // Remove the event editor's).
    private void SetTexts()
    {
        var labels = new (TextBlock Label, Control Field, Tsk.FieldLabel Name)[]
        {
            (TitleLabel, TitleBox, Tsk.FieldLabel.Title),
            (ListLabel, ListChoice, Tsk.FieldLabel.List),
            (DueLabel, DuePicker, Tsk.FieldLabel.Due),
            (RemindLabel, RemindChoice, Tsk.FieldLabel.Remind),
            (ImportanceLabel, ImportanceChoice, Tsk.FieldLabel.Importance),
            (NotesLabel, NotesBox, Tsk.FieldLabel.Notes),
        };
        foreach (var (label, field, name) in labels)
        {
            label.Text = Tsk.LabelText(name);
            AutomationProperties.SetName(field, Tsk.LabelText(name));
        }
        RepeatLabel.Text = Tsk.LabelText(Tsk.FieldLabel.Repeat);
        MessageLabel.Text = Tsk.LabelText(Tsk.FieldLabel.Message);
        NoDueButton.Content = Tsk.NoDueDate;
        MessageRemove.Content = L10n.T("Remove");
        CancelButton.Content = Cal.Cancel;
        SaveButton.Content = Tsk.CloseQuestion(false).Confirm;
        ReloadButton.Content = Tsk.Reload;
        ImportanceChoice.ItemsSource = Tsk.Importances.Select(Tsk.ImportanceTitle).ToList();
    }

    // wire: the fields to the controller's setters.
    private void Wire()
    {
        var c = controller;
        TitleBox.TextChanged += (_, _) =>
        {
            if (!syncing)
            {
                c.SetTitle(TitleBox.Text);
            }
        };
        TitleBox.KeyDown += (_, e) =>
        {
            // Return in the title saves (the GTK window's default widget).
            if (e.Key == Windows.System.VirtualKey.Enter)
            {
                e.Handled = true;
                DoSave();
            }
        };
        ListChoice.SelectionChanged += (_, _) =>
        {
            var i = ListChoice.SelectedIndex;
            if (!syncing && i >= 0 && i < lists.Count)
            {
                c.SetList(lists[i].Id);
            }
        };
        DuePicker.DateChanged += (_, e) =>
        {
            if (syncing)
            {
                return;
            }
            if (e.NewDate is { } d)
            {
                c.SetDueDate(new CalendarDate(string.Create(CultureInfo.InvariantCulture, $"{d.Year:D4}-{d.Month:D2}-{d.Day:D2}")));
            }
            else
            {
                c.SetDueDate(null);
            }
            WriteDue();
        };
        NoDueButton.Click += (_, _) =>
        {
            c.SetDueDate(null);
            WriteDue();
        };
        DueTimeBox.TextChanged += (_, _) =>
        {
            if (!syncing && TaskClock(DueTimeBox.Text) is { } t)
            {
                c.SetDueTime(t);
            }
        };
        RemindChoice.SelectionChanged += (_, _) =>
        {
            var i = RemindChoice.SelectedIndex;
            if (!syncing && i >= 0 && i < reminders.Count)
            {
                c.SetReminder(reminders[i]);
            }
        };
        ImportanceChoice.SelectionChanged += (_, _) =>
        {
            var i = ImportanceChoice.SelectedIndex;
            if (!syncing && i >= 0 && i < Tsk.Importances.Count)
            {
                c.SetImportance(Tsk.Importances[i]);
            }
        };
        NotesBox.TextChanged += (_, _) =>
        {
            if (!syncing)
            {
                c.SetNotes(NotesBox.Text);
            }
        };
        MessageRemove.Click += (_, _) => c.RemoveMessage();
        ReloadButton.Click += (_, _) =>
        {
            c.Reload();
            written = false;
            Render();
        };
        CancelButton.Click += (_, _) => _ = CloseAsync();
        SaveButton.Click += (_, _) => DoSave();
    }

    /// <summary>
    /// taskClock: the time field read: "" (no time), or "H:MM" / "HH:MM" of
    /// a day as "HH:MM"; null while it is neither.
    /// </summary>
    internal static string? TaskClock(string s)
    {
        s = (s ?? "").Trim();
        if (s.Length == 0)
        {
            return "";
        }
        if (s.Length == 4 && s[1] == ':')
        {
            s = "0" + s;
        }
        if (Tsk.ParseClock(s) is not { } t)
        {
            return null;
        }
        return string.Create(CultureInfo.InvariantCulture, $"{t.Hour:D2}:{t.Minute:D2}");
    }

    private void WireController()
    {
        var c = controller;
        c.Changed += (_, _) => Render();
        c.QuestionAsked += (_, q) => _ = AskAsync(q);
        c.ErrorRaised += (_, m) =>
        {
            refused = m.Text;
            Render();
        };
        c.Saved += (_, t) => saved?.Invoke(t);
        c.CloseRequested += (_, _) => CloseForGood();
    }

    // The close question (Save / Discard / Cancel), Save the default.
    private async Task AskAsync(TaskQuestion q)
    {
        Cal.Answer answer;
        try
        {
            answer = await state.Alerts.CalendarQuestionAsync(this, q.Question, confirmDefault: true);
        }
        catch (Exception e) when (e is InvalidOperationException or System.Runtime.InteropServices.COMException or TaskCanceledException)
        {
            // The question could not be shown: the window and its changes stay.
            answer = Cal.Answer.Cancel;
        }
        q.Answer(answer);
    }

    // Ctrl+Enter and Ctrl+S save; Escape and Ctrl+W ask to close.
    private void WireCommands()
    {
        var commands = Tracked.Commands;
        commands.Send.Handler = DoSave;
        commands.Send.CanExecute = () => !closing && controller.CanSave;
        commands.SaveDraft.Handler = DoSave;
        commands.SaveDraft.CanExecute = () => !closing && controller.CanSave;
        commands.CloseWindow.Handler = () => _ = CloseAsync();
        commands.CloseWindow.CanExecute = () => !PopupOpen;
    }

    // doSave: Save, Ctrl+Enter, Ctrl+S.
    private void DoSave()
    {
        if (closing || !controller.CanSave)
        {
            return;
        }
        refused = "";
        controller.Save();
    }

    // render: the controller's state; the form's fields go into the controls
    // once the task is there (and again after Reload).
    private void Render()
    {
        if (closing)
        {
            return;
        }
        var c = controller;
        Title = c.Title;
        TitleText.Text = c.Title;
        var f = c.Form;
        var ready = c.Ready;
        syncing = true;
        try
        {
            ApplyLists(f);
            ApplyReminders();
            if (ready && !written)
            {
                written = true;
                TitleBox.Text = f.Title;
                NotesBox.Text = f.Notes;
                DueTimeBox.Text = f.DueTime;
                ImportanceChoice.SelectedIndex = Math.Max(0, Tsk.Importances.ToList().IndexOf(f.Importance));
                DispatcherQueue.TryEnqueue(FocusField);
            }
        }
        finally
        {
            syncing = false;
        }
        WriteDue();

        var editable = ready && !c.Saving;
        foreach (var control in (Control[])[TitleBox, ListChoice, DuePicker, NoDueButton, RemindChoice, ImportanceChoice, NotesBox, MessageRemove])
        {
            control.IsEnabled = editable;
        }
        ListChoice.IsEnabled = editable && !c.Editing;
        DueTimeBox.IsEnabled = editable && f.HasDueDate && c.KeepsTime;

        var (repeat, note) = c.Repeat;
        RepeatText.Text = repeat;
        RepeatNote.Text = note;
        RepeatNote.Visibility = note.Length > 0 ? Visibility.Visible : Visibility.Collapsed;

        var hasMessage = f.Message is not null;
        MessageLabel.Visibility = hasMessage ? Visibility.Visible : Visibility.Collapsed;
        MessageLine.Visibility = hasMessage ? Visibility.Visible : Visibility.Collapsed;
        MessageText.Text = f.MessageSubject;
        ToolTipService.SetToolTip(MessageText, f.MessageSubject.Length > 0 ? f.MessageSubject : null);

        LoadFailedText.Text = !ready ? c.LoadFailed : "";
        LoadFailedText.Visibility = LoadFailedText.Text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        var lines = new List<string>();
        if (!c.Saving && ready)
        {
            lines.AddRange(c.Problems);
        }
        if (refused.Length > 0 && !c.Conflict)
        {
            lines.Add(refused);
        }
        ProblemsText.Text = string.Join("\n", lines);
        ProblemsText.Visibility = lines.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        ConflictText.Text = c.Conflict ? Tsk.ConflictText : "";
        ReloadButton.Visibility = c.Conflict ? Visibility.Visible : Visibility.Collapsed;
        SaveButton.IsEnabled = c.CanSave;
        Tracked.Commands.Send.Refresh();
        Tracked.Commands.SaveDraft.Refresh();
    }

    // applyLists: the List field's choices follow the lists.
    private void ApplyLists(Tsk.Form f)
    {
        var ls = controller.Lists;
        var names = ls.Select(Tsk.ListWithCapsule).ToList();
        var key = string.Join("\u0001", ls.Select((l, i) => l.Id.Value + "\0" + names[i]));
        if (key != listsKey)
        {
            listsKey = key;
            lists = ls;
            ListChoice.ItemsSource = names;
        }
        var index = lists.ToList().FindIndex(l => l.Id == f.ListId);
        if (ListChoice.SelectedIndex != index)
        {
            ListChoice.SelectedIndex = index;
        }
    }

    // applyReminders: the Remind field's choices follow the due date.
    private void ApplyReminders()
    {
        var cs = controller.ReminderChoices;
        var key = string.Join("\0", cs.Select(x => x.Text));
        if (key != remindKey)
        {
            remindKey = key;
            reminders = [.. cs.Select(x => x.Choice)];
            RemindChoice.ItemsSource = cs.Select(x => x.Text).ToList();
        }
        var index = reminders.ToList().IndexOf(controller.Form.Reminder);
        if (RemindChoice.SelectedIndex != index)
        {
            RemindChoice.SelectedIndex = index;
        }
    }

    // writeDue: the due date in its picker, the time field emptied without one.
    private void WriteDue()
    {
        var f = controller.Form;
        syncing = true;
        try
        {
            var zone = AppState.CalendarEnv().Zone;
            if (Cal.ParseDate(f.DueDate, zone) is { } day)
            {
                var noon = new DateTime(day.Year, day.Month, day.Day, 12, 0, 0, DateTimeKind.Unspecified);
                var shown = new DateTimeOffset(noon, TimeZoneInfo.Local.GetUtcOffset(noon));
                if (DuePicker.Date is not { } d || d.Year != day.Year || d.Month != day.Month || d.Day != day.Day)
                {
                    DuePicker.Date = shown;
                }
            }
            else if (DuePicker.Date is not null)
            {
                DuePicker.Date = null;
            }
            if (!f.HasDueDate && DueTimeBox.Text.Length > 0)
            {
                DueTimeBox.Text = "";
            }
            NoDueButton.Visibility = f.HasDueDate ? Visibility.Visible : Visibility.Collapsed;
            AutomationProperties.SetHelpText(DuePicker, Tsk.DueFieldText(f, AppState.CalendarEnv()));
        }
        finally
        {
            syncing = false;
        }
    }

    // focusField: the keyboard in the field the request named.
    private void FocusField()
    {
        if (closing)
        {
            return;
        }
        if (focus == Tsk.FieldLabel.Due && DuePicker.IsEnabled)
        {
            DuePicker.Focus(FocusState.Programmatic);
            return;
        }
        TitleBox.Focus(FocusState.Programmatic);
        if (controller.Form.SelectTitle)
        {
            TitleBox.SelectAll();
        }
        else
        {
            TitleBox.Select(TitleBox.Text.Length, 0);
        }
    }

    private void OnRootLoaded(object sender, RoutedEventArgs e)
    {
        Root.Loaded -= OnRootLoaded;
        FocusField();
    }

    // The caption's button and Alt+F4: without changes the window goes on
    // closing; otherwise the close is cancelled for the question.
    private void OnClosing(AppWindow sender, AppWindowClosingEventArgs args)
    {
        if (closing)
        {
            return;
        }
        if (!controller.Dirty)
        {
            closing = true;
            return;
        }
        args.Cancel = true;
        _ = DispatcherQueue.TryEnqueue(() => _ = CloseAsync());
    }

    private void CloseForGood()
    {
        if (closing)
        {
            return;
        }
        closing = true;
        Close();
    }

    // teardown: the window leaves the registry.
    private void OnClosed(object sender, WindowEventArgs args)
    {
        closing = true;
        sourceToken.Cancel();
        manager.Remove(this);
    }
}
