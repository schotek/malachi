// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/syncgroup.go (syncGroup: newSyncGroup,
// startSyncGroup, connected, notify, accountsChanged, the activation of
// a window); Swift: none yet.
//
// The sync group (docs/plans/instance-sync.md, docs/api.md §4.25) for the
// whole application: one SyncGroupController, made with the application,
// which runs from the first connection, not only while Preferences shows,
// so that the main window's bar (MainWindow.SyncGroup.cs, State.Bar)
// follows the group's status. Preferences → Sync (Preferences/SyncPage)
// draws the page from the controller's state while it is open; the sheets
// (SyncGroups/SyncSheetPresenter) open over Preferences while it is open,
// else over the main window. Every rule is the controller's. A password
// goes from its box straight into the controller, which sends it in a
// call's parameters; it is never logged.
//
// The settings of the group (docs/api.md §4.25, Settings) run here too:
// SettingSyncer over the settings store (SettingsStore.SyncValues),
// started again with every connection; what another computer changed comes
// as notify.syncSettingsChanged and is written to the store without going
// back. This computer's proposed name is the first label of its host name.
// Every activation of a window of the app asks the controller for a quiet
// round (Activated: at most once in 30 s, only with the key known).

using System;
using System.Collections.Generic;
using Malachi.App.Preferences;
using Malachi.App.SyncGroups;
using Malachi.Core.Controllers;
using Malachi.Core.Settings;
using Malachi.Core.SyncGroups;
using Malachi.Core.Text;
using Microsoft.Extensions.Logging;

namespace Malachi.App.Shell;

/// <summary>The sync group.</summary>
public sealed partial class AppState
{
    private readonly List<IDisposable> syncGroupTokens = [];
    private SettingSyncer? settingSyncer;
    private SyncSheetPresenter? syncSheets;

    /// <summary>The sync group, one for the application.</summary>
    public SyncGroupController SyncGroup { get; private set; } = null!;

    /// <summary>The sheets of the sync group (Preferences tells it when it opens and closes).</summary>
    internal SyncSheetPresenter SyncSheets => syncSheets!;

    private void InitializeSyncGroup()
    {
        SyncGroup = new SyncGroupController(
            Client,
            SyncView.DeviceName(),
            when: t => Format.FormatDateTime(t),
            logger: Logs.CreateLogger<SyncGroupController>());
        SyncGroup.OpenIntegrationsRequested += (_, _) => PreferencesWindow.Show(this)?.ShowIntegrations();
        settingSyncer = new SettingSyncer(Client, Settings.SyncValues(), logger: Logs.CreateLogger<SettingSyncer>());
        syncSheets = new SyncSheetPresenter(SyncGroup, () => MainWindow, Logs.CreateLogger<SyncSheetPresenter>());
        syncGroupTokens.Add(Notifications.AddConnectionState(s =>
        {
            if (s is ConnectionState.Connected or ConnectionState.InfoFailed)
            {
                SyncGroupConnected();
            }
        }));
        syncGroupTokens.Add(Notifications.AddSyncGroupState(SyncGroup.HandleStatus));
        syncGroupTokens.Add(Notifications.AddSyncSettingsChanged(keys => settingSyncer?.Changed(keys)));
        // A web storage account may have come or gone.
        syncGroupTokens.Add(Notifications.AddAccountsChanged(SyncGroup.HandleAccountsChanged));
        // A window of the app became active: what changed on another
        // computer meanwhile comes at once (SyncGroupController.Activated).
        Windows.WindowActivated += OnWindowActivated;
        if (Notifications.ConnectionState is ConnectionState.Connected)
        {
            SyncGroupConnected();
        }
    }

    // The status, the storage accounts and the settings document are asked
    // again (a new daemon may be in another phase).
    private void SyncGroupConnected()
    {
        SyncGroup.Start();
        settingSyncer?.Start();
    }

    private void OnWindowActivated(object? sender, EventArgs e) => SyncGroup.Activated();

    private void CloseSyncGroup()
    {
        Windows.WindowActivated -= OnWindowActivated;
        foreach (var t in syncGroupTokens)
        {
            t.Dispose();
        }
        syncGroupTokens.Clear();
        syncSheets?.Stop();
        settingSyncer?.Dispose();
        settingSyncer = null;
        SyncGroup.Dispose();
    }
}
