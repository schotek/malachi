// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasks/doc.go (ViewNick) and list.go (Scope,
// DefaultScope, GroupScope, ListScope, Key, ParseScope, SmartGroups,
// GroupTitle, Queries, SectionKind, SectionTitle, ChipKind, Chip, ChipText,
// Row, Section, HideDoneNever, HideDoneChoices, DefaultHideDoneDays,
// SectionOptions, closedAt, Sections, importanceRank, CompareOpen,
// compareCreated, compareClosed, ListOf, RowOf, SubtaskText,
// readOnlyReason, CanToggle, CanEdit, CanDelete, RowOrder, FindRow,
// Reconcile, MoveSelection). No Swift counterpart yet: the Windows client
// ports the Go reference ahead of macOS (docs/plans/tasks.md §19).
//
// The tasks' pure UI logic and every text they show (docs/plans/tasks.md
// §5, wireframes W1–W5): the Tasks view of the Calendar mode, the tasks in
// the week and the month, the detail, the New Task / Edit Task form, the
// read-only reasons and the states, the pre-fill from a message and a
// board case, the Board's Today strip line, the reminder notification and
// the view's keys. Every other file of this folder is a partial of Tsk.
//
// Windows: Go's package tasks is the static class Tsk (Swift's Cal is the
// calendar's), in the namespace Malachi.Core.Tasks: a class Tasks there
// would hide its namespace, and Task, TaskStatus and the namespace
// System.Threading.Tasks are in scope wherever a file awaits anything. Go's
// Translator is L10n (the msgids verbatim); Go's Env is Cal.Env, whose zone
// decides what a day is. Go's time.Time is a DateTimeOffset with the zone
// passed in; Go's zero time is null. Strings from servers and other people
// are cleaned again here and formatted into msgids, never concatenated into
// sentences.

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Calendars;
using Malachi.Core.I18n;

namespace Malachi.Core.Tasks;

/// <summary>The tasks' pure logic and texts (Go's package <c>tasks</c>).</summary>
public static partial class Tsk
{
    /// <summary>
    /// doc.go ViewNick: the value of the key calendar-view for the Tasks view
    /// (the fifth view beside Cal.Views' four, which a client that has tasks
    /// adds itself).
    /// </summary>
    public const string ViewNick = "tasks";

    // ------------------------------------------------------------------
    // Scope
    // ------------------------------------------------------------------

    /// <summary>
    /// list.go Scope: what the Tasks view shows, a smart group across the
    /// visible lists or one list (<see cref="List"/> set, the group ignored).
    /// </summary>
    /// <param name="Group">The smart group.</param>
    /// <param name="List">The list; null for a group.</param>
    public readonly record struct Scope(TaskGroup Group, TaskListId? List = null)
    {
        /// <summary>Key: the scope as one string ("group:today", "list:tl_…"), what a client stores to come back to it.</summary>
        public string Key => List is { } l ? "list:" + l.Value : "group:" + Group.Value;
    }

    /// <summary>DefaultScope: the Today group.</summary>
    public static Scope DefaultScope => new(new TaskGroup(TaskGroup.Today));

    /// <summary>GroupScope: a smart group.</summary>
    public static Scope GroupScope(TaskGroup g) => new(g);

    /// <summary>ListScope: one list.</summary>
    public static Scope ListScope(TaskListId id) => new(new TaskGroup(""), id);

    /// <summary>The scope's list, when it is one with an id (Go's <c>s.List != ""</c>).</summary>
    internal static bool IsList(Scope s) => s.List is { Value.Length: > 0 };

    /// <summary>ParseScope: reads <see cref="Scope.Key"/>; <see cref="DefaultScope"/> for anything else.</summary>
    public static Scope ParseScope(string? key)
    {
        key ??= "";
        if (key.StartsWith("list:", StringComparison.Ordinal) && key.Length > "list:".Length)
        {
            return ListScope(new TaskListId(key["list:".Length..]));
        }
        if (key.StartsWith("group:", StringComparison.Ordinal))
        {
            var g = new TaskGroup(key["group:".Length..]);
            if (SmartGroups.Contains(g))
            {
                return GroupScope(g);
            }
        }
        return DefaultScope;
    }

