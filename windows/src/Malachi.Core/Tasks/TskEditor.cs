// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasks/editor.go (ReminderHour, ReminderChoice, Form,
// NewForm, FormOf, Form.Due, ReminderChoices, Form.reminderOf,
// Form.ReminderAt, ReminderChoiceTitle, DueFieldText, Form.SetDueDate,
// Form.SetDueTime, Form.fitReminder, Form.RemoveMessage, Problem,
// ProblemText, Validate, Form.Input, Form.Patch, EmptyPatch, Field, Merge,
// ListChoices, RepeatFieldNote, CloseQuestion, DeleteQuestion); no Swift
// counterpart yet.
//
// The New Task / Edit Task window's model (W3, right): the form, its
// choices, its validation and what it sends (task.create's full input,
// task.update's patch of the changed fields only). The title is required;
// the due date is a day, with a time only on a list that keeps one (not
// Microsoft To Do); repetition is read only in this version; a task never
// moves between lists. Nothing is stored before Save.
//
// Windows: Go's Form is a value whose setters change it in place; here it
// is an immutable record and the setters return the changed form
// (WithDueDate, WithDueTime, WithoutMessage). Go's "" of a list, a date and
// a zone is null; Go's byte lengths are UTF-8 byte counts.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.I18n;

namespace Malachi.Core.Tasks;

public static partial class Tsk
{
    /// <summary>ReminderHour: the hour of the day-based reminders ("at 9:00").</summary>
    public const int ReminderHour = 9;

    /// <summary>ReminderChoice: a choice of the Remind field.</summary>
    public enum ReminderChoice
    {
        /// <summary>No reminder.</summary>
        None,

        /// <summary>On the due day at <see cref="ReminderHour"/>.</summary>
        DueDay,

        /// <summary>The day before the due day at <see cref="ReminderHour"/>.</summary>
        DayBefore,

        /// <summary>At the due time (a due date with a time).</summary>
        AtDueTime,

        /// <summary>Tomorrow at <see cref="ReminderHour"/> (a task without a due date).</summary>
        Tomorrow,

        /// <summary>The task's own reminder, which is none of the others, kept as it is.</summary>
        Kept,
    }

    /// <summary>Form: what the editor holds.</summary>
    public sealed record Form
    {
        /// <summary>The list; null none.</summary>
        public TaskListId? ListId { get; init; }

        /// <summary>The title as typed; <see cref="Input"/> trims it.</summary>
        public string Title { get; init; } = "";

        /// <summary>The due day; null none.</summary>
        public CalendarDate? DueDate { get; init; }

        /// <summary>The due time "HH:MM", or "" for the day.</summary>
        public string DueTime { get; init; } = "";

        /// <summary>The task's own zone of the time (kept when editing); null floating.</summary>
        public TimeZoneName? DueZone { get; init; }

        /// <summary>The Remind choice.</summary>
        public ReminderChoice Reminder { get; init; }

        /// <summary>The instant of <see cref="ReminderChoice.Kept"/>.</summary>
        public DateTimeOffset? KeptReminder { get; init; }

        /// <summary>The importance.</summary>
        public TaskImportance Importance { get; init; } = TaskImportance.Normal;

        /// <summary>The notes.</summary>
        public string Notes { get; init; } = "";

        /// <summary>The message a new task is made from (removable, W3's "From message: … ✕").</summary>
        public MessageRef? Message { get; init; }

        /// <summary>The message's subject for display.</summary>
        public string MessageSubject { get; init; } = "";

        /// <summary>
        /// The board case a new task is made from: board.linkTask's parameters
        /// with an empty task id, sent after task.create (null none).
        /// </summary>
        public BoardLinkTaskParams? Case { get; init; }

        /// <summary>The editor opens with the whole title selected (a title proposed from someone else's text, U15).</summary>
        public bool SelectTitle { get; init; }

        /// <summary>Whether the form has a due date.</summary>
        public bool HasDueDate => DueDate is { Value.Length: > 0 };

        /// <summary>Due: the form's due date as the API takes it; null without one.</summary>
        public TaskDue? Due() => HasDueDate
            ? new TaskDue { Date = DueDate!.Value, Time = DueTime.Length > 0 ? DueTime : null, TimeZone = DueTime.Length > 0 ? DueZone : null }
            : null;

        /// <summary>
        /// SetDueDate: the form with the due date changed (null or "" removes
        /// it with its time) and the reminder kept valid: a choice the new
        /// date does not allow falls back to the nearest one that is (at the
        /// due time → on the due day; a day-based one without a date → none).
        /// </summary>
        public Form WithDueDate(CalendarDate? d)
        {
            var empty = d is not { Value.Length: > 0 };
            return (this with { DueDate = empty ? null : d, DueTime = empty ? "" : DueTime }).FitReminder();
        }

