// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasks/detail.go (FieldLabel, LabelText,
// ImportanceTitle, Importances, NoRepeat, RepeatText, NoReminder,
// ReminderText, DetailRow, MessageLink, CaseLink, Detail, DetailOf,
// maxLinks, SafeLinks); no Swift counterpart yet.
//
// The task detail (W3, left), shown like an event's detail: the check box
// with the title, the rows List, Due, Remind, Repeat and Importance, the
// notes as plain text with their http(s) links as buttons (each opened
// through "Open this link?"), the message the task was made from and the
// board case, and why the task cannot be changed when it cannot.
//
// Windows: Go's url.Parse is Uri.TryCreate (an absolute http or https URI
// with a host); a string with a space, "<", ">" or a quote is dropped
// before, as in Go.

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.I18n;

namespace Malachi.Core.Tasks;

public static partial class Tsk
{
    /// <summary>FieldLabel: a field of the detail and the editor.</summary>
    public enum FieldLabel
    {
        /// <summary>The title.</summary>
        Title,

        /// <summary>The list.</summary>
        List,

        /// <summary>The due date.</summary>
        Due,

        /// <summary>The reminder.</summary>
        Remind,

        /// <summary>The repetition.</summary>
        Repeat,

        /// <summary>The importance.</summary>
        Importance,

        /// <summary>The notes.</summary>
        Notes,

        /// <summary>The message the task was made from.</summary>
        Message,

        /// <summary>The board case the task was made from.</summary>
        Case,
    }

    /// <summary>LabelText: a field's label.</summary>
    public static string LabelText(FieldLabel f) => f switch
    {
        // TRANSLATORS: a field of the task editor: the task's title.
        FieldLabel.Title => L10n.C("task field", "Title"),
        // TRANSLATORS: a field of a task: the task list it is in.
        FieldLabel.List => L10n.C("task field", "List"),
        // TRANSLATORS: a field of a task: its due date.
        FieldLabel.Due => L10n.C("task field", "Due"),
        // TRANSLATORS: a field of a task: when to remind the user.
        FieldLabel.Remind => L10n.C("task field", "Remind"),
        // TRANSLATORS: a field of a task: how it repeats.
        FieldLabel.Repeat => L10n.C("task field", "Repeat"),
        // TRANSLATORS: a field of a task: low, normal or high.
        FieldLabel.Importance => L10n.C("task field", "Importance"),
        // TRANSLATORS: a field of a task: its notes, plain text.
        FieldLabel.Notes => L10n.C("task field", "Notes"),
        // TRANSLATORS: a field of a task: the message it was made from.
        FieldLabel.Message => L10n.C("task field", "From Message"),
        // TRANSLATORS: a field of a task: the board case it was made from.
        _ => L10n.C("task field", "Board Case"),
    };

    /// <summary>ImportanceTitle: an importance's name.</summary>
    public static string ImportanceTitle(TaskImportance i) => i.Value switch
    {
        // TRANSLATORS: a task's importance.
        TaskImportance.Low => L10n.C("importance", "Low"),
        // TRANSLATORS: a task's importance.
        TaskImportance.High => L10n.C("importance", "High"),
        // TRANSLATORS: a task's importance.
        _ => L10n.C("importance", "Normal"),
    };

    /// <summary>Importances: the editor's choices in their order.</summary>
    public static IReadOnlyList<TaskImportance> Importances { get; } = [TaskImportance.Low, TaskImportance.Normal, TaskImportance.High];

    /// <summary>NoRepeat: the Repeat row of a task that does not repeat.</summary>
    public static string NoRepeat =>
        // TRANSLATORS: a task's Repeat field: it does not repeat.
        L10n.T("Does not repeat");

    /// <summary>RepeatText: the Repeat row: NoRepeat, or the rule's sentence from the due day (else the day it was made, else today).</summary>
    public static string RepeatText(TaskItem t, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(t);
        ArgumentNullException.ThrowIfNull(env);
        if (t.Recurrence is null)
        {
            return NoRepeat;
        }
        var start = Today(now, env);
        if (ResolveDue(t.Due, env.Zone) is { } d)
        {
            start = d.Day;
        }
        else if (t.Created is { } c)
        {
            start = Cal.StartOfDay(c, env.Zone);
        }
        return Cal.RecurrenceText(t.Recurrence, start, env);
    }

    /// <summary>NoReminder: the Remind row and choice without a reminder.</summary>
    public static string NoReminder =>
        // TRANSLATORS: a task's Remind field: no reminder.
        L10n.C("reminder", "None");

