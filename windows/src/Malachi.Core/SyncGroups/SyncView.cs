// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/syncgroup_view.go (syncPagePartOf,
// syncUnlocked, syncSheetFieldsOf, syncSheetCanSubmit, syncStrengthWeak,
// syncConflictsKey, syncDevicesKey, syncHostLabel) and of conflictsLine of
// syncgroup_page.go; Swift: none yet.
//
// The pure part of the sync group's views (Malachi.App
// Preferences/SyncPage, SyncGroups/SyncSheetDialog, the main window's
// bar): what a state of SyncGroupController shows, without WinUI. Every
// rule stays the controller's; this only says which of the page's and the
// sheet's parts stand. GTK keeps it in its window package; Windows keeps
// it in Core so that it is tested on any OS (docs/windows-port.md §7.4).

using System;
using System.Collections.Generic;
using System.Text;
using Malachi.Core.Api;
using Malachi.Core.Controllers;

namespace Malachi.Core.SyncGroups;

/// <summary>syncPagePart: what Preferences → Sync shows.</summary>
public enum SyncPagePart
{
    /// <summary>The first status has not come (the intro only).</summary>
    Loading,

    /// <summary>No web storage account (Open Integrations).</summary>
    NoStorage,

    /// <summary>No group (the storage and Set Up Sync…).</summary>
    SetUp,

    /// <summary>In a group (locked, running or failing).</summary>
    Group,
}

/// <summary>
/// syncSheetFields: the parts of the sheet's dialog a sheet shows, and the
/// labels of its password fields.
/// </summary>
public sealed record SyncSheetFields
{
    /// <summary>The current password.</summary>
    public bool Current { get; init; }

    /// <summary>The (new) password.</summary>
    public bool Password { get; init; }

    /// <summary>Its repeat.</summary>
    public bool Again { get; init; }

    /// <summary>The strength meter (only once something is typed).</summary>
    public bool Strength { get; init; }

    /// <summary>This computer's name.</summary>
    public bool Device { get; init; }

    /// <summary>Remember for 30 days.</summary>
    public bool Remember { get; init; }

    /// <summary>Delete this computer's files (Leave).</summary>
    public bool DeleteFiles { get; init; }

    /// <summary>What joining does with this computer's decisions.</summary>
    public bool Initial { get; init; }

    /// <summary>What is shared.</summary>
    public bool Share { get; init; }

    /// <summary>Remove…'s Change the password.</summary>
    public bool NewKey { get; init; }

    /// <summary>The conflicts' rows.</summary>
    public bool Conflicts { get; init; }

    /// <summary>The current password's label.</summary>
    public string CurrentLabel { get; init; } = "";

    /// <summary>The (new) password's label.</summary>
    public string PasswordLabel { get; init; } = "";

    /// <summary>Its repeat's label.</summary>
    public string AgainLabel { get; init; } = "";

    /// <summary>The primary button removes or leaves; Enter in a field never presses it.</summary>
    public bool Destructive { get; init; }
}

/// <summary>The pure rules of the sync group's views.</summary>
public static class SyncView
{
    /// <summary>The join sheet's choices in the rows' order.</summary>
    public static IReadOnlyList<string> Initials { get; } = [SyncGroupInitial.Group, SyncGroupInitial.Merge, SyncGroupInitial.Local];

    /// <summary>syncPagePartOf: the page's part for <paramref name="st"/>.</summary>
    public static SyncPagePart PartOf(SyncGroupState st)
    {
        ArgumentNullException.ThrowIfNull(st);
        if (!st.Loaded)
        {
            return SyncPagePart.Loading;
        }
        if (st.NoStorage)
        {
            return SyncPagePart.NoStorage;
        }
        return st.Phase.Value == SyncGroupPhase.None ? SyncPagePart.SetUp : SyncPagePart.Group;
    }

    /// <summary>
    /// syncUnlocked: the group runs or failed its last round (Sync Now,
    /// Change Password…, Lock, Remove…, Resolve… are offered).
    /// </summary>
    public static bool Unlocked(SyncGroupState st)
    {
        ArgumentNullException.ThrowIfNull(st);
        return st.Phase.Value is SyncGroupPhase.Running or SyncGroupPhase.Error;
    }

