// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/syncctl/text.go (Strings, Texts, ConflictsBar,
// EndedText, StatusLine, ErrorText, DeviceLine, WaitingLine,
// PasswordProblem, VersionText, KindText) and the controller's cleanName;
// Swift: none yet (the Go reference came first; the Omarchy client is its
// first port).
//
// The texts of Preferences → Sync, its sheets, the conflicts dialog and
// the main window's bars (docs/api.md §4.25, docs/plans/instance-sync.md
// §7). Go's Translator is L10n; the board's names (Board, a state, Status,
// relative times) are Board.Text's, as Go takes them from ui/internal/board.
// Every string is plain text: a computer's name and a subject come from
// other instances and mail and are cleaned to one line (CleanName).

using System;
using System.Globalization;
using System.Text;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.I18n;

namespace Malachi.Core.SyncGroups;

/// <summary>syncctl.Strings: the fixed texts of the page, its sheets and its bars.</summary>
public sealed record SyncStrings
{
    /// <summary>The page's title (Preferences → Sync).</summary>
    public string PageTitle { get; init; } = "";

    /// <summary>The page's sentence under its title.</summary>
    public string PageIntro { get; init; } = "";

    /// <summary>The page without a web storage account.</summary>
    public string NoStorage { get; init; } = "";

    /// <summary>The button to Preferences → Integrations.</summary>
    public string OpenIntegrations { get; init; } = "";

    /// <summary>The row of the storage account.</summary>
    public string StorageLabel { get; init; } = "";

    /// <summary>Set Up Sync….</summary>
    public string SetUp { get; init; } = "";

    /// <summary>The progress line of syncGroup.probe.</summary>
    public string Checking { get; init; } = "";

    /// <summary>The heading of this computer's name.</summary>
    public string ThisComputer { get; init; } = "";

    /// <summary>The field of this computer's name.</summary>
    public string DeviceNameLabel { get; init; } = "";

    /// <summary>The heading of the computers.</summary>
    public string Devices { get; init; } = "";

    /// <summary>The line under this computer.</summary>
    public string ThisDevice { get; init; } = "";

    /// <summary>Remove….</summary>
    public string Remove { get; init; } = "";

    /// <summary>Sync Now.</summary>
    public string SyncNow { get; init; } = "";

    /// <summary>The progress line of a round.</summary>
    public string Syncing { get; init; } = "";

    /// <summary>Change Password….</summary>
    public string ChangePassword { get; init; } = "";

    /// <summary>Lock.</summary>
    public string Lock { get; init; } = "";

    /// <summary>Leave the Sync Group….</summary>
    public string Leave { get; init; } = "";

    /// <summary>Unlock….</summary>
    public string Unlock { get; init; } = "";

    /// <summary>Remember for 30 days.</summary>
    public string RememberLabel { get; init; } = "";

    /// <summary>The hint under it.</summary>
    public string RememberHint { get; init; } = "";

    /// <summary>The row of the conflicts.</summary>
    public string ConflictsLabel { get; init; } = "";

    /// <summary>Resolve….</summary>
    public string Resolve { get; init; } = "";

    /// <summary>The heading of the scopes.</summary>
    public string WhatIsShared { get; init; } = "";

    /// <summary>What the board scope shares.</summary>
    public string WhatIsSharedBoard { get; init; } = "";

    /// <summary>The switch of the board scope.</summary>
    public string ShareBoard { get; init; } = "";

    /// <summary>The switch of the settings scope.</summary>
    public string ShareSettings { get; init; } = "";

    /// <summary>What the settings scope shares.</summary>
    public string WhatIsSharedSettings { get; init; } = "";

    /// <summary>The switch of the tasks scope.</summary>
    public string ShareTasks { get; init; } = "";

    /// <summary>What the tasks scope shares.</summary>
    public string WhatIsSharedTasks { get; init; } = "";

    /// <summary>The heading of the sheets' scope check boxes.</summary>
    public string ShareLabel { get; init; } = "";

    /// <summary>The key's date; %s is a date.</summary>
    public string KeyRememberedNote { get; init; } = "";

    /// <summary>The create sheet's title.</summary>
    public string CreateTitle { get; init; } = "";

    /// <summary>The join sheet's title.</summary>
    public string JoinTitle { get; init; } = "";

    /// <summary>The unlock sheet's title.</summary>
    public string UnlockTitle { get; init; } = "";

    /// <summary>The change password sheet's title.</summary>
    public string ChangePasswordTitle { get; init; } = "";

    /// <summary>The password field.</summary>
    public string PasswordLabel { get; init; } = "";

