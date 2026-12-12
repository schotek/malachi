// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiCore/Calendar/CalendarProposal.swift
// (Cal.proposalCard, ProposalCard, ProposalItemView, exceptText,
// proposalEdit, proposalExpired, excludedDatesLabel); Go:
// ui/internal/calendar/proposal.go (ProposalCardOf). The card of events the
// assistant proposed (docs/plans/assistant-event-proposals.md §5), from the
// daemon's proposal (assistant.eventProposalGet), never from the model's
// words: every event with its time, rule, left-out days and place, the
// dates under a disclosure, and per event whether it was added.

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.I18n;

namespace Malachi.Core.Calendars;

public static partial class Cal
{
    /// <summary>proposal.go ProposalDatesShown: the dates the disclosure lists before "and %d more".</summary>
    public const int ProposalDatesShown = 50;

    /// <summary>proposal.go ProposalCard: the whole card.</summary>
    public sealed record ProposalCard
    {
        /// <summary>Heads the card.</summary>
        public string Title { get; init; } = "";

        /// <summary>The assistant's sentence of what this is ("" none).</summary>
        public string Note { get; init; } = "";

        /// <summary>Heads the calendar choice ("Calendar:").</summary>
        public string CalendarLabel { get; init; } = "";

        /// <summary>The events.</summary>
        public IReadOnlyList<ProposalItemView> Items { get; init; } = [];

        /// <summary>The primary button ("Add to Calendar", "Add 2 Events").</summary>
        public string Add { get; init; } = "";

        /// <summary>An open item and nothing being added.</summary>
        public bool CanAdd { get; init; }

        /// <summary>The other button.</summary>
        public string Dismiss { get; init; } = "";

        /// <summary>As <see cref="CanAdd"/>.</summary>
        public bool CanDismiss { get; init; }

        /// <summary>Events are being added; the card shows a progress ring.</summary>
        public bool Busy { get; init; }

        /// <summary>The line of a card with nothing open, "" while something is.</summary>
        public string Status { get; init; } = "";

        /// <summary>Show in Calendar of a card with an added event ("" none).</summary>
        public string ShowInCalendar { get; init; } = "";

        /// <summary>Value equality over the items too (a record compares lists by reference).</summary>
        public bool SameAs(ProposalCard? other) =>
            other is not null && Title == other.Title && Note == other.Note && CalendarLabel == other.CalendarLabel &&
            Add == other.Add && CanAdd == other.CanAdd && Dismiss == other.Dismiss && CanDismiss == other.CanDismiss &&
            Busy == other.Busy && Status == other.Status && ShowInCalendar == other.ShowInCalendar &&
            Items.Count == other.Items.Count && Items.Zip(other.Items).All(p => p.First.SameAs(p.Second));
    }

    /// <summary>proposal.go ProposalItemView: one event of the card.</summary>
    public sealed record ProposalItemView
    {
        /// <summary>The item's index in the proposal.</summary>
        public int Index { get; init; }

        /// <summary>The title (Untitled Event when empty).</summary>
        public string Title { get; init; } = "";

        /// <summary>The first date and time.</summary>
        public string When { get; init; } = "";

        /// <summary>The rule, "" for a single event.</summary>
        public string Repeat { get; init; } = "";

        /// <summary>"Except 16 February 2027", "" none.</summary>
        public string Except { get; init; } = "";

        /// <summary>The place.</summary>
        public string Location { get; init; } = "";

        /// <summary>The alerts, "" for the default alert.</summary>
        public string Alerts { get; init; } = "";

        /// <summary>The disclosure's title ("12 dates"), "" for one date.</summary>
        public string Dates { get; init; } = "";

        /// <summary>The disclosure's rows, at most <see cref="ProposalDatesShown"/>.</summary>
        public IReadOnlyList<string> DateList { get; init; } = [];

        /// <summary>"and 3 more", "" when all show.</summary>
        public string More { get; init; } = "";

        /// <summary>The item's line after the user acted, "" while pending.</summary>
        public string State { get; init; } = "";

        /// <summary><see cref="State"/> is an error.</summary>
        public bool Failed { get; init; }

        /// <summary>Left-out days the server kept, "" none.</summary>
        public string Warning { get; init; } = "";

        /// <summary>Edit… is offered.</summary>
        public bool CanEdit { get; init; }

        /// <summary>The added event.</summary>
        public CalendarEventId? EventId { get; init; }

        /// <summary>Value equality over the date list too.</summary>
        public bool SameAs(ProposalItemView? other) =>
            other is not null && this with { DateList = [] } == other with { DateList = [] } && DateList.SequenceEqual(other.DateList);
    }

    /// <summary>proposal.go ProposalEdit: the item's Edit… button.</summary>
    // TRANSLATORS: A button on an event the assistant proposed: open it in the New Event window to change it before adding it.
    public static string ProposalEdit => L10n.T("Edit…");

    /// <summary>proposal.go ProposalExpired: the card of a proposal the daemon no longer has.</summary>
    public static string ProposalExpired => L10n.T("This proposal is no longer available. Ask the assistant again.");

    /// <summary>proposal.go ExcludedDatesLabel: the editor's row of left-out days.</summary>
    public static string ExcludedDatesLabel => L10n.T("Except");

    /// <summary>proposal.go ExceptText: "Except 16 February 2027 and 23 February 2027", "" for none.</summary>
    public static string ExceptText(IReadOnlyList<CalendarDate>? dates, Env env)
    {
        ArgumentNullException.ThrowIfNull(env);
        var days = DatesText(dates, env);
        return days.Length == 0 ? "" : L10n.T("Except %s", days);
    }

