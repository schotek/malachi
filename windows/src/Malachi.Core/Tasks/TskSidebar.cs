// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasks/sidebar.go (GroupRow, ListRow, Sidebar,
// SidebarOf, SidebarLists, ListRowOf, DefaultList, WritableLists,
// KeepsTime), today.go (StripShown, Strip, StripOf, StripTitle),
// today_block.go (BlockShown, Block, BlockOf) and
// notifications.go (SnoozeMinutes, AlertNotification, AlertDue, dots,
// MarkDone, SnoozeADay); no Swift counterpart yet.
//
// The Calendar sidebar's Tasks group (W1): the smart groups with their
// counts, then the task lists with a checkbox, a colour and the kind
// capsule; the server's lists in the daemon's order, the local list last.
// The board's Today page gets a block of today's tasks (W4; the older
// line StripOf stays as the reference has it). A task's
// reminder (notify.taskAlert): "Task: …", the due date and the list, with
// Done (only when the daemon says the task can be completed) and Snooze a
// Day; the title is plain text.

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Calendars;
using Malachi.Core.I18n;

namespace Malachi.Core.Tasks;

public static partial class Tsk
{
    /// <summary>GroupRow: a smart group's row.</summary>
    public sealed record GroupRow
    {
        /// <summary>The group's scope.</summary>
        public required Scope Scope { get; init; }

        /// <summary>Its name.</summary>
        public string Title { get; init; } = "";

        /// <summary>The open tasks in the group (Today counts the overdue ones too).</summary>
        public int Count { get; init; }

        /// <summary>False for Done, which shows no count, and for a count of zero.</summary>
        public bool CountShown { get; init; }

        /// <summary>How many of Today's are overdue.</summary>
        public int Overdue { get; init; }

        /// <summary>The group is selected.</summary>
        public bool Selected { get; init; }
    }

    /// <summary>ListRow: a task list's row (also Preferences').</summary>
    public sealed record ListRow
    {
        /// <summary>The list's scope.</summary>
        public required Scope Scope { get; init; }

        /// <summary>The list.</summary>
        public required TaskList List { get; init; }

        /// <summary>The list's id.</summary>
        public TaskListId Id => List.Id;

        /// <summary>Its account; null for the local list.</summary>
        public AccountId? AccountId => List.AccountId;

        /// <summary>Its name.</summary>
        public string Title { get; init; } = "";

        /// <summary>Its kind capsule.</summary>
        public string Capsule { get; init; } = "";

        /// <summary>Its colour.</summary>
        public string Color { get; init; } = "";

        /// <summary>The checkbox.</summary>
        public bool Visible { get; init; }

        /// <summary>The list cannot be changed.</summary>
        public bool ReadOnly { get; init; }

        /// <summary>The default list.</summary>
        public bool IsDefault { get; init; }

        /// <summary>Its open tasks.</summary>
        public int OpenCount { get; init; }

        /// <summary>The list is selected.</summary>
        public bool Selected { get; init; }
    }

    /// <summary>Sidebar: the group.</summary>
    /// <param name="Heading">The group's heading.</param>
    /// <param name="Groups">The smart groups.</param>
    /// <param name="ListsHeading">The lists' heading.</param>
    /// <param name="Lists">The lists.</param>
    public sealed record Sidebar(string Heading, IReadOnlyList<GroupRow> Groups, string ListsHeading, IReadOnlyList<ListRow> Lists);

    /// <summary>SidebarOf: the group for the lists and counts of taskList.list, with <paramref name="sel"/> marked.</summary>
    public static Sidebar SidebarOf(IReadOnlyList<TaskList> lists, TaskGroupCounts counts, Scope sel)
    {
        ArgumentNullException.ThrowIfNull(lists);
        ArgumentNullException.ThrowIfNull(counts);
        var groups = new List<GroupRow>();
        foreach (var g in SmartGroups)
        {
            var (count, overdue) = g.Value switch
            {
                TaskGroup.Open => (counts.Today + counts.Upcoming + counts.NoDate, counts.Overdue),
                TaskGroup.Today => (counts.Today, counts.Overdue),
                TaskGroup.Upcoming => (counts.Upcoming, 0),
                TaskGroup.NoDate => (counts.NoDate, 0),
                _ => (0, 0),
            };
            groups.Add(new GroupRow
            {
                Scope = GroupScope(g),
                Title = GroupTitle(g),
                Selected = !IsList(sel) && sel.Group == g,
                Count = count,
                Overdue = overdue,
                CountShown = g.Value != TaskGroup.Done && count > 0,
            });
        }
        var rows = SidebarLists(lists).Select(l => ListRowOf(l) with { Selected = sel.List == l.Id }).ToList();
        return new Sidebar(ViewTitle, groups, ListsHeading, rows);
    }