    /// <summary>Its repeat.</summary>
    public string PasswordAgain { get; init; } = "";

    /// <summary>The current password field.</summary>
    public string CurrentPassword { get; init; } = "";

    /// <summary>The new password field.</summary>
    public string NewPassword { get; init; } = "";

    /// <summary>Its repeat.</summary>
    public string NewPasswordAgain { get; init; } = "";

    /// <summary>The warning of a new password.</summary>
    public string PasswordWarning { get; init; } = "";

    /// <summary>Create.</summary>
    public string Create { get; init; } = "";

    /// <summary>Join.</summary>
    public string Join { get; init; } = "";

    /// <summary>Cancel.</summary>
    public string Cancel { get; init; } = "";

    /// <summary>Save.</summary>
    public string Save { get; init; } = "";

    /// <summary>The heading of the join sheet's choice.</summary>
    public string InitialLabel { get; init; } = "";

    /// <summary>Take the group's.</summary>
    public string InitialGroup { get; init; } = "";

    /// <summary>Merge.</summary>
    public string InitialMerge { get; init; } = "";

    /// <summary>Keep this computer's.</summary>
    public string InitialLocal { get; init; } = "";

    /// <summary>Its hint.</summary>
    public string InitialGroupHint { get; init; } = "";

    /// <summary>Its hint.</summary>
    public string InitialMergeHint { get; init; } = "";

    /// <summary>Its hint.</summary>
    public string InitialLocalHint { get; init; } = "";

    /// <summary>The remove question; %s is a computer's name.</summary>
    public string RemoveTitle { get; init; } = "";

    /// <summary>Its body.</summary>
    public string RemoveBody { get; init; } = "";

    /// <summary>Its check box.</summary>
    public string RemoveNewKey { get; init; } = "";

    /// <summary>The check box's hint.</summary>
    public string RemoveNewKeyHint { get; init; } = "";

    /// <summary>The leave question.</summary>
    public string LeaveTitle { get; init; } = "";

    /// <summary>Its body.</summary>
    public string LeaveBody { get; init; } = "";

    /// <summary>Its check box.</summary>
    public string LeaveDeleteFiles { get; init; } = "";

    /// <summary>Its button.</summary>
    public string LeaveAction { get; init; } = "";

    /// <summary>The conflicts dialog's title.</summary>
    public string ConflictsTitle { get; init; } = "";

    /// <summary>Its sentence.</summary>
    public string ConflictsIntro { get; init; } = "";

    /// <summary>The choice of this computer's version.</summary>
    public string TakeThis { get; init; } = "";

    /// <summary>All as on a computer; %s is its name.</summary>
    public string TakeAll { get; init; } = "";

    /// <summary>A group of a newer version.</summary>
    public string Unsupported { get; init; } = "";

    /// <summary>The main window's bar of a locked group.</summary>
    public string LockedBar { get; init; } = "";

    /// <summary>Its button.</summary>
    public string EnterPassword { get; init; } = "";

    /// <summary>The conflicts bar's button.</summary>
    public string ConflictsAction { get; init; } = "";
}

/// <summary>syncctl's texts.</summary>
public static class SyncText
{
    /// <summary>The most characters of a cleaned name (Go cleanName).</summary>
    public const int NameCharacters = 60;

