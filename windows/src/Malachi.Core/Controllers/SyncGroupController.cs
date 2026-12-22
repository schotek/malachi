// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/syncctl/controller.go (Controller, State, Form,
// Device, Conflict, Bar, Sheet); Swift: none yet (the Go reference came
// first; the GTK and Omarchy clients run it as it is).
//
// Preferences → Sync and the main window's bars of the sync group
// (docs/api.md §4.25; the design is docs/plans/instance-sync.md §7): the
// instances of the user — Malachi Mail on each of their computers — share
// the board and their settings through a folder of a web storage account,
// encrypted with a password only the user knows.
//
// The page by the group's phase. Without a web storage account: the
// sentence and Open Integrations. Without a group: the storage account (a
// choice when there are several) and Set Up Sync…, which asks the folder
// (syncGroup.probe) and opens the sheet that creates a group (the password
// twice) or joins the one there (the password once and what this
// computer's own decisions become); both with the computer's name,
// Remember for 30 days and what is shared. A group that ended without
// Leave says why above Set Up Sync…. Locked: Unlock…. Running or failing:
// the status line, the computer's name, the computers with Remove…,
// Conflicts with Resolve…, the waiting line, the key's date, the scopes,
// Sync Now, Change Password…, Lock and Leave the Sync Group….
//
// Go's call is Perform with the same rule: an owned call (one that holds
// the progress line) drops its reply when another owned call started
// since; every reply is dropped after Close. Passwords leave only in the
// calls' parameters and are dropped with their sheet; nothing typed is
// logged.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text;
using Malachi.Core.Api;
using Malachi.Core.Controllers.Infrastructure;
using Malachi.Core.I18n;
using Malachi.Core.SyncGroups;
using Malachi.Core.Text;
using Malachi.Core.Transport;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace Malachi.Core.Controllers;

/// <summary>syncctl.Sheet: the sheet open over the page.</summary>
public enum SyncSheet
{
    /// <summary>None.</summary>
    None,

    /// <summary>Create a sync group.</summary>
    Create,

    /// <summary>Join the group in the folder.</summary>
    Join,

    /// <summary>Unlock a locked group.</summary>
    Unlock,

    /// <summary>Change the password.</summary>
    ChangePassword,

    /// <summary>Remove another computer.</summary>
    Remove,

    /// <summary>Leave the group.</summary>
    Leave,

    /// <summary>The conflicts dialog.</summary>
    Conflicts,
}

/// <summary>syncctl.Bar's kind: what the main window's bar is about.</summary>
public enum SyncBarKind
{
    /// <summary>No bar.</summary>
    None,

    /// <summary>The group is locked: the action opens Unlock.</summary>
    Locked,

    /// <summary>Conflicts wait: the action opens the dialog.</summary>
    Conflicts,

    /// <summary>The group ended without Leave: the action opens Preferences → Sync.</summary>
    Ended,
}

/// <summary>syncctl.Storage: a web storage account to choose.</summary>
public sealed record SyncStorage(AccountId Id, string Name);

/// <summary>A button of the conflicts dialog's All as on “…” (Go's Storage with a device id).</summary>
public sealed record SyncTakeAll(string DeviceId, string Text);

/// <summary>syncctl.Device: a row of the computers.</summary>
public sealed record SyncDevice
{
    /// <summary>The device's id.</summary>
    public required string Id { get; init; }

    /// <summary>Its name, cleaned to one line.</summary>
    public required string Name { get; init; }

    /// <summary>The line under it ("this computer", "Last synced …").</summary>
    public required string Line { get; init; }

    /// <summary>It is this computer.</summary>
    public bool This { get; init; }

    /// <summary>Remove… (not this computer, the group unlocked).</summary>
    public bool CanRemove { get; init; }
}

/// <summary>
/// syncctl.Conflict: a row of the conflicts dialog, a case's (Subject its
/// subject) or a setting's (Key, Subject the setting's name).
/// </summary>
public sealed record SyncConflictRow
{
    /// <summary>The conflict's id.</summary>
    public required string Id { get; init; }

    /// <summary>The case's subject or the setting's name.</summary>
    public required string Subject { get; init; }

    /// <summary>What the conflict is about, in words.</summary>
    public required string Kind { get; init; }

    /// <summary>The setting's key; "" for a case.</summary>
    public string Key { get; init; } = "";

    /// <summary>This computer's version in words.</summary>
    public required string Local { get; init; }

    /// <summary>The other computer's version in words.</summary>
    public required string Remote { get; init; }

    /// <summary>The other computer's name.</summary>
    public required string RemoteName { get; init; }

    /// <summary>The other computer's id.</summary>
    public required string RemoteDevice { get; init; }

    /// <summary>The user's choice so far: <see cref="SyncGroupController.TakeLocal"/>, <see cref="SyncGroupController.TakeRemote"/> or "".</summary>
    public string Take { get; init; } = "";
}

/// <summary>syncctl.Bar: a bar of the main window ("" Text: none).</summary>
public sealed record SyncBar
{
    /// <summary>The bar's sentence.</summary>
    public string Text { get; init; } = "";

    /// <summary>Its button.</summary>
    public string Action { get; init; } = "";

