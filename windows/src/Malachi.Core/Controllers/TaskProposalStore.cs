// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/assistantpanel/task_proposals.go (TaskProposalStore,
// ParseTaskProposalResult, taskProposalID, taskProposalGone); its model is
// EventProposalStore.cs, the port of the event proposals' store. No Swift
// counterpart yet (docs/plans/tasks.md §19: macOS follows).
//
// The application's copy of the task proposals its panels show (U17,
// docs/api.md §4.18): a card in a panel's transcript (TaskProposalContent)
// names a proposal by id; the store reads it from the daemon
// (assistant.taskProposalGet) when a card first shows, again on
// notify.taskProposalChanged, and sends the user's Add, Dismiss and the
// editor's save (assistant.taskProposalResolve). One per application. The
// phases are the event proposals' (EventProposalPhase).
//
// Windows: Go's done callbacks are the awaited RpcError (null after the
// daemon answered; also when some tasks failed, whose items say why); a
// failure of the transport is an error of code unavailable and the store
// reads the proposal again. An accept waits 15 s plus 30 s per task (Go
// taskProposalTimeout, taskProposalAddTimeout). Create it, and call it, on
// the UI thread.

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

/// <summary>The application's task proposals (Go <c>assistantpanel.TaskProposalStore</c>).</summary>
public sealed partial class TaskProposalStore : IDisposable
{
    // Go taskProposalTimeout and taskProposalAddTimeout.
    private static readonly TimeSpan ReadTimeout = TimeSpan.FromSeconds(15);
    private static readonly TimeSpan AddTimeout = TimeSpan.FromSeconds(30);

    // The first line of the bridge's propose_task result (mcpbridge
    // tools_tasks.go): "task proposal tp_… is pending: …".
    private const string Head = "task proposal ";
    private const string Tail = " is pending:";

    private readonly RpcClient client;
    private readonly ControllerScope scope;
    private readonly ILogger logger;
    private readonly Dictionary<string, Entry> entries = [];

    private sealed class Entry
    {
        public EventProposalPhase Phase { get; set; } = EventProposalPhase.Loading;

        public TaskProposal? Proposal { get; set; }

        // The user's choice on the card (null: the proposal's).
        public TaskListId? List { get; set; }

        public int Generation { get; set; }

        public bool Reading { get; set; }
    }

    /// <summary>A store over <paramref name="client"/>, on the calling (UI) thread; nothing is read yet.</summary>
    /// <param name="client">The daemon.</param>
    /// <param name="logger">Receives method names and error codes, never a proposal.</param>
    /// <param name="pending">Counts the store's background work; one of its own when null.</param>
    public TaskProposalStore(RpcClient client, ILogger<TaskProposalStore>? logger = null, PendingWork? pending = null)
    {
        ArgumentNullException.ThrowIfNull(client);
        this.client = client;
        this.logger = (ILogger?)logger ?? NullLogger.Instance;
        scope = new ControllerScope(pending);
    }

    /// <summary>A proposal changed (read, resolved, its list chosen); the argument is its id (Go <c>OnChange</c>).</summary>
    public event EventHandler<string>? Changed;

    /// <summary>
    /// ParseTaskProposalResult: the proposal id of a propose_task result the
    /// bridge wrote; null for anything else (a failed call's text, the
    /// model's words).
    /// </summary>
    public static string? ParseTaskProposalResult(string? text)
    {
        if (text is null)
        {
            return null;
        }
        var newline = text.IndexOf('\n', StringComparison.Ordinal);
        var line = newline < 0 ? text : text[..newline];
        if (!line.StartsWith(Head, StringComparison.Ordinal))
        {
            return null;
        }
        var rest = line[Head.Length..];
        var cut = rest.IndexOf(Tail, StringComparison.Ordinal);
        if (cut < 0)
        {
            return null;
        }
        var id = rest[..cut];
        var after = rest[(cut + Tail.Length)..];
        if (!IsProposalId(id) || (after.Length > 0 && after[0] != ' '))
        {
            return null;
        }
        return id;
    }

