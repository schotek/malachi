// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasks/calendar_rows.go (DefaultTasksInCalendar,
// RangeQuery, ByDay, CellLine, WeekCell, MonthCell, MoreTasks, TaskCount,
// TasksInCalendarTitle, HideDoneTitle, HideDoneChoice); no Swift
// counterpart yet.
//
// The tasks with a due date in the week and the month (U5, W2): a dashed
// line with a check box under the day's all-day events, never in the time
// grid, at most one line per day. The week shows the first task and "+N
// tasks"; the month a single task, or "N tasks" when there are more. The
// preference "Tasks in week and month" (on by default) turns them off; the
// Agenda stays without tasks.
//
// Windows: Go's map by api.Date is a dictionary keyed by the date string;
// Go's (CellLine, bool) is a CellLine or null.

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Calendars;
using Malachi.Core.I18n;

namespace Malachi.Core.Tasks;

public static partial class Tsk
{
    /// <summary>DefaultTasksInCalendar: the default of "Tasks in week and month".</summary>
    public const bool DefaultTasksInCalendar = true;

    /// <summary>RangeQuery: task.list of the days [from, to) in env's zone (the visible lists, open and done tasks).</summary>
    public static TaskListParams RangeQuery(DateTimeOffset from, DateTimeOffset to, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(env);
        return new TaskListParams { From = Cal.DateOf(from, env.Zone), To = Cal.DateOf(to, env.Zone) };
    }

    /// <summary>
    /// ByDay: tasks by their due day in env's zone (the date string), each
    /// day open tasks first (in the list's order), then the closed ones;
    /// tasks without a due date are left out.
    /// </summary>
    public static IReadOnlyDictionary<string, IReadOnlyList<TaskItem>> ByDay(IEnumerable<TaskItem> tasks, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(tasks);
        ArgumentNullException.ThrowIfNull(env);
        var z = env.Zone;
        var days = new Dictionary<string, List<TaskItem>>(StringComparer.Ordinal);
        foreach (var t in tasks)
        {
            if (ResolveDue(t.Due, z) is not { } d)
            {
                continue;
            }
            var k = Cal.DateOf(d.Day, z).Value;
            if (!days.TryGetValue(k, out var list))
            {
                days[k] = list = [];
            }
            list.Add(t);
        }
        return days.ToDictionary(
            e => e.Key,
            e => (IReadOnlyList<TaskItem>)Cal.StableSorted(e.Value, (a, b) =>
            {
                if (IsClosed(a) != IsClosed(b))
                {
                    return IsClosed(a) ? 1 : -1;
                }
                return IsClosed(a) ? CompareClosed(a, b) : CompareOpen(a, b, z);
            }),
            StringComparer.Ordinal);
    }

    /// <summary>CellLine: a day's one line of tasks.</summary>
    public sealed record CellLine
    {
        /// <summary>The task the line shows (its check box works); null for the month's count line.</summary>
        public Row? Row { get; init; }

        /// <summary>The line: the task's title, or "3 tasks".</summary>
        public string Text { get; init; } = "";

        /// <summary>The day's tasks.</summary>
        public int Count { get; init; }

        /// <summary>The week's "+2 tasks" after the line ("" none).</summary>
        public string More { get; init; } = "";

        /// <summary>The count line's tasks are all done.</summary>
        public bool AllChecked { get; init; }
    }

    /// <summary>WeekCell: a day's line in the week's all-day strip: the first task and "+N tasks" for the rest; null without tasks.</summary>
    public static CellLine? WeekCell(IReadOnlyList<TaskItem>? day, IReadOnlyList<TaskList>? lists, DateTimeOffset now, Cal.Env env)
    {
        if (day is not { Count: > 0 })
        {
            return null;
        }
        var r = RowOf(day[0], lists, now, env);
        return new CellLine { Row = r, Text = r.Title, Count = day.Count, More = day.Count > 1 ? MoreTasks(day.Count - 1) : "" };
    }

    /// <summary>MonthCell: a day's line in the month's cell: the task when it is the only one, else "N tasks"; null without tasks.</summary>
    public static CellLine? MonthCell(IReadOnlyList<TaskItem>? day, IReadOnlyList<TaskList>? lists, DateTimeOffset now, Cal.Env env)
    {
        switch (day?.Count ?? 0)
        {
            case 0:
                return null;
            case 1:
                var r = RowOf(day![0], lists, now, env);
                return new CellLine { Row = r, Text = r.Title, Count = 1 };
        }
        return new CellLine { Text = TaskCount(day!.Count), Count = day.Count, AllChecked = day.All(IsClosed) };
    }

    /// <summary>MoreTasks: "+2 tasks".</summary>
    public static string MoreTasks(int n) =>
        // TRANSLATORS: after the one task shown on a day of the week: how many
        // more tasks are due that day.
        L10n.N("+%d task", "+%d tasks", n, n);

    /// <summary>TaskCount: "3 tasks".</summary>
    public static string TaskCount(int n) => L10n.N("%d task", "%d tasks", n, n);

    /// <summary>TasksInCalendarTitle: the preference's row (W5).</summary>
    public static string TasksInCalendarTitle =>
        // TRANSLATORS: Preferences → Calendar: show the tasks with a due date in
        // the Week and Month views.
        L10n.T("Tasks in Week and Month");

    /// <summary>HideDoneTitle: the row of "Hide done tasks" (W5).</summary>
    public static string HideDoneTitle =>
        // TRANSLATORS: Preferences → Calendar: a done task disappears from its
        // list after some days (the choices follow: "After 7 days", "Never").
        L10n.T("Hide Done Tasks");

    /// <summary>HideDoneChoice: a choice of <see cref="HideDoneTitle"/>, "After 7 days" or "Never".</summary>
    public static string HideDoneChoice(int days) => days == HideDoneNever
        // TRANSLATORS: the choice of "Hide Done Tasks" that keeps them.
        ? L10n.C("hide done tasks", "Never")
        // TRANSLATORS: a choice of "Hide Done Tasks": a done task disappears
        // from its list this many days after it was done.
        : L10n.N("After %d day", "After %d days", days, days);
}