    /// <summary>What it is about.</summary>
    public SyncBarKind Kind { get; init; }
}

/// <summary>syncctl.Scopes: what a computer shares with its group.</summary>
/// <param name="Board">The board.</param>
/// <param name="Settings">The settings.</param>
/// <param name="Tasks">The local task list.</param>
public readonly record struct SyncScopes(bool Board, bool Settings, bool Tasks)
{
    /// <summary>The scopes of the daemon's status, an absent tasks as on (Go scopesOf).</summary>
    /// <param name="s">The status's scopes.</param>
    /// <returns>What is shared.</returns>
    public static SyncScopes Of(SyncGroupScopes s)
    {
        ArgumentNullException.ThrowIfNull(s);
        return new(s.Board, s.Settings, s.TasksOn);
    }
}

/// <summary>
/// syncctl.Form: the open sheet's fields: whether a password is typed (never
/// the password), the problem under them, and the sheet's primary button.
/// </summary>
public sealed record SyncForm
{
    /// <summary>The sheet's title.</summary>
    public string Title { get; init; } = "";

    /// <summary>A (new) password is typed.</summary>
    public bool HasPassword { get; init; }

    /// <summary>Its repeat is typed.</summary>
    public bool HasAgain { get; init; }

    /// <summary>The current password is typed.</summary>
    public bool HasCurrent { get; init; }

    /// <summary>What is wrong with a new password ("" nothing).</summary>
    public string PasswordProblem { get; init; } = "";

    /// <summary>The meter's level of a new password; none on sheets that ask an existing one.</summary>
    public SyncPasswordStrength Strength { get; init; }

    /// <summary>The meter's line.</summary>
    public string StrengthText { get; init; } = "";

    /// <summary>This computer's name as typed.</summary>
    public string DeviceName { get; init; } = "";

    /// <summary>Remember for 30 days.</summary>
    public bool Remember { get; init; }

    /// <summary>What joining does with this computer's decisions.</summary>
    public SyncGroupInitial Initial { get; init; } = SyncGroupInitial.Group;

    /// <summary>Remove…'s Change the password.</summary>
    public bool NewKey { get; init; }

    /// <summary>Leave's Delete this computer's files.</summary>
    public bool DeleteFiles { get; init; }

    /// <summary>The board scope of a group created or joined.</summary>
    public bool ShareBoard { get; init; }

    /// <summary>The settings scope of a group created or joined.</summary>
    public bool ShareSettings { get; init; }

    /// <summary>The tasks scope of a group created or joined.</summary>
    public bool ShareTasks { get; init; }

    /// <summary>The sheet asks the scopes.</summary>
    public bool ShowShare { get; init; }

    /// <summary>The sheet's sentence.</summary>
    public string Body { get; init; } = "";

    /// <summary>The primary button.</summary>
    public string Primary { get; init; } = "";

    /// <summary>The primary button is enabled.</summary>
    public bool CanSubmit { get; init; }
}

/// <summary>
/// syncctl.State: everything the page, its sheets and the bars show. Every
/// string is plain text (never markup), translated; device names and
/// subjects come from other instances and mail.
/// </summary>
public sealed record SyncGroupState
{
    /// <summary>The group's phase.</summary>
    public SyncGroupPhase Phase { get; init; } = SyncGroupPhase.None;

    /// <summary>The first status came.</summary>
    public bool Loaded { get; init; }

    /// <summary>The web storage accounts.</summary>
    public IReadOnlyList<SyncStorage> Storages { get; init; } = [];

    /// <summary>The chosen one (the group's while in one); null none.</summary>
    public AccountId? Storage { get; init; }

    /// <summary>There is no web storage account (Open Integrations).</summary>
    public bool NoStorage { get; init; }

    /// <summary>Set Up Sync….</summary>
    public bool CanSetUp { get; init; }

    /// <summary>The sentence of a group that ended.</summary>
    public string Ended { get; init; } = "";

    /// <summary>The line about the last round.</summary>
    public string StatusLine { get; init; } = "";

    /// <summary>This computer's name in the group.</summary>
    public string DeviceName { get; init; } = "";

    /// <summary>The computers.</summary>
    public IReadOnlyList<SyncDevice> Devices { get; init; } = [];

    /// <summary>The conflicts waiting.</summary>
    public int Conflicts { get; init; }

    /// <summary>The line of changes waiting for mail.</summary>
    public string Waiting { get; init; } = "";

    /// <summary>The key's date.</summary>
    public string KeyNote { get; init; } = "";

    /// <summary>Sync Now.</summary>
    public bool CanSyncNow { get; init; }

    /// <summary>What this computer shares.</summary>
    public SyncScopes Scopes { get; init; }

    /// <summary>The scope switches are shown (a daemon that knows them).</summary>
    public bool ShowScopes { get; init; }

    /// <summary>The switch of the tasks too (a daemon that shares them).</summary>
    public bool ShowTasks { get; init; }

    /// <summary>They may be turned.</summary>
    public bool CanSetScopes { get; init; }

    /// <summary>The progress line.</summary>
    public string Progress { get; init; } = "";

    /// <summary>A call holds the page.</summary>
    public bool Busy { get; init; }

