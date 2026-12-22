// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasks/links.go (CaseMark, CaseItemMark, CaseDueMark,
// MarkText, MessageNotStored, DeadlineToTasksMenu), pill.go (MessagePill,
// ThreadPill, OffersFromMessage) and prefill.go (subjectPrefix,
// StripSubject, ListForAccount, FromMessage, caseTitle, FromCaseItem,
// FromCaseDue); no Swift counterpart yet.
//
// What a board case shows of the tasks made of it (U11, U16): beside each
// to-do the assistant noted, Add to Tasks… until the user made a task of
// it, then In Tasks (or In Tasks, done); beside the deadline To Tasks…
// next to Add to Calendar…, then the same mark. The case and the task are
// never kept in step. Where a new task comes from besides New Task: a
// message (Create Task…, U15) and a board case (U16); each only fills the
// New Task window, nothing is created before Save. A message's subject is
// someone else's text (rule 3): only proposed, wholly selected, never read
// for a date, and the message's text never goes into the notes. The pills
// of the message list (U19).
//
// Windows: Go's (Form, bool) results are a Form or null; Go's zonename.Of
// is Cal.IanaZoneName.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.I18n;

namespace Malachi.Core.Tasks;

public static partial class Tsk
{
    /// <summary>CaseMark: the state of a to-do or of the deadline of a case.</summary>
    /// <param name="Offered">Add to Tasks… (To Tasks… at the deadline) is offered.</param>
    /// <param name="Task">The task made of it; null none.</param>
    /// <param name="Done">That task is done.</param>
    public readonly record struct CaseMark(bool Offered = false, TaskId? Task = null, bool Done = false);

    /// <summary>
    /// CaseItemMark: the mark of the case's to-do number <paramref name="item"/>
    /// (an index into its annotation's Tasks, Board.TaskItems); the zero mark
    /// when the notes do not count or have no such item.
    /// </summary>
    public static CaseMark CaseItemMark(Board.Case c, bool annotated, int item)
    {
        ArgumentNullException.ThrowIfNull(c);
        if (Board.AnnotationOf(c, annotated) is not { } a || item < 0 || item >= a.Tasks.Count)
        {
            return default;
        }
        foreach (var l in a.TaskLinks)
        {
            if (l.Item == item && l.TaskId.Value is { Length: > 0 })
            {
                return new CaseMark(Task: l.TaskId, Done: l.Done == true);
            }
        }
        return new CaseMark(Offered: !c.Visibility.IsDone && Board.CleanLine(a.Tasks[item], API.Limits.MaxTaskTitleBytes).Length > 0);
    }

    /// <summary>CaseDueMark: the mark of the case's deadline; the zero mark when the notes do not count or have no deadline.</summary>
    public static CaseMark CaseDueMark(Board.Case c, bool annotated)
    {
        ArgumentNullException.ThrowIfNull(c);
        if (Board.AnnotationOf(c, annotated) is not { Due: not null } a)
        {
            return default;
        }
        if (a.DueTask is { Value.Length: > 0 } task)
        {
            return new CaseMark(Task: task, Done: a.DueTaskDone);
        }
        return new CaseMark(Offered: !c.Visibility.IsDone);
    }

    /// <summary>MarkText: a made task's mark, In Tasks or In Tasks, done; "" when no task was made.</summary>
    public static string MarkText(CaseMark m) =>
        m.Task is not { Value.Length: > 0 } ? "" : m.Done ? InTasksDone : InTasks;

    /// <summary>
    /// MessageNotStored: the detail's line under the message a task was made
    /// from when Malachi Mail keeps no copy of it: Show in Mail has nothing to show.
    /// </summary>
    public static string MessageNotStored =>
        // TRANSLATORS: the task detail, under the message the task was made
        // from, when that message is no longer stored (deleted, or older than
        // the mail kept offline): Show in Mail cannot open it.
        L10n.T("This message is not stored in Malachi Mail.");

