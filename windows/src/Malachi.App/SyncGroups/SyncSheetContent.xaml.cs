// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/syncgroup_sheet.go (syncSheet: texts,
// connect, clearPasswords, update, showConflicts, conflictRow); Swift:
// none yet. The pure rules are Core's SyncView (syncgroup_view.go).
//
// The content of a sheet of the sync group, one per open sheet of
// SyncGroupController (State.Sheet), built when the sheet opens and shown
// anew from every state (Update); SyncView.FieldsOf says which of its
// parts stand. What the user types or turns goes to the controller. The
// password boxes are never filled from the controller (it does not give a
// password back) and are emptied when the sheet goes (ClearPasswords);
// nothing typed is logged. The dialog around it is SyncSheetPresenter's.

using System;
using System.Collections.Generic;
using Malachi.Core.Controllers;
using Malachi.Core.SyncGroups;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App.SyncGroups;

/// <summary>The content of a sheet of the sync group.</summary>
public sealed partial class SyncSheetContent : UserControl
{
    private readonly SyncGroupController ctl;
    private readonly RadioButton[] initials;

    // The conflicts' rows were built for this; their choices by conflict.
    private string conflictsKey = "";
    private readonly Dictionary<string, (RadioButton Local, RadioButton Remote)> conflictRows = [];

    // A control is being set from the state (its handler passes).
    private bool setting;

    /// <summary>The content of <paramref name="st"/>'s sheet over <paramref name="ctl"/>.</summary>
    public SyncSheetContent(SyncGroupController ctl, SyncGroupState st)
    {
        ArgumentNullException.ThrowIfNull(ctl);
        ArgumentNullException.ThrowIfNull(st);
        this.ctl = ctl;
        Kind = st.Sheet;
        InitializeComponent();
        initials = [InitialGroup, InitialMerge, InitialLocal];
        SetTexts(st);
        Connect();
    }

    /// <summary>The sheet this content is.</summary>
    public SyncSheet Kind { get; }

    /// <summary>The sheet is gone (closed by the user or by the state); its handlers pass.</summary>
    public bool Gone { get; set; }

    private bool Live => !setting && !Gone;

    /// <summary>Gives the keyboard to the first field (the current or the new password, else nothing).</summary>
    public void FocusFirst(SyncGroupState st)
    {
        var f = SyncView.FieldsOf(st);
        if (f.Current)
        {
            CurrentField.Focus(FocusState.Programmatic);
        }
        else if (f.Password)
        {
            PasswordField.Focus(FocusState.Programmatic);
        }
    }

    /// <summary>Empties the password boxes (their handlers pass).</summary>
    public void ClearPasswords()
    {
        var was = setting;
        setting = true;
        CurrentField.Password = "";
        PasswordField.Password = "";
        AgainField.Password = "";
        setting = was;
    }

    // The sheet's fixed texts and its fields' starting values.
    private void SetTexts(SyncGroupState st)
    {
        var t = st.Texts;
        var fields = SyncView.FieldsOf(st);
        CurrentField.Header = fields.CurrentLabel;
        PasswordField.Header = fields.PasswordLabel;
        AgainField.Header = fields.AgainLabel;
        DeviceField.Header = t.DeviceNameLabel;
        DeviceField.Text = st.Form.DeviceName;
        RememberCheck.Content = t.RememberLabel;
        RememberHint.Text = t.RememberHint;
        DeleteFilesCheck.Content = t.LeaveDeleteFiles;
        NewKeyCheck.Content = t.RemoveNewKey;
        NewKeyHint.Text = t.RemoveNewKeyHint;
        InitialHeader.Text = t.InitialLabel;
        InitialGroupTitle.Text = t.InitialGroup;
        InitialGroupHint.Text = t.InitialGroupHint;
        InitialMergeTitle.Text = t.InitialMerge;
        InitialMergeHint.Text = t.InitialMergeHint;
        InitialLocalTitle.Text = t.InitialLocal;
        InitialLocalHint.Text = t.InitialLocalHint;
        AutomationProperties.SetName(InitialGroup, t.InitialGroup);
        AutomationProperties.SetName(InitialMerge, t.InitialMerge);
        AutomationProperties.SetName(InitialLocal, t.InitialLocal);
        ShareHeader.Text = t.ShareLabel;
        ShareBoardCheck.Content = t.ShareBoard;
        ShareSettingsCheck.Content = t.ShareSettings;
        ShareTasksCheck.Content = t.ShareTasks;
    }

