// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksctl/options.go (Answer, Question, Message,
// Options, Clock, loc, hideDone, tasksInCalendar, ErrorMessage, message);
// no Swift counterpart yet.
//
// The tasks' controllers, like the calendar's: the Tasks view
// (TasksController), a task's detail (TaskDetailController), the New Task /
// Edit Task window (TaskEditorController) and the tasks' part of
// Preferences → Calendar (TaskPreferencesController), over an
// ITaskDataSource. A client's view reads their models, calls their methods
// and answers their events. Every method runs on the UI thread.
//
// Windows: Go's hooks (OnChange, OnQuestion, OnError, …) are events; a
// question carries its Answer callback as Go's does (TaskQuestion), Go's
// Answer is Cal.Answer. A handler that throws is reported to the
// controllers' PendingWork and the next one is called all the same
// (docs/windows-port.md §7.5). Go's RPCText is RpcErrorText.Text unless
// set; the two display settings are SettingsStore's (ForSettings).

using System;
using Malachi.Core.Api;
using Malachi.Core.Calendars;
using Malachi.Core.Controllers.Infrastructure;
using Malachi.Core.Settings;
using Malachi.Core.Tasks;
using Malachi.Core.Text;

namespace Malachi.Core.Controllers;

/// <summary>Go <c>tasksctl.Question</c>: what a controller asks, with where its answer goes.</summary>
/// <param name="Question">The question.</param>
/// <param name="Answer">Takes the user's answer.</param>
public sealed record TaskQuestion(Cal.Question Question, Action<Cal.Answer> Answer);

/// <summary>Go <c>tasksctl.Message</c>: a sentence a controller wants shown (a toast or a banner); Reload offers the button that shows the server's task.</summary>
/// <param name="Text">The sentence.</param>
/// <param name="Reload">Offer Reload (a conflict).</param>
public sealed record TaskMessage(string Text, bool Reload = false);

/// <summary>Go <c>tasksctl.Options</c>: what the tasks' controllers are made with.</summary>
public sealed record TaskOptions
{
    /// <summary>The dates' zone and writer.</summary>
    public required Cal.Env Env { get; init; }

    /// <summary>The clock; the system's when null.</summary>
    public Func<DateTimeOffset>? Now { get; init; }

    /// <summary>The locale's first day (This Week).</summary>
    public Cal.Weekday WeekStart { get; init; } = Cal.Weekday.Monday;

    /// <summary>The client's text of an RPC error it has no sentence of; RpcErrorText.Text when null.</summary>
    public Func<string, RpcError?, string>? RpcText { get; init; }

    /// <summary>"Tasks in week and month"; the default when null.</summary>
    public Func<bool>? TasksInCalendar { get; init; }

    /// <summary>Changes "Tasks in week and month".</summary>
    public Action<bool>? SetTasksInCalendar { get; init; }

    /// <summary>"Hide done tasks" in days; the default when null.</summary>
    public Func<int>? HideDoneDays { get; init; }

    /// <summary>Changes "Hide done tasks".</summary>
    public Action<int>? SetHideDoneDays { get; init; }

    /// <summary>Where a handler's failure is reported; one of its own when null.</summary>
    public PendingWork? Pending { get; init; }

    /// <summary>Options whose display settings are <paramref name="settings"/>' tasks-in-calendar and tasks-hide-done-days.</summary>
    public static TaskOptions ForSettings(SettingsStore settings, Cal.Env env, Cal.Weekday weekStart, PendingWork? pending = null)
    {
        ArgumentNullException.ThrowIfNull(settings);
        return new TaskOptions
        {
            Env = env,
            WeekStart = weekStart,
            TasksInCalendar = () => settings.TasksInCalendar,
            SetTasksInCalendar = v => settings.TasksInCalendar = v,
            HideDoneDays = () => settings.TasksHideDoneDays,
            SetHideDoneDays = v => settings.TasksHideDoneDays = v,
            Pending = pending,
        };
    }

    /// <summary>Clock: now.</summary>
    public DateTimeOffset Clock() => Now?.Invoke() ?? DateTimeOffset.Now;

    /// <summary>The "hide done tasks" setting.</summary>
    internal int HideDone => HideDoneDays?.Invoke() ?? Tsk.DefaultHideDoneDays;

    /// <summary>The "tasks in week and month" setting.</summary>
    internal bool InCalendar => TasksInCalendar?.Invoke() ?? Tsk.DefaultTasksInCalendar;

    /// <summary>ErrorMessage: a refused write's sentence: the tasks' own, the preview's, else the client's RPC text; "" for none.</summary>
    public string ErrorMessage(RpcError? e)
    {
        if (e is null)
        {
            return "";
        }
        if (TaskData.IsPreview(e))
        {
            return Tsk.PreviewOnly;
        }
        if (Tsk.ErrorText(e) is { } t)
        {
            return t;
        }
        return RpcText is { } f ? f(Tsk.ViewTitle, e) : RpcErrorText.Text(Tsk.ViewTitle, e);
    }

    /// <summary>message: <paramref name="e"/> as a message, with Reload for a conflict.</summary>
    internal TaskMessage Message(RpcError? e) => new(ErrorMessage(e), e?.Code.Value == ErrorCode.TaskConflict);
}

/// <summary>Raises the tasks' controllers' events: a handler that throws is reported, the next is called.</summary>
internal static class TaskEvents
{
    [System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "CA1031", Justification = "A view's handler must not break the controller.")]
    public static void Raise<T>(PendingWork pending, EventHandler<T>? handlers, object sender, T value)
    {
        if (handlers is null)
        {
            return;
        }
        foreach (var handler in handlers.GetInvocationList())
        {
            try
            {
                ((EventHandler<T>)handler).Invoke(sender, value);
            }
            catch (Exception e)
            {
                pending.Report(e);
            }
        }
    }

    [System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "CA1031", Justification = "A view's handler must not break the controller.")]
    public static void Raise(PendingWork pending, EventHandler? handlers, object sender)
    {
        if (handlers is null)
        {
            return;
        }
        foreach (var handler in handlers.GetInvocationList())
        {
            try
            {
                ((EventHandler)handler).Invoke(sender, EventArgs.Empty);
            }
            catch (Exception e)
            {
                pending.Report(e);
            }
        }
    }
}
