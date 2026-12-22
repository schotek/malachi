// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/syncgroup_page.go (syncPage: bindSync,
// newSyncPage, render, showStorages, showDevices); Swift: none yet. The
// pure rules are Core's SyncView (syncgroup_view.go).
//
// Preferences → Sync (docs/plans/instance-sync.md §7) over the
// application's sync group (AppState.SyncGroup, Shell/AppState.SyncGroup.cs):
// the page by the group's phase as SyncGroupController's state says it,
// drawn again after every change of it while the window is open. What the
// user does goes to the controller; its sheets open over this window
// (SyncGroups/SyncSheetPresenter.cs). Every text is Core's; names of
// other computers are plain text (TextBlock.Text, SettingsCard.Header as a
// string).

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.App.Shell;
using Malachi.Core.Api;
using Malachi.Core.Controllers;
using Malachi.Core.SyncGroups;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using SettingsCard = CommunityToolkit.WinUI.Controls.SettingsCard;

namespace Malachi.App.Preferences;

/// <summary>The Sync page of the preferences.</summary>
public sealed partial class SyncPage : UserControl
{
    // The separators of the storages' key, and a key no state has.
    private const char Field = (char)0;
    private const char Item = (char)1;
    private const string Unset = "\t";

    private readonly SyncGroupController ctl;
    private readonly List<AccountId> storages = [];
    private string storagesKey = Unset;
    private string devicesKey = Unset;

    // A widget is being set from the state (its handler passes).
    private bool setting;
    private bool pending;
    private bool closed;

    /// <summary>The page over the application's sync group.</summary>
    public SyncPage(AppState state)
    {
        ArgumentNullException.ThrowIfNull(state);
        ctl = state.SyncGroup;
        InitializeComponent();
        var t = ctl.State().Texts;
        PageDescription.Text = t.PageIntro;
        NoStorageRow.Header = t.NoStorage;
        OpenIntegrationsButton.Content = t.OpenIntegrations;
        StorageRow.Header = t.StorageLabel;
        AutomationProperties.SetName(StorageChoice, t.StorageLabel);
        SetupRow.Header = t.SetUp;
        SetupButton.Content = t.SetUp;
        UnlockButton.Content = t.Unlock;
        SyncNowButton.Content = t.SyncNow;
        DeviceRow.Header = t.ThisComputer;
        ConflictsRow.Header = t.ConflictsLabel;
        ResolveButton.Content = t.Resolve;
        DevicesHeader.Text = t.Devices;
        SharedHeader.Text = t.WhatIsShared;
        ShareBoardRow.Header = t.ShareBoard;
        ShareBoardRow.Description = t.WhatIsSharedBoard;
        AutomationProperties.SetName(ShareBoardSwitch, t.ShareBoard);
        ShareSettingsRow.Header = t.ShareSettings;
        ShareSettingsRow.Description = t.WhatIsSharedSettings;
        AutomationProperties.SetName(ShareSettingsSwitch, t.ShareSettings);
        ShareTasksRow.Header = t.ShareTasks;
        ShareTasksRow.Description = t.WhatIsSharedTasks;
        AutomationProperties.SetName(ShareTasksSwitch, t.ShareTasks);
        ChangePasswordButton.Content = t.ChangePassword;
        LockButton.Content = t.Lock;
        LeaveButton.Content = t.Leave;
        ctl.Changed += OnChanged;
        Render();
    }

    /// <summary>Ends the page's binding (the window closed).</summary>
    public void Close()
    {
        closed = true;
        ctl.Changed -= OnChanged;
    }

    private bool Live => !setting && !closed;

    // A change comes inside a control's own handler (a switch turned):
    // the page is drawn on the next turn of the dispatcher, once.
    private void OnChanged(object? sender, EventArgs e)
    {
        if (pending || closed)
        {
            return;
        }
        pending = true;
        if (!DispatcherQueue.TryEnqueue(() =>
        {
            pending = false;
            Render();
        }))
        {
            pending = false;
        }
    }

