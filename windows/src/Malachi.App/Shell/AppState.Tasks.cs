// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/tasks.go (tasksSource, taskOptions,
// tasksNotification, tasksAccountsChanged, tasksConnectionChanged,
// tasksSignIn); no Swift counterpart yet (docs/plans/tasks.md §19 is the GTK
// port this follows; the Omarchy client is the reference of the behaviour).
//
// The application's tasks (docs/plans/tasks.md, wave 1 of the Windows UI):
//
// - one tasks source for the application, the main window's (TaskSource):
//   made and started on the first ask, the daemon's over the application's
//   client, or the invented samples with MALACHI_TASKS_SAMPLES=1 or
//   MALACHI_CALENDAR_SAMPLES=1 (read once at start), whose writes change
//   them (EmulatesWrites), so that a preview can be tried; its answers come
//   through the dispatcher, never before the call that asked returns;
// - the controllers' options (TaskOptions): the calendar's zone and formats,
//   the locale's first day, the two display settings of the gschema
//   (tasks-in-calendar, tasks-hide-done-days);
// - the routing of the daemon's notifications: notify.tasksChanged and
//   notify.taskAlert reach the source once it exists, notify.accountsChanged
//   and the connection the daemon's source (AccountsChanged,
//   ConnectionChanged), as for the calendar;
// - the tasks' reminders (wave 2): notify.taskAlert makes the source if
//   there is none yet (a reminder goes to the desktop whatever the window
//   shows), its Alert changes become toasts (Platform/TaskAlertNotifier),
//   and a click on one comes back through Program (AnswerTaskAlert);
// - the New Task / Edit Task window (TaskEditors, one at a time) and the
//   tasks' sign-in (Allow Tasks… of a consent banner: account.oauthStart
//   with tasks: true, the page opened in the browser).
//
// What later waves call (the seam; see also MainWindow.Tasks.cs): the
// source (TaskSource: its Snapshot, Observe and writes), TaskOptions(),
// TaskEditors.Open(request, saved) for New Task with a form (Create Task…
// from Mail, the Board's Add to Tasks…, the assistant's Edit…) and Edit
// Task, and TasksSamples (a preview answers "The preview cannot do that.").

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Threading.Tasks;
using Malachi.App.Tasks;
using Malachi.Core.Api;
using Malachi.Core.Calendars;
using Malachi.Core.Controllers;
using Malachi.Core.I18n;
using Malachi.Core.Platform;
using Malachi.Core.Presentation;
using Malachi.Core.Tasks;
using Malachi.Core.Text;
using Malachi.Core.Transport;
using Malachi.Core.Wizard;
using Microsoft.Extensions.Logging;

namespace Malachi.App.Shell;

/// <summary>The tasks' application-wide state.</summary>
public sealed partial class AppState
{
    private readonly List<IDisposable> taskTokens = [];
    private ITaskDataSource? taskSource;
    private Malachi.Core.Boards.BoardObserverToken? taskAlertToken;
    private Malachi.App.Platform.TaskAlertNotifier? taskAlerts;
    private TaskEditorManager? taskEditors;

    /// <summary>
    /// The tasks run on the invented samples (MALACHI_TASKS_SAMPLES=1 or the
    /// calendar's samples, read once at start).
    /// </summary>
    public bool TasksSamples { get; private set; }

    /// <summary>
    /// The application's tasks source (Go <c>tasksSource</c>), made and
    /// started on the first ask: the daemon's, or the samples.
    /// </summary>
    public ITaskDataSource TaskSource
    {
        get
        {
            if (taskSource is { } existing)
            {
                return existing;
            }
            if (TasksSamples)
            {
                var dispatcher = Dispatcher;
                taskSource = InMemoryTaskSource.Sample(
                    DateTimeOffset.Now, TimeZoneInfo.Local, a => dispatcher.TryEnqueue(() => a()));
                ((InMemoryTaskSource)taskSource).EmulatesWrites = true;
            }
            else
            {
                var daemon = new DaemonTaskSource(Client, TimeZoneInfo.Local, logger: Logs.CreateLogger<DaemonTaskSource>());
                taskSource = daemon;
                daemon.Start();
            }
            // A reminder of the source goes to the desktop.
            taskAlertToken = taskSource.Observe(change =>
            {
                if (change is { Kind: TaskChangeKind.Alert, Alert: { } alert })
                {
                    taskAlerts?.Alert(alert);
                }
            });
            return taskSource;
        }
    }

