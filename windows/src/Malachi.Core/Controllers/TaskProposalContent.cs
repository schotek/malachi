// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/assistantpanel/controller.go (ContentTaskProposal);
// no Swift counterpart yet.

namespace Malachi.Core.Controllers;

/// <summary>
/// Tasks the assistant proposed (propose_task), by the proposal's id: the
/// view shows the card of the <see cref="TaskProposalStore"/>'s proposal
/// (Tsk.ProposalCardOf) with Add, Edit… and Dismiss. Only a controller with
/// <see cref="AssistantPanelController.ShowsTaskProposals"/> adds it.
/// </summary>
/// <param name="Proposal">The proposal's id, as the head of the propose_task result names it.</param>
public sealed record TaskProposalContent(string Proposal) : AssistantPanelContent;