        /// <summary>SetDueTime: the form with the due time changed ("" the day).</summary>
        public Form WithDueTime(string t) => (this with { DueTime = HasDueDate ? t ?? "" : "" }).FitReminder();

        /// <summary>RemoveMessage: the ✕ of "From message": the task is made without the link.</summary>
        public Form WithoutMessage() => this with { Message = null, MessageSubject = "" };

        /// <summary>
        /// ReminderAt: the reminder the form sends, in UTC; null none.
        /// </summary>
        public DateTimeOffset? ReminderAt(DateTimeOffset now, Cal.Env env) => ReminderOf(Reminder, now, env)?.ToUniversalTime();

        // reminderOf: choice c's instant for the form; null for none or a
        // choice the form's due date does not allow.
        internal DateTimeOffset? ReminderOf(ReminderChoice c, DateTimeOffset now, Cal.Env env)
        {
            ArgumentNullException.ThrowIfNull(env);
            var z = env.Zone;
            DateTimeOffset At(DateTimeOffset day)
            {
                var p = Cal.PartsOf(day, z);
                return Cal.Date(p.Year, p.Month, p.Day, ReminderHour, 0, z);
            }
            var d = ResolveDue(Due(), z);
            return c switch
            {
                ReminderChoice.DueDay when d is { } x => At(x.Day),
                ReminderChoice.DayBefore when d is { } x => At(Cal.AddDays(x.Day, -1, z)),
                ReminderChoice.AtDueTime when d is { At: { } at } => at,
                ReminderChoice.Tomorrow => At(Cal.AddDays(Today(now, env), 1, z)),
                ReminderChoice.Kept => KeptReminder,
                _ => null,
            };
        }

        // fitReminder: a choice the form no longer allows falls back.
        internal Form FitReminder()
        {
            if (ReminderChoices(this).Contains(Reminder))
            {
                return this;
            }
            return this with { Reminder = Reminder == ReminderChoice.AtDueTime && HasDueDate ? ReminderChoice.DueDay : ReminderChoice.None };
        }

        /// <summary>Input: task.create's input: every field the form has.</summary>
        public TaskInput Input(DateTimeOffset now, Cal.Env env)
        {
            var notes = Cal.TrimSpace(Notes);
            var at = ReminderAt(now, env);
            return new TaskInput
            {
                Title = Cal.TrimSpace(Title),
                Notes = notes.Length > 0 ? notes : null,
                Due = Due(),
                Reminder = at is null ? null : new TaskReminder { At = at },
                Importance = string.IsNullOrEmpty(Importance.Value) ? TaskImportance.Normal : Importance,
            };
        }

        /// <summary>
        /// Patch: task.update's input: only what changed from
        /// <paramref name="orig"/> (the form of the task as it was opened, or
        /// as the server has it after a conflict). Empty: nothing changed.
        /// </summary>
        public TaskInput Patch(Form orig, DateTimeOffset now, Cal.Env env)
        {
            ArgumentNullException.ThrowIfNull(orig);
            var title = Cal.TrimSpace(Title);
            var notes = Cal.TrimSpace(Notes);
            TaskDue? due = null;
            if (DueDate != orig.DueDate || DueTime != orig.DueTime || (DueTime.Length > 0 && DueZone != orig.DueZone))
            {
                due = Due() ?? new TaskDue();
            }
            var a = ReminderAt(now, env);
            var b = orig.ReminderAt(now, env);
            return new TaskInput
            {
                Title = title != Cal.TrimSpace(orig.Title) ? title : null,
                Notes = notes != Cal.TrimSpace(orig.Notes) ? notes : null,
                Due = due,
                Reminder = a != b ? new TaskReminder { At = a } : null,
                Importance = Importance != orig.Importance ? Importance : (TaskImportance?)null,
            };
        }
    }

    /// <summary>NewForm: an empty new task in <paramref name="list"/>.</summary>
    public static Form NewForm(TaskListId? list) => new() { ListId = list, Importance = TaskImportance.Normal };

    /// <summary>FormOf: the form of an existing task, its reminder matched to a choice when it is one (else kept).</summary>
    public static Form FormOf(TaskItem t, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(t);
        var f = new Form
        {
            ListId = t.ListId,
            Title = Board.CleanLine(t.Title, API.Limits.MaxTaskTitleBytes),
            Notes = CleanNotes(t.Notes),
            Importance = string.IsNullOrEmpty(t.Importance.Value) ? TaskImportance.Normal : t.Importance,
        };
        if (t.Due is { Date.Value.Length: > 0 } due)
        {
            f = f with { DueDate = due.Date, DueTime = due.Time ?? "", DueZone = due.TimeZone };
        }
        if (t.RemindAt is { } remind)
        {
            f = f with { Reminder = ReminderChoice.Kept, KeptReminder = remind };
            foreach (var c in ReminderChoices(f))
            {
                if (c is ReminderChoice.Kept or ReminderChoice.None)
                {
                    continue;
                }
                if (f.ReminderOf(c, now, env) is { } at && at == remind)
                {
                    f = f with { Reminder = c, KeptReminder = null };
                    break;
                }
            }
        }
        return f;
    }

