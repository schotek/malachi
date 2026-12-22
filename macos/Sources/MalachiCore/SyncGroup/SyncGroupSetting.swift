// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// syncctl's setting conflicts (ui/internal/syncctl/setting.go): the name of
// a shared setting and its two versions in words. A value comes from
// another instance: a name in it is cleaned and shown as plain text.

import Foundation

extension SyncGroup {
    /// The conflict key of the board's preferences (board.preferences).
    static let boardPrefsKey = SyncConflictKind.boardPrefs

    /// syncctl.SettingName: the title of the setting's row in Preferences,
    /// else the gschema's summary; an unknown key as "Setting: key".
    public static func settingName(_ key: String) -> String {
        switch key {
        case boardPrefsKey: return Board.Text.boardName
        case "unified-inbox": return L10n.T("Show All Inboxes")
        case "confirm-delete": return L10n.T("Confirm Before Deleting")
        case "desktop-notifications": return L10n.T("Show Desktop Notifications")
        case "notification-sound": return L10n.T("Play Sound")
        case "show-preview-line": return L10n.T("Show Preview Line")
        case "group-by-conversation": return L10n.T("Group by Conversation")
        case "conversation-chat-layout": return L10n.T("Show as Chat")
        case "conversation-chat-html": return L10n.T("Render HTML in Chat")
        case "conversation-chat-truncate-mine": return L10n.T("Shorten My Messages in Chat")
        case "conversation-chat-truncate-others": return L10n.T("Shorten Others' Messages in Chat")
        case "show-avatars": return L10n.T("Show Avatars")
        case "monochrome-avatars": return L10n.T("Monochrome Avatars")
        case "monospace-plain-text": return L10n.T("Use Monospace Font for Plain Text")
        case "assistant-menu": return L10n.T("Show the Assistant Menu")
        case "assistant-consent": return L10n.T("The assistant panel may send mail to Claude")
        case "board-triage-consent": return L10n.T("The Board's triage may send mail to Claude")
        case "tasks-in-calendar": return Tasks.tasksInCalendarTitle
        case "tasks-hide-done-days": return Tasks.hideDoneTitle
        case "mark-read-delay": return L10n.T("Mark as Read After")
        case "text-zoom": return L10n.T("Text Zoom")
        case "assistant-chatgpt-consent-version": return L10n.T("The accepted ChatGPT mail consent version")
        case "board-triage-chatgpt-consent-version": return L10n.T("The accepted OpenAI board consent version")
        case "color-scheme": return L10n.T("Color Scheme")
        case "message-list-density": return L10n.T("Density")
        case "search-scope": return L10n.T("Where a search looks")
        case "assistant-target": return L10n.T("Open In")
        case "assistant-model": return L10n.T("Model")
        case "board-default-style": return Board.Text.defaultStyleSetting
        case "board-start-mode": return Board.Text.startModeSetting
        case "board-triage-model": return L10n.T("The model the Board's triage uses")
        case "calendar-view": return L10n.T("The view the Calendar was shown in last")
        case "contacts-suggest-scope": return ContactBook.suggestionsGroup
        case "assistant-chatgpt-model": return L10n.T("The model the ChatGPT provider uses")
        case "board-triage-chatgpt-model": return L10n.T("The model ChatGPT uses for the board")
        case "assistant-provider": return L10n.T("Assistant Uses")
        case "board-account-filter": return L10n.T("The account the Board is filtered to")
        case "collapsed-accounts": return L10n.T("Accounts whose folders are hidden in the sidebar")
        case "favourite-folders": return L10n.T("Folders pinned to the Favourites section of the sidebar")
        case "collapsed-folders": return L10n.T("Folders whose subfolders are hidden in the sidebar")
        default:
            // TRANSLATORS: a sync conflict about a setting this version does not name; %s is its technical key, such as "text-zoom".
            return L10n.T("Setting: %s", cleanName(key))
        }
    }

    /// syncctl.SettingValues: the two versions of a setting conflict in
    /// words. `accounts` names accounts by their id.
    public static func settingValues(
        key: String, local: JSONValue?, remote: JSONValue?, accounts: [AccountID: String]
    ) -> (local: String, remote: String) {
        if key == boardPrefsKey {
            return boardPrefsValues(local, remote, accounts: accounts)
        }
        return (settingValue(key, local, accounts: accounts), settingValue(key, remote, accounts: accounts))
    }

    static func settingValue(_ key: String, _ value: JSONValue?, accounts: [AccountID: String]) -> String {
        guard let value else { return onlyElsewhere }
        switch value {
        case .null:
            if key == "favourite-folders" || key == "collapsed-folders" || key == "collapsed-accounts" {
                return itemCount(0)
            }
            return onlyElsewhere
        case .bool(let b):
            return onOff(b)
        case .number(let d):
            let n = Int(d)
            switch key {
            case "mark-read-delay":
                // TRANSLATORS: a version of the setting Mark as Read After.
                return L10n.N("%d second", "%d seconds", n)
            case "text-zoom":
                return "\(n) %"
            case "tasks-hide-done-days":
                return Tasks.hideDoneChoice(n)
            default:
                return String(n)
            }
        case .string(let s):
            return choiceName(key, s, accounts: accounts)
        case .array(let a):
            return itemCount(a.count)
        case .object:
            return onlyElsewhere
        }
    }

