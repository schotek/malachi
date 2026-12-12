// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiCore/API/AssistantEventsAPI.swift; Go:
// backend/pkg/api/assistant_events.go; contract: docs/api.md §4.18, §5
// (notify.eventProposalChanged); design:
// docs/plans/assistant-event-proposals.md.
//
// Events an assistant proposed: the panel's model offers events through
// the bridge (propose_event); the daemon checks and keeps the proposal in
// memory, the panel shows it as a card from this data, and the events are
// created only when the user adds them. A proposal has no attendees, video
// call or attachments. Every string is plain text the daemon cleaned and
// is shown as plain text only (TextBlock.Text).

using System;
using System.Collections.Generic;
using System.Text.Json.Serialization;

namespace Malachi.Core.Api;

/// <summary>api.EventProposalItemState: where an item of a proposal stands.</summary>
[JsonConverter(typeof(StringWireValueConverter<EventProposalItemState>))]
public readonly record struct EventProposalItemState(string Value) : IWireEnumeration<EventProposalItemState>
{
    /// <summary>Waits for the user.</summary>
    public const string Pending = "pending";

    /// <summary>Accepted; event.create is running.</summary>
    public const string Creating = "creating";

    /// <summary>The event exists (<see cref="EventProposalItem.EventId"/>).</summary>
    public const string Created = "created";

    /// <summary>The user made it in the event editor instead.</summary>
    public const string Edited = "edited";

    /// <summary>The create failed (<see cref="EventProposalItem.Error"/>); it may be accepted again.</summary>
    public const string Failed = "failed";

    /// <summary>The user dismissed it.</summary>
    public const string Dismissed = "dismissed";

    /// <summary>The user can still act on the item.</summary>
    public bool IsOpen => Value is Pending or Failed;

    /// <summary>The value of a wire string.</summary>
    public static implicit operator EventProposalItemState(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>api.EventProposalAction: what <c>assistant.eventProposalResolve</c> does.</summary>
[JsonConverter(typeof(StringWireValueConverter<EventProposalAction>))]
public readonly record struct EventProposalAction(string Value) : IWireEnumeration<EventProposalAction>
{
    /// <summary>Create the events.</summary>
    public const string Accept = "accept";

    /// <summary>Drop them.</summary>
    public const string Dismiss = "dismiss";

    /// <summary>The user made them in the event editor.</summary>
    public const string Edited = "edited";

    /// <summary>The value of a wire string.</summary>
    public static implicit operator EventProposalAction(string value) => new(value);

    /// <summary>The wire string.</summary>
    public override string ToString() => Value ?? "";
}

/// <summary>
/// api.EventProposalOccurrence: one instance of an item, timed (Start, End
/// in UTC) or all-day (StartDate, EndDate exclusive).
/// </summary>
public sealed record EventProposalOccurrence
{
    /// <summary>A timed instance's start.</summary>
    [JsonPropertyName("start")]
    public DateTimeOffset? Start { get; init; }

    /// <summary>A timed instance's end.</summary>
    [JsonPropertyName("end")]
    public DateTimeOffset? End { get; init; }

    /// <summary>An all-day instance's first day.</summary>
    [JsonPropertyName("startDate")]
    public CalendarDate? StartDate { get; init; }

    /// <summary>An all-day instance's day after its last.</summary>
    [JsonPropertyName("endDate")]
    public CalendarDate? EndDate { get; init; }
}

/// <summary>api.EventProposalError: why an item failed, event.create's code and technical English message.</summary>
public sealed record EventProposalError
{
    /// <summary>The error's code.</summary>
    [JsonPropertyName("code")]
    public ErrorCode Code { get; init; }

    /// <summary>The technical English message (never shown as it is).</summary>
    [JsonPropertyName("message")]
    public string Message { get; init; } = "";
}

/// <summary>
/// api.EventProposalItem: one event of a proposal; Event as event.create
/// would take it, its texts cleaned; Occurrences are its instances after
/// the excluded dates, at most <see cref="API.Limits.MaxEventProposalOccurrences"/>.
/// </summary>
public sealed record EventProposalItem
{
    /// <summary>The event.</summary>
    [JsonPropertyName("event")]
    public required EventInput Event { get; init; }

    /// <summary>Its instances.</summary>
    [JsonPropertyName("occurrences")]
    [JsonConverter(typeof(NullAsEmptyListConverter<EventProposalOccurrence>))]
    public IReadOnlyList<EventProposalOccurrence> Occurrences { get; init => field = value ?? []; } = [];

    /// <summary>Where it stands.</summary>
    [JsonPropertyName("state")]
    public EventProposalItemState State { get; init; } = EventProposalItemState.Pending;

    /// <summary>Created: the event.</summary>
    [JsonPropertyName("eventId")]
    public CalendarEventId? EventId { get; init; }

    /// <summary>Created: excluded dates the server kept.</summary>
    [JsonPropertyName("excludedFailed")]
    public IReadOnlyList<CalendarDate>? ExcludedFailed { get; init; }

    /// <summary>Failed: why.</summary>
    [JsonPropertyName("error")]
    public EventProposalError? Error { get; init; }
}

/// <summary>api.EventProposal: 1 to <see cref="API.Limits.MaxEventProposalItems"/> events for one calendar.</summary>
public sealed record EventProposal
{
    /// <summary>The proposal ("ep_…").</summary>
    [JsonPropertyName("id")]
    public required string Id { get; init; }

    /// <summary>When the bridge stored it.</summary>
    [JsonPropertyName("createdAt")]
    public DateTimeOffset? CreatedAt { get; init; }

    /// <summary>When the daemon forgets it.</summary>
    [JsonPropertyName("expiresAt")]
    public DateTimeOffset? ExpiresAt { get; init; }

    /// <summary>The calendar the events go to.</summary>
    [JsonPropertyName("calendarId")]
    public required CalendarId CalendarId { get; init; }

    /// <summary>The assistant's sentence of what this is.</summary>
    [JsonPropertyName("note")]
    public string? Note { get; init; }

    /// <summary>The events.</summary>
    [JsonPropertyName("items")]
    [JsonConverter(typeof(NullAsEmptyListConverter<EventProposalItem>))]
    public IReadOnlyList<EventProposalItem> Items { get; init => field = value ?? []; } = [];
}

/// <summary>The params of <c>assistant.eventPropose</c> (the bridge's; clients do not call it).</summary>
public sealed record AssistantEventProposeParams
{
    /// <summary>The calendar; null: the default one.</summary>
    [JsonPropertyName("calendarId")]
    public CalendarId? CalendarId { get; init; }

    /// <summary>The assistant's sentence.</summary>
    [JsonPropertyName("note")]
    public string? Note { get; init; }

    /// <summary>The events.</summary>
    [JsonPropertyName("items")]
    public required IReadOnlyList<EventInput> Items { get; init; }
}

/// <summary>The result of <c>assistant.eventPropose</c>.</summary>
public sealed record AssistantEventProposeResult
{
    /// <summary>The stored proposal.</summary>
    [JsonPropertyName("proposal")]
    public required EventProposal Proposal { get; init; }
}

/// <summary>The params of <c>assistant.eventProposalGet</c>.</summary>
public sealed record AssistantEventProposalGetParams
{
    /// <summary>The proposal.</summary>
    [JsonPropertyName("id")]
    public required string Id { get; init; }
}

/// <summary>The result of <c>assistant.eventProposalGet</c>.</summary>
public sealed record AssistantEventProposalGetResult
{
    /// <summary>The proposal.</summary>
    [JsonPropertyName("proposal")]
    public required EventProposal Proposal { get; init; }
}

/// <summary>
/// The params of <c>assistant.eventProposalResolve</c>: Items are indexes
/// (null: every item the action applies to); CalendarId, with accept, is the
/// calendar the user chose on the card.
/// </summary>
public sealed record AssistantEventProposalResolveParams
{
    /// <summary>The proposal.</summary>
    [JsonPropertyName("id")]
    public required string Id { get; init; }

    /// <summary>What to do.</summary>
    [JsonPropertyName("action")]
    public required EventProposalAction Action { get; init; }

    /// <summary>The items it applies to; null: all.</summary>
    [JsonPropertyName("items")]
    public IReadOnlyList<int>? Items { get; init; }

    /// <summary>With accept: the calendar chosen on the card.</summary>
    [JsonPropertyName("calendarId")]
    public CalendarId? CalendarId { get; init; }
}

/// <summary>The result of <c>assistant.eventProposalResolve</c>.</summary>
public sealed record AssistantEventProposalResolveResult
{
    /// <summary>The proposal after it.</summary>
    [JsonPropertyName("proposal")]
    public required EventProposal Proposal { get; init; }
}

/// <summary>api.EventProposalChangedNotification: the proposal's items changed state.</summary>
public sealed record EventProposalChangedNotification
{
    /// <summary>The proposal.</summary>
    [JsonPropertyName("id")]
    public string Id { get; init; } = "";
}