    /// <summary>The error line (the sheet's while one is open).</summary>
    public string Error { get; init; } = "";

    /// <summary>The open sheet.</summary>
    public SyncSheet Sheet { get; init; }

    /// <summary>Its fields.</summary>
    public SyncForm Form { get; init; } = new();

    /// <summary>The conflicts dialog's rows.</summary>
    public IReadOnlyList<SyncConflictRow> ConflictRows { get; init; } = [];

    /// <summary>The computers of All as on “…”, this one first.</summary>
    public IReadOnlyList<SyncTakeAll> TakeAll { get; init; } = [];

    /// <summary>The dialog's Resolve.</summary>
    public bool CanResolve { get; init; }

    /// <summary>The main window's bar.</summary>
    public SyncBar Bar { get; init; } = new();

    /// <summary>The fixed texts.</summary>
    public required SyncStrings Texts { get; init; }
}

/// <summary>syncctl.Controller: the page with the widgets replaced by a state.</summary>
/// <remarks>
/// Create it, and call it, on the UI thread; every event is raised there.
/// Subscribe, then call <see cref="Start"/>.
/// </remarks>
public sealed partial class SyncGroupController : IDisposable
{
    /// <summary>A conflict's choice of this computer's version.</summary>
    public const string TakeLocal = "local";

    /// <summary>A conflict's choice of the other computer's version.</summary>
    public const string TakeRemote = "remote";

    private readonly ControllerScope scope;
    private readonly ILogger logger;
    private readonly TimeProvider time;
    private readonly Func<DateTimeOffset, string> when;
    private readonly string hostName;
    private readonly SyncStrings texts = SyncText.Texts();

    private int op;
    private string busy = "";

    private SyncGroupStatus? status;
    private readonly List<SyncStorage> storages = [];
    private Dictionary<AccountId, string> accounts = [];
    private AccountId? chosen;
    private string errText = "";

    private SyncSheet sheet;
    private string password = "";
    private string again = "";
    private string current = "";
    private string deviceName = "";
    private bool remember = true;
    private SyncGroupInitial initial = SyncGroupInitial.Group;
    private string removing = "";
    private bool newKey;
    private bool deleteFiles;
    private bool shareBoard;
    private bool shareSettings;
    private bool shareTasks;
    private string sheetErr = "";
    private IReadOnlyList<SyncConflict> conflicts = [];
    private readonly Dictionary<string, string> takes = [];

    // activeAt: the last round Activated asked for; activating: one runs.
    private DateTimeOffset? activeAt;
    private bool activating;

    /// <summary>
    /// The least time between two rounds <see cref="Activated"/> asks for:
    /// switching between windows does not run a round each time (Go <c>ActivatedInterval</c>).
    /// </summary>
    public static readonly TimeSpan ActivatedInterval = TimeSpan.FromSeconds(30);

    /// <summary>The page over <paramref name="client"/>, on the calling (UI) thread (Go NewController).</summary>
    /// <param name="client">The daemon.</param>
    /// <param name="deviceName">Proposes this computer's name (its host name).</param>
    /// <param name="time">The clock; the system's when null.</param>
    /// <param name="when">Formats a moment in the user's words (a reminder, the key's expiry); the local date and time when null.</param>
    /// <param name="logger">Receives error codes, never a password or a name.</param>
    /// <param name="pending">Counts the page's background work; one of its own when null.</param>
    public SyncGroupController(
        RpcClient client,
        string deviceName = "",
        TimeProvider? time = null,
        Func<DateTimeOffset, string>? when = null,
        ILogger<SyncGroupController>? logger = null,
        PendingWork? pending = null)
    {
        ArgumentNullException.ThrowIfNull(client);
        Client = client;
        hostName = deviceName ?? "";
        this.time = time ?? TimeProvider.System;
        this.when = when ?? (t => t.ToLocalTime().ToString("yyyy-MM-dd HH:mm", CultureInfo.InvariantCulture));
        this.logger = (ILogger?)logger ?? NullLogger.Instance;
        scope = new ControllerScope(pending);
    }

    /// <summary>The state changed: read <see cref="State"/> again (Go <c>OnChange</c>).</summary>
    public event EventHandler? Changed;

    /// <summary>Open Integrations (Go <c>OnOpenIntegrations</c>).</summary>
    public event EventHandler? OpenIntegrationsRequested;

    /// <summary>The daemon.</summary>
    public RpcClient Client { get; }

    /// <summary>The page was closed.</summary>
    public bool IsClosed => scope.IsClosed;

    /// <summary>The last status the daemon gave; null before the first.</summary>
    public SyncGroupStatus? Status => status;

    /// <summary>Asks the status and the storage accounts.</summary>
    public void Start()
    {
        scope.VerifyAccess();
        Refresh();
        LoadStorages();
        RaiseChanged();
    }

    /// <summary>The page went away; late replies are dropped and the sheet with its passwords forgotten.</summary>
    public void Close()
    {
        if (IsClosed)
        {
            return;
        }
        op++;
        ClearSheet();
        scope.Close();
    }

    /// <inheritdoc/>
    public void Dispose() => Close();