    // What the user does goes to the controller.
    private void Connect()
    {
        CurrentField.PasswordChanged += (_, _) =>
        {
            if (Live)
            {
                ctl.SetCurrent(CurrentField.Password);
            }
        };
        PasswordField.PasswordChanged += (_, _) =>
        {
            if (Live)
            {
                ctl.SetPassword(PasswordField.Password);
            }
        };
        AgainField.PasswordChanged += (_, _) =>
        {
            if (Live)
            {
                ctl.SetAgain(AgainField.Password);
            }
        };
        DeviceField.TextChanged += (_, _) =>
        {
            if (Live)
            {
                ctl.SetDeviceName(DeviceField.Text);
            }
        };
        RememberCheck.Click += (_, _) =>
        {
            if (Live)
            {
                ctl.SetRemember(RememberCheck.IsChecked == true);
            }
        };
        DeleteFilesCheck.Click += (_, _) =>
        {
            if (Live)
            {
                ctl.SetDeleteFiles(DeleteFilesCheck.IsChecked == true);
            }
        };
        NewKeyCheck.Click += (_, _) =>
        {
            if (Live)
            {
                ctl.SetNewKey(NewKeyCheck.IsChecked == true);
            }
        };
        for (var i = 0; i < initials.Length; i++)
        {
            var initial = SyncView.Initials[i];
            var radio = initials[i];
            radio.Checked += (_, _) =>
            {
                if (Live)
                {
                    ctl.SetInitial(initial);
                }
            };
        }
        ShareBoardCheck.Click += (_, _) =>
        {
            if (Live)
            {
                ctl.SetShareBoard(ShareBoardCheck.IsChecked == true);
            }
        };
        ShareSettingsCheck.Click += (_, _) =>
        {
            if (Live)
            {
                ctl.SetShareSettings(ShareSettingsCheck.IsChecked == true);
            }
        };
        ShareTasksCheck.Click += (_, _) =>
        {
            if (Live)
            {
                ctl.SetShareTasks(ShareTasksCheck.IsChecked == true);
            }
        };
    }

    /// <summary>Shows <paramref name="st"/> (the same sheet as <see cref="Kind"/>).</summary>
    public void Update(SyncGroupState st)
    {
        ArgumentNullException.ThrowIfNull(st);
        if (Gone)
        {
            return;
        }
        setting = true;
        try
        {
            var f = st.Form;
            var fields = SyncView.FieldsOf(st);
            BodyText.Text = f.Body;
            BodyText.Visibility = Shown(f.Body.Length > 0);
            ErrorText.Text = st.Error;
            ErrorText.Visibility = Shown(st.Error.Length > 0);
            BusyRing.IsActive = st.Busy;
            BusyRing.Visibility = Shown(st.Busy);

            // The password fields: only those of this sheet; the labels may
            // change (Remove… with Change the password).
            CurrentField.Visibility = Shown(fields.Current);
            PasswordField.Visibility = Shown(fields.Password);
            AgainField.Visibility = Shown(fields.Again);
            CurrentField.Header = fields.CurrentLabel;
            PasswordField.Header = fields.PasswordLabel;
            AgainField.Header = fields.AgainLabel;
            AutomationProperties.SetName(CurrentField, fields.CurrentLabel);
            AutomationProperties.SetName(PasswordField, fields.PasswordLabel);
            AutomationProperties.SetName(AgainField, fields.AgainLabel);
            PasswordPanel.Visibility = Shown(fields.Current || fields.Password || fields.Again);
            StrengthPanel.Visibility = Shown(fields.Strength);
            StrengthBar.Value = (int)f.Strength;
            var weak = SyncView.StrengthWeak(f.Strength);
            StrengthBar.ShowError = weak;
            StrengthBar.ShowPaused = f.Strength == SyncPasswordStrength.Fair;
            AutomationProperties.SetName(StrengthBar, f.StrengthText);
            StrengthText.Text = f.StrengthText;
            StrengthWeakText.Text = f.StrengthText;
            StrengthText.Visibility = Shown(!weak);
            StrengthWeakText.Visibility = Shown(weak);
            ProblemText.Text = f.PasswordProblem;
            ProblemText.Visibility = Shown(f.PasswordProblem.Length > 0 && (fields.Password || fields.Again));

            DeviceField.Visibility = Shown(fields.Device);
            RememberPanel.Visibility = Shown(fields.Remember);
            DeleteFilesCheck.Visibility = Shown(fields.DeleteFiles);
            OptionsPanel.Visibility = Shown(fields.Device || fields.Remember || fields.DeleteFiles);
            RememberCheck.IsChecked = f.Remember;
            DeleteFilesCheck.IsChecked = f.DeleteFiles;
            NewKeyPanel.Visibility = Shown(fields.NewKey);
            NewKeyCheck.IsChecked = f.NewKey;
            InitialPanel.Visibility = Shown(fields.Initial);
            for (var i = 0; i < initials.Length; i++)
            {
                if (SyncView.Initials[i] == f.Initial.Value && initials[i].IsChecked != true)
                {
                    initials[i].IsChecked = true;
                }
            }
            SharePanel.Visibility = Shown(fields.Share);
            ShareBoardCheck.IsChecked = f.ShareBoard;
            ShareSettingsCheck.IsChecked = f.ShareSettings;
            ShareTasksCheck.IsChecked = f.ShareTasks;

            TakeAllPanel.Visibility = Shown(fields.Conflicts && st.TakeAll.Count > 0);
            ConflictsScroller.Visibility = Shown(fields.Conflicts && st.ConflictRows.Count > 0);
            if (fields.Conflicts)
            {
                ShowConflicts(st);
            }

            // Nothing while a call runs: what is typed then would not be
            // what was sent.
            foreach (var c in new Control[] { CurrentField, PasswordField, AgainField, DeviceField, RememberCheck, DeleteFilesCheck, NewKeyCheck, InitialGroup, InitialMerge, InitialLocal, ShareBoardCheck, ShareSettingsCheck, ShareTasksCheck })
            {
                c.IsEnabled = !st.Busy;
            }
            TakeAllPanel.IsHitTestVisible = !st.Busy;
            ConflictsPanel.IsHitTestVisible = !st.Busy;
        }
        finally
        {
            setting = false;
        }
    }