    /// <summary>
    /// ReminderText: when a reminder at <paramref name="at"/> fires, seen
    /// from the due date: "On the due day at 9:00", "The day before at 9:00",
    /// else the short date with the time.
    /// </summary>
    public static string ReminderText(DateTimeOffset? at, TaskDue? due, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(env);
        if (at is not { } a)
        {
            return NoReminder;
        }
        var z = env.Zone;
        var clock = Cal.Text.TimeText(a, env);
        if (ResolveDue(due, z) is { } d)
        {
            var day = Cal.StartOfDay(a, z);
            if (day == d.Day)
            {
                // TRANSLATORS: a task's reminder; %s is a time, e.g. "9:00".
                return L10n.T("On the due day at %s", clock);
            }
            if (day == Cal.AddDays(d.Day, -1, z))
            {
                // TRANSLATORS: a task's reminder; %s is a time, e.g. "9:00".
                return L10n.T("The day before at %s", clock);
            }
        }
        // TRANSLATORS: a task's reminder: a date and a time, e.g. "Fri 11 Dec at
        // 9:00".
        return L10n.T("%s at %s", ShortDateText(a, now, env), clock);
    }

    /// <summary>DetailRow: a labelled row of the detail.</summary>
    /// <param name="Field">Which field.</param>
    /// <param name="Label">Its label.</param>
    /// <param name="Value">Its value.</param>
    /// <param name="Warn">Shown as a warning (an overdue due date).</param>
    /// <param name="Color">The list's colour (the List row's dot), "" none.</param>
    public sealed record DetailRow(FieldLabel Field, string Label, string Value, bool Warn = false, string Color = "");

    /// <summary>MessageLink: the message a task was made from.</summary>
    public sealed record MessageLink
    {
        /// <summary>Its label.</summary>
        public string Label { get; init; } = "";

        /// <summary>The subject, cleaned.</summary>
        public string Subject { get; init; } = "";

        /// <summary>The sender, "Jana Nováková".</summary>
        public string Line { get; init; } = "";

        /// <summary>The message's account.</summary>
        public AccountId? AccountId { get; init; }

        /// <summary>A stored copy; null without one.</summary>
        public MessageId? MessageId { get; init; }

        /// <summary>Show in Mail can show it (a stored copy).</summary>
        public bool CanShow { get; init; }

        /// <summary>Why Show in Mail is not offered ("" when it is): <see cref="MessageNotStored"/>.</summary>
        public string Note { get; init; } = "";
    }

    /// <summary>CaseLink: the board case a task was made from.</summary>
    public sealed record CaseLink
    {
        /// <summary>Its label.</summary>
        public string Label { get; init; } = "";

        /// <summary>The case.</summary>
        public required BoardCaseId CaseId { get; init; }

        /// <summary>The case's state ("Waiting for You", with "Done" when it is done).</summary>
        public string State { get; init; } = "";

        /// <summary>The linked message's subject when known.</summary>
        public string Subject { get; init; } = "";

        /// <summary>The case is done.</summary>
        public bool Done { get; init; }
    }

    /// <summary>Detail: the detail's content.</summary>
    public sealed record Detail
    {
        /// <summary>The task.</summary>
        public required TaskItem Task { get; init; }

        /// <summary>The title, cleaned.</summary>
        public string Title { get; init; } = "";

        /// <summary>Done or cancelled.</summary>
        public bool Checked { get; init; }

        /// <summary>Cancelled.</summary>
        public bool Cancelled { get; init; }

        /// <summary>The check box works.</summary>
        public bool CanToggle { get; init; }

        /// <summary>Why the task cannot be changed ("" it can).</summary>
        public string ReadOnly { get; init; } = "";

        /// <summary>The labelled rows.</summary>
        public IReadOnlyList<DetailRow> Rows { get; init; } = [];

        /// <summary>The Notes heading ("" no notes).</summary>
        public string NotesLabel { get; init; } = "";

        /// <summary>The notes, plain text ("" none).</summary>
        public string Notes { get; init; } = "";

        /// <summary>The notes' http(s) links.</summary>
        public IReadOnlyList<string> Links { get; init; } = [];

        /// <summary>"3 subtasks" ("" none): kept, only counted.</summary>
        public string Subtasks { get; init; } = "";

        /// <summary>The message it was made from.</summary>
        public MessageLink? Message { get; init; }

        /// <summary>The board case it was made from.</summary>
        public CaseLink? Case { get; init; }

        /// <summary>Edit is offered.</summary>
        public bool CanEdit { get; init; }

        /// <summary>Delete is offered.</summary>
        public bool CanDelete { get; init; }

        /// <summary>Show in Mail is offered.</summary>
        public bool CanShowInMail { get; init; }
    }

