// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/waiting_drafts.go (refreshWaitingDrafts,
// showWaitingDrafts; openWaitingDrafts is the application's) and of the
// lost connection of omarchy/src/core/waitingdrafts.cpp. The texts and what
// a click does are PendingDraft's (ui/internal/pendingdraft/waiting.go).

using System;
using System.Collections.Generic;
using Malachi.Core.Api;
using Malachi.Core.Model;
using Malachi.Core.Transport;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace Malachi.Core.Controllers;

/// <summary>
/// The drafts an assistant wrote that wait for the user: the hint in the
/// main window's status bar. The list is the daemon's (<c>draft.list</c>
/// with <c>assistant</c>): asked for whenever the accounts were listed and
/// after every <c>notify.draftsChanged</c>, in every mode. UI-thread-affine;
/// its calls run in the mailbox's scope and end with it.
/// </summary>
public sealed partial class WaitingDraftsController
{
    private readonly MailboxController mailbox;
    private readonly ILogger logger;
    private ulong generation;

    /// <summary>Follows <paramref name="mailbox"/>'s accounts.</summary>
    /// <param name="mailbox">The client, the scope and the accounts.</param>
    /// <param name="logger">Method names and codes only.</param>
    public WaitingDraftsController(MailboxController mailbox, ILogger<WaitingDraftsController>? logger = null)
    {
        ArgumentNullException.ThrowIfNull(mailbox);
        this.mailbox = mailbox;
        this.logger = (ILogger?)logger ?? NullLogger.Instance;
        mailbox.AccountsLoaded += (_, _) => Refresh();
    }

    /// <summary><see cref="Drafts"/> were replaced.</summary>
    public event EventHandler? Changed;

    /// <summary>The waiting drafts, newest first; empty while nothing is known.</summary>
    public IReadOnlyList<Draft> Drafts { get; private set; } = [];

    /// <summary>The hint (<see cref="PendingDraft.WaitingText"/>); "" hides it.</summary>
    public string Text => PendingDraft.WaitingText(Drafts);

    /// <summary>What a click on it does (<see cref="PendingDraft.WaitingTooltip"/>).</summary>
    public string Tooltip => PendingDraft.WaitingTooltip(Drafts);

    /// <summary>
    /// Asks the daemon which drafts wait. A daemon from before the list
    /// refuses the call: no hint.
    /// </summary>
    public void Refresh()
    {
        mailbox.Scope.VerifyAccess();
        var gen = ++generation;
        mailbox.Scope.Perform(mailbox.Client, API.DraftList, new DraftListParams { Assistant = true }, outcome =>
        {
            if (gen != generation)
            {
                return; // an older question's answer
            }
            if (!outcome.TryGetValue(out var res, out var error))
            {
                LogListFailed(logger, error!.Message);
                Show([]);
                return;
            }
            Show(res.Drafts);
        });
    }

    /// <summary>The connection state changed: without a daemon nothing is known until the accounts are listed again.</summary>
    public void HandleConnection(ConnectionState state)
    {
        mailbox.Scope.VerifyAccess();
        if (state is ConnectionState.Unavailable or ConnectionState.ProtocolMismatch or ConnectionState.Stopping)
        {
            generation++;
            Show([]);
        }
    }

    private void Show(IReadOnlyList<Draft> drafts)
    {
        Drafts = drafts;
        Changed?.Invoke(this, EventArgs.Empty);
    }

    [LoggerMessage(Level = LogLevel.Debug, Message = "draft.list assistant failed: {Reason}")]
    private static partial void LogListFailed(ILogger logger, string reason);
}
