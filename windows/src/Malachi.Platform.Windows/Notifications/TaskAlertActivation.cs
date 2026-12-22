// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/task_alerts.go (TaskAlertTarget with the
// action it came with); no Swift counterpart yet. What a task's reminder
// toast carries back when it or one of its buttons is clicked
// (NotificationArguments.ForTaskAlert): the reminder and its task. A click
// is trusted no further than a click: the task is read again before Done.

using Malachi.Core.Api;

namespace Malachi.Platform.Windows.Notifications;

/// <summary>What the user did with a task's reminder toast (Go's app.task-alert-* actions).</summary>
public enum TaskAlertResponse
{
    /// <summary>A click on the toast: the reminder dismissed, the task's detail in the Tasks view.</summary>
    Open,

    /// <summary>Done: the reminder dismissed and the task completed.</summary>
    Done,

    /// <summary>Snooze a Day: task.snoozeAlert for a day.</summary>
    Snooze,
}

/// <summary>A click on a task's reminder toast or on one of its buttons (Go <c>TaskAlertTarget</c> and the action).</summary>
/// <param name="Response">What the click asks for.</param>
/// <param name="AlertId">The reminder.</param>
/// <param name="TaskId">Its task.</param>
public sealed record TaskAlertActivation(TaskAlertResponse Response, TaskAlertId AlertId, TaskId TaskId);