    private static Visibility Shown(bool shown) => shown ? Visibility.Visible : Visibility.Collapsed;

    // The conflicts' rows, built again when they changed; the choices shown.
    private void ShowConflicts(SyncGroupState st)
    {
        var key = SyncView.ConflictsKey(st.ConflictRows, st.TakeAll);
        if (key != conflictsKey)
        {
            conflictsKey = key;
            TakeAllPanel.Children.Clear();
            foreach (var a in st.TakeAll)
            {
                var id = a.DeviceId;
                var b = new Button { Content = a.Text };
                AutomationProperties.SetAutomationId(b, "SyncSheetTakeAll");
                b.Click += (_, _) =>
                {
                    if (Live)
                    {
                        ctl.ChooseAll(id);
                    }
                };
                TakeAllPanel.Children.Add(b);
            }
            ConflictsPanel.Children.Clear();
            conflictRows.Clear();
            foreach (var k in st.ConflictRows)
            {
                ConflictsPanel.Children.Add(ConflictRow(k, st.Texts.TakeThis));
            }
        }
        foreach (var k in st.ConflictRows)
        {
            if (!conflictRows.TryGetValue(k.Id, out var pair))
            {
                continue;
            }
            pair.Local.IsChecked = k.Take == SyncGroupController.TakeLocal;
            pair.Remote.IsChecked = k.Take == SyncGroupController.TakeRemote;
        }
    }

    // A conflict: what it is about, and both versions to choose, each under
    // its computer's name.
    private Border ConflictRow(SyncConflictRow k, string thisComputer)
    {
        var box = new StackPanel { Spacing = 6 };
        box.Children.Add(Plain(k.Subject, "BodyStrongTextBlockStyle"));
        if (k.Kind.Length > 0)
        {
            box.Children.Add(Plain(k.Kind, "CaptionTextBlockStyle"));
        }
        var group = "SyncConflict" + k.Id;
        RadioButton Side(string name, string value, string take)
        {
            var inner = new StackPanel { Spacing = 2 };
            inner.Children.Add(Plain(name, "CaptionTextBlockStyle"));
            inner.Children.Add(Plain(value, null));
            var r = new RadioButton { GroupName = group, Content = inner };
            AutomationProperties.SetName(r, name);
            var id = k.Id;
            r.Checked += (_, _) =>
            {
                if (Live)
                {
                    ctl.Choose(id, take);
                }
            };
            box.Children.Add(r);
            return r;
        }
        var local = Side(thisComputer, k.Local, SyncGroupController.TakeLocal);
        var remote = Side(k.RemoteName, k.Remote, SyncGroupController.TakeRemote);
        conflictRows[k.Id] = (local, remote);
        return new Border { Style = (Style)Resources["SyncConflictRowStyle"], Child = box };
    }

    // A wrapping block of plain text (never markup) in a style of the app.
    private static TextBlock Plain(string text, string? style)
    {
        var t = new TextBlock { Text = text, TextWrapping = TextWrapping.WrapWholeWords };
        if (style is not null && Application.Current.Resources.TryGetValue(style, out var s) && s is Style st)
        {
            t.Style = st;
        }
        return t;
    }
}