    /// <summary>SmartGroups: the sidebar's smart groups in their order (W1).</summary>
    public static IReadOnlyList<TaskGroup> SmartGroups { get; } =
        [TaskGroup.Open, TaskGroup.Today, TaskGroup.Upcoming, TaskGroup.NoDate, TaskGroup.Done];

    /// <summary>GroupTitle: a smart group's name.</summary>
    public static string GroupTitle(TaskGroup g) => g.Value switch
    {
        // TRANSLATORS: a smart group of the tasks: due after today.
        TaskGroup.Upcoming => L10n.C("tasks", "Upcoming"),
        // TRANSLATORS: a smart group and a section of the tasks: without a
        // due date.
        TaskGroup.NoDate => L10n.C("tasks", "No Date"),
        // TRANSLATORS: a smart group and a section of the tasks: the
        // finished ones.
        TaskGroup.Done => L10n.C("tasks", "Done"),
        TaskGroup.Overdue => SectionTitle(SectionKind.Overdue),
        // TRANSLATORS: a smart group: every task of the visible lists.
        TaskGroup.Open => L10n.C("tasks", "All Tasks"),
        // TRANSLATORS: a smart group and a section of the tasks: due today
        // (and the overdue ones in the group).
        _ => L10n.C("tasks", "Today"),
    };

    /// <summary>
    /// Queries: the task.list requests of the scope, without zone and page
    /// (the source adds them): a list and All Tasks ask their open and their
    /// done tasks; Today asks today's and the done ones (for Done Today); the
    /// other groups themselves.
    /// </summary>
    public static IReadOnlyList<TaskListParams> Queries(Scope s)
    {
        if (IsList(s))
        {
            TaskListId[] ids = [s.List!.Value];
            return
            [
                new TaskListParams { Group = TaskGroup.Open, ListIds = ids, IncludeHidden = true },
                new TaskListParams { Group = TaskGroup.Done, ListIds = [.. ids], IncludeHidden = true },
            ];
        }
        if (s.Group.Value is TaskGroup.Today or TaskGroup.Open or null or "")
        {
            var open = s.Group.Value == TaskGroup.Open ? TaskGroup.Open : TaskGroup.Today;
            return [new TaskListParams { Group = new TaskGroup(open) }, new TaskListParams { Group = TaskGroup.Done }];
        }
        return [new TaskListParams { Group = s.Group }];
    }

    // ------------------------------------------------------------------
    // Sections and rows
    // ------------------------------------------------------------------

    /// <summary>SectionKind: a section of the list, in the sections' order.</summary>
    public enum SectionKind
    {
        /// <summary>Due before today and not done.</summary>
        Overdue,

        /// <summary>Due today.</summary>
        Today,

        /// <summary>Due later this week.</summary>
        ThisWeek,

        /// <summary>Due after this week.</summary>
        Later,

        /// <summary>No due date.</summary>
        NoDate,

        /// <summary>Done today.</summary>
        DoneToday,

        /// <summary>Done.</summary>
        Done,
    }

    /// <summary>SectionTitle: a section's heading.</summary>
    public static string SectionTitle(SectionKind k) => k switch
    {
        // TRANSLATORS: a section of the tasks: due before today and not done.
        SectionKind.Overdue => L10n.C("tasks", "Overdue"),
        SectionKind.Today => GroupTitle(TaskGroup.Today),
        // TRANSLATORS: a section of the tasks: due later this week.
        SectionKind.ThisWeek => L10n.C("tasks", "This Week"),
        // TRANSLATORS: a section of the tasks: due after this week.
        SectionKind.Later => L10n.C("tasks", "Later"),
        SectionKind.NoDate => GroupTitle(TaskGroup.NoDate),
        // TRANSLATORS: a section of the tasks: finished today.
        SectionKind.DoneToday => L10n.C("tasks", "Done Today"),
        _ => GroupTitle(TaskGroup.Done),
    };

    /// <summary>ChipKind: what a row's chip says the task comes from.</summary>
    public enum ChipKind
    {
        /// <summary>Made from a message (a link with a Message-ID).</summary>
        Message,