    /// <summary>syncctl.Texts: the fixed texts.</summary>
    public static SyncStrings Texts() =>
        new()
        {
            // TRANSLATORS: a page of Preferences: sharing the board between the user's computers through their web storage.
            PageTitle = L10n.T("Sync"),
            PageIntro = L10n.T("Share the board, settings and tasks between your computers through a folder of your web storage. The files are encrypted with a password only you know."),
            // TRANSLATORS: the Sync page when no web storage account exists.
            NoStorage = L10n.T("Add a web storage account in Integrations first."),
            OpenIntegrations = L10n.T("Open Integrations"),
            StorageLabel = L10n.T("Web Storage"),
            // TRANSLATORS: button of the Sync page: create a sync group or join the one in the folder.
            SetUp = L10n.T("Set Up Sync…"),
            Checking = L10n.T("Looking at the folder…"),
            // TRANSLATORS: the Sync page: heading of this computer's name in the group.
            ThisComputer = L10n.T("This Computer"),
            DeviceNameLabel = L10n.T("Computer Name"),
            // TRANSLATORS: the Sync page: heading of the list of the computers in the group.
            Devices = L10n.T("Computers"),
            // TRANSLATORS: the Sync page: beside the name of the computer the app runs on.
            ThisDevice = L10n.T("this computer"),
            Remove = L10n.T("Remove…"),
            SyncNow = L10n.T("Sync Now"),
            Syncing = L10n.T("Syncing…"),
            // TRANSLATORS: the Sync page: change the password of the sync group.
            ChangePassword = L10n.T("Change Password…"),
            // TRANSLATORS: the Sync page: forget the key until the password is typed again.
            Lock = L10n.T("Lock"),
            // TRANSLATORS: the Sync page: take this computer out of the sync group.
            Leave = L10n.T("Leave the Sync Group…"),
            Unlock = L10n.T("Unlock…"),
            // TRANSLATORS: a check box when typing the sync password.
            RememberLabel = L10n.T("Remember for 30 days"),
            RememberHint = L10n.T("The key stays in the keyring of this computer; then Malachi Mail asks for the password again."),
            // TRANSLATORS: the Sync page: decisions made differently on two computers.
            ConflictsLabel = L10n.T("Conflicts"),
            Resolve = L10n.T("Resolve…"),
            // TRANSLATORS: the Sync page: heading of what the computers share.
            WhatIsShared = L10n.T("What Is Shared"),
            WhatIsSharedBoard = L10n.T("The board: states, done and reminders, the assistant's notes, promises, deadline events and triage runs. The drafts of suggested replies stay on each computer."),
            // TRANSLATORS: the Sync page: a switch under What Is Shared.
            ShareBoard = Board.Text.BoardName,
            // TRANSLATORS: the Sync page: a switch under What Is Shared, the preferences shared with the user's other computers.
            ShareSettings = L10n.C("sync scope", "Settings"),
            WhatIsSharedSettings = L10n.T("Appearance, behaviour and consents to the assistant. Paths to programs and window sizes stay on each computer."),
            // TRANSLATORS: the Sync page: a switch under What Is Shared, the tasks of the local task list.
            ShareTasks = L10n.C("sync scope", "Tasks"),
            WhatIsSharedTasks = L10n.T("The tasks on this computer, with the messages they were made from and the reminders you dismissed. Tasks of Microsoft To Do and CalDAV stay with their servers."),
            // TRANSLATORS: the sheets that create or join a sync group: heading of the check boxes Board, Settings and Tasks.
            ShareLabel = L10n.T("Share"),
            // TRANSLATORS: the Sync page; %s is a date.
            KeyRememberedNote = L10n.T("The key is remembered until %s."),
            // TRANSLATORS: title of the sheet that creates a sync group.
            CreateTitle = L10n.T("Create a Sync Group"),
            // TRANSLATORS: title of the sheet that joins the sync group in the folder.
            JoinTitle = L10n.T("Join the Sync Group"),
            UnlockTitle = L10n.T("Unlock Sync"),
            ChangePasswordTitle = L10n.T("Change the Sync Password"),
            PasswordLabel = L10n.T("Password"),
            PasswordAgain = L10n.T("Password Again"),
            CurrentPassword = L10n.T("Current Password"),
            NewPassword = L10n.T("New Password"),
            NewPasswordAgain = L10n.T("New Password Again"),
            PasswordWarning = L10n.T("A forgotten password cannot be recovered: keep it somewhere safe. Your web storage never sees it."),
            Create = L10n.T("Create"),
            Join = L10n.T("Join"),
            Cancel = L10n.T("Cancel"),
            Save = L10n.T("Save"),
            // TRANSLATORS: the join sheet: what happens with what this computer already decided on the board.
            InitialLabel = L10n.T("What This Computer Has"),
            InitialGroup = L10n.T("Take the Group's"),
            InitialMerge = L10n.T("Merge"),
            InitialLocal = L10n.T("Keep This Computer's"),
            InitialGroupHint = L10n.T("The group's decisions win; what only this computer decided stays here."),
            InitialMergeHint = L10n.T("Both are kept; you choose where they differ."),
            InitialLocalHint = L10n.T("This computer's decisions win and go to the others."),
            // TRANSLATORS: title of the question before removing a computer from the sync group; %s is its name.
            RemoveTitle = L10n.T("Remove “%s”?"),
            RemoveBody = L10n.T("Its files are deleted from the web storage. If the computer is lost, change the password too: whoever has it could join again with the remembered key."),
            // TRANSLATORS: check box of that question.
            RemoveNewKey = L10n.T("Change the password"),
            RemoveNewKeyHint = L10n.T("Every other computer then joins again with the new password."),
            LeaveTitle = L10n.T("Leave the Sync Group?"),
            LeaveBody = L10n.T("This computer stops syncing; the board here stays as it is."),
            LeaveDeleteFiles = L10n.T("Delete this computer's files from the web storage"),
            // TRANSLATORS: the button of that question.
            LeaveAction = L10n.T("Leave"),
            // TRANSLATORS: title of the dialog of sync conflicts.
            ConflictsTitle = L10n.T("Sync Conflicts"),
            ConflictsIntro = L10n.T("These cases and settings were changed differently on two computers. Choose which version applies; the choice goes to every computer."),
            // TRANSLATORS: a choice in the conflicts dialog.
            TakeThis = L10n.T("This Computer"),
            // TRANSLATORS: a button of the conflicts dialog; %s is a computer's name.
            TakeAll = L10n.T("All as on “%s”"),
            Unsupported = L10n.T("A newer Malachi Mail made the sync group in this folder; update this one to join it."),
            LockedBar = L10n.T("Sync is locked: the board is not shared until you type the password."),
            EnterPassword = L10n.T("Enter Password…"),
            ConflictsAction = L10n.T("Resolve…"),
        };

