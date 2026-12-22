// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/tasks.go (showTasks, hideTasks, leaveTasks,
// revealTasks, addTasksToggle, modeSwitchName, openTaskDetail,
// openTaskDetailAt, closeTaskDetail, taskDetailShown, openTaskEditor,
// openTaskEditorWith, showTaskMessage, deleteTaskAsked, toggleTaskOf); the
// Omarchy client (Main.qml tasksMode, showTasks, showCalendar) is the
// reference of the behaviour; no Swift counterpart yet.
//
// The main window's tasks (docs/plans/tasks.md, wave 1 of the Windows UI;
// §19 is the GTK port this follows). The Tasks view (Tasks/TasksPage) is a
// page beside the Calendar's in the same place, shown while the window is
// in Calendar mode: Board.Mode has no value of its own for it (its values
// and board-start-mode keep their meaning), the mode switch has a Tasks
// segment after Calendar (ModeTasksButton), and the window's mode stays
// Calendar while the view shows, so the mail's gates hold as in the
// Calendar. It is remembered across starts in calendar-tasks-view
// (SettingsStore.CalendarTasksView; Omarchy's keyTasksView, macOS
// Settings.calendarTasksView): written true when the view shows, false when
// the user goes from it to the calendar and when the user chooses the
// Calendar from another mode (which shows the calendar's last view); Mail and
// Board leave it without writing, and a window that opens in the Calendar
// opens it while the key is true (Tsk.OpensTasksView, DecideStart).
// Ctrl+Shift+5 shows it from the Calendar's page (Tsk.KeyFor's TasksView),
// Ctrl+3 and the Calendar segment go back to the calendar (SetMode,
// MainWindow.Mode.cs), Mail and Board leave it. While it shows
// the title bar's box is the tasks' search ("Search Tasks"; its text is the
// view's and ends when the view goes, the calendar's query comes back),
// the toasts lie over the page and F10 opens its "…" menu. Ctrl+Shift+T
// (ShortcutMap, macOS's File ▸ New Task) opens New Task in every mode.
//
// The seam for the later waves (Create Task… from Mail and the Task pill,
// the Board's links and the Today strip line, the assistant's proposal
// card, the calendar's task lines, the Preferences section, the reminders):
//
//   state.TaskSource, state.TaskOptions()   the source and the options
//                                            (Shell/AppState.Tasks.cs)
//   OpenTaskEditor(request, saved)           New Task (request.TaskId null,
//                                            with its form) or Edit Task;
//                                            one editor at a time, the same
//                                            task's raised; saved after a save
//   OpenTaskDetail(id)                       the detail beside the task's row
//   OpenTaskDetailAt(id, anchor)             … pointing at anchor (a view of
//                                            the Tasks or the Calendar page)
//   RevealTasks(scope, id)                   the Tasks view at scope, id selected
//   ShowTasks(), HideTasks(), TasksShown     the view shown, left for the calendar
//   ShowTaskMessage(message), ToggleTask(t), DeleteTaskAsked(t)
//                                            Show in Mail, a check box and
//                                            Delete outside the view's rows

using System;
using Malachi.App.Tasks;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.Controllers;
using Malachi.Core.Tasks;
using Microsoft.UI.Input;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Windows.UI.Core;
using WinKey = Windows.System.VirtualKey;

namespace Malachi.App;

/// <summary>The main window's tasks.</summary>
public sealed partial class MainWindow
{
    // The Tasks view is the Calendar mode's page (Go w.cal.tasks.shown).
    private bool tasksShown;

    // The task detail's flyout is open (Escape, the keys).
    private bool taskDetailOpen;

    // ShowTasks is turning the window to the Calendar: SetMode keeps the
    // stored Tasks view instead of forgetting it.
    private bool enteringTasks;

    /// <summary>Whether the Tasks view shows (the window is then in Calendar mode).</summary>
    public bool TasksShown => tasksShown;

    /// <summary>Whether a task's detail flyout is open.</summary>
    public bool TaskDetailOpen => taskDetailOpen;

    /// <summary>The Tasks view (the smoke tests, the development steps).</summary>
    internal TasksPage TasksPageView => TasksView;

