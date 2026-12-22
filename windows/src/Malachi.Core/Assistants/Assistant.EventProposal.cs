// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiCore/Assistant/AssistantEventProposal.swift
// (proposeEventTool, parseEventProposalResult); Go:
// ui/internal/assistant/event_proposal.go (ParseEventProposalResult). The
// events the panel's assistant proposed (propose_event;
// docs/plans/assistant-event-proposals.md): the card's texts are
// Cal.ProposalCardOf's, the proposal itself the daemon's, never the
// result's words.

using System;

namespace Malachi.Core.Assistants;

public static partial class Assistant
{
    /// <summary>
    /// The tool whose result names an event proposal
    /// (<see cref="ParseEventProposalResult"/>), without the bridge's prefix.
    /// </summary>
    public const string ProposeEventTool = "propose_event";

    /// <summary>
    /// The tool whose result names a task proposal
    /// (<c>TaskProposalStore.ParseTaskProposalResult</c>; Go assistantpanel
    /// controller.go), without the bridge's prefix.
    /// </summary>
    public const string ProposeTaskTool = "propose_task";

    private const string EventProposalHead = "event proposal ";
    private const string EventProposalTail = " is pending:";

    /// <summary>
    /// assistant.ParseEventProposalResult: the proposal a propose_event
    /// result names; null otherwise. Only the result's first line counts,
    /// only with the bridge's exact head, "event proposal &lt;id&gt; is
    /// pending:", followed by the end of the line or a space; the id is 1 to
    /// 64 ASCII letters, digits, "_" or "-" (the daemon's ids are "ep_" and
    /// hex).
    /// </summary>
    public static string? ParseEventProposalResult(string text)
    {
        ArgumentNullException.ThrowIfNull(text);
        var nl = text.IndexOf('\n', StringComparison.Ordinal);
        var line = nl < 0 ? text : text[..nl];
        if (!line.StartsWith(EventProposalHead, StringComparison.Ordinal))
        {
            return null;
        }
        var rest = line[EventProposalHead.Length..];
        var tail = rest.IndexOf(EventProposalTail, StringComparison.Ordinal);
        if (tail < 0)
        {
            return null;
        }
        var id = rest[..tail];
        var after = rest[(tail + EventProposalTail.Length)..];
        if (after.Length > 0 && after[0] != ' ')
        {
            return null;
        }
        return ProposalId(id) ? id : null;
    }

    // 1 to 64 ASCII letters, digits, "_" or "-".
    private static bool ProposalId(string s)
    {
        if (s.Length is 0 or > 64)
        {
            return false;
        }
        foreach (var c in s)
        {
            if (!(char.IsAsciiLetterOrDigit(c) || c == '_' || c == '-'))
            {
                return false;
            }
        }
        return true;
    }
}