    /// <summary>Takes notify.syncGroupState.</summary>
    public void HandleStatus(SyncGroupStatus st)
    {
        ArgumentNullException.ThrowIfNull(st);
        SetStatus(st);
        RaiseChanged();
    }

    /// <summary>Takes notify.accountsChanged: a storage account may have come or gone.</summary>
    public void HandleAccountsChanged() => LoadStorages();

    private static int ConflictCount(SyncGroupStatus? st) => st?.Conflicts ?? 0;

    private void SetStatus(SyncGroupStatus st)
    {
        var old = status;
        status = st;
        if (st.StorageAccountId is { } id)
        {
            chosen = id;
        }
        if (sheet == SyncSheet.Conflicts && ConflictCount(st) == 0)
        {
            ClearSheet();
        }
        if (sheet == SyncSheet.Conflicts && (old is null || ConflictCount(old) != ConflictCount(st)))
        {
            LoadConflicts();
        }
        if (sheet == SyncSheet.Unlock && st.Phase != SyncGroupPhase.Locked)
        {
            ClearSheet();
        }
    }

    private void Refresh() =>
        Call(API.SyncGroupStatus, new EmptyParams(), owned: false, outcome =>
        {
            if (outcome.TryGetValue(out var st, out _))
            {
                SetStatus(st);
            }
        });

    private void LoadStorages() =>
        Call(API.AccountList, new EmptyParams(), owned: false, outcome =>
        {
            if (!outcome.TryGetValue(out var res, out _))
            {
                return;
            }
            storages.Clear();
            accounts = [];
            foreach (var a in res.Accounts)
            {
                var name = a.Config.Name.Trim();
                accounts[a.Id] = name;
                if (a.Config.Kind?.Value != AccountKind.Storage)
                {
                    continue;
                }
                if (name.Length == 0 && a.Config.Storage is { } sc)
                {
                    name = sc.ServerUrl;
                }
                storages.Add(new SyncStorage(a.Id, name));
            }
            if (!storages.Any(s => s.Id == chosen))
            {
                chosen = storages.Count > 0 ? storages[0].Id : (AccountId?)null;
            }
        });

    // --- the page --------------------------------------------------------

    /// <summary>Picks the storage account of Set Up Sync….</summary>
    public void ChooseStorage(AccountId id)
    {
        if (InGroup)
        {
            return;
        }
        chosen = id;
        RaiseChanged();
    }

    /// <summary>The page's Open Integrations.</summary>
    public void OpenIntegrations() => scope.Guard(() => OpenIntegrationsRequested?.Invoke(this, EventArgs.Empty));

    /// <summary>Asks the folder of the chosen storage and opens the sheet that creates or joins its group.</summary>
    public void SetUp()
    {
        if (busy.Length > 0 || InGroup || chosen is not { } storage)
        {
            return;
        }
        errText = "";
        busy = texts.Checking;
        Call(API.SyncGroupProbe, new SyncGroupProbeParams { StorageAccountId = storage }, owned: true, outcome =>
        {
            if (!outcome.TryGetValue(out var res, out var error))
            {
                errText = Failure(texts.Checking, error);
            }
            else if (res.HasGroup && !res.Supported)
            {
                errText = texts.Unsupported;
            }
            else
            {
                OpenSheet(res.HasGroup ? SyncSheet.Join : SyncSheet.Create);
            }
        });
        RaiseChanged();
    }

    /// <summary>Opens the sheet that unlocks the group.</summary>
    public void Unlock()
    {
        if (Phase == SyncGroupPhase.Locked)
        {
            OpenSheet(SyncSheet.Unlock);
            RaiseChanged();
        }
    }

    /// <summary>Opens Change Password….</summary>
    public void ChangePassword()
    {
        if (Unlocked)
        {
            OpenSheet(SyncSheet.ChangePassword);
            RaiseChanged();
        }
    }

    /// <summary>Asks before removing the computer.</summary>
    public void Remove(string deviceId)
    {
        if (!Unlocked || status is null || deviceId == status.DeviceId || !status.Devices.Any(d => d.Id == deviceId))
        {
            return;
        }
        OpenSheet(SyncSheet.Remove);
        removing = deviceId;
        RaiseChanged();
    }

    /// <summary>Asks before this computer leaves the group.</summary>
    public void Leave()
    {
        if (InGroup)
        {
            OpenSheet(SyncSheet.Leave);
            RaiseChanged();
        }
    }

    /// <summary>Forgets the key until the password is typed again.</summary>
    public void Lock()
    {
        if (!Unlocked || busy.Length > 0)
        {
            return;
        }
        busy = texts.Lock;
        Call(API.SyncGroupLock, new EmptyParams(), owned: true, outcome =>
        {
            if (!outcome.TryGetValue(out var st, out var error))
            {
                errText = Failure(texts.Lock, error);
                return;
            }
            SetStatus(st);
        });
        RaiseChanged();
    }

    /// <summary>Runs a round.</summary>
    public void SyncNow()
    {
        if (!Unlocked || busy.Length > 0)
        {
            return;
        }
        busy = texts.Syncing;
        Call(API.SyncGroupNow, new EmptyParams(), owned: true, outcome =>
        {
            if (!outcome.TryGetValue(out var st, out var error))
            {
                errText = Failure(texts.SyncNow, error);
                return;
            }
            SetStatus(st);
        });
        RaiseChanged();
    }