        /// <summary>Made from a board case.</summary>
        Case,

        /// <summary>A repeating task.</summary>
        Repeats,
    }

    /// <summary>Chip: a row's small label.</summary>
    /// <param name="Kind">What it says.</param>
    /// <param name="Text">Its text.</param>
    public readonly record struct Chip(ChipKind Kind, string Text);

    /// <summary>ChipText: a chip's text.</summary>
    public static string ChipText(ChipKind k) => k switch
    {
        // TRANSLATORS: a small label in a task's row: the task was made from
        // a board case.
        ChipKind.Case => L10n.C("task chip", "case"),
        // TRANSLATORS: a small label in a task's row: the task repeats.
        ChipKind.Repeats => L10n.C("task chip", "repeats"),
        // TRANSLATORS: a small label in a task's row: the task was made from a
        // message.
        _ => L10n.C("task chip", "message"),
    };

    /// <summary>Row: one task of the list (W1), also the base of the calendar's task lines.</summary>
    public sealed record Row
    {
        /// <summary>The task as the source has it (id, list, version for the writes).</summary>
        public required TaskItem Task { get; init; }

        /// <summary>The task's id.</summary>
        public TaskId Id => Task.Id;

        /// <summary>Cleaned plain text, <see cref="UntitledTask"/> when empty.</summary>
        public string Title { get; init; } = "";

        /// <summary>Done or cancelled.</summary>
        public bool Checked { get; init; }

        /// <summary>Closed without being done.</summary>
        public bool Cancelled { get; init; }

        /// <summary>The check box works; else <see cref="ToggleNote"/> says why.</summary>
        public bool CanToggle { get; init; }

        /// <summary>Why the check box does not work ("" it does).</summary>
        public string ToggleNote { get; init; } = "";

        /// <summary>The chips.</summary>
        public IReadOnlyList<Chip> Chips { get; init; } = [];

        /// <summary><see cref="DueText"/> ("" none).</summary>
        public string Due { get; init; } = "";

        /// <summary>The due date is past.</summary>
        public bool Overdue { get; init; }

        /// <summary>High importance.</summary>
        public bool Important { get; init; }

        /// <summary>The list's colour ("" an unknown list).</summary>
        public string Color { get; init; } = "";

        /// <summary>The list's name ("" an unknown list).</summary>
        public string ListName { get; init; } = "";

        /// <summary>The task has notes.</summary>
        public bool HasNotes { get; init; }

        /// <summary>"3 subtasks" ("" none).</summary>
        public string Subtasks { get; init; } = "";

        /// <summary>Whether both show the same (the chips compared in order).</summary>
        public bool Equals(Row? other) =>
            other is not null && Task == other.Task && Title == other.Title && Checked == other.Checked
            && Cancelled == other.Cancelled && CanToggle == other.CanToggle && ToggleNote == other.ToggleNote
            && Chips.SequenceEqual(other.Chips) && Due == other.Due && Overdue == other.Overdue && Important == other.Important
            && Color == other.Color && ListName == other.ListName && HasNotes == other.HasNotes && Subtasks == other.Subtasks;

        /// <inheritdoc/>
        public override int GetHashCode() => HashCode.Combine(Task.Id, Title, Checked, Due);
    }

    /// <summary>Section: a heading with its rows.</summary>
    /// <param name="Kind">Which section.</param>
    /// <param name="Title">Its heading.</param>
    /// <param name="Rows">Its rows.</param>
    public sealed record Section(SectionKind Kind, string Title, IReadOnlyList<Row> Rows);

    /// <summary>HideDoneNever: the value of "hide done tasks after" that keeps them.</summary>
    public const int HideDoneNever = 0;

    /// <summary>DefaultHideDoneDays: the default of that preference.</summary>
    public const int DefaultHideDoneDays = 7;

    /// <summary>HideDoneChoices: the choices of "Hide done tasks after" in days (W5); <see cref="HideDoneNever"/> keeps them.</summary>
    public static IReadOnlyList<int> HideDoneChoices { get; } = [1, 7, 30, HideDoneNever];

