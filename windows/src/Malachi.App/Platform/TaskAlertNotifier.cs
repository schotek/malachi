// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/task_alerts.go (taskAlertNotificationID,
// taskAlertNote, taskAlert, TaskAlertAction); the Omarchy client's
// taskAlert is the reference of the behaviour; no Swift counterpart yet.
//
// A task's reminder on the desktop (docs/plans/tasks.md W4):
// notify.taskAlert due, through the application's tasks source
// (AppState.Tasks.cs routes it there, making the source if need be), is a
// toast under its own tag ("task-alert-…", apart from the events'
// "alert-…") with Tsk.AlertNotification's title and body (plain text), Done
// only when the daemon says the task can be completed, then Snooze a Day.
// Off with desktop notifications, like the events' alerts; the new-mail
// sound follows its own setting and Windows' quiet hours, as for mail. A
// reminder dismissed by any client is withdrawn.
//
// What the user did with it comes back through Program (Answer, on the UI
// thread): a click on the toast dismisses the reminder for every client and
// shows the task's detail in the Tasks view; Done dismisses it and completes
// the task, read again first (the toast is trusted no further than a click);
// Snooze a Day is task.snoozeAlert. As the events' alerts, the toast's close
// button is not reported to an unpackaged app (windows/README.md).

using System;
using Malachi.App.Shell;
using Malachi.Core.Api;
using Malachi.Core.Presentation;
using Malachi.Core.Tasks;
using Malachi.Platform.Windows.Notifications;
using Microsoft.Extensions.Logging;

namespace Malachi.App.Platform;

/// <summary>The tasks' reminders as Windows toasts, and the answers to them.</summary>
internal sealed partial class TaskAlertNotifier
{
    private readonly AppState state;
    private readonly INewMailSound sound;
    private readonly ILogger logger;

    /// <summary>A notifier for <paramref name="state"/>'s reminders, with <paramref name="sound"/> as mail's.</summary>
    public TaskAlertNotifier(AppState state, INewMailSound sound, ILogger logger)
    {
        ArgumentNullException.ThrowIfNull(state);
        ArgumentNullException.ThrowIfNull(sound);
        this.state = state;
        this.sound = sound;
        this.logger = logger;
    }

    /// <summary>A reminder's toast tag (Go <c>taskAlertNotificationID</c>).</summary>
    public static string TagOf(TaskAlertId id) => DesktopNotification.Identifier("task-alert-" + (id.Value ?? ""));

    /// <summary>
    /// A reminder from the source (Go <c>taskAlert</c>): a due one goes to the
    /// desktop (with desktop notifications on), a dismissed one is withdrawn.
    /// </summary>
    public void Alert(TaskAlert a)
    {
        ArgumentNullException.ThrowIfNull(a);
        if (a.AlertId.Value is not { Length: > 0 })
        {
            return;
        }
        var tag = TagOf(a.AlertId);
        if (a.State.Value != EventAlertState.Due)
        {
            PlatformServices.WithdrawTag(tag);
            return;
        }
        if (!state.Settings.DesktopNotifications)
        {
            return;
        }
        if (state.Settings.NotificationSound && !sound.IsQuietTime)
        {
            sound.Play();
        }
        var n = Tsk.AlertNotification(a, state.TaskSource.Snapshot.Lists, DateTimeOffset.Now, state.TaskOptions().Env);
        PlatformServices.PresentTaskAlert(n.Title, n.Body, a.AlertId, a.TaskId, a.CanComplete, tag);
    }

    /// <summary>A click on a reminder's toast or one of its buttons (Go <c>TaskAlertAction</c>), on the UI thread.</summary>
    public void Answer(TaskAlertActivation alert)
    {
        ArgumentNullException.ThrowIfNull(alert);
        var source = state.TaskSource;
        PlatformServices.WithdrawTag(TagOf(alert.AlertId));
        switch (alert.Response)
        {
            case TaskAlertResponse.Open:
                source.DismissAlert(new TaskDismissAlertParams { AlertId = alert.AlertId }, Fail);
                state.ShowMainWindow();
                if (state.MainWindow is { } window)
                {
                    window.ShowTasks();
                    window.OpenTaskDetail(alert.TaskId);
                }
                break;
            case TaskAlertResponse.Done:
                source.DismissAlert(new TaskDismissAlertParams { AlertId = alert.AlertId }, Fail);
                source.GetTask(alert.TaskId, true, (task, e) =>
                {
                    if (e is not null || task is null || !Tsk.CanToggle(task) || Tsk.IsClosed(task))
                    {
                        Fail(e);
                        return;
                    }
                    source.Complete(task, true, (_, ce) => Fail(ce));
                });
                break;
            case TaskAlertResponse.Snooze:
                source.SnoozeAlert(new TaskSnoozeAlertParams { AlertId = alert.AlertId, Minutes = Tsk.SnoozeMinutes }, Fail);
                break;
        }
    }

    // A refused write: a log line with its code, never a toast.
    private void Fail(RpcError? e)
    {
        if (e is not null)
        {
            LogFailed(logger, e.Code.Value);
        }
    }

    [LoggerMessage(Level = LogLevel.Warning, Message = "task alert: refused ({Code})")]
    private static partial void LogFailed(ILogger logger, int code);
}