    /// <summary>SidebarLists: the lists in the sidebar's order: the server's in the daemon's order (account by account), the local list last.</summary>
    public static IReadOnlyList<TaskList> SidebarLists(IReadOnlyList<TaskList>? lists)
    {
        lists ??= [];
        return [.. lists.Where(l => !IsLocal(l)), .. lists.Where(IsLocal)];
    }

    /// <summary>ListRowOf: a list's row.</summary>
    public static ListRow ListRowOf(TaskList l)
    {
        ArgumentNullException.ThrowIfNull(l);
        return new ListRow
        {
            Scope = ListScope(l.Id),
            List = l,
            Title = ListName(l),
            Capsule = Capsule(l.Kind),
            Color = l.Color,
            Visible = l.Visible,
            ReadOnly = l.ReadOnly,
            IsDefault = l.IsDefault == true,
            OpenCount = l.OpenCount,
        };
    }

    /// <summary>DefaultList: the list new tasks go to: the one marked default, else the local list, else null.</summary>
    public static TaskListId? DefaultList(IReadOnlyList<TaskList>? lists)
    {
        lists ??= [];
        if (lists.FirstOrDefault(l => l.IsDefault == true) is { } d)
        {
            return d.Id;
        }
        return lists.Any(l => l.Id == TaskListId.Local) ? TaskListId.Local : (TaskListId?)null;
    }

    /// <summary>WritableLists: the lists a new task may go to: not read only, not Microsoft To Do's flagged e-mails.</summary>
    public static IReadOnlyList<TaskList> WritableLists(IReadOnlyList<TaskList>? lists) =>
        [.. SidebarLists(lists).Where(l => !l.ReadOnly && l.WellKnown?.Value != TaskListWellKnown.FlaggedEmails)];

    /// <summary>KeepsTime: a list whose tasks keep a due time: not Microsoft To Do, which keeps the day only.</summary>
    public static bool KeepsTime(TaskList l)
    {
        ArgumentNullException.ThrowIfNull(l);
        return l.Kind.Value != TaskListKind.Graph;
    }

    // ------------------------------------------------------------------
    // The board's Today line (today.go)
    // ------------------------------------------------------------------

    /// <summary>StripShown: how many tasks the line shows.</summary>
    public const int StripShown = 2;

    /// <summary>Strip: the line.</summary>
    public sealed record Strip
    {
        /// <summary>Its heading.</summary>
        public string Title { get; init; } = "";

        /// <summary>At most <see cref="StripShown"/> of today's open tasks (not the overdue ones), in the list's order.</summary>
        public IReadOnlyList<Row> Rows { get; init; } = [];

        /// <summary>"+1" for today's others ("" none).</summary>
        public string More { get; init; } = "";

        /// <summary>"1 overdue ›" ("" none); it opens the Today group.</summary>
        public string Overdue { get; init; } = "";

        /// <summary>How many are overdue.</summary>
        public int OverdueCount { get; init; }
    }

    /// <summary>StripOf: the line for the Today group's tasks (task.list today); null when there is nothing to show.</summary>
    public static Strip? StripOf(IEnumerable<TaskItem> tasks, IReadOnlyList<TaskList>? lists, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(tasks);
        ArgumentNullException.ThrowIfNull(env);
        var z = env.Zone;
        var today = Today(now, env);
        var due = new List<TaskItem>();
        var overdue = 0;
        foreach (var t in tasks)
        {
            if (IsClosed(t) || ResolveDue(t.Due, z) is not { } d)
            {
                continue;
            }
            if (d.Day < today)
            {
                overdue++;
            }
            else if (Cal.SameDay(d.Day, today, z))
            {
                due.Add(t);
            }
        }
        if (due.Count == 0 && overdue == 0)
        {
            return null;
        }
        var sorted = Sections(due, DefaultScope, new SectionOptions { Now = now, Env = env, Lists = lists ?? [] });
        var rows = sorted.SelectMany(s => s.Rows).Take(StripShown).ToList();
        var more = due.Count - rows.Count;
        return new Strip
        {
            Title = StripTitle,
            OverdueCount = overdue,
            Rows = rows,
            // Windows-only string: Go's "+%d" is no msgid.
            More = more > 0 ? "+" + more.ToString(System.Globalization.CultureInfo.InvariantCulture) : "",
            // TRANSLATORS: the board's line of today's tasks: how many tasks are
            // overdue; the arrow opens the Tasks view.
            Overdue = overdue > 0 ? L10n.N("%d overdue ›", "%d overdue ›", overdue, overdue) : "",
        };
    }

