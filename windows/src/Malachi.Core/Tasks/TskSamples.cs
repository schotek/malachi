// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasks/samples.go (SampleTasksList, SampleFlaggedList,
// SampleHouseholdList, Samples, SampleData, InGroup, CountsOf, Filter,
// Samples.SampleAccountName, SampleID); no Swift counterpart yet.
//
// The invented sample data of MALACHI_TASKS_SAMPLES, for layout checks
// without a daemon, after the wireframes W1–W4: the calendar samples' Work
// account (Microsoft 365) with its Tasks list and its read-only flagged
// e-mails, the Nextcloud account (CalDAV) with a Household list, and the
// local list; tasks overdue, today, this week, later, without a date and
// done today, one from a message, one from a board case and a repeating
// one. Every name and address is invented. Filter answers task.list over
// them the way the daemon does, for the in-memory source.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Calendars;

namespace Malachi.Core.Tasks;

public static partial class Tsk
{
    /// <summary>samples.go SampleTasksList: the Work account's Microsoft To Do "Tasks".</summary>
    public static readonly TaskListId SampleTasksList = new("tl_sample_tasks");

    /// <summary>samples.go SampleFlaggedList: the Work account's flagged e-mails (read only, hidden).</summary>
    public static readonly TaskListId SampleFlaggedList = new("tl_sample_flagged");

    /// <summary>samples.go SampleHouseholdList: the Nextcloud account's Household list.</summary>
    public static readonly TaskListId SampleHouseholdList = new("tl_sample_household");

    /// <summary>Samples: the sample data of one moment.</summary>
    public sealed record Samples
    {
        /// <summary>The lists.</summary>
        public IReadOnlyList<TaskList> Lists { get; init => field = value ?? []; } = [];

        /// <summary>The accounts with tasks.</summary>
        public IReadOnlyList<TaskAccount> Accounts { get; init => field = value ?? []; } = [];

        /// <summary>The tasks.</summary>
        public IReadOnlyList<TaskItem> Tasks { get; init => field = value ?? []; } = [];

        /// <summary>The calendar samples' accounts (names, addresses, capabilities for Preferences).</summary>
        public IReadOnlyList<Account> MailAccounts { get; init => field = value ?? []; } = [];

        /// <summary>SampleAccountName: a sample account's name ("Work"), "" unknown.</summary>
        public string SampleAccountName(AccountId id) => MailAccounts.FirstOrDefault(a => a.Id == id)?.Config.Name ?? "";
    }