    // proposal.go datesText: unreadable dates are left out.
    private static string DatesText(IReadOnlyList<CalendarDate>? dates, Env env)
    {
        var days = new List<string>();
        foreach (var d in dates ?? [])
        {
            if (ParseDate(d, env.Zone) is { } t)
            {
                days.Add(Text.DayMonthYearText(t, env));
            }
        }
        return ListText(days);
    }

    /// <summary>proposal.go ProposalCardOf: the card of <paramref name="p"/> in env's zone.</summary>
    public static ProposalCard ProposalCardOf(EventProposal p, Env env)
    {
        ArgumentNullException.ThrowIfNull(p);
        ArgumentNullException.ThrowIfNull(env);
        int open = 0, added = 0, edited = 0;
        var busy = false;
        var items = new List<ProposalItemView>();
        for (var i = 0; i < p.Items.Count; i++)
        {
            var it = p.Items[i];
            switch (it.State.Value)
            {
                case EventProposalItemState.Pending or EventProposalItemState.Failed:
                    open++;
                    break;
                case EventProposalItemState.Creating:
                    busy = true;
                    break;
                case EventProposalItemState.Created:
                    added++;
                    break;
                case EventProposalItemState.Edited:
                    edited++;
                    break;
            }
            items.Add(ProposalItem(i, it, env));
        }
        if (busy)
        {
            items = [.. items.Select(v => v with { CanEdit = false })];
        }
        var status = "";
        if (open == 0 && !busy)
        {
            status = added > 0 ? L10n.T("Added to your calendar.")
                : edited > 0 ? L10n.T("Created in the event editor.")
                : L10n.T("Dismissed.");
        }
        return new ProposalCard
        {
            Title = L10n.T("The assistant suggests adding to your calendar:"),
            Note = Board.CleanLine(p.Note, API.Limits.MaxEventProposalNote * 4),
            CalendarLabel = L10n.T("Calendar:"),
            Items = items,
            Add = open <= 1 ? L10n.T("Add to Calendar") : L10n.N("Add %d Event", "Add %d Events", open),
            CanAdd = open > 0 && !busy,
            Dismiss = L10n.T("Dismiss"),
            CanDismiss = open > 0 && !busy,
            Busy = busy,
            Status = status,
            ShowInCalendar = added > 0 ? Cal.ShowInCalendar : "",
        };
    }

    private static ProposalItemView ProposalItem(int i, EventProposalItem it, Env env)
    {
        var e = it.Event;
        var starts = new List<DateTimeOffset>();
        var when = "";
        foreach (var o in it.Occurrences)
        {
            var occ = new Occurrence
            {
                AccountId = new AccountId(""),
                Title = "",
                Start = o.Start,
                End = o.End,
                StartDate = o.StartDate,
                EndDate = o.EndDate,
                AllDay = e.AllDay,
                Status = EventStatus.Confirmed,
                ShowAs = ShowAs.Busy,
            };
            if (Span(occ, env.Zone) is not { } span)
            {
                continue;
            }
            if (starts.Count == 0)
            {
                when = TimeLine(occ, env);
            }
            starts.Add(span.Start);
        }
        var alerts = "";
        if (e.Alerts is { } list)
        {
            alerts = list.Count == 0 ? AlertTitle(-1) : ListText([.. list.Select(m => AlertTitleFor(m, e.AllDay))]);
        }
        var dates = "";
        IReadOnlyList<string> dateList = [];
        var more = "";
        if (starts.Count > 1)
        {
            dates = L10n.N("%d date", "%d dates", starts.Count);
            dateList = [.. starts.Take(ProposalDatesShown).Select(s => Text.LongDateText(s, env))];
            if (starts.Count > ProposalDatesShown)
            {
                more = Board.Text.AndMore(starts.Count - ProposalDatesShown);
            }
        }
        string state = "", warning = "";
        bool canEdit = false, failed = false;
        switch (it.State.Value)
        {
            case EventProposalItemState.Pending:
                canEdit = true;
                break;
            case EventProposalItemState.Creating:
                state = L10n.T("Adding…");
                break;
            case EventProposalItemState.Created:
                state = L10n.T("Added");
                var days = DatesText(it.ExcludedFailed, env);
                if (days.Length > 0)
                {
                    warning = L10n.T("These left-out days stayed in the calendar; remove them there: %s", days);
                }
                break;
            case EventProposalItemState.Edited:
                state = L10n.T("Created in the event editor");
                break;
            case EventProposalItemState.Dismissed:
                state = L10n.T("Dismissed");
                break;
            case EventProposalItemState.Failed:
                canEdit = true;
                failed = true;
                state = L10n.T("Not added: %s", ProposalError(it.Error));
                break;
        }
        return new ProposalItemView
        {
            Index = i,
            Title = CleanTitle(e.Title),
            When = when,
            Repeat = e.Recurrence is { } r && starts.Count > 0 ? RecurrenceText(r, starts[0], env) : "",
            Except = ExceptText(e.ExcludedDates, env),
            Location = CleanLine(e.Location),
            Alerts = alerts,
            Dates = dates,
            DateList = dateList,
            More = more,
            State = state,
            Failed = failed,
            Warning = warning,
            CanEdit = canEdit,
            EventId = it.EventId,
        };
    }

    private static string ProposalError(EventProposalError? e) =>
        (e is not null ? Text.ErrorText(e.Code) : null) ?? L10n.T("The calendar server refused it.");
}