    /// <summary>
    /// ReminderChoices: the Remind field's choices for the form's due date:
    /// None, then on the due day, the day before and at the due time (with a
    /// time), or tomorrow without a due date, and the kept reminder.
    /// </summary>
    public static IReadOnlyList<ReminderChoice> ReminderChoices(Form f)
    {
        ArgumentNullException.ThrowIfNull(f);
        var output = new List<ReminderChoice> { ReminderChoice.None };
        if (f.HasDueDate)
        {
            output.Add(ReminderChoice.DueDay);
            output.Add(ReminderChoice.DayBefore);
            if (f.DueTime.Length > 0)
            {
                output.Add(ReminderChoice.AtDueTime);
            }
        }
        else
        {
            output.Add(ReminderChoice.Tomorrow);
        }
        if (f.KeptReminder is not null)
        {
            output.Add(ReminderChoice.Kept);
        }
        return output;
    }

    /// <summary>ReminderChoiceTitle: a choice's text in the Remind field.</summary>
    public static string ReminderChoiceTitle(ReminderChoice c, Form f, DateTimeOffset now, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(f);
        ArgumentNullException.ThrowIfNull(env);
        var nine = Cal.Text.TimeText(Cal.Date(2000, 1, 1, ReminderHour, 0, env.Zone), env);
        return c switch
        {
            ReminderChoice.DueDay => L10n.T("On the due day at %s", nine),
            ReminderChoice.DayBefore => L10n.T("The day before at %s", nine),
            // TRANSLATORS: a choice of a task's Remind field: at its due time.
            ReminderChoice.AtDueTime => L10n.T("At the due time"),
            // TRANSLATORS: a choice of a task's Remind field; %s is a time.
            ReminderChoice.Tomorrow => L10n.T("Tomorrow at %s", nine),
            ReminderChoice.Kept => ReminderText(f.KeptReminder, f.Due(), now, env),
            _ => NoReminder,
        };
    }

    /// <summary>DueFieldText: the Due field's text, "Fri 18 Dec 2026", with the time; NoDueDate without one.</summary>
    public static string DueFieldText(Form f, Cal.Env env)
    {
        ArgumentNullException.ThrowIfNull(f);
        ArgumentNullException.ThrowIfNull(env);
        return ResolveDue(f.Due(), env.Zone) is { } r ? WithTime(YearDateText(r.Day, env), r, env) : NoDueDate;
    }

    /// <summary>Problem: something Save refuses.</summary>
    public enum Problem
    {
        /// <summary>No title.</summary>
        TitleRequired,

        /// <summary>The title is too long.</summary>
        TitleTooLong,

        /// <summary>The notes are too long.</summary>
        NotesTooLong,

        /// <summary>The due date is not valid.</summary>
        BadDate,

        /// <summary>The due time is not valid.</summary>
        BadTime,

        /// <summary>A time on a list that keeps the day only.</summary>
        TimeNotKept,

        /// <summary>No list, or one that cannot be written.</summary>
        NoList,
    }

    /// <summary>ProblemText: a problem's line under the form.</summary>
    public static string ProblemText(Problem p) => p switch
    {
        Problem.TitleTooLong => L10n.T("The title is too long."),
        Problem.NotesTooLong => L10n.T("The notes are too long."),
        Problem.BadDate => L10n.T("The due date is not valid."),
        Problem.BadTime => L10n.T("The due time is not valid."),
        Problem.TimeNotKept => L10n.T("This list keeps only the due day, not a time."),
        Problem.NoList => L10n.T("Choose a task list that can be changed."),
        _ => L10n.T("Enter a title."),
    };

    /// <summary>Validate: what Save would refuse for <paramref name="f"/> in <paramref name="lists"/>, in the order of the form's fields.</summary>
    public static IReadOnlyList<Problem> Validate(Form f, IReadOnlyList<TaskList>? lists)
    {
        ArgumentNullException.ThrowIfNull(f);
        var output = new List<Problem>();
        var title = Cal.TrimSpace(f.Title);
        if (title.Length == 0)
        {
            output.Add(Problem.TitleRequired);
        }
        else if (Encoding.UTF8.GetByteCount(title) > API.Limits.MaxTaskTitleBytes)
        {
            output.Add(Problem.TitleTooLong);
        }
        var l = ListOf(lists, f.ListId);
        if (l is null || l.ReadOnly || l.WellKnown?.Value == TaskListWellKnown.FlaggedEmails)
        {
            output.Add(Problem.NoList);
        }
        if (f.HasDueDate && Cal.ParseDate(f.DueDate, TimeZoneInfo.Utc) is null)
        {
            output.Add(Problem.BadDate);
        }
        if (f.DueTime.Length > 0)
        {
            if (ParseClock(f.DueTime) is null)
            {
                output.Add(Problem.BadTime);
            }
            else if (l is not null && !KeepsTime(l))
            {
                output.Add(Problem.TimeNotKept);
            }
        }
        if (Encoding.UTF8.GetByteCount(f.Notes) > API.Limits.MaxTaskNotesBytes)
        {
            output.Add(Problem.NotesTooLong);
        }
        return output;
    }

