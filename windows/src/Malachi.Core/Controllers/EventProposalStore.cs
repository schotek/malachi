// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiCore/Controllers/EventProposalStore.swift; GTK:
// ui/internal/assistantpanel/event_proposals.go (EventProposalStore).
//
// The application's copy of the event proposals its panels show
// (docs/api.md §4.18, docs/plans/assistant-event-proposals.md). A card in a
// panel's transcript (EventProposalContent) names a proposal by id; the
// store reads it from the daemon when a card first shows (Proposal), again
// on notify.eventProposalChanged (Changed), and sends the user's Add,
// Dismiss and the editor's save. One per application, so two windows show
// the same state. Each proposal has its own generation: an older answer
// that ends after a newer call is dropped.
//
// Windows: Swift's completion closures are the awaited RpcError (null after
// the daemon answered; also when some events failed, whose items say why);
// a failure of the transport is an error of code unavailable and the store
// reads the proposal again rather than guess. Create it, and call it, on the
// UI thread.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Malachi.Core.Api;
using Malachi.Core.Controllers.Infrastructure;
using Malachi.Core.Transport;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace Malachi.Core.Controllers;

/// <summary>Where a card's proposal stands in the store (Swift <c>EventProposalStore.Phase</c>).</summary>
public enum EventProposalPhase
{
    /// <summary>Not read yet.</summary>
    Loading,

    /// <summary><see cref="EventProposalStore.Proposal"/> holds it.</summary>
    Ready,

    /// <summary>The daemon has no such proposal (it expired, the daemon restarted, an older daemon).</summary>
    Missing,
}

/// <summary>The application's event proposals (Swift <c>EventProposalStore</c>).</summary>
public sealed partial class EventProposalStore : IDisposable
{
    private readonly RpcClient client;
    private readonly ControllerScope scope;
    private readonly ILogger logger;
    private readonly Dictionary<string, Entry> entries = [];

    private sealed class Entry
    {
        public EventProposalPhase Phase { get; set; } = EventProposalPhase.Loading;

        public EventProposal? Proposal { get; set; }

        // The user's choice on the card (null: the proposal's).
        public CalendarId? Calendar { get; set; }

        public int Generation { get; set; }

        public bool Reading { get; set; }
    }

    /// <summary>A store over <paramref name="client"/>, on the calling (UI) thread; nothing is read yet.</summary>
    /// <param name="client">The daemon.</param>
    /// <param name="logger">Receives method names and error codes, never a proposal.</param>
    /// <param name="pending">Counts the store's background work; one of its own when null.</param>
    public EventProposalStore(RpcClient client, ILogger<EventProposalStore>? logger = null, PendingWork? pending = null)
    {
        ArgumentNullException.ThrowIfNull(client);
        this.client = client;
        this.logger = (ILogger?)logger ?? NullLogger.Instance;
        scope = new ControllerScope(pending);
    }

    /// <summary>A proposal changed (read, resolved, its calendar chosen); the argument is its id.</summary>
    public event EventHandler<string>? Changed;

    /// <summary>
    /// The proposal with <paramref name="id"/> and its phase; one the store
    /// has not read yet is read now (Loading until it arrives).
    /// </summary>
    public (EventProposal? Proposal, EventProposalPhase Phase) Proposal(string id)
    {
        ArgumentNullException.ThrowIfNull(id);
        scope.VerifyAccess();
        var e = EntryOf(id);
        if (e.Phase == EventProposalPhase.Loading && !e.Reading)
        {
            Read(id);
        }
        return (e.Proposal, e.Phase);
    }

    /// <summary>The calendar the card shows chosen: the user's choice, else the proposal's.</summary>
    public CalendarId? Calendar(string id) =>
        entries.TryGetValue(id, out var e) ? e.Calendar ?? e.Proposal?.CalendarId : null;

    /// <summary>The card's calendar choice.</summary>
    public void SetCalendar(string id, CalendarId calendar)
    {
        scope.VerifyAccess();
        if (Calendar(id) == calendar)
        {
            return;
        }
        EntryOf(id).Calendar = calendar;
        Raise(id);
    }

    /// <summary>notify.eventProposalChanged: a proposal the store holds is read again.</summary>
    public void OnChanged(string id)
    {
        scope.VerifyAccess();
        if (entries.TryGetValue(id, out var e) && e.Phase != EventProposalPhase.Missing)
        {
            Read(id);
        }
    }

