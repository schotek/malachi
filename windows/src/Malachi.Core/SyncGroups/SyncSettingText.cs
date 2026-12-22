// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/syncctl/setting.go (SettingName, SettingValues and
// their helpers).
//
// A conflict about a shared setting in words for the conflicts dialog: the
// setting's name as Preferences calls it, and each computer's value (on or
// off, a number, a choice by its name, a list by its length, an account by
// its name). Values come from other instances: nothing here is shown as
// markup, and a string value no table names is cleaned to one line.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text.Json;
using Malachi.Core.Api;
using Malachi.Core.Assistants;
using Malachi.Core.Boards;
using Malachi.Core.Contacts;
using Malachi.Core.I18n;
using Malachi.Core.Tasks;

namespace Malachi.Core.SyncGroups;

/// <summary>syncctl's names and values of shared settings.</summary>
public static class SyncSettingText
{
    /// <summary>The conflict key of the board's preferences, which the daemon shares itself (Go boardPrefsKey).</summary>
    public const string BoardPrefsKey = "board.prefs";

    /// <summary>
    /// syncctl.SettingName: a shared setting of a conflict by the title of its
    /// row in Preferences, else the gschema's summary of the key; a key this
    /// client does not know as "Setting: key".
    /// </summary>
    public static string SettingName(string key) => key switch
    {
        BoardPrefsKey => Board.Text.BoardName,
        "unified-inbox" => L10n.T("Show All Inboxes"),
        "confirm-delete" => L10n.T("Confirm Before Deleting"),
        "desktop-notifications" => L10n.T("Show Desktop Notifications"),
        "notification-sound" => L10n.T("Play Sound"),
        "show-preview-line" => L10n.T("Show Preview Line"),
        "group-by-conversation" => L10n.T("Group by Conversation"),
        "conversation-chat-layout" => L10n.T("Show as Chat"),
        "conversation-chat-html" => L10n.T("Render HTML in Chat"),
        "conversation-chat-truncate-mine" => L10n.T("Shorten My Messages in Chat"),
        "conversation-chat-truncate-others" => L10n.T("Shorten Others' Messages in Chat"),
        "show-avatars" => L10n.T("Show Avatars"),
        "monochrome-avatars" => L10n.T("Monochrome Avatars"),
        "monospace-plain-text" => L10n.T("Use Monospace Font for Plain Text"),
        "assistant-menu" => L10n.T("Show the Assistant Menu"),
        "assistant-consent" => L10n.T("The assistant panel may send mail to Claude"),
        "board-triage-consent" => L10n.T("The Board's triage may send mail to Claude"),
        "tasks-in-calendar" => Tsk.TasksInCalendarTitle,
        "tasks-hide-done-days" => Tsk.HideDoneTitle,
        "mark-read-delay" => L10n.T("Mark as Read After"),
        "text-zoom" => L10n.T("Text Zoom"),
        "assistant-chatgpt-consent-version" => L10n.T("The accepted ChatGPT mail consent version"),
        "board-triage-chatgpt-consent-version" => L10n.T("The accepted OpenAI board consent version"),
        "color-scheme" => L10n.T("Color Scheme"),
        "message-list-density" => L10n.T("Density"),
        "search-scope" => L10n.T("Where a search looks"),
        "assistant-target" => L10n.T("Open In"),
        "assistant-model" => L10n.T("Model"),
        "board-default-style" => Board.Text.DefaultStyleSetting,
        "board-start-mode" => Board.Text.StartModeSetting,
        "board-triage-model" => L10n.T("The model the Board's triage uses"),
        "calendar-view" => L10n.T("The view the Calendar was shown in last"),
        "contacts-suggest-scope" => ContactsText.SuggestionsGroup,
        "assistant-chatgpt-model" => L10n.T("The model the ChatGPT provider uses"),
        "board-triage-chatgpt-model" => L10n.T("The model ChatGPT uses for the board"),
        "assistant-provider" => L10n.T("Assistant Uses"),
        "board-account-filter" => L10n.T("The account the Board is filtered to"),
        "collapsed-accounts" => L10n.T("Accounts whose folders are hidden in the sidebar"),
        "favourite-folders" => L10n.T("Folders pinned to the Favourites section of the sidebar"),
        "collapsed-folders" => L10n.T("Folders whose subfolders are hidden in the sidebar"),
        // TRANSLATORS: a sync conflict about a setting this version does not
        // name; %s is its technical key, such as "text-zoom".
        _ => SyncText.FormatName(L10n.T("Setting: %s"), SyncText.CleanName(key)),
    };