    /// <summary>DeadlineToTasksMenu: the case's menu item beside "Add Deadline to Calendar…".</summary>
    public static string DeadlineToTasksMenu =>
        // TRANSLATORS: an item of a board case's menu, next to "Add Deadline to
        // Calendar…": opens New Task with the case's deadline.
        L10n.T("Add Deadline to Tasks…");

    // ------------------------------------------------------------------
    // Pills (pill.go)
    // ------------------------------------------------------------------

    /// <summary>MessagePill: the list pill of a message, TaskPill while an open task is linked to it, else "" (U19).</summary>
    public static string MessagePill(MessageSummary s)
    {
        ArgumentNullException.ThrowIfNull(s);
        return s.HasTask == true ? TaskPill : "";
    }

    /// <summary>ThreadPill: the list pill of a conversation, TaskPill while a member in scope has an open linked task, else "".</summary>
    public static string ThreadPill(ThreadSummary t)
    {
        ArgumentNullException.ThrowIfNull(t);
        return t.TaskCount is > 0 ? TaskPill : "";
    }

    /// <summary>
    /// OffersFromMessage: Create Task… is offered for a message (U15, W4): not
    /// in the outbox or the drafts, and not for an issue's event.
    /// </summary>
    public static bool OffersFromMessage(MessageSummary s, bool outbox, bool drafts)
    {
        ArgumentNullException.ThrowIfNull(s);
        if (outbox || drafts || string.IsNullOrEmpty(s.Id.Value))
        {
            return false;
        }
        return s.Issue is null || s.Issue.Item.Value != IssueItemKind.Event;
    }

    // ------------------------------------------------------------------
    // Pre-fill (prefill.go)
    // ------------------------------------------------------------------

    // subjectPrefix: one reply or forward prefix: the English ones every
    // client writes, the German, Czech and Nordic ones Outlook writes, with
    // Outlook's counter ("Re[2]:").
    [GeneratedRegex(@"^\s*(re|fwd?|aw|wg|odp|sv|vs)\s*(\[\d+\])?\s*:\s*", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant)]
    private static partial Regex SubjectPrefix();

    /// <summary>StripSubject: a subject without any number of Re:/Fwd: prefixes, cleaned to one line.</summary>
    public static string StripSubject(string? s)
    {
        s = Board.CleanLine(s, API.Limits.MaxTaskTitleBytes);
        while (true)
        {
            var m = SubjectPrefix().Match(s);
            if (!m.Success || m.Length == 0)
            {
                return Cal.TrimSpace(s);
            }
            s = s[m.Length..];
        }
    }

    /// <summary>
    /// ListForAccount: the list a task made from something of an account goes
    /// to: the account's Microsoft To Do Tasks list, else its first writable
    /// list, else the default list when it can be written, else the first
    /// writable list; null when no list can be written.
    /// </summary>
    public static TaskListId? ListForAccount(IReadOnlyList<TaskList>? lists, AccountId? account)
    {
        var writable = WritableLists(lists);
        if (account is { Value.Length: > 0 } a)
        {
            if (writable.FirstOrDefault(l => l.AccountId == a && l.WellKnown?.Value == TaskListWellKnown.Default) is { } d)
            {
                return d.Id;
            }
            if (writable.FirstOrDefault(l => l.AccountId == a) is { } first)
            {
                return first.Id;
            }
        }
        var def = DefaultList(lists);
        if (def is { } dl && writable.Any(l => l.Id == dl))
        {
            return dl;
        }
        return writable.Count > 0 ? writable[0].Id : (TaskListId?)null;
    }

    /// <summary>
    /// FromMessage: New Task for a message (or a collapsed conversation's
    /// newest message): the subject without its prefixes as the title,
    /// wholly selected; no due date; the list of the message's account, else
    /// the default; linked to the message (the ✕ in the window removes the link).
    /// </summary>
    public static Form FromMessage(string? subject, MessageRef reference, IReadOnlyList<TaskList>? lists)
    {
        ArgumentNullException.ThrowIfNull(reference);
        return NewForm(ListForAccount(lists, reference.AccountId)) with
        {
            Title = StripSubject(subject),
            SelectTitle = true,
            Message = reference,
            MessageSubject = Board.CleanLine(subject, API.Limits.MaxTaskLinkSubjectBytes),
        };
    }