    private void Render()
    {
        if (closed)
        {
            return;
        }
        setting = true;
        try
        {
            var st = ctl.State();
            var part = SyncView.PartOf(st);
            var inGroup = part == SyncPagePart.Group;
            var unlocked = SyncView.Unlocked(st);

            // Without a group.
            SetupGroup.Visibility = Shown(part is SyncPagePart.NoStorage or SyncPagePart.SetUp);
            NoStorageRow.Visibility = Shown(part == SyncPagePart.NoStorage);
            StorageRow.Visibility = Shown(part == SyncPagePart.SetUp && st.Storages.Count > 0);
            ShowStorages(st);
            EndedBar.Message = st.Ended;
            EndedBar.IsOpen = part == SyncPagePart.SetUp && st.Ended.Length > 0;
            EndedBar.Visibility = Shown(EndedBar.IsOpen);
            SetupRow.Visibility = Shown(part == SyncPagePart.SetUp);
            SetupButton.IsEnabled = st.CanSetUp;

            // The group.
            StatusGroup.Visibility = Shown(inGroup);
            StatusRow.Header = st.StatusLine;
            StatusRow.Visibility = Shown(st.StatusLine.Length > 0);
            UnlockButton.Visibility = Shown(st.Phase.Value == SyncGroupPhase.Locked);
            UnlockButton.IsEnabled = !st.Busy;
            SyncNowButton.Visibility = Shown(unlocked);
            SyncNowButton.IsEnabled = st.CanSyncNow;
            DeviceRow.Description = st.DeviceName;
            DeviceRow.Visibility = Shown(st.DeviceName.Length > 0);
            var conflicts = SyncView.ConflictsLine(st);
            if (conflicts.Length == 0)
            {
                ConflictsRow.ClearValue(SettingsCard.DescriptionProperty);
            }
            else
            {
                ConflictsRow.Description = conflicts;
            }
            ConflictsRow.Visibility = Shown(st.Conflicts > 0);
            ResolveButton.IsEnabled = unlocked && !st.Busy;
            WaitingRow.Header = st.Waiting;
            WaitingRow.Visibility = Shown(st.Waiting.Length > 0);
            KeyRow.Header = st.KeyNote;
            KeyRow.Visibility = Shown(st.KeyNote.Length > 0);

            DevicesGroup.Visibility = Shown(inGroup && st.Devices.Count > 0);
            ShowDevices(st);

            SharedGroup.Visibility = Shown(inGroup);
            ShareBoardSwitch.Visibility = Shown(st.ShowScopes);
            ShareSettingsSwitch.Visibility = Shown(st.ShowScopes);
            ShareTasksRow.Visibility = Shown(!st.ShowScopes || st.ShowTasks);
            ShareTasksSwitch.Visibility = Shown(st.ShowTasks);
            ShareBoardSwitch.IsEnabled = st.CanSetScopes;
            ShareSettingsSwitch.IsEnabled = st.CanSetScopes;
            ShareTasksSwitch.IsEnabled = st.CanSetScopes;
            if (st.ShowScopes)
            {
                if (ShareBoardSwitch.IsOn != st.Scopes.Board)
                {
                    ShareBoardSwitch.IsOn = st.Scopes.Board;
                }
                if (ShareSettingsSwitch.IsOn != st.Scopes.Settings)
                {
                    ShareSettingsSwitch.IsOn = st.Scopes.Settings;
                }
                if (ShareTasksSwitch.IsOn != st.Scopes.Tasks)
                {
                    ShareTasksSwitch.IsOn = st.Scopes.Tasks;
                }
            }

            ChangePasswordButton.Visibility = Shown(inGroup && unlocked);
            LockButton.Visibility = Shown(inGroup && unlocked);
            LeaveButton.Visibility = Shown(inGroup);
            ActionButtons.Visibility = Shown(inGroup);
            ChangePasswordButton.IsEnabled = !st.Busy;
            LockButton.IsEnabled = !st.Busy;
            LeaveButton.IsEnabled = !st.Busy;
            ProgressText.Text = st.Progress;
            ProgressRow.Visibility = Shown(st.Progress.Length > 0);
            ProgressSpinner.IsActive = st.Progress.Length > 0;
            // The error of a sheet shows on the sheet.
            var pageError = st.Sheet == SyncSheet.None ? st.Error : "";
            ErrorText.Text = pageError;
            ErrorText.Visibility = Shown(pageError.Length > 0);
            ActionsGroup.Visibility = Shown(inGroup || st.Progress.Length > 0 || pageError.Length > 0);
        }
        finally
        {
            setting = false;
        }
    }

