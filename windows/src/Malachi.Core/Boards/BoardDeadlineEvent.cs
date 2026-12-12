// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiCore/Board/BoardDeadlineEvent.swift; GTK:
// ui/internal/board/deadline_event.go (DeadlineEventMinutes,
// DeadlineOffered, DeadlineLinked, DeadlineEvent, deadlineNotes,
// DeadlineCalendar, AddToCalendar, AddDeadlineToCalendar, InCalendar,
// DeadlineNotesHeading).
//
// A deadline the assistant found in a case, put into the calendar on the
// user's request: Add to Calendar… opens the New Event window filled by
// DeadlineEvent; saving it creates the event (event.create) and the client
// links it to the case (IBoardSource.LinkEvent, board.linkEvent). Nothing
// is ever created without that window being saved
// (docs/plans/board-deadline-calendar.md). Swift's Calendar is a culture
// and a time zone, as in BoardView.cs; the date of the message is the
// detail's (Format.FormatDateTime).

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Calendars;
using Malachi.Core.I18n;
using DateFormat = Malachi.Core.Text.Format;

namespace Malachi.Core.Boards;

public static partial class Board
{
    /// <summary>How long the event of a deadline with a time is: it ends at the deadline.</summary>
    public const int DeadlineEventMinutes = 30;

    /// <summary>How long the event of a time something begins at (<see cref="Annotation.DueStarts"/>) is: it starts then.</summary>
    public const int DeadlineStartEventMinutes = 60;

    /// <summary>
    /// Whether case <paramref name="c"/> offers Add to Calendar… for its
    /// deadline: its annotation counts and has one, no event is linked to it
    /// yet, and the case is not done. A deadline in the past is offered too.
    /// </summary>
    public static bool DeadlineOffered(Case c, bool annotated)
    {
        ArgumentNullException.ThrowIfNull(c);
        return AnnotationOf(c, annotated) is { Due: not null, DueEvent: null } && !c.Visibility.IsDone;
    }

    /// <summary>The event made of the case's deadline; null when none (or the notes do not count).</summary>
    public static CalendarEventId? DeadlineLinked(Case c, bool annotated)
    {
        ArgumentNullException.ThrowIfNull(c);
        return AnnotationOf(c, annotated) is { Due: not null } a ? a.DueEvent : null;
    }

    /// <summary>
    /// The New Event window's content for the case's deadline (null when it
    /// has none that counts): the case's title; a day is an all-day event on
    /// it, a time an event of <see cref="DeadlineEventMinutes"/> ending at it
    /// in <paramref name="timeZone"/> (the local zone when null), the time
    /// an event begins (<see cref="Annotation.DueStarts"/>) one of
    /// <see cref="DeadlineStartEventMinutes"/> starting at it; the
    /// calendar's default alert; no attendees. The notes, plain text, say
    /// where it comes from: the board, the quoted sentence, the person and
    /// the date of the message (in <paramref name="culture"/>).
    /// </summary>
    public static EventInput? DeadlineEvent(Case c, bool annotated, CultureInfo? culture = null, TimeZoneInfo? timeZone = null)
    {
        ArgumentNullException.ThrowIfNull(c);
        if (AnnotationOf(c, annotated) is not { Due: { } due } a)
        {
            return null;
        }
        var zone = timeZone ?? TimeZoneInfo.Local;
        var title = CleanLine(a.Title, Cap.Title);
        if (title.Length == 0)
        {
            title = CleanLine(c.Subject, Cap.Title);
            if (title.Length == 0)
            {
                title = L10n.T("(No subject)");
            }
        }
        title = CleanLine(title, API.Limits.MaxEventTitleBytes);
        var notes = DeadlineNotes(c, a, culture ?? CultureInfo.CurrentCulture, zone);
        if (a.DueAllDay)
        {
            var day = due.UtcDateTime.Date;
            return new EventInput
            {
                Title = title,
                AllDay = true,
                StartDate = new CalendarDate(DayString(day)),
                EndDate = new CalendarDate(DayString(day.AddDays(1))),
                Notes = notes,
            };
        }
        var at = TimeZoneInfo.ConvertTime(due, zone);
        var (start, end) = a.DueStarts
            ? (at, at.AddMinutes(DeadlineStartEventMinutes))
            : (at.AddMinutes(-DeadlineEventMinutes), at);
        return new EventInput
        {
            Title = title,
            AllDay = false,
            Start = new LocalDateTime(LocalString(start)),
            End = new LocalDateTime(LocalString(end)),
            TimeZone = new TimeZoneName(Cal.IanaZoneName(zone)),
            Notes = notes,
        };
    }

    /// <summary>
    /// The calendar a deadline's event goes to: the first of
    /// <paramref name="writable"/> (the writable calendars of the enabled
    /// accounts, each account's default first) that belongs to the case's
    /// <paramref name="account"/>, else null (the window's own choice: the
    /// first writable).
    /// </summary>
    public static CalendarId? DeadlineCalendar(IReadOnlyList<Api.Calendar> writable, AccountId account)
    {
        ArgumentNullException.ThrowIfNull(writable);
        return writable.FirstOrDefault(k => k.AccountId == account)?.Id;
    }

    // The event's notes: the heading, the quote, and the message's person
    // and date (the case's person when the conversation is not loaded).
    private static string DeadlineNotes(Case c, Annotation a, CultureInfo culture, TimeZoneInfo zone)
    {
        var lines = new List<string> { Text.DeadlineNotesHeading };
        var quote = CleanLine(a.DueQuote, Cap.Quote);
        if (quote.Length > 0)
        {
            lines.Add(Text.Quoted(quote));
        }
        var person = CleanLine(c.Person, Cap.Person);
        var when = "";
        if (a.DueMessage is { } id && c.Messages?.FirstOrDefault(x => x.Id == id) is { } m)
        {
            person = CleanLine(m.From, Cap.Person);
            when = DateFormat.FormatDateTime(m.Date, culture, zone);
        }
        var line = Text.PersonAndTime(person, when);
        if (line.Length > 0)
        {
            lines.Add(line);
        }
        return string.Join("\n", lines);
    }

    private static string DayString(DateTime day) => day.ToString("yyyy-MM-dd", CultureInfo.InvariantCulture);

    private static string LocalString(DateTimeOffset t) => t.ToString("yyyy-MM-dd'T'HH:mm:ss", CultureInfo.InvariantCulture);

    public static partial class Text
    {
        /// <summary>The link at a case's deadline and the deadline row's button.</summary>
        public static string AddToCalendar => L10n.T("Add to Calendar…");

        /// <summary>The case's context menu item.</summary>
        public static string AddDeadlineToCalendar =>
            // TRANSLATORS: an item of a board case's context menu: opens New Event
            // filled with the deadline the assistant found in the case.
            L10n.T("Add Deadline to Calendar…");

        /// <summary>Marks a deadline the user made an event of.</summary>
        public static string InCalendar =>
            // TRANSLATORS: next to a deadline on the board: the user added it to
            // the calendar.
            L10n.T("In Calendar");

        /// <summary>The first line of the notes of an event made of a deadline.</summary>
        public static string DeadlineNotesHeading =>
            // TRANSLATORS: the first line of the notes of a calendar event made of
            // a deadline the assistant found on the board; the quoted sentence
            // follows.
            L10n.T("Deadline from the Malachi Mail board:");
    }
}