    /// <summary>SampleData: the samples of the week of <paramref name="now"/> in <paramref name="z"/>.</summary>
    public static Samples SampleData(DateTimeOffset now, TimeZoneInfo z)
    {
        ArgumentNullException.ThrowIfNull(z);
        // Windows-only strings: invented sample data, not for translation.
        var today = Cal.StartOfDay(now, z);
        CalendarDate Day(int n) => Cal.DateOf(Cal.AddDays(today, n, z), z);
        DateTimeOffset At(int n, int h, int m)
        {
            var p = Cal.PartsOf(Cal.AddDays(today, n, z), z);
            return Cal.Date(p.Year, p.Month, p.Day, h, m, z).ToUniversalTime();
        }
        var synced = now.AddMinutes(-2).ToUniversalTime();
        var created = now.AddHours(-72).ToUniversalTime();
        // The week's days after today, so that This Week has a task on any
        // day but Sunday; Sunday's falls into Later.
        var weekday = Cal.PartsOf(today, z).Weekday;
        var inWeek = weekday is Cal.Weekday.Saturday or Cal.Weekday.Sunday ? 0 : 1;
        var cal = Cal.SampleData(now, z);
        TaskList[] lists =
        [
            new()
            {
                Id = SampleTasksList, AccountId = Cal.SampleWork, Kind = TaskListKind.Graph, Name = "Tasks", Color = "#1f6feb",
                WellKnown = TaskListWellKnown.Default, Visible = true, IsDefault = true, LastSyncAt = synced,
            },
            new()
            {
                Id = SampleFlaggedList, AccountId = Cal.SampleWork, Kind = TaskListKind.Graph, Name = "Flagged E-mails",
                Color = "#d4a72c", ReadOnly = true, WellKnown = TaskListWellKnown.FlaggedEmails, LastSyncAt = synced,
            },
            new()
            {
                Id = SampleHouseholdList, AccountId = Cal.SampleNextcloud, Kind = TaskListKind.CalDAV, Name = "Household",
                Color = "#1a7f37", Visible = true, LastSyncAt = synced,
            },
            new() { Id = TaskListId.Local, Kind = TaskListKind.Local, Visible = true },
        ];
        TaskAccount[] accounts =
        [
            new() { AccountId = Cal.SampleWork, Kind = TaskListKind.Graph, Sync = true, Status = TaskSyncStatus.Idle, LastSync = synced },
            new() { AccountId = Cal.SampleNextcloud, Kind = TaskListKind.CalDAV, Sync = true, Status = TaskSyncStatus.Idle, LastSync = synced },
        ];
        var jana = new Address { Name = "Jana Nováková", Email = "jana@example.org" };
        TaskItem Task(string id, TaskListId list, string title) => new()
        {
            Id = new TaskId(id),
            ListId = list,
            AccountId = lists.First(l => l.Id == list).AccountId,
            Title = title,
            Status = TaskItemStatus.Open,
            Importance = TaskImportance.Normal,
            Version = "1",
            Created = created,
            Modified = created,
        };
        var overdue = Task("tk_sample_offer", SampleTasksList, "Send the offer for the licence extension") with
        {
            Due = new TaskDue { Date = Day(-4) },
            RemindAt = At(-4, 9, 0),
            Importance = TaskImportance.High,
            HasNotes = true,
            Notes = "Price list: https://example.com/pricing\nTwo more seats from January.",
            Links = ["https://example.com/pricing"],
            Link = new TaskLink
            {
                AccountId = Cal.SampleWork,
                RfcMessageId = "offer.1@example.org",
                MessageId = new MessageId("msg_sample_offer"),
                Subject = "Re: Licence extension",
                From = jana,
            },
        };
        var call = Task("tk_sample_call", SampleTasksList, "Call the supplier") with { Due = new TaskDue { Date = Day(0) } };
        var invoice = Task("tk_sample_invoice", TaskListId.Local, "Check the invoice") with
        {
            Due = new TaskDue { Date = Day(0), Time = "14:00" },
            Link = new TaskLink { AccountId = Cal.SampleWork, CaseId = new BoardCaseId("c_sample_invoice"), CaseState = BoardState.You, Subject = "Invoice 2026-118" },
        };
        var plants = Task("tk_sample_plants", SampleHouseholdList, "Water the plants") with
        {
            Due = new TaskDue { Date = Day(0) },
            Recurrence = new Recurrence { Frequency = RecurrenceFrequency.Weekly, Interval = 1 },
            ReadOnly = true,
            ReadOnlyReason = TaskReadOnlyReason.Recurring,
        };
        var report = Task("tk_sample_report", SampleTasksList, "Prepare the quarterly report") with { Due = new TaskDue { Date = Day(inWeek) } };
        var later = Task("tk_sample_renew", SampleHouseholdList, "Renew the parking permit") with { Due = new TaskDue { Date = Day(27) } };
        var nodate = Task("tk_sample_books", TaskListId.Local, "Read the new style guide");
        var ideas = Task("tk_sample_ideas", SampleTasksList, "Collect ideas for the team day") with { Importance = TaskImportance.Low, SubtaskCount = 3 };
        var done = Task("tk_sample_done", SampleTasksList, "Book the meeting room") with
        {
            Status = TaskItemStatus.Done,
            Due = new TaskDue { Date = Day(0) },
            CompletedAt = now.AddHours(-1).ToUniversalTime(),
        };
        var doneOld = Task("tk_sample_done_old", SampleHouseholdList, "Pay the electricity bill") with
        {
            Status = TaskItemStatus.Done,
            CompletedAt = now.AddDays(-3).ToUniversalTime(),
        };
        var flagged = Task("tk_sample_flagged", SampleFlaggedList, "Re: Conference programme") with
        {
            ReadOnly = true,
            ReadOnlyReason = TaskReadOnlyReason.FlaggedEmails,
        };
        TaskItem[] tasks = [overdue, call, invoice, plants, report, later, nodate, ideas, done, doneOld, flagged];
        return new Samples
        {
            MailAccounts = cal.Accounts,
            Accounts = accounts,
            Tasks = tasks,
            Lists = [.. lists.Select(l => l with { OpenCount = tasks.Count(t => t.ListId == l.Id && !IsClosed(t)) })],
        };
    }