    /// <summary>syncSheetFieldsOf: what the open sheet of <paramref name="st"/> shows.</summary>
    public static SyncSheetFields FieldsOf(SyncGroupState st)
    {
        ArgumentNullException.ThrowIfNull(st);
        var t = st.Texts;
        var f = st.Form;
        static SyncSheetFields NewPassword(SyncSheetFields s, string label, string again) =>
            s with { Password = true, Again = true, Strength = true, PasswordLabel = label, AgainLabel = again };
        var s = new SyncSheetFields();
        switch (st.Sheet)
        {
            case SyncSheet.Create:
                s = NewPassword(s, t.PasswordLabel, t.PasswordAgain) with { Device = true, Remember = true, Share = f.ShowShare };
                break;
            case SyncSheet.Join:
                s = s with { Password = true, PasswordLabel = t.PasswordLabel, Device = true, Remember = true, Initial = true, Share = f.ShowShare };
                break;
            case SyncSheet.Unlock:
                s = s with { Password = true, PasswordLabel = t.PasswordLabel, Remember = true };
                break;
            case SyncSheet.ChangePassword:
                s = NewPassword(s with { Current = true, CurrentLabel = t.CurrentPassword }, t.NewPassword, t.NewPasswordAgain);
                break;
            case SyncSheet.Remove:
                s = s with { NewKey = true, Destructive = true };
                if (f.NewKey)
                {
                    s = NewPassword(s with { Current = true, CurrentLabel = t.CurrentPassword }, t.NewPassword, t.NewPasswordAgain);
                }
                break;
            case SyncSheet.Leave:
                s = s with { DeleteFiles = true, Destructive = true };
                break;
            case SyncSheet.Conflicts:
                s = s with { Conflicts = true };
                break;
            default:
                break;
        }
        // The meter stands only once something is typed.
        return s with { Strength = s.Strength && f.Strength != SyncPasswordStrength.None };
    }

    /// <summary>syncSheetCanSubmit: the primary button may be pressed now.</summary>
    public static bool CanSubmit(SyncGroupState st)
    {
        ArgumentNullException.ThrowIfNull(st);
        if (st.Busy || st.Sheet == SyncSheet.None)
        {
            return false;
        }
        return st.Sheet == SyncSheet.Conflicts ? st.CanResolve : st.Form.CanSubmit;
    }

    /// <summary>syncStrengthWeak: the meter is drawn in the error colour.</summary>
    public static bool StrengthWeak(SyncPasswordStrength s) => s == SyncPasswordStrength.Weak;

    /// <summary>conflictsLine: the conflicts row's line on the page, the bar's sentence.</summary>
    public static string ConflictsLine(SyncGroupState st)
    {
        ArgumentNullException.ThrowIfNull(st);
        return st.Bar.Kind == SyncBarKind.Conflicts ? st.Bar.Text : "";
    }

    /// <summary>
    /// syncConflictsKey: everything the conflicts' rows show but the
    /// choices, so that a choice does not build them again.
    /// </summary>
    public static string ConflictsKey(IReadOnlyList<SyncConflictRow> rows, IReadOnlyList<SyncTakeAll> takeAll)
    {
        ArgumentNullException.ThrowIfNull(rows);
        ArgumentNullException.ThrowIfNull(takeAll);
        var b = new StringBuilder();
        foreach (var k in rows)
        {
            foreach (var s in new[] { k.Id, k.Subject, k.Kind, k.Local, k.Remote, k.RemoteName, k.RemoteDevice })
            {
                b.Append(s).Append(Field);
            }
            b.Append(Item);
        }
        foreach (var a in takeAll)
        {
            b.Append(a.DeviceId).Append(Field).Append(a.Text).Append(Item);
        }
        return b.ToString();
    }

    /// <summary>syncDevicesKey: everything the computers' rows show.</summary>
    public static string DevicesKey(IReadOnlyList<SyncDevice> devices, string removeLabel)
    {
        ArgumentNullException.ThrowIfNull(devices);
        var b = new StringBuilder(removeLabel);
        foreach (var d in devices)
        {
            b.Append(Item);
            foreach (var s in new[] { d.Id, d.Name, d.Line })
            {
                b.Append(s).Append(Field);
            }
            if (d.This)
            {
                b.Append('t');
            }
            if (d.CanRemove)
            {
                b.Append('r');
            }
        }
        return b.ToString();
    }

    /// <summary>syncDeviceName: this computer's proposed name, the first label of its host name.</summary>
    public static string DeviceName() => HostLabel(Environment.MachineName);

    /// <summary>syncHostLabel: the first label of <paramref name="host"/>.</summary>
    public static string HostLabel(string? host)
    {
        host = (host ?? "").Trim();
        var i = host.IndexOf('.', StringComparison.Ordinal);
        return i > 0 ? host[..i] : host;
    }

    // The separators of the keys (Go's 0 and 1 bytes).
    private const char Field = (char)0;
    private const char Item = (char)1;
}