    /// <summary>The New Task / Edit Task window (one at a time).</summary>
    internal TaskEditorManager TaskEditors => taskEditors ??= new TaskEditorManager(this);

    /// <summary>The options of every tasks controller (Go <c>taskOptions</c>).</summary>
    public TaskOptions TaskOptions() =>
        Core.Controllers.TaskOptions.ForSettings(Settings, CalendarEnv(), Cal.LocaleFirstDay(CultureInfo.CurrentCulture));

    /// <summary>
    /// Allow Tasks… of a consent banner (Go <c>tasksSignIn</c>): the
    /// account's sign-in in the browser with the tasks scope; the daemon
    /// completes it and announces it, the source follows. A refusal is a
    /// toast over <paramref name="window"/>.
    /// </summary>
    public void TasksSignIn(MainWindow window, AccountId account)
    {
        ArgumentNullException.ThrowIfNull(window);
        _ = TasksSignInAsync(window, account);
    }

    private async Task TasksSignInAsync(MainWindow window, AccountId account)
    {
        if (TasksSamples)
        {
            window.Toasts.Show(Tsk.PreviewOnly);
            return;
        }
        string url;
        try
        {
            var parameters = new AccountOAuthStartParams { AccountId = account, BrowserPage = OAuth.BrowserPage(), Tasks = true };
            url = (await Client.CallAsync(API.AccountOAuthStart, parameters, RpcTimeouts.OAuthStart)).AuthUrl;
        }
        catch (Exception e) when (e is RpcException or RpcClientException or TimeoutException or OperationCanceledException)
        {
            window.Toasts.Show(RpcErrorText.Text(L10n.T("Starting the sign-in"), e));
            return;
        }
        if (!OAuth.IsBrowserUrl(url))
        {
            window.Toasts.Show(OAuth.RefusedBrowserUrlText());
            return;
        }
        try
        {
            await Launcher.OpenUrlAsync(url, WindowPresenter.Handle(window));
        }
        catch (Exception e) when (e is ArgumentException or InvalidOperationException or System.ComponentModel.Win32Exception)
        {
            var detail = e is ArgumentException ? "not an https address" : e.Message; // Windows-only string (the technical detail, as in GTK)
            // TRANSLATORS: %s is a technical error message.
            window.Toasts.Show(L10n.T("The link could not be opened: %s", detail));
        }
    }

    // After the calendar: the samples' flag and the notifications' routing.
    private void InitializeTasks()
    {
        TasksSamples = Environment.GetEnvironmentVariable(TaskData.SamplesEnv) == "1" || CalendarSamples;
        taskAlerts = new Malachi.App.Platform.TaskAlertNotifier(
            this, new Malachi.Platform.Windows.Sound.NewMailSound(Logs.CreateLogger("Malachi.App.Tasks")), Logs.CreateLogger("Malachi.App.Tasks"));
        // A reminder makes the source: it goes to the desktop (Go tasksNotification).
        taskTokens.Add(Notifications.AddTasks(n =>
        {
            if (taskSource is { } s)
            {
                s.Handle(n);
            }
            else if (n is DaemonNotification.TaskAlert && !IsStopping)
            {
                TaskSource.Handle(n);
            }
        }));
        taskTokens.Add(Notifications.AddAccountsChanged(() => (taskSource as DaemonTaskSource)?.AccountsChanged()));
        taskTokens.Add(Notifications.AddConnectionState(state =>
            (taskSource as DaemonTaskSource)?.ConnectionChanged(state is ConnectionState.Connected or ConnectionState.InfoFailed)));
    }

    /// <summary>
    /// A click on a task's reminder toast or one of its buttons (Program, on
    /// the UI thread): the task's detail, Done or Snooze a Day
    /// (TaskAlertNotifier.Answer). Nothing past Quit's point of no return.
    /// </summary>
    public void AnswerTaskAlert(Malachi.Platform.Windows.Notifications.TaskAlertActivation alert)
    {
        ArgumentNullException.ThrowIfNull(alert);
        if (IsStopping)
        {
            return;
        }
        taskAlerts?.Answer(alert);
    }

    // Quit's Release: the routing goes, then the source.
    private void CloseTasks()
    {
        taskAlertToken?.Cancel();
        taskAlertToken = null;
        foreach (var t in taskTokens)
        {
            t.Dispose();
        }
        taskTokens.Clear();
        (taskSource as IDisposable)?.Dispose();
        taskSource = null;
    }
}
