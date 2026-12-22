// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasks/due.go (Due, ResolveDue, ParseClock, Today,
// IsOverdue, IsClosed, ShortDateText, YearDateText, relativeDay, withTime,
// DueText, DueDetailText, NoDueDate); no Swift counterpart yet.
//
// A task's due date: a day, with a wall-clock time only where the source
// keeps one (TaskDue). The day decides the sections and whether a task is
// overdue (only a day before today is: a time later today is still today);
// the texts are relative where the wireframes show them ("today",
// "tomorrow"), else the short date with the weekday.
//
// Windows: a zone the system does not know (TimeZoneInfo cannot find the
// IANA name) counts as floating, as Go's time.LoadLocation failing does.

using System;
using Malachi.Core.Api;
using Malachi.Core.Calendars;
using Malachi.Core.I18n;

namespace Malachi.Core.Tasks;

public static partial class Tsk
{
    /// <summary>Due: a due date resolved in a zone.</summary>
    /// <param name="Day">The due day's midnight in the zone.</param>
    /// <param name="At">The due instant when the due date has a time; null for a day.</param>
    public readonly record struct Due(DateTimeOffset Day, DateTimeOffset? At = null);

    /// <summary>
    /// ResolveDue: <paramref name="d"/> in <paramref name="z"/>: the day of
    /// its date, or the day of its instant (its time in its own zone, a
    /// floating time in z); null for none or an unreadable date or time.
    /// </summary>
    public static Due? ResolveDue(TaskDue? d, TimeZoneInfo z)
    {
        ArgumentNullException.ThrowIfNull(z);
        if (d is null || string.IsNullOrEmpty(d.Date.Value))
        {
            return null;
        }
        if (Cal.ParseDate(d.Date, z) is not { } day)
        {
            return null;
        }
        if (string.IsNullOrEmpty(d.Time))
        {
            return new Due(day);
        }
        if (ParseClock(d.Time) is not { } clock)
        {
            return null;
        }
        var (h, m) = clock;
        var wall = z;
        if (d.TimeZone is { Value.Length: > 0 } name && TimeZoneInfo.TryFindSystemTimeZoneById(name.Value, out var found))
        {
            wall = found;
        }
        var p = Cal.PartsOf(day, z);
        var at = Cal.Date(p.Year, p.Month, p.Day, h, m, wall);
        return new Due(Cal.StartOfDay(at, z), at);
    }

    /// <summary>ParseClock: reads "HH:MM" (00:00–23:59); null for anything else.</summary>
    public static (int Hour, int Minute)? ParseClock(string? s)
    {
        if (s is not { Length: 5 } || s[2] != ':' || !char.IsAsciiDigit(s[0]) || !char.IsAsciiDigit(s[1])
            || !char.IsAsciiDigit(s[3]) || !char.IsAsciiDigit(s[4]))
        {
            return null;
        }
        var h = ((s[0] - '0') * 10) + (s[1] - '0');
        var m = ((s[3] - '0') * 10) + (s[4] - '0');
        return h > 23 || m > 59 ? null : (h, m);
    }

    /// <summary>Today: now's day in env's zone.</summary>
    public static DateTimeOffset Today(DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(env);
        return Cal.StartOfDay(now, env.Zone);
    }

    /// <summary>IsOverdue: an open task due on a day before today.</summary>
    public static bool IsOverdue(TaskItem t, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(t);
        ArgumentNullException.ThrowIfNull(env);
        return !IsClosed(t) && ResolveDue(t.Due, env.Zone) is { } d && d.Day < Today(now, env);
    }

    /// <summary>IsClosed: a done or cancelled task (an unknown status is open).</summary>
    public static bool IsClosed(TaskItem t)
    {
        ArgumentNullException.ThrowIfNull(t);
        return t.Status.Value is TaskItemStatus.Done or TaskItemStatus.Cancelled;
    }

    /// <summary>ShortDateText: a short date with the weekday, "Fri 11 Dec"; with the year when it is not now's.</summary>
    public static string ShortDateText(DateTimeOffset day, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(env);
        if (Cal.PartsOf(day, env.Zone).Year != Cal.PartsOf(now, env.Zone).Year)
        {
            return YearDateText(day, env);
        }
        // TRANSLATORS: strftime format for a short date with the weekday and
        // without the year, e.g. "Fri 11 Dec" (a task's due date).
        // xgettext:no-c-format
        return env.Date(day, L10n.T("%a %-d %b"));
    }

    /// <summary>YearDateText: a short date with the weekday and the year, "Fri 18 Dec 2026" (the editor's Due field).</summary>
    public static string YearDateText(DateTimeOffset day, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(env);
        // TRANSLATORS: strftime format for a short date with the weekday and
        // the year, e.g. "Fri 18 Dec 2026" (a task's due date).
        // xgettext:no-c-format
        return env.Date(day, L10n.T("%a %-d %b %Y"));
    }

    // relativeDay: "today", "tomorrow" or "yesterday" for those days, ""
    // otherwise.
    private static string RelativeDay(DateTimeOffset day, DateTimeOffset now, Cal.Env env)
    {
        var z = env.Zone;
        var today = Today(now, env);
        if (Cal.SameDay(day, today, z))
        {
            // TRANSLATORS: a task's due date: today.
            return L10n.C("due", "today");
        }
        if (Cal.SameDay(day, Cal.AddDays(today, 1, z), z))
        {
            // TRANSLATORS: a task's due date: tomorrow.
            return L10n.C("due", "tomorrow");
        }
        if (Cal.SameDay(day, Cal.AddDays(today, -1, z), z))
        {
            // TRANSLATORS: a task's due date: yesterday.
            return L10n.C("due", "yesterday");
        }
        return "";
    }

    // withTime: adds the due time to a day's text, "today · 10:00".
    private static string WithTime(string text, Due d, Cal.Env env) =>
        d.At is { } at ? Cal.Text.Dot(text, Cal.Text.TimeText(at, env)) : text;

    /// <summary>
    /// DueText: a row's due date: "today", "tomorrow", "yesterday", else the
    /// short date, with the time when there is one; "" without a due date.
    /// </summary>
    public static string DueText(TaskDue? d, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(env);
        if (ResolveDue(d, env.Zone) is not { } r)
        {
            return "";
        }
        var text = RelativeDay(r.Day, now, env);
        if (text.Length == 0)
        {
            text = ShortDateText(r.Day, now, env);
        }
        return WithTime(text, r, env);
    }

    /// <summary>
    /// DueDetailText: the detail's Due row (W3): the short date with the
    /// time, and "overdue" or "today" when it is so, "Fri 11 Dec · overdue".
    /// </summary>
    public static string DueDetailText(TaskItem t, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(t);
        ArgumentNullException.ThrowIfNull(env);
        if (ResolveDue(t.Due, env.Zone) is not { } r)
        {
            return NoDueDate;
        }
        var text = WithTime(ShortDateText(r.Day, now, env), r, env);
        if (IsOverdue(t, now, env))
        {
            // TRANSLATORS: after a task's due date in its detail: the date has
            // passed and the task is not done.
            return Cal.Text.Dot(text, L10n.T("overdue"));
        }
        if (!IsClosed(t) && Cal.SameDay(r.Day, Today(now, env), env.Zone))
        {
            return Cal.Text.Dot(text, L10n.C("due", "today"));
        }
        return text;
    }

    /// <summary>NoDueDate: the Due row and field of a task without a due date.</summary>
    public static string NoDueDate =>
        // TRANSLATORS: a task's Due field: the task has no due date.
        L10n.T("No due date");
}