    /// <summary>
    /// The card's Add: the open items (all, or those of <paramref name="items"/>)
    /// go into the chosen calendar. They show Adding… at once; the result is
    /// the daemon's error, null also when some events failed (their items
    /// say why).
    /// </summary>
    public async Task<RpcError?> AddAsync(string id, IReadOnlyList<int>? items = null)
    {
        scope.VerifyAccess();
        if (!entries.TryGetValue(id, out var e) || e.Proposal is not { } p)
        {
            return null;
        }
        var n = 0;
        var marked = new List<EventProposalItem>(p.Items.Count);
        for (var i = 0; i < p.Items.Count; i++)
        {
            var it = p.Items[i];
            if ((items is null || items.Contains(i)) && it.State.IsOpen)
            {
                n++;
                it = it with { State = EventProposalItemState.Creating, Error = null };
            }
            marked.Add(it);
        }
        if (n == 0)
        {
            return null;
        }
        e.Proposal = p with { Items = marked };
        Raise(id);
        return await ResolveAsync(id, new AssistantEventProposalResolveParams
        {
            Id = id,
            Action = EventProposalAction.Accept,
            Items = items,
            CalendarId = Calendar(id),
        });
    }

    /// <summary>The card's Dismiss: every open item goes.</summary>
    public Task<RpcError?> DismissAsync(string id) =>
        ResolveAsync(id, new AssistantEventProposalResolveParams { Id = id, Action = EventProposalAction.Dismiss });

    /// <summary>Item <paramref name="index"/> was created in the event editor opened from the card's Edit….</summary>
    public Task<RpcError?> EditedAsync(string id, int index) =>
        ResolveAsync(id, new AssistantEventProposalResolveParams { Id = id, Action = EventProposalAction.Edited, Items = [index] });

    /// <summary>Stops reporting; answers on their way are dropped.</summary>
    public void Dispose() => scope.Close();

    private Entry EntryOf(string id)
    {
        if (!entries.TryGetValue(id, out var e))
        {
            e = new Entry();
            entries[id] = e;
        }
        return e;
    }

    private void Read(string id)
    {
        if (scope.IsClosed)
        {
            return;
        }
        var e = EntryOf(id);
        var my = ++e.Generation;
        e.Reading = true;
        scope.Run(async _ => await ReadAsync(id, my));
    }

    private async Task ReadAsync(string id, int my)
    {
        EventProposal? proposal = null;
        Exception? error = null;
        try
        {
            proposal = (await client.CallAsync(API.AssistantEventProposalGet, new AssistantEventProposalGetParams { Id = id }, scope.Lifetime)).Proposal;
        }
        catch (Exception x) when (x is RpcException or RpcClientException or OperationCanceledException or TimeoutException)
        {
            error = x;
        }
        if (scope.IsClosed || !entries.TryGetValue(id, out var e) || e.Generation != my)
        {
            return;
        }
        e.Reading = false;
        if (proposal is not null)
        {
            e.Phase = EventProposalPhase.Ready;
            e.Proposal = proposal;
        }
        else if (Gone(error))
        {
            e.Phase = EventProposalPhase.Missing;
        }
        else
        {
            // A transient failure keeps what was read; a card still loading
            // tries again when it is drawn next.
            LogFailure(API.AssistantEventProposalGet.Name, error);
            return;
        }
        Raise(id);
    }

    private async Task<RpcError?> ResolveAsync(string id, AssistantEventProposalResolveParams p)
    {
        scope.VerifyAccess();
        var e = EntryOf(id);
        var my = ++e.Generation;
        try
        {
            var r = await client.CallAsync(API.AssistantEventProposalResolve, p, CancellationToken.None);
            if (!scope.IsClosed && e.Generation == my)
            {
                e.Phase = EventProposalPhase.Ready;
                e.Proposal = r.Proposal;
                Raise(id);
            }
            return null;
        }
        catch (Exception x) when (x is RpcException or RpcClientException or OperationCanceledException or TimeoutException)
        {
            LogFailure(API.AssistantEventProposalResolve.Name, x);
            if (!scope.IsClosed)
            {
                if (Gone(x))
                {
                    e.Phase = EventProposalPhase.Missing;
                    Raise(id);
                }
                else
                {
                    // The daemon's state is unknown (a timeout, a lost
                    // connection): read it again rather than guess.
                    Read(id);
                }
            }
            return x is RpcException rx ? rx.Error : new RpcError { Code = ErrorCode.Unavailable };
        }
    }

    private void Raise(string id) => scope.Guard(() => Changed?.Invoke(this, id));

    /// <summary>The error of a proposal the daemon does not have, or of a daemon without proposals.</summary>
    internal static bool Gone(Exception? e) =>
        e is RpcException { Error.Code.Value: ErrorCode.EventProposalNotFound or ErrorCode.MethodNotFound or ErrorCode.NotImplemented };

    private void LogFailure(string method, Exception? e)
    {
        if (logger.IsEnabled(LogLevel.Information))
        {
            LogCallFailed(logger, method, e is RpcException r ? r.Error.Code.Value : 0);
        }
    }

    [LoggerMessage(Level = LogLevel.Information, Message = "{Method} failed (code {Code})")]
    private static partial void LogCallFailed(ILogger logger, string method, int code);
}