    /// <summary>syncctl.ConflictsBar: the main window's bar while <paramref name="n"/> conflicts wait.</summary>
    public static string ConflictsBar(int n) =>
        // TRANSLATORS: a bar of the main window.
        L10n.N("%d decision differs between your computers.", "%d decisions differ between your computers.", n);

    /// <summary>
    /// syncctl.EndedText: the page's (and the bar's) sentence after the
    /// instance left its group without Leave; "" for none.
    /// </summary>
    public static string EndedText(SyncGroupEnded? e) => e?.Value switch
    {
        SyncGroupEnded.Removed => L10n.T("This computer was removed from the sync group."),
        SyncGroupEnded.Replaced => L10n.T("The sync group got a new password. Join it again with the new password."),
        _ => "",
    };

    /// <summary>
    /// syncctl.StatusLine: the page's line about the last round, and the
    /// status bar's note: "Synced 2 minutes ago", the error, or nothing
    /// before the first round.
    /// </summary>
    public static string StatusLine(SyncGroupStatus st, DateTimeOffset now, TimeZoneInfo? timeZone = null)
    {
        ArgumentNullException.ThrowIfNull(st);
        switch (st.Phase.Value)
        {
            case SyncGroupPhase.Locked:
                return L10n.T("Sync is locked");
            case SyncGroupPhase.Error:
                return L10n.T("Sync failed: %s", ErrorText(st.LastError ?? ""));
            case SyncGroupPhase.Running:
                if (st.LastSync is not { } last)
                {
                    return L10n.T("Not synced yet");
                }
                // TRANSLATORS: %s is a relative time such as "2 minutes ago".
                return L10n.T("Synced %s", Board.Text.RelativeTime(last, now, timeZone));
            default:
                return "";
        }
    }

    /// <summary>
    /// syncctl.ErrorText: the user's words for a failed round's lastError (an
    /// error code name and a technical message, never shown as such).
    /// </summary>
    public static string ErrorText(string lastError)
    {
        ArgumentNullException.ThrowIfNull(lastError);
        var space = lastError.IndexOf(' ', StringComparison.Ordinal);
        var code = space < 0 ? lastError : lastError[..space];
        return code switch
        {
            "syncGroupCorrupt" => L10n.T("a file of the group is damaged or was changed"),
            "syncGroupFormatUnsupported" => L10n.T("a newer Malachi Mail changed the group"),
            "authFailed" or "authRequired" or "remoteAccessDenied" => L10n.T("the web storage refused the sign-in"),
            "remoteQuotaExceeded" => L10n.T("the web storage is full"),
            _ => L10n.T("the web storage could not be reached"),
        };
    }

    /// <summary>syncctl.DeviceLine: the line under a computer of the list.</summary>
    public static string DeviceLine(SyncGroupDevice d, DateTimeOffset now, TimeZoneInfo? timeZone = null)
    {
        ArgumentNullException.ThrowIfNull(d);
        if (d.IsThis)
        {
            return Texts().ThisDevice;
        }
        if (d.LastSeen is not { } seen)
        {
            return "";
        }
        // TRANSLATORS: under a computer of the sync group; %s is a relative time such as "2 hours ago".
        return L10n.T("Last synced %s", Board.Text.RelativeTime(seen, now, timeZone));
    }

    /// <summary>syncctl.WaitingLine: how many changes of the others wait for mail ("" none).</summary>
    public static string WaitingLine(int n) =>
        n <= 0
            ? ""
            : L10n.N(
                "%d change from another computer waits for mail this computer does not have yet.",
                "%d changes from other computers wait for mail this computer does not have yet.",
                n);