    // taskProposalID: 1 to 64 ASCII letters, digits, "_" or "-".
    private static bool IsProposalId(string s) =>
        s.Length is > 0 and <= 64 && s.All(c => c is (>= 'a' and <= 'z') or (>= 'A' and <= 'Z') or (>= '0' and <= '9') or '_' or '-');

    /// <summary>
    /// The proposal with <paramref name="id"/> and its phase; one the store
    /// has not read yet is read now (Loading until it arrives).
    /// </summary>
    public (TaskProposal? Proposal, EventProposalPhase Phase) Proposal(string id)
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

    /// <summary>The list the card shows chosen: the user's choice, else the proposal's (null before it was read).</summary>
    public TaskListId? List(string id) =>
        entries.TryGetValue(id, out var e) ? e.List ?? e.Proposal?.ListId : null;

    /// <summary>The card's list popup.</summary>
    public void SetList(string id, TaskListId list)
    {
        scope.VerifyAccess();
        if (List(id) == list)
        {
            return;
        }
        EntryOf(id).List = list;
        Raise(id);
    }

    /// <summary>notify.taskProposalChanged: a proposal the store holds is read again (Go <c>Changed</c>).</summary>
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
    /// go into the chosen list. They show Adding… at once; the result is the
    /// daemon's error, null also when some tasks failed (their items say why).
    /// </summary>
    public async Task<RpcError?> AddAsync(string id, IReadOnlyList<int>? items = null)
    {
        scope.VerifyAccess();
        if (!entries.TryGetValue(id, out var e) || e.Proposal is not { } p)
        {
            return null;
        }
        var n = 0;
        var marked = new List<TaskProposalItem>(p.Items.Count);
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
        return await ResolveAsync(
            id,
            new AssistantTaskProposalResolveParams { Id = id, Action = EventProposalAction.Accept, Items = items, ListId = List(id) },
            ReadTimeout + (n * AddTimeout));
    }

    /// <summary>The card's Dismiss: every open item goes.</summary>
    public Task<RpcError?> DismissAsync(string id) =>
        ResolveAsync(id, new AssistantTaskProposalResolveParams { Id = id, Action = EventProposalAction.Dismiss }, ReadTimeout);

    /// <summary>Item <paramref name="index"/> was created in the task editor opened from the card's Edit….</summary>
    public Task<RpcError?> EditedAsync(string id, int index) =>
        ResolveAsync(id, new AssistantTaskProposalResolveParams { Id = id, Action = EventProposalAction.Edited, Items = [index] }, ReadTimeout);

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
        TaskProposal? proposal = null;
        Exception? error = null;
        try
        {
            proposal = (await client.CallAsync(
                API.AssistantTaskProposalGet, new AssistantTaskProposalGetParams { Id = id }, ReadTimeout, scope.Lifetime)).Proposal;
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
            LogFailure(API.AssistantTaskProposalGet.Name, error);
            return;
        }
        Raise(id);
    }

    private async Task<RpcError?> ResolveAsync(string id, AssistantTaskProposalResolveParams p, TimeSpan timeout)
    {
        scope.VerifyAccess();
        var e = EntryOf(id);
        var my = ++e.Generation;
        try
        {
            var r = await client.CallAsync(API.AssistantTaskProposalResolve, p, timeout, CancellationToken.None);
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
            LogFailure(API.AssistantTaskProposalResolve.Name, x);
            if (!scope.IsClosed)
            {
                if (Gone(x))
                {
                    e.Phase = EventProposalPhase.Missing;
                    Raise(id);
                }
                else
                {
                    Read(id);
                }
            }
            return x is RpcException rx ? rx.Error : new RpcError { Code = ErrorCode.Unavailable };
        }
    }

    private void Raise(string id) => scope.Guard(() => Changed?.Invoke(this, id));

    /// <summary>taskProposalGone: a proposal the daemon does not have, or a daemon without task proposals.</summary>
    internal static bool Gone(Exception? e) =>
        e is RpcException { Error.Code.Value: ErrorCode.TaskProposalNotFound or ErrorCode.MethodNotFound or ErrorCode.NotImplemented };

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