    /// <summary>SectionOptions: what the sections are made with.</summary>
    public sealed record SectionOptions
    {
        /// <summary>Now.</summary>
        public required DateTimeOffset Now { get; init; }

        /// <summary>The dates' zone and writer.</summary>
        public required Cal.Env Env { get; init; }

        /// <summary>The first day of the week (This Week ends before the next one).</summary>
        public Cal.Weekday WeekStart { get; init; } = Cal.Weekday.Monday;

        /// <summary>
        /// Hides the tasks done more than that many days ago in a list's Done
        /// section (<see cref="HideDoneNever"/> keeps them); the Done group
        /// shows every one.
        /// </summary>
        public int HideDoneDays { get; init; }

        /// <summary>The lists, which give the rows their colour and name.</summary>
        public IReadOnlyList<TaskList> Lists { get; init; } = [];
    }

    // closedAt: when a closed task was closed (CompletedAt, else Modified);
    // null for Go's zero time.
    private static DateTimeOffset? ClosedAt(TaskItem t) => t.CompletedAt ?? t.Modified;

    /// <summary>
    /// Sections: the scope's sections, empty ones left out: the open tasks
    /// by their due day (Overdue, Today, This Week, Later, No Date), then the
    /// closed ones (Done Today, and in a list Done within HideDoneDays; the
    /// Done group one Done section with all). A task listed twice is shown once.
    /// </summary>
    public static IReadOnlyList<Section> Sections(IEnumerable<TaskItem> tasks, Scope s, SectionOptions o)
    {
        ArgumentNullException.ThrowIfNull(tasks);
        ArgumentNullException.ThrowIfNull(o);
        var z = o.Env.Zone;
        var today = Today(o.Now, o.Env);
        var weekEnd = Cal.AddDays(Cal.StartOfWeek(today, o.WeekStart, z), 7, z);
        var buckets = new Dictionary<SectionKind, List<TaskItem>>();
        var seen = new HashSet<TaskId>();
        void Add(SectionKind k, TaskItem t)
        {
            if (!buckets.TryGetValue(k, out var b))
            {
                buckets[k] = b = [];
            }
            b.Add(t);
        }
        foreach (var t in tasks)
        {
            if (!seen.Add(t.Id))
            {
                continue;
            }
            if (IsClosed(t))
            {
                var at = ClosedAt(t);
                if (!IsList(s) && s.Group.Value == TaskGroup.Done)
                {
                    Add(SectionKind.Done, t);
                }
                else if (at is { } a && a >= today)
                {
                    Add(SectionKind.DoneToday, t);
                }
                else if ((IsList(s) || s.Group.Value == TaskGroup.Open) && (o.HideDoneDays == HideDoneNever || (at is { } b && b >= Cal.AddDays(today, -o.HideDoneDays, z))))
                {
                    Add(SectionKind.Done, t);
                }
                continue;
            }
            var d = ResolveDue(t.Due, z);
            SectionKind kind;
            if (d is not { } due)
            {
                kind = SectionKind.NoDate;
            }
            else if (due.Day < today)
            {
                kind = SectionKind.Overdue;
            }
            else if (due.Day == today)
            {
                kind = SectionKind.Today;
            }
            else if (due.Day < weekEnd)
            {
                kind = SectionKind.ThisWeek;
            }
            else
            {
                kind = SectionKind.Later;
            }
            Add(kind, t);
        }
        var output = new List<Section>();
        for (var k = SectionKind.Overdue; k <= SectionKind.Done; k++)
        {
            if (!buckets.TryGetValue(k, out var ts) || ts.Count == 0)
            {
                continue;
            }
            var sorted = k >= SectionKind.DoneToday ? Cal.StableSorted(ts, CompareClosed) : Cal.StableSorted(ts, (a, b) => CompareOpen(a, b, z));
            output.Add(new Section(k, SectionTitle(k), [.. sorted.Select(t => RowOf(t, o.Lists, o.Now, o.Env))]));
        }
        return output;
    }