    /// <summary>
    /// syncctl.SettingValues: the two versions of a setting conflict in
    /// words; a value missing on a side (it names only what this computer
    /// does not have, or the group is locked) is "Only on another computer".
    /// The board's preferences name only what differs, one "row: value" a
    /// line.
    /// </summary>
    /// <param name="key">The conflict's key: a gschema key or <see cref="BoardPrefsKey"/>.</param>
    /// <param name="local">This computer's value; null when it has none.</param>
    /// <param name="remote">The other computer's value; null when it has none.</param>
    /// <param name="accounts">The names of the accounts by id.</param>
    public static (string Local, string Remote) SettingValues(
        string key, JsonElement? local, JsonElement? remote, IReadOnlyDictionary<AccountId, string> accounts)
    {
        ArgumentNullException.ThrowIfNull(accounts);
        if (key == BoardPrefsKey)
        {
            return BoardPrefsValues(local, remote, accounts);
        }
        return (SettingValue(key, local, accounts), SettingValue(key, remote, accounts));
    }

    private static bool IsListKey(string key) => key is "favourite-folders" or "collapsed-folders" or "collapsed-accounts";

    private static string SettingValue(string key, JsonElement? raw, IReadOnlyDictionary<AccountId, string> accounts)
    {
        if (raw is not { } v || v.ValueKind == JsonValueKind.Undefined || (v.ValueKind == JsonValueKind.Null && !IsListKey(key)))
        {
            return OnlyElsewhere();
        }
        switch (v.ValueKind)
        {
            case JsonValueKind.True:
                return OnOff(true);
            case JsonValueKind.False:
                return OnOff(false);
            case JsonValueKind.Number:
                if (!v.TryGetDouble(out var d) || !double.IsFinite(d))
                {
                    return OnlyElsewhere();
                }
                var n = (int)Math.Clamp(Math.Truncate(d), int.MinValue, int.MaxValue);
                return key switch
                {
                    // TRANSLATORS: a version of the setting Mark as Read After.
                    "mark-read-delay" => L10n.N("%d second", "%d seconds", n),
                    "text-zoom" => n.ToString(CultureInfo.InvariantCulture) + " %",
                    "tasks-hide-done-days" => Tsk.HideDoneChoice(n),
                    _ => n.ToString(CultureInfo.InvariantCulture),
                };
            case JsonValueKind.String:
                return ChoiceName(key, v.GetString() ?? "", accounts);
            case JsonValueKind.Array:
                return ItemCount(v.GetArrayLength());
            case JsonValueKind.Null:
                return ItemCount(0);
            default:
                return OnlyElsewhere();
        }
    }

    // choiceName: a string setting's value as Preferences names it.
    private static string ChoiceName(string key, string v, IReadOnlyDictionary<AccountId, string> accounts)
    {
        switch (key)
        {
            case "color-scheme":
                return v switch
                {
                    "light" => L10n.T("Light"),
                    "dark" => L10n.T("Dark"),
                    _ => L10n.T("Follow System"),
                };
            case "message-list-density":
                return v == "compact" ? L10n.T("Compact") : L10n.T("Comfortable");
            case "search-scope":
                return v switch
                {
                    "account" => L10n.C("search scope", "Account"),
                    "all" => L10n.C("search scope", "All Accounts"),
                    _ => L10n.C("search scope", "Folder"),
                };
            case "assistant-target":
                return Assistant.TargetName(Assistant.ParseTarget(v));
            case "assistant-model" or "board-triage-model":
                return Assistant.ModelName(Assistant.ParseModel(v));
            case "board-default-style":
                return Board.Text.DefaultStyleTitle(Board.ParseDefaultStyle(v));
            case "board-start-mode":
                return Board.Text.StartModeTitle(Board.ParseStartChoice(v));
            case "calendar-view":
                switch (v)
                {
                    case "day":
                        return L10n.T("Day");
                    case "week":
                        return L10n.T("Week");
                    case "month":
                        return L10n.T("Month");
                    case "agenda":
                        return L10n.T("Agenda");
                }
                break;
            case "contacts-suggest-scope":
                return ContactsText.ScopeText(new ContactSearchScope(v));
            case "assistant-provider":
                if (v == Assistant.ProviderClaude)
                {
                    return Assistant.ApiText().ClaudeCode;
                }
                if (v == Assistant.ProviderChatGpt)
                {
                    return Assistant.ApiText().ChatGpt;
                }
                if (Assistant.IsAccountProvider(v))
                {
                    return AccountName(new AccountId(v), accounts);
                }
                break;
            case "board-account-filter":
                return v.Length == 0 ? L10n.C("account filter", "All Accounts") : AccountName(new AccountId(v), accounts);
        }
        return SyncText.CleanName(v);
    }