    private static Visibility Shown(bool shown) => shown ? Visibility.Visible : Visibility.Collapsed;

    // The storage choice, filled when the accounts changed; the chosen one
    // selected.
    private void ShowStorages(SyncGroupState st)
    {
        var key = string.Join(Item, st.Storages.Select(s => s.Id.Value + Field + s.Name));
        if (key != storagesKey)
        {
            storagesKey = key;
            storages.Clear();
            StorageChoice.Items.Clear();
            foreach (var s in st.Storages)
            {
                storages.Add(s.Id);
                StorageChoice.Items.Add(new ComboBoxItem { Content = s.Name });
            }
        }
        var index = st.Storage is { } chosen ? storages.IndexOf(chosen) : -1;
        if (StorageChoice.SelectedIndex != index)
        {
            StorageChoice.SelectedIndex = index;
        }
        StorageChoice.IsEnabled = !st.Busy && storages.Count > 1;
    }

    // The computers' cards, built again only when they changed.
    private void ShowDevices(SyncGroupState st)
    {
        var key = SyncView.DevicesKey(st.Devices, st.Texts.Remove);
        if (key == devicesKey)
        {
            return;
        }
        devicesKey = key;
        DeviceCards.Children.Clear();
        foreach (var d in st.Devices)
        {
            var card = new SettingsCard { Header = d.Name };
            if (d.Line.Length > 0)
            {
                card.Description = d.Line;
            }
            AutomationProperties.SetName(card, d.Name);
            if (d.CanRemove)
            {
                var id = d.Id;
                var remove = new Button { Content = st.Texts.Remove };
                AutomationProperties.SetAutomationId(remove, "SyncRemove");
                remove.Click += (_, _) =>
                {
                    if (Live)
                    {
                        ctl.Remove(id);
                    }
                };
                card.Content = remove;
            }
            DeviceCards.Children.Add(card);
        }
    }

    private void OnOpenIntegrationsClick(object sender, RoutedEventArgs e)
    {
        if (Live)
        {
            ctl.OpenIntegrations();
        }
    }

    private void OnStorageSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        var i = StorageChoice.SelectedIndex;
        if (Live && i >= 0 && i < storages.Count)
        {
            ctl.ChooseStorage(storages[i]);
        }
    }

    private void OnSetupClick(object sender, RoutedEventArgs e)
    {
        if (Live)
        {
            ctl.SetUp();
        }
    }

    private void OnUnlockClick(object sender, RoutedEventArgs e)
    {
        if (Live)
        {
            ctl.Unlock();
        }
    }

    private void OnSyncNowClick(object sender, RoutedEventArgs e)
    {
        if (Live)
        {
            ctl.SyncNow();
        }
    }

    private void OnResolveClick(object sender, RoutedEventArgs e)
    {
        if (Live)
        {
            ctl.Resolve();
        }
    }

    private void OnChangePasswordClick(object sender, RoutedEventArgs e)
    {
        if (Live)
        {
            ctl.ChangePassword();
        }
    }

    private void OnLockClick(object sender, RoutedEventArgs e)
    {
        if (Live)
        {
            ctl.Lock();
        }
    }

    private void OnLeaveClick(object sender, RoutedEventArgs e)
    {
        if (Live)
        {
            ctl.Leave();
        }
    }

    private void OnScopeToggled(object sender, RoutedEventArgs e)
    {
        if (Live)
        {
            // Without its switch (a daemon that does not share tasks) the tasks stay as the state has them.
            var tasks = ShareTasksSwitch.Visibility == Visibility.Visible ? ShareTasksSwitch.IsOn : ctl.State().Scopes.Tasks;
            ctl.SetScopes(new SyncScopes(ShareBoardSwitch.IsOn, ShareSettingsSwitch.IsOn, tasks));
        }
    }
}