    /// <summary>
    /// A window of the app became active. In a group whose key is known it
    /// asks the daemon for a round (syncGroup.now), at most once in
    /// <see cref="ActivatedInterval"/> and never while another runs, so that
    /// what changed elsewhere while the app was in the background comes at
    /// once. Nothing shows: no progress line, and a failure only waits for
    /// the next round (the status says what went wrong).
    /// </summary>
    public void Activated()
    {
        if (IsClosed || activating || busy.Length > 0 || !Unlocked)
        {
            return;
        }
        var t = time.GetUtcNow();
        if (activeAt is { } last && t - last < ActivatedInterval && t - last >= TimeSpan.Zero)
        {
            return;
        }
        activeAt = t;
        activating = true;
        Call(API.SyncGroupNow, new EmptyParams(), owned: false, outcome =>
        {
            activating = false;
            if (outcome.TryGetValue(out var st, out _))
            {
                SetStatus(st);
            }
        });
    }

    /// <summary>Opens the conflicts dialog.</summary>
    public void Resolve()
    {
        if (!Unlocked || ConflictCount(status) == 0)
        {
            return;
        }
        OpenSheet(SyncSheet.Conflicts);
        LoadConflicts();
        RaiseChanged();
    }

    private void LoadConflicts() =>
        Call(API.SyncGroupConflicts, new EmptyParams(), owned: false, outcome =>
        {
            if (!outcome.TryGetValue(out var res, out var error))
            {
                sheetErr = Failure(texts.ConflictsTitle, error);
                return;
            }
            conflicts = res.Conflicts;
            foreach (var id in takes.Keys.ToList())
            {
                if (!conflicts.Any(k => k.Id == id))
                {
                    takes.Remove(id);
                }
            }
        });

    // --- the sheets ------------------------------------------------------

    private void OpenSheet(SyncSheet s)
    {
        ClearSheet();
        sheet = s;
        deviceName = status?.DeviceName is { Length: > 0 } n ? n : hostName;
        initial = SyncGroupInitial.Group;
        remember = true;
        shareBoard = shareSettings = shareTasks = true;
    }

    // Drops the sheet and its passwords.
    private void ClearSheet()
    {
        sheet = SyncSheet.None;
        password = again = current = "";
        removing = "";
        newKey = deleteFiles = false;
        sheetErr = "";
        takes.Clear();
        conflicts = [];
    }

    /// <summary>The sheet's (new) password field.</summary>
    public void SetPassword(string s)
    {
        password = s ?? "";
        sheetErr = "";
        RaiseChanged();
    }

    /// <summary>The repeat of the new password.</summary>
    public void SetAgain(string s)
    {
        again = s ?? "";
        sheetErr = "";
        RaiseChanged();
    }

    /// <summary>The current password (Change Password…, Remove with a new password).</summary>
    public void SetCurrent(string s)
    {
        current = s ?? "";
        sheetErr = "";
        RaiseChanged();
    }

    /// <summary>This computer's name.</summary>
    public void SetDeviceName(string s)
    {
        deviceName = s ?? "";
        RaiseChanged();
    }

    /// <summary>Remember for 30 days.</summary>
    public void SetRemember(bool on)
    {
        remember = on;
        RaiseChanged();
    }

    /// <summary>What joining does with this computer's decisions.</summary>
    public void SetInitial(SyncGroupInitial i)
    {
        if (i.IsValid)
        {
            initial = i;
            RaiseChanged();
        }
    }

    /// <summary>The create and join sheets' Share the board.</summary>
    public void SetShareBoard(bool on)
    {
        shareBoard = on;
        RaiseChanged();
    }

    /// <summary>The create and join sheets' Share settings.</summary>
    public void SetShareSettings(bool on)
    {
        shareSettings = on;
        RaiseChanged();
    }

    /// <summary>The create and join sheets' Share tasks.</summary>
    public void SetShareTasks(bool on)
    {
        shareTasks = on;
        RaiseChanged();
    }

    /// <summary>
    /// Turns what this computer shares with its group (syncGroup.setScopes).
    /// The switches show the change at once; a refusal takes it back with
    /// its sentence. Tasks go only to a daemon that shares them.
    /// </summary>
    public void SetScopes(SyncScopes want)
    {
        if (!InGroup || busy.Length > 0 || status?.Scopes is not { } old)
        {
            return;
        }
        if (want == SyncScopes.Of(old))
        {
            return;
        }
        var next = new SyncGroupScopes { Board = want.Board, Settings = want.Settings };
        var p = new SyncGroupSetScopesParams { Board = want.Board, Settings = want.Settings };
        if (old.Tasks is not null)
        {
            next = next with { Tasks = want.Tasks };
            p = p with { Tasks = want.Tasks };
        }
        status = status with { Scopes = next };
        errText = "";
        Call(API.SyncGroupSetScopes, p, owned: false, outcome =>
        {
            if (!outcome.TryGetValue(out var st, out var error))
            {
                if (status is { Scopes: { } shown } cur && SyncScopes.Of(shown) == want)
                {
                    status = cur with { Scopes = old };
                }
                errText = Failure(texts.WhatIsShared, error);
                return;
            }
            SetStatus(st);
        });
        RaiseChanged();
    }