    // importanceRank: high before normal before low.
    private static int ImportanceRank(TaskImportance i) => i.Value switch
    {
        TaskImportance.High => 0,
        TaskImportance.Low => 2,
        _ => 1,
    };

    /// <summary>
    /// CompareOpen: the order of open tasks: by due day (none last), a day
    /// before a time on the same day, by time, then high importance first,
    /// then the older first (created), then title and id.
    /// </summary>
    public static int CompareOpen(TaskItem a, TaskItem b, TimeZoneInfo z)
    {
        ArgumentNullException.ThrowIfNull(a);
        ArgumentNullException.ThrowIfNull(b);
        var da = ResolveDue(a.Due, z);
        var db = ResolveDue(b.Due, z);
        if (da.HasValue != db.HasValue)
        {
            return da.HasValue ? -1 : 1;
        }
        if (da is { } x && db is { } y)
        {
            var c = Cal.Compare(x.Day, y.Day);
            if (c != 0)
            {
                return c;
            }
            if (x.At.HasValue != y.At.HasValue)
            {
                return x.At is null ? -1 : 1;
            }
            if (x.At is { } xa && y.At is { } ya)
            {
                c = Cal.Compare(xa, ya);
                if (c != 0)
                {
                    return c;
                }
            }
        }
        return Cal.Or(
            Cal.Compare(ImportanceRank(a.Importance), ImportanceRank(b.Importance)),
            CompareCreated(a, b),
            Cal.CompareBytes(a.Title.ToLowerInvariant(), b.Title.ToLowerInvariant()),
            Cal.CompareBytes(a.Id.Value, b.Id.Value));
    }

    // compareCreated: the older first, a task without a time last.
    private static int CompareCreated(TaskItem a, TaskItem b) => (a.Created, b.Created) switch
    {
        (null, null) => 0,
        (null, _) => 1,
        (_, null) => -1,
        ({ } x, { } y) => Cal.Compare(x, y),
    };

    // compareClosed: the most recently closed first.
    internal static int CompareClosed(TaskItem a, TaskItem b) =>
        Cal.Or(Cal.Compare(ClosedAt(b) ?? DateTimeOffset.MinValue, ClosedAt(a) ?? DateTimeOffset.MinValue), Cal.CompareBytes(a.Id.Value, b.Id.Value));

    /// <summary>ListOf: the list of <paramref name="id"/> among <paramref name="lists"/>; null when none is.</summary>
    public static TaskList? ListOf(IEnumerable<TaskList>? lists, TaskListId? id) =>
        id is null ? null : lists?.FirstOrDefault(l => l.Id == id.Value);

    /// <summary>RowOf: a task's row.</summary>
    public static Row RowOf(TaskItem t, IReadOnlyList<TaskList>? lists, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(t);
        ArgumentNullException.ThrowIfNull(env);
        var canToggle = CanToggle(t);
        var chips = new List<Chip>();
        if (t.Link is { RfcMessageId.Length: > 0 })
        {
            chips.Add(new Chip(ChipKind.Message, ChipText(ChipKind.Message)));
        }
        if (t.Link is { CaseId.Value.Length: > 0 })
        {
            chips.Add(new Chip(ChipKind.Case, ChipText(ChipKind.Case)));
        }
        if (t.Recurrence is not null)
        {
            chips.Add(new Chip(ChipKind.Repeats, ChipText(ChipKind.Repeats)));
        }
        var l = ListOf(lists, t.ListId);
        return new Row
        {
            Task = t,
            Title = CleanTitle(t.Title),
            Checked = IsClosed(t),
            Cancelled = t.Status.Value == TaskItemStatus.Cancelled,
            Due = DueText(t.Due, now, env),
            Overdue = IsOverdue(t, now, env),
            Important = t.Importance.Value == TaskImportance.High,
            HasNotes = t.HasNotes == true || !string.IsNullOrEmpty(t.Notes),
            CanToggle = canToggle,
            ToggleNote = canToggle ? "" : ReadOnlyText(ReadOnlyReasonOf(t)),
            Color = l?.Color ?? "",
            ListName = l is null ? "" : ListName(l),
            Chips = chips,
            Subtasks = t.SubtaskCount is { } n && n > 0 ? SubtaskText(n) : "",
        };
    }

