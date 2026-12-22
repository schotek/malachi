// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/calendar_tasks.go (calendarTaskRange,
// tasksInCalendar, calendarTasksSourceChanged, hookTaskSettings,
// calendarTasksChanged, calendarTaskDays, weekTaskLines, monthTaskLines,
// newCalendarTaskLine); the Omarchy client's CalendarTaskLine.qml,
// CalendarWeek.qml and CalendarMonth.qml are the reference of the
// behaviour; no Swift counterpart yet.
//
// The tasks in the Calendar's Week, Day and Month (docs/plans/tasks.md W2):
// one line per day under the all-day bars (the Week and the Day) or under
// the pills (the Month), never in the time grid, from Tsk.ByDay, WeekCell
// and MonthCell. The days' tasks come from one task.list of the shown range
// (Tsk.RangeQuery), cached by the application's tasks source; its answer
// draws the views again (Changed). A line's check box marks the task done
// (MainWindow.ToggleTask), a click on it opens the task's detail at the
// line (MainWindow.OpenTaskDetailAt), "+N tasks" and the Month's count line
// ("3 tasks") show the Tasks view. Off with tasks-in-calendar (Preferences →
// Calendar → Tasks in Week and Month); Hide Done Tasks makes the Tasks
// view's sections again. Every text is plain (TextBlock.Text).

using System;
using System.Collections.Generic;
using Malachi.App.Shell;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.Settings;
using Malachi.Core.Tasks;
using Microsoft.UI.Xaml;

namespace Malachi.App.Calendars;

/// <summary>The tasks' lines of the main window's calendar views.</summary>
internal sealed class CalendarTaskLines : IDisposable
{
    private readonly AppState state;
    private readonly MainWindow window;
    private readonly List<SettingsChangeToken> settingTokens = [];
    private BoardObserverToken? token;

    // The shown range's tasks: the range they are of, and the range asked for (Go calendarTaskRange).
    private string key = "";
    private string want = "";
    private IReadOnlyList<TaskItem> tasks = [];

    /// <summary>The lines of <paramref name="window"/>'s calendar over <paramref name="state"/>'s tasks source.</summary>
    public CalendarTaskLines(AppState state, MainWindow window)
    {
        ArgumentNullException.ThrowIfNull(state);
        ArgumentNullException.ThrowIfNull(window);
        this.state = state;
        this.window = window;
        // hookTaskSettings: the two display settings draw the lines again;
        // Hide Done Tasks makes the Tasks view's sections again too.
        settingTokens.Add(state.Settings.OnChange(SettingsKey.TasksInCalendar, Forget));
        settingTokens.Add(state.Settings.OnChange(SettingsKey.TasksHideDoneDays, () =>
        {
            window.TasksPageView.Controller?.Rebuild();
            Forget();
        }));
    }

    /// <summary>The lines changed: the views draw them again.</summary>
    public event EventHandler? Changed;

    /// <summary>"Tasks in Week and Month".</summary>
    public bool Shown => state.Settings.TasksInCalendar;

    /// <summary>The lines of <paramref name="days"/> (the Week's or the Day's columns), one per day (null: none that day); null without any.</summary>
    public IReadOnlyList<Tsk.CellLine?>? WeekLines(IReadOnlyList<DateTimeOffset> days) => Lines(days, week: true);

    /// <summary>The Month's lines of <paramref name="days"/> (its cells), as <see cref="WeekLines"/>.</summary>
    public IReadOnlyList<Tsk.CellLine?>? MonthLines(IReadOnlyList<DateTimeOffset> days) => Lines(days, week: false);

    /// <summary>A line's check box: the task done or not done.</summary>
    public void Toggle(TaskItem t) => window.ToggleTask(t);

    /// <summary>A click on a line: the task's detail at the line.</summary>
    public void Open(TaskId id, FrameworkElement anchor) => window.OpenTaskDetailAt(id, anchor);

    /// <summary>"+N tasks" and the Month's count line: the Tasks view.</summary>
    public void ShowTasksView() => window.ShowTasks();

    /// <inheritdoc/>
    public void Dispose()
    {
        foreach (var t in settingTokens)
        {
            t.Cancel();
        }
        settingTokens.Clear();
        token?.Cancel();
        token = null;
    }

    private Tsk.CellLine?[]? Lines(IReadOnlyList<DateTimeOffset> days, bool week)
    {
        if (days.Count == 0 || !Shown)
        {
            return null;
        }
        var env = state.TaskOptions().Env;
        var by = TaskDays(days[0], Cal.AddDays(days[^1], 1, env.Zone), env);
        if (by is null)
        {
            return null;
        }
        var lists = state.TaskSource.Snapshot.Lists;
        var now = DateTimeOffset.Now;
        var output = new Tsk.CellLine?[days.Count];
        var some = false;
        for (var i = 0; i < days.Count; i++)
        {
            by.TryGetValue(Cal.DateOf(days[i], env.Zone).Value, out var day);
            var line = week ? Tsk.WeekCell(day, lists, now, env) : Tsk.MonthCell(day, lists, now, env);
            output[i] = line;
            some |= line is not null;
        }
        return some ? output : null;
    }

    // calendarTaskDays: the tasks of the days [from, to) by due day, null
    // while they load; the first ask for a range starts its load, whose
    // answer draws the views again.
    private IReadOnlyDictionary<string, IReadOnlyList<TaskItem>>? TaskDays(DateTimeOffset from, DateTimeOffset to, Cal.Env env)
    {
        var source = state.TaskSource;
        token ??= source.Observe(SourceChanged);
        var q = Tsk.RangeQuery(from, to, env);
        var k = (q.From?.Value ?? "") + "/" + (q.To?.Value ?? "");
        if (source.CachedTasks(q) is { } hit)
        {
            key = k;
            tasks = hit;
        }
        else if (want != k)
        {
            want = k;
            source.Tasks(q, (ts, e) =>
            {
                if (want != k || TaskData.IsSuperseded(e))
                {
                    return;
                }
                if (e is null && ts is not null)
                {
                    key = k;
                    tasks = ts;
                }
                Changed?.Invoke(this, EventArgs.Empty);
            });
        }
        return key == k ? Tsk.ByDay(tasks, env) : null;
    }

    // calendarTasksSourceChanged: changed tasks are asked for again,
    // changed lists drawn again.
    private void SourceChanged(TaskSourceChange change)
    {
        switch (change.Kind)
        {
            case TaskChangeKind.Tasks when key.Length > 0 || want.Length > 0:
                Forget();
                break;
            case TaskChangeKind.Snapshot when key.Length > 0:
                Changed?.Invoke(this, EventArgs.Empty);
                break;
        }
    }

    // calendarTasksChanged: the range's tasks forgotten, the views drawn again.
    private void Forget()
    {
        key = "";
        want = "";
        tasks = [];
        Changed?.Invoke(this, EventArgs.Empty);
    }
}