    /// <summary>Remove…'s Change the password.</summary>
    public void SetNewKey(bool on)
    {
        newKey = on;
        RaiseChanged();
    }

    /// <summary>Leave's Delete this computer's files.</summary>
    public void SetDeleteFiles(bool on)
    {
        deleteFiles = on;
        RaiseChanged();
    }

    /// <summary>Picks a conflict's side (<see cref="TakeLocal"/> or <see cref="TakeRemote"/>).</summary>
    public void Choose(string id, string take)
    {
        if (sheet != SyncSheet.Conflicts || (take != TakeLocal && take != TakeRemote))
        {
            return;
        }
        takes[id] = take;
        RaiseChanged();
    }

    /// <summary>Picks every conflict as on the computer (this one's id: local).</summary>
    public void ChooseAll(string deviceId)
    {
        if (sheet != SyncSheet.Conflicts || status is null)
        {
            return;
        }
        foreach (var k in conflicts)
        {
            if (deviceId == status.DeviceId)
            {
                takes[k.Id] = TakeLocal;
            }
            else if (deviceId == k.RemoteDevice)
            {
                takes[k.Id] = TakeRemote;
            }
        }
        RaiseChanged();
    }

    /// <summary>Closes the sheet.</summary>
    public void Cancel()
    {
        if (sheet != SyncSheet.None && busy.Length == 0)
        {
            ClearSheet();
            RaiseChanged();
        }
    }

    /// <summary>The sheet's primary button.</summary>
    public void Submit()
    {
        var f = Form();
        if (!f.CanSubmit || busy.Length > 0)
        {
            return;
        }
        void Done(Outcome<SyncGroupStatus> outcome)
        {
            if (!outcome.TryGetValue(out var st, out var error))
            {
                sheetErr = Failure(f.Primary, error);
                return;
            }
            ClearSheet();
            SetStatus(st);
        }
        var name = deviceName.Trim();
        switch (sheet)
        {
            case SyncSheet.Create when chosen is { } storage:
                busy = texts.Create;
                Call(API.SyncGroupCreate, new SyncGroupCreateParams
                {
                    StorageAccountId = storage,
                    Password = password,
                    DeviceName = name,
                    Remember = remember,
                    Scopes = Scopes(),
                }, owned: true, Done);
                break;
            case SyncSheet.Join when chosen is { } storage:
                busy = texts.Join;
                Call(API.SyncGroupJoin, new SyncGroupJoinParams
                {
                    StorageAccountId = storage,
                    Password = password,
                    DeviceName = name,
                    Initial = initial,
                    Remember = remember,
                    Scopes = Scopes(),
                }, owned: true, Done);
                break;
            case SyncSheet.Unlock:
                busy = texts.Unlock;
                Call(API.SyncGroupUnlock, new SyncGroupUnlockParams { Password = password, Remember = remember }, owned: true, Done);
                break;
            case SyncSheet.ChangePassword:
                busy = texts.Save;
                Call(API.SyncGroupChangePassword, new SyncGroupChangePasswordParams { OldPassword = current, NewPassword = password }, owned: true, outcome =>
                {
                    if (outcome.IsSuccess)
                    {
                        Refresh(); // changePassword answers the status too; ask anew for the key's date
                    }
                    Done(outcome);
                });
                break;
            case SyncSheet.Remove:
                busy = texts.Remove;
                Call(API.SyncGroupRemoveDevice, new SyncGroupRemoveDeviceParams
                {
                    DeviceId = removing,
                    Password = newKey ? current : null,
                    NewPassword = newKey ? password : null,
                }, owned: true, Done);
                break;
            case SyncSheet.Leave:
                busy = texts.LeaveAction;
                Call(API.SyncGroupLeave, new SyncGroupLeaveParams { DeleteMyFiles = deleteFiles }, owned: true, outcome =>
                {
                    if (!outcome.IsSuccess)
                    {
                        sheetErr = Failure(f.Primary, outcome.Error);
                        return;
                    }
                    ClearSheet();
                    Refresh();
                });
                break;
            case SyncSheet.Conflicts:
                var choices = conflicts
                    .Where(k => takes.GetValueOrDefault(k.Id) is { Length: > 0 })
                    .Select(k => new SyncConflictChoice { Id = k.Id, Take = takes[k.Id] })
                    .ToList();
                busy = texts.Resolve;
                Call(API.SyncGroupResolve, new SyncGroupResolveParams { Choices = choices }, owned: true, outcome =>
                {
                    if (!outcome.TryGetValue(out var st, out var error))
                    {
                        sheetErr = Failure(texts.ConflictsTitle, error);
                        return;
                    }
                    SetStatus(st);
                    if (ConflictCount(st) > 0)
                    {
                        LoadConflicts();
                        return;
                    }
                    ClearSheet();
                });
                break;
        }
        RaiseChanged();
    }