    private static string AccountName(AccountId id, IReadOnlyDictionary<AccountId, string> accounts)
    {
        var n = SyncText.CleanName(accounts.GetValueOrDefault(id));
        return n.Length > 0 ? n : L10n.T("Account");
    }

    private static string OnOff(bool on) =>
        // TRANSLATORS: a version of a switch in the dialog of sync conflicts.
        on ? L10n.C("setting value", "On") : L10n.C("setting value", "Off");

    private static string ItemCount(int n) =>
        // TRANSLATORS: a version of a list setting (favourite folders, folded
        // accounts) in the dialog of sync conflicts.
        L10n.N("%d item", "%d items", n);

    private static string OnlyElsewhere() =>
        // TRANSLATORS: a version of a setting in the dialog of sync conflicts
        // that names only accounts or folders this computer does not have.
        L10n.T("Only on another computer");

    private static BoardPreferences? Preferences(JsonElement? raw)
    {
        if (raw is not { ValueKind: JsonValueKind.Object } v)
        {
            return null;
        }
        try
        {
            return v.Deserialize(ApiJsonContext.Wire.BoardPreferences);
        }
        catch (JsonException)
        {
            return null;
        }
    }

    // boardPrefsValues: the board preferences that differ, each as
    // "row: value", on each side.
    private static (string, string) BoardPrefsValues(JsonElement? local, JsonElement? remote, IReadOnlyDictionary<AccountId, string> accounts)
    {
        var l = Preferences(local);
        var r = Preferences(remote);
        if (l is null || r is null)
        {
            return (l is null ? OnlyElsewhere() : Board.Text.BoardName, r is null ? OnlyElsewhere() : Board.Text.BoardName);
        }
        var ls = new List<string>();
        var rs = new List<string>();
        void Add(string row, string a, string b)
        {
            if (a == b)
            {
                return;
            }
            // TRANSLATORS: a difference of the board's settings in the dialog
            // of sync conflicts; %[1]s is the setting's row, %[2]s its value.
            var f = L10n.T("%[1]s: %[2]s");
            ls.Add(L10n.Format(f, row, a));
            rs.Add(L10n.Format(f, row, b));
        }
        Add(Board.Text.ShowBoardSetting, OnOff(l.Enabled), OnOff(r.Enabled));
        Add(Board.Text.TriageSettingsConsent, OnOff(l.Assistant), OnOff(r.Assistant));
        Add(Board.Text.TriageSettingsAutomatic, OnOff(l.AutoTriage), OnOff(r.AutoTriage));
        Add(Board.Text.TriageSettingsInterval, Board.Text.TriageInterval(l.AutoTriageMinutes), Board.Text.TriageInterval(r.AutoTriageMinutes));
        Add(Board.Text.TriageSettingsDaily, Board.Text.TriageDailyCap(l.AutoTriageDailyCases), Board.Text.TriageDailyCap(r.AutoTriageDailyCases));
        Add(Board.Text.StateName(Board.State.Hot), Board.Text.Days(l.Windows.Hot), Board.Text.Days(r.Windows.Hot));
        Add(Board.Text.StateName(Board.State.You), Board.Text.Days(l.Windows.You), Board.Text.Days(r.Windows.You));
        Add(Board.Text.StateName(Board.State.Them), Board.Text.Days(l.Windows.Them), Board.Text.Days(r.Windows.Them));
        Add(Board.Text.StateName(Board.State.Info), Board.Text.Days(l.Windows.Info), Board.Text.Days(r.Windows.Info));
        Add(Board.Text.TriageSettingsAccounts, TriageAccounts(l.TriageAccounts, accounts), TriageAccounts(r.TriageAccounts, accounts));
        if (ls.Count == 0)
        {
            return (Board.Text.BoardName, Board.Text.BoardName);
        }
        return (string.Join('\n', ls), string.Join('\n', rs));
    }

    private static string TriageAccounts(IReadOnlyList<AccountId> ids, IReadOnlyDictionary<AccountId, string> accounts)
    {
        if (ids.Count == 0)
        {
            return Board.Text.TriageSettingsAccountsAll;
        }
        var names = ids.Select(id => AccountName(id, accounts)).ToList();
        names.Sort(StringComparer.Ordinal);
        return string.Join(", ", names);
    }
}