    /// <summary>
    /// InGroup: whether <paramref name="t"/> is in group <paramref name="g"/>
    /// at now (the daemon's rule): today = open and due today or earlier,
    /// overdue = before today, upcoming = after today, noDate = without a due
    /// date, open = every open, done = done or cancelled.
    /// </summary>
    public static bool InGroup(TaskItem t, TaskGroup g, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(t);
        ArgumentNullException.ThrowIfNull(env);
        if (g.Value == TaskGroup.Done)
        {
            return IsClosed(t);
        }
        if (IsClosed(t))
        {
            return false;
        }
        var d = ResolveDue(t.Due, env.Zone);
        var today = Today(now, env);
        return g.Value switch
        {
            TaskGroup.Today => d is { } x && x.Day <= today,
            TaskGroup.Overdue => d is { } x && x.Day < today,
            TaskGroup.Upcoming => d is { } x && x.Day > today,
            TaskGroup.NoDate => d is null,
            _ => true,
        };
    }

    /// <summary>CountsOf: the smart groups' counts over the visible lists.</summary>
    public static TaskGroupCounts CountsOf(IEnumerable<TaskItem> tasks, IReadOnlyList<TaskList> lists, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(tasks);
        int today = 0, overdue = 0, upcoming = 0, noDate = 0;
        foreach (var t in tasks)
        {
            if (ListOf(lists, t.ListId) is not { Visible: true })
            {
                continue;
            }
            today += InGroup(t, TaskGroup.Today, now, env) ? 1 : 0;
            overdue += InGroup(t, TaskGroup.Overdue, now, env) ? 1 : 0;
            upcoming += InGroup(t, TaskGroup.Upcoming, now, env) ? 1 : 0;
            noDate += InGroup(t, TaskGroup.NoDate, now, env) ? 1 : 0;
        }
        return new TaskGroupCounts { Today = today, Overdue = overdue, Upcoming = upcoming, NoDate = noDate };
    }

    /// <summary>
    /// Filter: answers task.list <paramref name="p"/> over
    /// <paramref name="tasks"/>: the group or the days [From, To), the lists
    /// (the visible ones unless named or IncludeHidden), without notes and
    /// links like the daemon's lists, in the daemon's order (open by due
    /// date, done most recent first).
    /// </summary>
    public static IReadOnlyList<TaskItem> Filter(
        IEnumerable<TaskItem> tasks, IReadOnlyList<TaskList> lists, TaskListParams p, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(tasks);
        ArgumentNullException.ThrowIfNull(p);
        ArgumentNullException.ThrowIfNull(env);
        var z = env.Zone;
        var named = p.ListIds is { Count: > 0 } ids ? ids : null;
        var from = p.From?.Value ?? "";
        var to = p.To?.Value ?? "";
        var output = new List<TaskItem>();
        foreach (var t in tasks)
        {
            if (ListOf(lists, t.ListId) is not { } l
                || (named is not null && !named.Contains(t.ListId))
                || (named is null && p.IncludeHidden != true && !l.Visible))
            {
                continue;
            }
            if (from.Length > 0 || to.Length > 0)
            {
                if (ResolveDue(t.Due, z) is not { } d)
                {
                    continue;
                }
                var k = Cal.DateOf(d.Day, z).Value;
                if ((from.Length > 0 && string.CompareOrdinal(k, from) < 0) || (to.Length > 0 && string.CompareOrdinal(k, to) >= 0))
                {
                    continue;
                }
            }
            else if (p.Group is { Value.Length: > 0 } g && !InGroup(t, g, now, env))
            {
                continue;
            }
            output.Add(t with { Notes = null, Links = null });
        }
        return Cal.StableSorted(output, (a, b) =>
        {
            if (IsClosed(a) != IsClosed(b))
            {
                return IsClosed(a) ? 1 : -1;
            }
            return IsClosed(a) ? CompareClosed(a, b) : CompareOpen(a, b, z);
        });
    }

    /// <summary>SampleID: the id of the n-th task the in-memory source creates.</summary>
    public static TaskId SampleId(int n) => new("tk_new_" + n.ToString(CultureInfo.InvariantCulture));
}