    // ------------------------------------------------------------------
    // The board's Today block (today_block.go)
    // ------------------------------------------------------------------

    /// <summary>BlockShown: how many rows the block shows.</summary>
    public const int BlockShown = 8;

    /// <summary>Block: the block of today's tasks.</summary>
    public sealed record Block
    {
        /// <summary>Its heading.</summary>
        public string Title { get; init; } = "";

        /// <summary>The overdue tasks, then today's, in the Today group's order; at most <see cref="BlockShown"/>.</summary>
        public IReadOnlyList<Row> Rows { get; init; } = [];

        /// <summary>"+2" for the tasks the block does not show ("" none).</summary>
        public string More { get; init; } = "";
    }

    /// <summary>BlockOf: the block for the Today group's tasks (task.list today); null when no open task is overdue or due today.</summary>
    public static Block? BlockOf(IEnumerable<TaskItem> tasks, IReadOnlyList<TaskList>? lists, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(tasks);
        ArgumentNullException.ThrowIfNull(env);
        var z = env.Zone;
        var today = Today(now, env);
        var due = new List<TaskItem>();
        foreach (var t in tasks)
        {
            if (IsClosed(t) || ResolveDue(t.Due, z) is not { } d)
            {
                continue;
            }
            if (d.Day < today || Cal.SameDay(d.Day, today, z))
            {
                due.Add(t);
            }
        }
        if (due.Count == 0)
        {
            return null;
        }
        var sorted = Sections(due, DefaultScope, new SectionOptions { Now = now, Env = env, Lists = lists ?? [] });
        var rows = sorted.SelectMany(s => s.Rows).Take(BlockShown).ToList();
        var more = due.Count - rows.Count;
        return new Block
        {
            Title = StripTitle,
            Rows = rows,
            // Windows-only string: Go's "+%d" is no msgid.
            More = more > 0 ? "+" + more.ToString(System.Globalization.CultureInfo.InvariantCulture) : "",
        };
    }

    /// <summary>StripTitle: heads the line.</summary>
    public static string StripTitle =>
        // TRANSLATORS: the board's Today page: the heading of the line of the
        // tasks due today.
        L10n.T("Tasks Today");

    // ------------------------------------------------------------------
    // Reminders (notifications.go)
    // ------------------------------------------------------------------

    /// <summary>SnoozeMinutes: how long Snooze a Day puts a reminder off.</summary>
    public const int SnoozeMinutes = 24 * 60;

    /// <summary>AlertNotification: a reminder's notification.</summary>
    public static Cal.Notification AlertNotification(TaskAlert a, IReadOnlyList<TaskList>? lists, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(a);
        var list = ListOf(lists, a.ListId) is { } l ? ListWithCapsule(l) : "";
        return new Cal.Notification(
            // TRANSLATORS: the title of a task's reminder; %s is the task's title.
            L10n.T("Task: %s", CleanTitle(a.Title)),
            Cal.Text.Dots(AlertDue(a.Due, now, env), list));
    }

    /// <summary>
    /// AlertDue: the due date in a reminder: "Due today", "Due tomorrow",
    /// "Due Fri 11 Dec", "Was due Fri 11 Dec"; "" without one.
    /// </summary>
    public static string AlertDue(TaskDue? d, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(env);
        if (ResolveDue(d, env.Zone) is not { } r)
        {
            return "";
        }
        var today = Today(now, env);
        if (r.Day == today)
        {
            return WithTime(L10n.T("Due today"), r, env);
        }
        if (r.Day == Cal.AddDays(today, 1, env.Zone))
        {
            return WithTime(L10n.T("Due tomorrow"), r, env);
        }
        if (r.Day < today)
        {
            // TRANSLATORS: a task's reminder; %s is a past date, e.g. "Fri 11 Dec".
            return L10n.T("Was due %s", ShortDateText(r.Day, now, env));
        }
        // TRANSLATORS: a task's reminder; %s is a date, e.g. "Fri 11 Dec".
        return WithTime(L10n.T("Due %s", ShortDateText(r.Day, now, env)), r, env);
    }

    /// <summary>MarkDone: a reminder's button that completes the task (also the Done item of a row's menu).</summary>
    public static string MarkDone =>
        // TRANSLATORS: a button of a task's reminder: mark the task done.
        L10n.C("task alert", "Done");

    /// <summary>SnoozeADay: a reminder's button that puts it off by a day.</summary>
    public static string SnoozeADay =>
        // TRANSLATORS: a button of a task's reminder.
        L10n.T("Snooze a Day");
}
