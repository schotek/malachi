// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the event proposals' part of
// macos/Sources/MalachiMail/App/AppState.swift (eventProposals,
// addEventProposalChanged in wireProfile); GTK:
// window/assistant_event_proposals.go (AttachEventProposals,
// EventProposalChanged). The events the assistant panel's model proposed
// (docs/api.md §4.18, docs/plans/assistant-event-proposals.md), once for the
// application, so two windows show the same card state: one
// EventProposalStore, which reads a proposal when a card first shows and
// again on notify.eventProposalChanged.

using System;
using System.Collections.Generic;
using Malachi.Core.Controllers;
using Microsoft.Extensions.Logging;

namespace Malachi.App.Shell;

/// <summary>The event proposals of the assistant panels' cards.</summary>
public sealed partial class AppState
{
    private readonly List<IDisposable> eventProposalTokens = [];

    /// <summary>The event proposals, one store for the application.</summary>
    public EventProposalStore EventProposals { get; private set; } = null!;

    // After the profile.
    private void InitializeEventProposals()
    {
        EventProposals = new EventProposalStore(Client, Logs.CreateLogger<EventProposalStore>());
        eventProposalTokens.Add(Notifications.AddEventProposalChanged(n => EventProposals.OnChanged(n.Id)));
    }

    private void CloseEventProposals()
    {
        foreach (var t in eventProposalTokens)
        {
            t.Dispose();
        }
        eventProposalTokens.Clear();
        EventProposals.Dispose();
    }
}