    // The sheet's Share switches as create and join send them.
    private SyncGroupScopes Scopes() => new() { Board = shareBoard, Settings = shareSettings, Tasks = shareTasks };

    // --- the state -------------------------------------------------------

    private SyncGroupPhase Phase => status?.Phase ?? SyncGroupPhase.None;

    private bool InGroup => Phase != SyncGroupPhase.None;

    private bool Unlocked => Phase == SyncGroupPhase.Running || Phase == SyncGroupPhase.Error;

    private SyncForm Form()
    {
        var t = texts;
        var trimmed = deviceName.Trim();
        var named = trimmed.Length > 0 && Encoding.UTF8.GetByteCount(trimmed) <= API.Limits.MaxSyncGroupDeviceName;
        string problem = "", strengthText = "";
        var strength = SyncPasswordStrength.None;
        bool NewOk()
        {
            problem = SyncText.PasswordProblem(password, again);
            strength = SyncPassword.Strength(password);
            strengthText = SyncPassword.StrengthText(strength);
            return password.Length > 0 && again == password && problem.Length == 0;
        }
        var typed = password.Length > 0 && Encoding.UTF8.GetByteCount(password) <= API.Limits.MaxSyncGroupPasswordBytes;
        string title = "", primary = "", body = "";
        var canSubmit = false;
        switch (sheet)
        {
            case SyncSheet.Create:
                (title, primary, body) = (t.CreateTitle, t.Create, t.PasswordWarning);
                canSubmit = NewOk() && named;
                break;
            case SyncSheet.Join:
                (title, primary) = (t.JoinTitle, t.Join);
                canSubmit = typed && named;
                break;
            case SyncSheet.Unlock:
                (title, primary) = (t.UnlockTitle, t.Unlock);
                canSubmit = typed;
                break;
            case SyncSheet.ChangePassword:
                (title, primary, body) = (t.ChangePasswordTitle, t.Save, t.PasswordWarning);
                canSubmit = current.Length > 0 && NewOk() && password != current;
                break;
            case SyncSheet.Remove:
                title = SyncText.FormatName(t.RemoveTitle, DeviceNameOf(removing));
                (primary, body) = (t.Remove, t.RemoveBody);
                canSubmit = !newKey || (current.Length > 0 && NewOk());
                break;
            case SyncSheet.Leave:
                (title, primary, body) = (t.LeaveTitle, t.LeaveAction, t.LeaveBody);
                canSubmit = true;
                break;
            case SyncSheet.Conflicts:
                (title, primary, body) = (t.ConflictsTitle, t.Resolve, t.ConflictsIntro);
                canSubmit = takes.Count > 0;
                break;
        }
        return new SyncForm
        {
            Title = title,
            HasPassword = password.Length > 0,
            HasAgain = again.Length > 0,
            HasCurrent = current.Length > 0,
            PasswordProblem = problem,
            Strength = strength,
            StrengthText = strengthText,
            DeviceName = deviceName,
            Remember = remember,
            Initial = initial,
            NewKey = newKey,
            DeleteFiles = deleteFiles,
            ShareBoard = shareBoard,
            ShareSettings = shareSettings,
            ShareTasks = shareTasks,
            ShowShare = sheet is SyncSheet.Create or SyncSheet.Join,
            Body = body,
            Primary = TrimEllipsis(primary),
            CanSubmit = canSubmit,
        };
    }

    private static string TrimEllipsis(string s) => s.EndsWith('…') ? s[..^1] : s;

    private string DeviceNameOf(string id) =>
        status?.Devices.FirstOrDefault(d => d.Id == id) is { } d ? SyncText.CleanName(d.Name) : "";

