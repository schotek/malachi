// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiCore/Controllers/AssistantPanelController.swift
// (AssistantPanelController.Content.eventProposal); GTK:
// ui/internal/assistantpanel/controller.go (ContentEventProposal).

namespace Malachi.Core.Controllers;

/// <summary>
/// Events the assistant proposed for the calendar (propose_event), by the
/// proposal's id: the view shows the card of the
/// <see cref="EventProposalStore"/>'s proposal (Cal.ProposalCardOf) with
/// Add, Edit… and Dismiss.
/// </summary>
/// <param name="Proposal">The proposal's id, as the head of the propose_event result names it.</param>
public sealed record EventProposalContent(string Proposal) : AssistantPanelContent;