    /// <summary>SubtaskText: counts a task's subtasks (kept, not shown one by one).</summary>
    public static string SubtaskText(int n) => L10n.N("%d subtask", "%d subtasks", n, n);

    // readOnlyReason: t's reason, cancelled for a cancelled task without one.
    internal static TaskReadOnlyReason ReadOnlyReasonOf(TaskItem t)
    {
        if (string.IsNullOrEmpty(t.ReadOnlyReason?.Value) && t.Status.Value == TaskItemStatus.Cancelled)
        {
            return TaskReadOnlyReason.Cancelled;
        }
        return t.ReadOnlyReason ?? new TaskReadOnlyReason("");
    }

    /// <summary>CanToggle: a check box that works: the task is not read only (a repeating task is, in this version) and not cancelled.</summary>
    public static bool CanToggle(TaskItem t)
    {
        ArgumentNullException.ThrowIfNull(t);
        return !t.ReadOnly && t.Status.Value != TaskItemStatus.Cancelled;
    }

    /// <summary>CanEdit: Edit, the task is not read only.</summary>
    public static bool CanEdit(TaskItem t) => CanToggle(t);

    /// <summary>CanDelete: Delete, the task is not read only (a repeating task is refused by the daemon as well).</summary>
    public static bool CanDelete(TaskItem t)
    {
        ArgumentNullException.ThrowIfNull(t);
        return !t.ReadOnly;
    }

    /// <summary>RowOrder: the rows' ids in the order shown (what the arrows walk).</summary>
    public static IReadOnlyList<TaskId> RowOrder(IEnumerable<Section> sections) =>
        [.. sections.SelectMany(s => s.Rows).Select(r => r.Id)];

    /// <summary>FindRow: the row of <paramref name="id"/> in <paramref name="sections"/>; null when none is.</summary>
    public static Row? FindRow(IEnumerable<Section> sections, TaskId? id) =>
        id is null ? null : sections.SelectMany(s => s.Rows).FirstOrDefault(r => r.Id == id.Value);

    /// <summary>
    /// Reconcile: the selection after the rows changed: <paramref name="sel"/>
    /// when it is still there, else the first row after it in the old order
    /// that is still there, else the nearest before it; null when none is.
    /// </summary>
    public static TaskId? Reconcile(IReadOnlyList<TaskId> prev, IReadOnlyList<TaskId> now, TaskId? sel)
    {
        ArgumentNullException.ThrowIfNull(prev);
        ArgumentNullException.ThrowIfNull(now);
        if (sel is not { } s || string.IsNullOrEmpty(s.Value))
        {
            return null;
        }
        if (now.Contains(s))
        {
            return s;
        }
        var i = IndexOf(prev, s);
        if (i < 0)
        {
            return null;
        }
        for (var j = i + 1; j < prev.Count; j++)
        {
            if (now.Contains(prev[j]))
            {
                return prev[j];
            }
        }
        for (var j = i - 1; j >= 0; j--)
        {
            if (now.Contains(prev[j]))
            {
                return prev[j];
            }
        }
        return null;
    }

    /// <summary>
    /// MoveSelection: the id <paramref name="delta"/> (±1) rows from
    /// <paramref name="current"/>, clamped to the ends; without a current (or
    /// one not in order) the first for a step forward and the last for a step
    /// back; null for no rows.
    /// </summary>
    public static TaskId? MoveSelection(IReadOnlyList<TaskId> order, TaskId? current, int delta)
    {
        ArgumentNullException.ThrowIfNull(order);
        if (order.Count == 0)
        {
            return null;
        }
        var i = current is { } c ? IndexOf(order, c) : -1;
        if (i < 0)
        {
            return delta < 0 ? order[^1] : order[0];
        }
        return order[int.Min(int.Max(i + delta, 0), order.Count - 1)];
    }

    private static int IndexOf(IReadOnlyList<TaskId> ids, TaskId id)
    {
        for (var i = 0; i < ids.Count; i++)
        {
            if (ids[i] == id)
            {
                return i;
            }
        }
        return -1;
    }
}
