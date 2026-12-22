// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the model half of ui/internal/window/pending_drafts.go
// (setPending, pendingDraft, hasPending, listsDraftsOf). mergePending and
// mergePendingThreads are the list controller's (TakePending with
// PendingDraft.MergeMessages and MergeThreads).

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.Core.Api;

namespace Malachi.Core.Model;

/// <content>The drafts the list shows that have no copy in the folder yet (<see cref="Model.PendingDraft"/>).</content>
public sealed partial class MailModel
{
    private Dictionary<MessageId, Draft> pending = [];

    /// <summary>pending_drafts.go <c>hasPending</c>: whether the list shows a pending draft's row.</summary>
    public bool HasPending => pending.Keys.Any(id => Message(id) is not null);

    /// <summary>
    /// pending_drafts.go <c>setPending</c>: replaces the pending drafts with
    /// those of folder <paramref name="k"/>'s first page and returns their
    /// rows, in the order given (newest first).
    /// </summary>
    public IReadOnlyList<MessageSummary> SetPending(FolderKey k, IReadOnlyList<Draft> drafts)
    {
        ArgumentNullException.ThrowIfNull(drafts);
        // A new dictionary: a clone shares the one it was made with.
        pending = [];
        var rows = new List<MessageSummary>();
        if (drafts.Count == 0 || k.IsUnified)
        {
            return rows;
        }
        var self = Account(k.Account) is { } a ? new Address { Name = a.Config.DisplayName, Email = a.Config.Email } : null;
        foreach (var given in drafts)
        {
            if (string.IsNullOrEmpty(given.Id?.Value))
            {
                continue;
            }
            var d = string.IsNullOrEmpty(given.AccountId.Value) ? given with { AccountId = k.Account } : given;
            var s = Malachi.Core.Model.PendingDraft.Summary(d, k.Folder, self);
            if (pending.TryAdd(s.Id, d))
            {
                rows.Add(s);
            }
        }
        return rows;
    }

    /// <summary>
    /// pending_drafts.go <c>pendingDraft</c>: the draft whose row
    /// <paramref name="id"/> is, while the list shows it; null otherwise.
    /// </summary>
    public Draft? PendingDraft(MessageId id) =>
        pending.TryGetValue(id, out var d) && Message(id) is not null ? d : null;

    /// <summary>
    /// pending_drafts.go <c>listsDraftsOf</c>: whether the list is the Drafts
    /// folder of account <paramref name="acc"/> (not a search over it).
    /// </summary>
    public bool ListsDraftsOf(AccountId acc) =>
        !Search.Active && ListFolder is { IsUnified: false } k && k.Account == acc && FolderRole(k) == Api.FolderRole.Drafts;

    /// <summary>
    /// Whether the daemon can be asked about <paramref name="s"/> as a
    /// message on the server: not a queued one (<see cref="InOutbox"/>) nor
    /// the row of a pending draft, which is no message at all. What the
    /// assistant and the panel take.
    /// </summary>
    public bool IsMail(MessageSummary s)
    {
        ArgumentNullException.ThrowIfNull(s);
        return !Malachi.Core.Model.PendingDraft.Is(s.Id) && !InOutbox(s);
    }
}