    // caseTitle: a case's title for a task: the assistant's own title, else
    // the subject without its prefixes.
    private static string CaseTitle(Board.Case c, Board.Annotation? a)
    {
        if (a is not null && Board.CleanLine(a.Title, API.Limits.MaxTaskTitleBytes) is { Length: > 0 } t)
        {
            return t;
        }
        return StripSubject(c.Subject);
    }

    /// <summary>
    /// FromCaseItem: New Task for the to-do number <paramref name="item"/> the
    /// assistant noted on the case: its text as the title, selected; the list
    /// of the case's account; Case set for board.linkTask after Save. Null
    /// when the notes do not count or have no such item.
    /// </summary>
    public static Form? FromCaseItem(Board.Case c, bool annotated, int item, IReadOnlyList<TaskList>? lists)
    {
        ArgumentNullException.ThrowIfNull(c);
        if (Board.AnnotationOf(c, annotated) is not { } a || item < 0 || item >= a.Tasks.Count)
        {
            return null;
        }
        var title = Board.CleanLine(a.Tasks[item], API.Limits.MaxTaskTitleBytes);
        if (title.Length == 0)
        {
            return null;
        }
        return NewForm(ListForAccount(lists, c.Account)) with
        {
            Title = title,
            SelectTitle = true,
            Case = new BoardLinkTaskParams { CaseId = c.Id, TaskId = new TaskId(""), Source = BoardTaskSource.Task, Item = item == 0 ? null : item },
        };
    }

    /// <summary>
    /// FromCaseDue: New Task for the case's deadline: the case's title, the
    /// deadline's day (with its time where the list keeps one), and notes
    /// that say where it comes from (the board, the quoted sentence, the
    /// person and the date of the message), like the event of Add to
    /// Calendar…. Null when the notes do not count or have no deadline.
    /// </summary>
    public static Form? FromCaseDue(Board.Case c, bool annotated, IReadOnlyList<TaskList>? lists, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(c);
        ArgumentNullException.ThrowIfNull(env);
        if (Board.AnnotationOf(c, annotated) is not { Due: { } due } a)
        {
            return null;
        }
        var z = env.Zone;
        var f = NewForm(ListForAccount(lists, c.Account)) with { Title = CaseTitle(c, a), SelectTitle = true };
        if (a.DueAllDay)
        {
            var u = due.ToUniversalTime();
            f = f with { DueDate = new CalendarDate($"{u.Year:D4}-{u.Month:D2}-{u.Day:D2}") };
        }
        else
        {
            f = f with { DueDate = Cal.DateOf(due, z) };
            if (ListOf(lists, f.ListId) is not { } l || KeepsTime(l))
            {
                var p = Cal.PartsOf(due, z);
                f = f with { DueTime = $"{p.Hour:D2}:{p.Minute:D2}", DueZone = new TimeZoneName(Cal.IanaZoneName(z)) };
            }
        }
        var lines = new List<string> { Board.Text.DeadlineNotesHeading };
        if (Board.CleanLine(a.DueQuote, 1024) is { Length: > 0 } q)
        {
            lines.Add(Board.Text.Quoted(q));
        }
        var person = Board.CleanLine(c.Person, 256);
        var when = "";
        foreach (var m in c.Messages ?? [])
        {
            if (m.Id is { Value.Length: > 0 } id && id == a.DueMessage)
            {
                person = Board.CleanLine(m.From, 256);
                if (m.Date != default)
                {
                    when = Cal.Text.DateTimeText(m.Date, env);
                }
                break;
            }
        }
        if (Board.Text.PersonAndTime(person, when) is { Length: > 0 } line)
        {
            lines.Add(line);
        }
        return f with
        {
            Notes = string.Join("\n", lines),
            Case = new BoardLinkTaskParams { CaseId = c.Id, TaskId = new TaskId(""), Source = BoardTaskSource.Due },
        };
    }
}