    /// <summary>
    /// Shows the Tasks view (the mode switch's Tasks segment,
    /// Ctrl+Shift+5): the window in Calendar mode with the view's page.
    /// </summary>
    public void ShowTasks()
    {
        if (mode != Board.Mode.Calendar)
        {
            enteringTasks = true;
            try
            {
                SetMode(Board.Mode.Calendar);
            }
            finally
            {
                enteringTasks = false;
            }
            if (mode != Board.Mode.Calendar)
            {
                return;
            }
        }
        TasksView.Attach(state, this, Commands);
        if (!tasksShown)
        {
            tasksShown = true;
            state.Settings.CalendarTasksView = true;
            Calendars.EventDetailFlyout.Close();
            // The calendar's query stays its own; the box is the tasks' now.
            CalendarView.SearchText = SearchBox.Text;
            SearchBox.Text = TasksView.SearchText;
            SearchBox.PlaceholderText = Tsk.SearchTasks;
            CalendarView.Visibility = Visibility.Collapsed;
            TasksView.Visibility = Visibility.Visible;
            SyncSearchArea();
            MoveToasts(TasksView.ToastLayer);
        }
        ApplyTasksTitle();
        SyncModeSwitch();
        Commands.RefreshAll();
        DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, () => TasksView.FocusList());
    }

    /// <summary>
    /// Shows the calendar's page again in Calendar mode (Ctrl+3, the
    /// Calendar segment, Show in Calendar).
    /// </summary>
    public void HideTasks()
    {
        if (!tasksShown)
        {
            return;
        }
        LeaveTasks();
        // The user went from the view to the calendar: the next start opens
        // the calendar (Omarchy's hideTasks, macOS TasksPageController.hide).
        state.Settings.CalendarTasksView = false;
        if (mode != Board.Mode.Calendar)
        {
            return;
        }
        CalendarView.Visibility = Visibility.Visible;
        SyncSearchArea();
        MoveToasts(CalendarView.ToastLayer);
        ApplyCalendarTitle();
        UpdateCalendarStatus();
        SyncModeSwitch();
        Commands.RefreshAll();
        DispatcherQueue.TryEnqueue(() => CalendarView.FocusContent());
    }

    /// <summary>Shows the Tasks view at <paramref name="scope"/> with <paramref name="task"/> selected (null none).</summary>
    public void RevealTasks(Tsk.Scope scope, TaskId? task)
    {
        ShowTasks();
        if (!tasksShown)
        {
            return;
        }
        ClearTasksSearchBox();
        TasksView.Reveal(scope, task);
    }

    /// <summary>Opens <paramref name="id"/>'s detail beside its row in the Tasks view.</summary>
    public void OpenTaskDetail(TaskId id) => OpenTaskDetailAt(id, null);

    /// <summary>
    /// Opens <paramref name="id"/>'s detail pointing at
    /// <paramref name="anchor"/> (null: the task's row in the Tasks view,
    /// else the page shown); the detail of another task closes first.
    /// </summary>
    public void OpenTaskDetailAt(TaskId id, FrameworkElement? anchor)
    {
        anchor ??= TasksView.RowFor(id) ?? (tasksShown ? TasksView : mode == Board.Mode.Calendar ? CalendarView : (FrameworkElement)Root);
        TaskDetailFlyout.Show(state, this, id, anchor);
    }

    /// <summary>Closes the task detail, if open.</summary>
    public void CloseTaskDetail()
    {
        if (taskDetailOpen)
        {
            TaskDetailFlyout.Close();
        }
    }

    /// <summary>The detail flyout opened or closed (TaskDetailFlyout).</summary>
    internal void TaskDetailShown(bool open) => taskDetailOpen = open;

    /// <summary>
    /// Opens New Task (<see cref="TaskEditorRequest.TaskId"/> null) or Edit
    /// Task; <paramref name="saved"/> runs after the task was saved. A new
    /// task is selected in the Tasks view once it was made.
    /// </summary>
    public void OpenTaskEditor(TaskEditorRequest request, Action<TaskItem>? saved = null)
    {
        ArgumentNullException.ThrowIfNull(request);
        state.TaskEditors.Open(request, t =>
        {
            if (request.TaskId is null)
            {
                TasksView.Controller?.Select(t.Id);
            }
            saved?.Invoke(t);
        });
    }

    /// <summary>
    /// Show in Mail of a task: the window in Mail with the message selected
    /// in its folder, as Show Invitation in Mail; a message no longer stored
    /// says so.
    /// </summary>
    public void ShowTaskMessage(MessageRef message)
    {
        ArgumentNullException.ThrowIfNull(message);
        CloseTaskDetail();
        if (message.MessageId.Value.Length == 0)
        {
            Toasts.Show(Tsk.MessageNotStored);
            return;
        }
        if (state.TasksSamples)
        {
            Toasts.Show(Tsk.PreviewOnly);
            return;
        }
        state.Integration?.ShowInvitationInMail(message);
    }

    /// <summary>A check box of a task outside the view's rows: done or not done through the source, a refusal as a toast.</summary>
    public void ToggleTask(TaskItem t)
    {
        ArgumentNullException.ThrowIfNull(t);
        if (!Tsk.CanToggle(t))
        {
            return;
        }
        state.TaskSource.Complete(t, !Tsk.IsClosed(t), (_, e) =>
        {
            if (e is not null)
            {
                Toasts.Show(Tsk.ToggleFailed(e));
            }
        });
    }

    /// <summary>Delete on a task outside the view's rows (a search result): the question, then task.delete; a task already gone counts as deleted.</summary>
    public void DeleteTaskAsked(TaskItem t)
    {
        ArgumentNullException.ThrowIfNull(t);
        if (!Tsk.CanDelete(t))
        {
            return;
        }
        _ = DeleteTaskAskedAsync(t);
    }

    private async System.Threading.Tasks.Task DeleteTaskAskedAsync(TaskItem t)
    {
        var source = state.TaskSource;
        var answer = await state.Alerts.CalendarQuestionAsync(this, Tsk.DeleteQuestion(t, source.Snapshot.Lists), confirmDefault: false);
        if (answer != Cal.Answer.Confirm)
        {
            return;
        }
        source.Delete(new TaskDeleteParams { TaskId = t.Id, Version = t.Version }, e =>
        {
            if (e is not null && e.Code.Value != ErrorCode.TaskNotFound)
            {
                Toasts.Show(state.TaskOptions().ErrorMessage(e));
            }
        });
    }

    /// <summary>The title bar's box empties (a scope chosen in the view's sidebar ends the search).</summary>
    internal void ClearTasksSearchBox()
    {
        if (tasksShown && SearchBox.Text.Length > 0)
        {
            SearchBox.Text = "";
        }
    }

    // InitializeMode's part: the switch's Tasks segment, Ctrl+Shift+5 in the
    // Calendar's page, the view's search and caption.
    private void InitializeTasks()
    {
        AutomationProperties.SetName(ModeTasksButton, Tsk.ViewTitle);
        ToolTipService.SetToolTip(ModeTasksButton, Tsk.ViewTitle);
        Commands.NewTask.Handler = NewTask;
        ModeTasksButton.Click += (_, _) =>
        {
            ShowTasks();
            SyncModeSwitch();
        };
        CalendarView.PreviewKeyDown += OnCalendarPreviewKeyDown;
        TasksView.SearchFocusRequested += (_, _) =>
        {
            RevealSearchForTyping();
            SearchBox.Focus(FocusState.Keyboard);
        };
        TasksView.TitleChanged += (_, _) => ApplyTasksTitle();
    }

    // Ctrl+Shift+5 in the Calendar's page (Tsk.KeyFor's TasksView).
    private void OnCalendarPreviewKeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Handled || mode != Board.Mode.Calendar || tasksShown)
        {
            return;
        }
        var press = Tsk.PressFromVirtualKey((int)e.Key, IsKeyDown(WinKey.Control), IsKeyDown(WinKey.Shift), IsKeyDown(WinKey.Menu));
        if (Tsk.KeyFor(press, new Tsk.KeyContext(InCalendar: true)) == Tsk.KeyAction.TasksView)
        {
            e.Handled = true;
            ShowTasks();
        }
    }

    // The view left (another mode, the calendar's page): its detail closes,
    // its search ends and the box gets the calendar's query back; the scope
    // and the selection stay.
    private void LeaveTasks()
    {
        if (!tasksShown)
        {
            return;
        }
        tasksShown = false;
        CloseTaskDetail();
        TasksView.EndSearch();
        TasksView.Visibility = Visibility.Collapsed;
        SearchBox.PlaceholderText = Cal.Text.SearchEvents;
        SearchBox.Text = CalendarView.SearchText;
    }

    // The window's caption in the view: "Tasks" (as the board's, no subtitle).
    private void ApplyTasksTitle()
    {
        if (tasksShown && mode == Board.Mode.Calendar)
        {
            Title = new ListHeading(TasksView.Title, "").Caption;
        }
    }

    // Whether the box is the tasks' search now.
    private bool SearchIsTasks => tasksShown && mode == Board.Mode.Calendar;

    // The box's typing and Return while the view shows: the view's search.
    private void TasksSearchChanged(string text) => TasksView.SetSearch(text);

    // Escape in the box while the view shows: the search ends, the list takes the keyboard.
    private void TasksSearchEnded()
    {
        SearchBox.Text = "";
        TasksView.EndSearch();
        TasksView.FocusList();
    }

    private static bool IsKeyDown(WinKey key) =>
        InputKeyboardSource.GetKeyStateForCurrentThread(key).HasFlag(CoreVirtualKeyStates.Down);
}
