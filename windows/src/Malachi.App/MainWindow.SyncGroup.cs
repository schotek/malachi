// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the bar of ui/internal/window/syncgroup.go (bindBanner,
// renderBanner; window.blp sync_group_banner); Swift: none yet.
//
// The main window's bar of the sync group (State.Bar of the application's
// SyncGroupController, Shell/AppState.SyncGroup.cs), under the update
// check's banner in every mode: a locked group with Enter Password… (the
// Unlock sheet over this window), conflicts with Resolve… (the conflicts'
// dialog), a group that ended without Leave with Set Up Sync…, which
// opens Preferences on the Sync page. The sentence is Core's and plain
// text; it changes on the UI thread with every change of the controller.

using System;
using Malachi.App.Preferences;
using Malachi.Core.Controllers;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App;

/// <content>The sync group's bar.</content>
public sealed partial class MainWindow
{
    // The bar's kind as shown, for its button.
    private SyncBarKind shownSyncBar;

    private void InitializeSyncGroup()
    {
        var group = state.SyncGroup;
        EventHandler changed = (_, _) => DispatcherQueue.TryEnqueue(RenderSyncGroupBar);
        group.Changed += changed;
        Closed += (_, _) => group.Changed -= changed;
        RenderSyncGroupBar();
    }

    private void RenderSyncGroupBar()
    {
        var bar = state.SyncGroup.State().Bar;
        shownSyncBar = bar.Kind;
        if (bar.Kind == SyncBarKind.None || bar.Text.Length == 0)
        {
            SyncGroupBar.IsOpen = false;
            SyncGroupBar.Margin = default;
            return;
        }
        SyncGroupBar.Severity = bar.Kind == SyncBarKind.Conflicts ? InfoBarSeverity.Informational : InfoBarSeverity.Warning;
        SyncGroupBar.Message = bar.Text;
        SyncGroupBarButton.Content = bar.Action;
        SyncGroupBarButton.Visibility = bar.Action.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        SyncGroupBar.Margin = new Thickness(6, 0, 6, 6);
        SyncGroupBar.IsOpen = true;
    }

    private void OnSyncGroupBarClick(object sender, RoutedEventArgs e)
    {
        switch (shownSyncBar)
        {
            case SyncBarKind.Locked:
                state.SyncGroup.Unlock();
                break;
            case SyncBarKind.Conflicts:
                state.SyncGroup.Resolve();
                break;
            case SyncBarKind.Ended:
                PreferencesWindow.Show(state)?.ShowSync();
                break;
            default:
                break;
        }
    }
}