    /// syncctl.choiceName: a string setting's value as Preferences names it.
    static func choiceName(_ key: String, _ v: String, accounts: [AccountID: String]) -> String {
        switch key {
        case "color-scheme":
            switch v {
            case "light": return L10n.T("Light")
            case "dark": return L10n.T("Dark")
            default: return L10n.T("Follow System")
            }
        case "message-list-density":
            return v == "compact" ? L10n.T("Compact") : L10n.T("Comfortable")
        case "search-scope":
            switch v {
            case "account": return L10n.C("search scope", "Account")
            case "all": return L10n.C("search scope", "All Accounts")
            default: return L10n.C("search scope", "Folder")
            }
        case "assistant-target":
            return Assistant.targetName(Assistant.parseTarget(v))
        case "assistant-model", "board-triage-model":
            return Assistant.modelName(Assistant.parseModel(v))
        case "board-default-style":
            return Board.Text.defaultStyleTitle(Board.parseDefaultStyle(v))
        case "board-start-mode":
            return Board.Text.startModeTitle(Board.parseStartChoice(v))
        case "calendar-view":
            switch v {
            case "day": return Cal.Text.viewTitle(.day)
            case "week": return Cal.Text.viewTitle(.week)
            case "month": return Cal.Text.viewTitle(.month)
            case "agenda": return Cal.Text.viewTitle(.agenda)
            default: break
            }
        case "contacts-suggest-scope":
            return ContactBook.scopeText(ContactSearchScope(rawValue: v))
        case "assistant-provider":
            if v == Assistant.providerClaude { return Assistant.apiText().claudeCode }
            if v == Assistant.providerChatGPT { return Assistant.apiText().chatGPT }
            if Assistant.isAccountProvider(v) { return accountName(AccountID(rawValue: v), accounts: accounts) }
        case "board-account-filter":
            if v.isEmpty { return Board.Text.allAccounts }
            return accountName(AccountID(rawValue: v), accounts: accounts)
        default:
            break
        }
        return cleanName(v)
    }

    static func accountName(_ id: AccountID, accounts: [AccountID: String]) -> String {
        let n = cleanName(accounts[id] ?? "")
        return n.isEmpty ? L10n.T("Account") : n
    }

    static func onOff(_ on: Bool) -> String {
        // TRANSLATORS: a version of a switch in the dialog of sync conflicts.
        on ? L10n.C("setting value", "On") : L10n.C("setting value", "Off")
    }

    static func itemCount(_ n: Int) -> String {
        // TRANSLATORS: a version of a list setting (favourite folders, folded accounts) in the dialog of sync conflicts.
        L10n.N("%d item", "%d items", n)
    }

    /// A version that names only what this computer does not have.
    static var onlyElsewhere: String { L10n.T("Only on another computer") }

    /// The board preferences of a JSON value; nil when it is none.
    private static func boardPreferences(_ v: JSONValue?) -> BoardPreferences? {
        guard let v, v != .null, let data = try? JSONCoding.encoder().encode(v) else { return nil }
        return try? JSONCoding.decoder().decode(BoardPreferences.self, from: data)
    }

    /// syncctl.boardPrefsValues: the board preferences that differ, each
    /// as "row: value", on each side.
    static func boardPrefsValues(_ local: JSONValue?, _ remote: JSONValue?, accounts: [AccountID: String]) -> (String, String) {
        guard let l = boardPreferences(local), let r = boardPreferences(remote) else {
            let ls = boardPreferences(local) != nil ? Board.Text.boardName : onlyElsewhere
            let rs = boardPreferences(remote) != nil ? Board.Text.boardName : onlyElsewhere
            return (ls, rs)
        }
        var ls: [String] = [], rs: [String] = []
        func add(_ row: String, _ a: String, _ b: String) {
            guard a != b else { return }
            // TRANSLATORS: a difference of the board's settings in the dialog of sync conflicts; %[1]s is the setting's row, %[2]s its value.
            let f = L10n.T("%[1]s: %[2]s")
            ls.append(SyncGroup.fill2(f, row, a))
            rs.append(SyncGroup.fill2(f, row, b))
        }
        add(Board.Text.showBoardSetting, onOff(l.enabled), onOff(r.enabled))
        add(Board.Text.triageSettingsConsent, onOff(l.assistant), onOff(r.assistant))
        add(Board.Text.triageSettingsAutomatic, onOff(l.autoTriage), onOff(r.autoTriage))
        add(Board.Text.triageSettingsInterval, Board.Text.triageInterval(minutes: l.autoTriageMinutes),
            Board.Text.triageInterval(minutes: r.autoTriageMinutes))
        add(Board.Text.triageSettingsDaily, Board.Text.triageDailyCap(l.autoTriageDailyCases),
            Board.Text.triageDailyCap(r.autoTriageDailyCases))
        let windows: [(Board.State, Int, Int)] = [
            (.hot, l.windows.hot, r.windows.hot), (.you, l.windows.you, r.windows.you),
            (.them, l.windows.them, r.windows.them), (.info, l.windows.info, r.windows.info),
        ]
        for (s, a, b) in windows {
            add(Board.Text.stateName(s), Board.Text.days(a), Board.Text.days(b))
        }
        add(Board.Text.triageSettingsAccounts, triageAccounts(l.triageAccounts, accounts: accounts),
            triageAccounts(r.triageAccounts, accounts: accounts))
        if ls.isEmpty {
            return (Board.Text.boardName, Board.Text.boardName)
        }
        return (ls.joined(separator: "\n"), rs.joined(separator: "\n"))
    }

    static func triageAccounts(_ ids: [AccountID], accounts: [AccountID: String]) -> String {
        if ids.isEmpty { return Board.Text.triageSettingsAccountsAll }
        return ids.map { accountName($0, accounts: accounts) }.sorted().joined(separator: ", ")
    }
}