    /// <summary>
    /// syncctl.PasswordProblem: what is wrong with a new password and its
    /// repeat ("" nothing). An empty repeat is no problem yet.
    /// </summary>
    public static string PasswordProblem(string password, string again)
    {
        ArgumentNullException.ThrowIfNull(password);
        ArgumentNullException.ThrowIfNull(again);
        if (password.Length == 0)
        {
            return "";
        }
        if (SyncPassword.Runes(password) < API.Limits.MinSyncGroupPasswordRunes)
        {
            return L10n.N("Use at least %d character.", "Use at least %d characters.", API.Limits.MinSyncGroupPasswordRunes);
        }
        if (Encoding.UTF8.GetByteCount(password) > API.Limits.MaxSyncGroupPasswordBytes)
        {
            return L10n.T("The password is too long.");
        }
        if (again.Length > 0 && !string.Equals(again, password, StringComparison.Ordinal))
        {
            return L10n.T("The passwords differ.");
        }
        return "";
    }

    /// <summary>
    /// syncctl.VersionText: one side of a case's conflict in words: the
    /// state's name, Done or Not done, a reminder's time or No reminder;
    /// <paramref name="when"/> formats a moment.
    /// </summary>
    public static string VersionText(string kind, SyncConflictVersion v, Func<DateTimeOffset, string> when)
    {
        ArgumentNullException.ThrowIfNull(v);
        ArgumentNullException.ThrowIfNull(when);
        switch (kind)
        {
            case "state":
                if (DaemonBoardSource.StateOf(v.State) is { } s)
                {
                    return Board.Text.StateName(s);
                }
                // TRANSLATORS: a side of a sync conflict: the state is left to the rules.
                return L10n.T("Decided by the rules");
            case "done":
                // TRANSLATORS: a side of a sync conflict: the case is done.
                return v.Done == true ? L10n.T("Done") : L10n.T("Not done");
            case "remind":
                if (v.Remind is not { } at)
                {
                    return L10n.T("No reminder");
                }
                // TRANSLATORS: a side of a sync conflict; %s is when the case comes back.
                return L10n.T("Remind %s", when(at));
            default:
                return "";
        }
    }

    /// <summary>syncctl.KindText: what a conflict is about.</summary>
    public static string KindText(string kind) => kind switch
    {
        "state" => Board.Text.StateLabel,
        // TRANSLATORS: what a sync conflict is about: whether the case is done.
        "done" => L10n.T("Done"),
        // TRANSLATORS: what a sync conflict is about: when the case comes back.
        "remind" => L10n.T("Reminder"),
        // TRANSLATORS: what a sync conflict is about: a preference shared by the user's computers.
        SyncConflict.SettingKind => L10n.C("sync conflict", "Setting"),
        _ => "",
    };

    /// <summary>
    /// syncctl.cleanName: a name another instance wrote, as one line: control
    /// and bidi characters become spaces, runs of white space one space, and
    /// more than <see cref="NameCharacters"/> characters end with "…".
    /// </summary>
    public static string CleanName(string? s)
    {
        if (string.IsNullOrEmpty(s))
        {
            return "";
        }
        var b = new StringBuilder(s.Length);
        foreach (var r in s.EnumerateRunes())
        {
            var v = r.Value;
            b.Append(v < 0x20 || v == 0x7f || (v >= 0x202a && v <= 0x202e) || (v >= 0x2066 && v <= 0x2069) ? " " : r.ToString());
        }
        // strings.Fields: Unicode white space.
        var words = b.ToString().Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        var line = string.Join(' ', words);
        var runes = new System.Collections.Generic.List<Rune>(line.EnumerateRunes());
        if (runes.Count <= NameCharacters)
        {
            return line;
        }
        var cut = new StringBuilder();
        foreach (var r in runes.GetRange(0, NameCharacters - 1))
        {
            cut.Append(r.ToString());
        }
        return cut.Append('…').ToString();
    }

    // Go's strings.Replace(format, "%s", name, 1): the name is put in
    // verbatim (a % in a computer's name stays as it is).
    internal static string FormatName(string format, string name)
    {
        var i = format.IndexOf("%s", StringComparison.Ordinal);
        return i < 0 ? format : string.Concat(format.AsSpan(0, i), name, format.AsSpan(i + 2));
    }

    // fmt.Sprint of an int.
    internal static string Number(int n) => n.ToString(CultureInfo.InvariantCulture);
}
