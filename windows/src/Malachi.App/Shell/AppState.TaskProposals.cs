// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/assistant_task_proposals.go
// (AttachTaskProposals, TaskProposalStore, TaskProposalChanged); no Swift
// counterpart yet. The tasks the assistant panel's model proposed
// (docs/api.md §4.18, docs/plans/tasks.md U17), once for the application,
// so two windows show the same card state: one TaskProposalStore, which
// reads a proposal when a card first shows and again on
// notify.taskProposalChanged. The event proposals (AppState.EventProposals.cs)
// are its model.

using System;
using System.Collections.Generic;
using Malachi.Core.Controllers;
using Microsoft.Extensions.Logging;

namespace Malachi.App.Shell;

/// <summary>The task proposals of the assistant panels' cards.</summary>
public sealed partial class AppState
{
    private readonly List<IDisposable> taskProposalTokens = [];

    /// <summary>The task proposals, one store for the application.</summary>
    public TaskProposalStore TaskProposals { get; private set; } = null!;

    // After the event proposals.
    private void InitializeTaskProposals()
    {
        TaskProposals = new TaskProposalStore(Client, Logs.CreateLogger<TaskProposalStore>());
        taskProposalTokens.Add(Notifications.AddTaskProposalChanged(n => TaskProposals.OnChanged(n.Id)));
    }

    private void CloseTaskProposals()
    {
        foreach (var t in taskProposalTokens)
        {
            t.Dispose();
        }
        taskProposalTokens.Clear();
        TaskProposals.Dispose();
    }
}