    /// <summary>DetailOf: a task's detail (as task.get returns it, with notes and link).</summary>
    public static Detail DetailOf(TaskItem t, IReadOnlyList<TaskList>? lists, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(t);
        ArgumentNullException.ThrowIfNull(env);
        var rows = new List<DetailRow>();
        if (ListOf(lists, t.ListId) is { } l)
        {
            rows.Add(new DetailRow(FieldLabel.List, LabelText(FieldLabel.List), ListWithCapsule(l), Color: l.Color));
        }
        rows.Add(new DetailRow(FieldLabel.Due, LabelText(FieldLabel.Due), DueDetailText(t, now, env), Warn: IsOverdue(t, now, env)));
        rows.Add(new DetailRow(FieldLabel.Remind, LabelText(FieldLabel.Remind), ReminderText(t.RemindAt, t.Due, now, env)));
        rows.Add(new DetailRow(FieldLabel.Repeat, LabelText(FieldLabel.Repeat), RepeatText(t, now, env)));
        rows.Add(new DetailRow(FieldLabel.Importance, LabelText(FieldLabel.Importance), ImportanceTitle(t.Importance)));
        var notes = CleanNotes(t.Notes);
        MessageLink? message = null;
        CaseLink? caseLink = null;
        if (t.Link is { } link)
        {
            if (!string.IsNullOrEmpty(link.RfcMessageId))
            {
                var canShow = link.MessageId is { Value.Length: > 0 };
                var line = "";
                if (link.From is { } from)
                {
                    line = Board.CleanLine(from.Name, API.Limits.MaxTaskLinkSubjectBytes);
                    if (line.Length == 0)
                    {
                        line = Board.CleanLine(from.Email, API.Limits.MaxTaskLinkSubjectBytes);
                    }
                }
                message = new MessageLink
                {
                    Label = LabelText(FieldLabel.Message),
                    Subject = Board.CleanLine(link.Subject, API.Limits.MaxTaskLinkSubjectBytes),
                    Line = line,
                    AccountId = link.AccountId,
                    MessageId = link.MessageId,
                    CanShow = canShow,
                    Note = canShow ? "" : MessageNotStored,
                };
            }
            if (link.CaseId is { Value.Length: > 0 } caseId)
            {
                var state = DaemonBoardSource.StateOf(link.CaseState) is { } st ? Board.Text.StateName(st) : "";
                var done = link.CaseDone == true;
                if (done)
                {
                    state = state.Length == 0 ? Board.Text.Done : Cal.Text.Dot(state, Board.Text.Done);
                }
                caseLink = new CaseLink
                {
                    Label = LabelText(FieldLabel.Case),
                    CaseId = caseId,
                    Done = done,
                    Subject = Board.CleanLine(link.Subject, API.Limits.MaxTaskLinkSubjectBytes),
                    State = state,
                };
            }
        }
        return new Detail
        {
            Task = t,
            Title = CleanTitle(t.Title),
            Checked = IsClosed(t),
            Cancelled = t.Status.Value == TaskItemStatus.Cancelled,
            CanToggle = CanToggle(t),
            CanEdit = CanEdit(t),
            CanDelete = CanDelete(t),
            ReadOnly = CanEdit(t) ? "" : ReadOnlyText(ReadOnlyReasonOf(t)),
            Rows = rows,
            Subtasks = t.SubtaskCount is { } n && n > 0 ? SubtaskText(n) : "",
            NotesLabel = notes.Length > 0 ? LabelText(FieldLabel.Notes) : "",
            Notes = notes,
            Links = notes.Length > 0 ? SafeLinks(t.Links) : [],
            Message = message,
            Case = caseLink,
            CanShowInMail = message?.CanShow ?? false,
        };
    }

    // maxLinks bounds the links shown under the notes.
    private const int MaxLinks = 20;

    /// <summary>
    /// SafeLinks: the http(s) links of <paramref name="links"/> (the
    /// daemon's, found in the notes), cleaned, without duplicates, at most 20;
    /// anything else is dropped.
    /// </summary>
    public static IReadOnlyList<string> SafeLinks(IEnumerable<string>? links)
    {
        var output = new List<string>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var raw in links ?? [])
        {
            var s = Board.CleanLine(raw, 2048);
            if (s.Length == 0 || s.IndexOfAny([' ', '<', '>', '"']) >= 0 || seen.Contains(s))
            {
                continue;
            }
            if (!Uri.TryCreate(s, UriKind.Absolute, out var u) || (u.Scheme != Uri.UriSchemeHttp && u.Scheme != Uri.UriSchemeHttps)
                || string.IsNullOrEmpty(u.Host))
            {
                continue;
            }
            seen.Add(s);
            output.Add(s);
            if (output.Count == MaxLinks)
            {
                break;
            }
        }
        return output;
    }
}