    /// <summary>EmptyPatch: a patch that changes nothing.</summary>
    public static bool EmptyPatch(TaskInput i)
    {
        ArgumentNullException.ThrowIfNull(i);
        return i.Title is null && i.Notes is null && i.Due is null && i.Reminder is null && i.Importance is null;
    }

    /// <summary>Field: the fields of the form the user may change (what a conflict keeps).</summary>
    [Flags]
    public enum Field
    {
        /// <summary>Nothing.</summary>
        None = 0,

        /// <summary>The title.</summary>
        Title = 1,

        /// <summary>The due date and time.</summary>
        Due = 2,

        /// <summary>The reminder.</summary>
        Reminder = 4,

        /// <summary>The importance.</summary>
        Importance = 8,

        /// <summary>The notes.</summary>
        Notes = 16,

        /// <summary>The message.</summary>
        Message = 32,
    }

    /// <summary>Merge: the form after a conflict: the server's task (<paramref name="server"/>) with the fields the user changed taken from <paramref name="mine"/>.</summary>
    public static Form Merge(Form server, Form mine, Field changed)
    {
        ArgumentNullException.ThrowIfNull(server);
        ArgumentNullException.ThrowIfNull(mine);
        var output = server;
        if (changed.HasFlag(Field.Title))
        {
            output = output with { Title = mine.Title };
        }
        if (changed.HasFlag(Field.Due))
        {
            output = output with { DueDate = mine.DueDate, DueTime = mine.DueTime, DueZone = mine.DueZone };
        }
        if (changed.HasFlag(Field.Reminder))
        {
            output = output with { Reminder = mine.Reminder, KeptReminder = mine.KeptReminder };
        }
        if (changed.HasFlag(Field.Importance))
        {
            output = output with { Importance = mine.Importance };
        }
        if (changed.HasFlag(Field.Notes))
        {
            output = output with { Notes = mine.Notes };
        }
        return (output with { Message = mine.Message, MessageSubject = mine.MessageSubject, Case = mine.Case }).FitReminder();
    }

    /// <summary>ListChoices: the List field's choices: a new task any writable list, an existing one only its own.</summary>
    public static IReadOnlyList<TaskList> ListChoices(Form f, IReadOnlyList<TaskList>? lists, bool editing)
    {
        ArgumentNullException.ThrowIfNull(f);
        if (editing)
        {
            return ListOf(lists, f.ListId) is { } l ? [l] : [];
        }
        return WritableLists(lists);
    }

    /// <summary>RepeatFieldNote: the editor's line under a read-only Repeat field.</summary>
    public static string RepeatFieldNote => L10n.T("Repetition can be set only where the task list lives.");

    /// <summary>CloseQuestion: what closing the editor with changes asks: Save, Discard or Cancel.</summary>
    public static Cal.Question CloseQuestion(bool editing) => new()
    {
        Heading = editing ? L10n.T("Save the Changes to This Task?") : L10n.T("Save the New Task?"),
        Body = L10n.T("If you don’t save, your changes are lost."),
        Confirm = L10n.T("Save"),
        Alternative = L10n.T("Discard"),
    };

    /// <summary>DeleteQuestion: what deleting <paramref name="t"/> asks: from the local list it goes from this computer, from a server's list from there too.</summary>
    public static Cal.Question DeleteQuestion(TaskItem t, IReadOnlyList<TaskList>? lists)
    {
        ArgumentNullException.ThrowIfNull(t);
        var l = ListOf(lists, t.ListId);
        return new Cal.Question
        {
            // TRANSLATORS: the question before a task is deleted; %s is its title.
            Heading = L10n.T("Delete “%s”?", CleanTitle(t.Title)),
            Confirm = L10n.T("Delete"),
            Body = l is not null && !IsLocal(l)
                // TRANSLATORS: the question before a task is deleted; %s is its list,
                // e.g. "Tasks (M365)".
                ? L10n.T("The task will be deleted from %s for every app that shows it.", ListWithCapsule(l))
                : L10n.T("The task will be deleted from this computer."),
        };
    }
}