    /// <summary>The page now.</summary>
    public SyncGroupState State()
    {
        var t = texts;
        var now = time.GetUtcNow();
        var st = status;
        var inGroup = InGroup;
        var form = sheet != SyncSheet.None ? Form() : new SyncForm();
        var error = sheet != SyncSheet.None && sheetErr.Length > 0 ? sheetErr : errText;
        var s = new SyncGroupState
        {
            Phase = Phase,
            Loaded = st is not null,
            Storages = [.. storages],
            Storage = chosen,
            Busy = busy.Length > 0,
            Progress = busy,
            Error = error,
            Sheet = sheet,
            Form = form,
            Texts = t,
            NoStorage = storages.Count == 0 && !inGroup,
        };
        if (st is null)
        {
            return s;
        }
        if (!inGroup)
        {
            s = s with { CanSetUp = chosen is not null && busy.Length == 0, Ended = SyncText.EndedText(st.Ended) };
        }
        else
        {
            s = s with
            {
                StatusLine = SyncText.StatusLine(st, now),
                DeviceName = SyncText.CleanName(st.DeviceName),
                Conflicts = ConflictCount(st),
                Waiting = SyncText.WaitingLine(st.Waiting ?? 0),
                KeyNote = st.KeyRemembered == true && st.KeyExpires is { } exp ? SyncText.FormatName(t.KeyRememberedNote, when(exp)) : "",
                CanSyncNow = Unlocked && busy.Length == 0,
                Scopes = st.Scopes is { } sc ? SyncScopes.Of(sc) : default,
                ShowScopes = st.Scopes is not null,
                ShowTasks = st.Scopes?.Tasks is not null,
                CanSetScopes = st.Scopes is not null && busy.Length == 0,
                Devices = [.. st.Devices.Select(d => new SyncDevice
                {
                    Id = d.Id,
                    Name = SyncText.CleanName(d.Name),
                    Line = SyncText.DeviceLine(d, now),
                    This = d.IsThis,
                    CanRemove = !d.IsThis && Unlocked,
                })],
            };
        }
        if (sheet == SyncSheet.Conflicts)
        {
            var seen = new HashSet<string>(StringComparer.Ordinal);
            var takeAll = new List<SyncTakeAll> { new(st.DeviceId ?? "", SyncText.FormatName(t.TakeAll, SyncText.CleanName(st.DeviceName))) };
            var rows = new List<SyncConflictRow>();
            foreach (var k in conflicts)
            {
                var name = SyncText.CleanName(k.RemoteName);
                var row = new SyncConflictRow
                {
                    Id = k.Id,
                    Subject = SyncText.CleanName(k.Subject),
                    Kind = SyncText.KindText(k.Kind),
                    Local = SyncText.VersionText(k.Kind, k.Local, when),
                    Remote = SyncText.VersionText(k.Kind, k.Remote, when),
                    RemoteName = name,
                    RemoteDevice = k.RemoteDevice,
                    Take = takes.GetValueOrDefault(k.Id) ?? "",
                };
                if (k.Kind == SyncConflict.SettingKind)
                {
                    var key = k.Key ?? "";
                    var (local, remote) = SyncSettingText.SettingValues(key, k.Local.Value, k.Remote.Value, accounts);
                    row = row with { Key = key, Subject = SyncSettingText.SettingName(key), Local = local, Remote = remote };
                }
                rows.Add(row);
                if (seen.Add(k.RemoteDevice))
                {
                    takeAll.Add(new SyncTakeAll(k.RemoteDevice, SyncText.FormatName(t.TakeAll, name)));
                }
            }
            s = s with { ConflictRows = rows, TakeAll = takeAll, CanResolve = form.CanSubmit && busy.Length == 0 };
        }
        if (st.Phase == SyncGroupPhase.Locked)
        {
            s = s with { Bar = new SyncBar { Kind = SyncBarKind.Locked, Text = t.LockedBar, Action = t.EnterPassword } };
        }
        else if (ConflictCount(st) > 0)
        {
            s = s with { Bar = new SyncBar { Kind = SyncBarKind.Conflicts, Text = SyncText.ConflictsBar(ConflictCount(st)), Action = t.ConflictsAction } };
        }
        else if (st.Ended is not null)
        {
            s = s with { Bar = new SyncBar { Kind = SyncBarKind.Ended, Text = SyncText.EndedText(st.Ended), Action = t.SetUp } };
        }
        return s;
    }

    // --- calls -----------------------------------------------------------

    // Go call: runs method in the background and then done on the UI
    // thread, unless the page closed or (owned) another owned call started
    // since. Owned calls hold the progress line. Create and join derive the
    // key from the password (Argon2id) and write to the storage; resolve
    // and a new password run a round: every call but the reads waits
    // SyncGroupTimeouts.LongCall, as the method says.
    private void Call<TParams, TResult>(RpcMethod<TParams, TResult> method, TParams parameters, bool owned, Action<Outcome<TResult>> done)
    {
        if (IsClosed)
        {
            return;
        }
        if (owned)
        {
            op++;
        }
        var my = op;
        scope.Perform(Client, method, parameters, outcome =>
        {
            if (IsClosed || (owned && my != op))
            {
                return;
            }
            if (owned)
            {
                busy = "";
            }
            done(outcome);
            RaiseChanged();
        });
    }

    // failure: the password and the group's own errors in the page's
    // words, others by RpcErrorText.
    private string Failure(string what, Exception? error)
    {
        if (RpcErrorText.DaemonError(error) is { } e)
        {
            LogFailed(logger, e.Code.Value);
            switch (e.Code.Value)
            {
                case ErrorCode.SyncGroupWrongPassword:
                    return L10n.T("The password is not right.");
                case ErrorCode.SyncGroupExists:
                    return L10n.T("The folder already holds a sync group: join it instead.");
                case ErrorCode.SyncGroupFormatUnsupported:
                    return texts.Unsupported;
                case ErrorCode.SyncGroupCorrupt:
                case ErrorCode.SyncGroupNotFound:
                    return SyncText.ErrorText(e.Code.Name);
            }
        }
        var s = RpcErrorText.Text(TrimEllipsis(what), error);
        return s.Length > 0 ? s : L10n.T("Sync failed.");
    }

    private void RaiseChanged()
    {
        if (IsClosed || Changed is not { } handlers)
        {
            return;
        }
        foreach (var handler in handlers.GetInvocationList())
        {
            scope.Guard(() => ((EventHandler)handler).Invoke(this, EventArgs.Empty));
        }
    }

    [LoggerMessage(Level = LogLevel.Information, Message = "sync group call failed: code {Code}")]
    private static partial void LogFailed(ILogger logger, int code);
}
