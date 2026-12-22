// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// syncctl's texts (ui/internal/syncctl/text.go): Preferences → Sync, its
// sheets, the conflicts dialog and the main window's bars. Device names,
// subjects and setting values are foreign text: `SyncGroup.cleanName`,
// then plain text only.

import Foundation

/// The sync group's client logic (ui/internal/syncctl; docs/api.md §4.25).
public enum SyncGroup {
    /// syncctl.Strings: the fixed texts of the page, its sheets and bars.
    public struct Strings: Sendable, Equatable {
        // The page.
        public var pageTitle, pageIntro, noStorage, openIntegrations: String
        public var storageLabel, setUp, checking: String
        public var thisComputer, deviceNameLabel, devices, thisDevice: String
        public var remove, syncNow, syncing, changePassword, lock, leave: String
        public var unlock, rememberLabel, rememberHint, conflictsLabel: String
        public var resolve, whatIsShared, whatIsSharedBoard: String
        public var keyRememberedNote: String
        public var shareBoard, shareSettings, whatIsSharedSettings: String
        public var shareTasks, whatIsSharedTasks: String
        public var shareLabel: String
        // The sheets.
        public var createTitle, joinTitle, unlockTitle, changePasswordTitle: String
        public var passwordLabel, passwordAgain, currentPassword: String
        public var newPassword, newPasswordAgain, passwordWarning: String
        public var create, join, cancel, save: String
        public var initialLabel, initialGroup, initialMerge, initialLocal: String
        public var initialGroupHint, initialMergeHint, initialLocalHint: String
        public var removeTitle, removeBody, removeNewKey, removeNewKeyHint: String
        public var leaveTitle, leaveBody, leaveDeleteFiles, leaveAction: String
        public var conflictsTitle, conflictsIntro, takeThis, takeAll: String
        public var unsupported: String
        // The main window's bars.
        public var lockedBar, enterPassword, conflictsAction: String
        // A device whose rounds run only on demand (a phone), where a group
        // can only be joined.
        public var onDemandIntro, onDemandNoGroup: String
        public var onDemandNoteTitle, onDemandNote, onDemandOK: String
    }

    /// syncctl.Texts.
    public static func texts() -> Strings {
        Strings(
            // TRANSLATORS: a page of Preferences: sharing the board between the user's computers through their web storage.
            pageTitle: L10n.T("Sync"),
            pageIntro: L10n.T("Share the board, settings and tasks between your computers through a folder of your web storage. The files are encrypted with a password only you know."),
            noStorage: L10n.T("Add a web storage account in Integrations first."),
            openIntegrations: L10n.T("Open Integrations"),
            storageLabel: L10n.T("Web Storage"),
            setUp: L10n.T("Set Up Sync…"),
            checking: L10n.T("Looking at the folder…"),
            thisComputer: L10n.T("This Computer"),
            deviceNameLabel: L10n.T("Computer Name"),
            devices: L10n.T("Computers"),
            thisDevice: L10n.T("this computer"),
            remove: L10n.T("Remove…"),
            syncNow: L10n.T("Sync Now"),
            syncing: L10n.T("Syncing…"),
            changePassword: L10n.T("Change Password…"),
            lock: L10n.T("Lock"),
            leave: L10n.T("Leave the Sync Group…"),
            unlock: L10n.T("Unlock…"),
            rememberLabel: L10n.T("Remember for 30 days"),
            rememberHint: L10n.T("The key stays in the keyring of this computer; then Malachi Mail asks for the password again."),
            conflictsLabel: L10n.T("Conflicts"),
            resolve: L10n.T("Resolve…"),
            whatIsShared: L10n.T("What Is Shared"),
            whatIsSharedBoard: L10n.T("The board: states, done and reminders, the assistant's notes, promises, deadline events and triage runs. The drafts of suggested replies stay on each computer."),
            keyRememberedNote: L10n.T("The key is remembered until %s."),
            shareBoard: Board.Text.boardName,
            shareSettings: L10n.C("sync scope", "Settings"),
            whatIsSharedSettings: L10n.T("Appearance, behaviour and consents to the assistant. Paths to programs and window sizes stay on each computer."),
            shareTasks: L10n.C("sync scope", "Tasks"),
            whatIsSharedTasks: L10n.T("The tasks on this computer, with the messages they were made from and the reminders you dismissed. Tasks of Microsoft To Do and CalDAV stay with their servers."),
            shareLabel: L10n.T("Share"),
            createTitle: L10n.T("Create a Sync Group"),
            joinTitle: L10n.T("Join the Sync Group"),
            unlockTitle: L10n.T("Unlock Sync"),
            changePasswordTitle: L10n.T("Change the Sync Password"),
            passwordLabel: L10n.T("Password"),
            passwordAgain: L10n.T("Password Again"),
            currentPassword: L10n.T("Current Password"),
            newPassword: L10n.T("New Password"),
            newPasswordAgain: L10n.T("New Password Again"),
            passwordWarning: L10n.T("A forgotten password cannot be recovered: keep it somewhere safe. Your web storage never sees it."),
            create: L10n.T("Create"),
            join: L10n.T("Join"),
            cancel: L10n.T("Cancel"),
            save: L10n.T("Save"),
            initialLabel: L10n.T("What This Computer Has"),
            initialGroup: L10n.T("Take the Group's"),
            initialMerge: L10n.T("Merge"),
            initialLocal: L10n.T("Keep This Computer's"),
            initialGroupHint: L10n.T("The group's decisions win; what only this computer decided stays here."),
            initialMergeHint: L10n.T("Both are kept; you choose where they differ."),
            initialLocalHint: L10n.T("This computer's decisions win and go to the others."),
            removeTitle: L10n.T("Remove “%s”?"),
            removeBody: L10n.T("Its files are deleted from the web storage. If the computer is lost, change the password too: whoever has it could join again with the remembered key."),
            removeNewKey: L10n.T("Change the password"),
            removeNewKeyHint: L10n.T("Every other computer then joins again with the new password."),
            leaveTitle: L10n.T("Leave the Sync Group?"),
            leaveBody: L10n.T("This computer stops syncing; the board here stays as it is."),
            leaveDeleteFiles: L10n.T("Delete this computer's files from the web storage"),
            leaveAction: L10n.T("Leave"),
            conflictsTitle: L10n.T("Sync Conflicts"),
            conflictsIntro: L10n.T("These cases and settings were changed differently on two computers. Choose which version applies; the choice goes to every computer."),
            takeThis: L10n.T("This Computer"),
            takeAll: L10n.T("All as on “%s”"),
            unsupported: L10n.T("A newer Malachi Mail made the sync group in this folder; update this one to join it."),
            lockedBar: L10n.T("Sync is locked: the board is not shared until you type the password."),
            enterPassword: L10n.T("Enter Password…"),
            conflictsAction: L10n.T("Resolve…"),
            onDemandIntro: L10n.T("Share the board and tasks with your computers through a folder of your web storage. The files are encrypted with a password only you know."),
            // TRANSLATORS: on a phone, where a sync group can only be joined.
            onDemandNoGroup: L10n.T("This folder has no sync group yet. Set up sync on a computer first, then join it here."),
            onDemandNoteTitle: L10n.T("Sync Is Not Automatic Here"),
            onDemandNote: L10n.T("This device syncs the board and tasks when you open them, when the app comes back with one of them open, shortly after you change something there, and when you tap Sync Now. Nothing syncs in the background."),
            onDemandOK: L10n.T("Close"))
    }

    /// Puts a name into a format with one %s (the Go fmtName: the first
    /// %s replaced, nothing else read as a directive). A translation from
    /// the catalogue carries the directive as Foundation's %@.
    static func fill(_ format: String, _ name: String) -> String {
        let s = format.range(of: "%s"), o = format.range(of: "%@")
        let first: Range<String.Index>?
        switch (s, o) {
        case let (s?, o?): first = s.lowerBound < o.lowerBound ? s : o
        default: first = s ?? o
        }
        guard let r = first else { return format }
        return format.replacingCharacters(in: r, with: name)
    }

    /// Puts two values into a format with Go's indexed directives %[1]s
    /// and %[2]s (in a catalogue translation %[1]@ and %[2]@, should the
    /// conversion ever read them), in whichever order the translation has.
    static func fill2(_ format: String, _ first: String, _ second: String) -> String {
        var out = ""
        var rest = Substring(format)
        while let r = rest.range(of: "%[") {
            out += rest[..<r.lowerBound]
            let tail = rest[r.upperBound...]
            if tail.hasPrefix("1]s") || tail.hasPrefix("1]@") {
                out += first
                rest = tail.dropFirst(3)
            } else if tail.hasPrefix("2]s") || tail.hasPrefix("2]@") {
                out += second
                rest = tail.dropFirst(3)
            } else {
                out += "%["
                rest = tail
            }
        }
        return out + rest
    }

    /// syncctl.ConflictsBar.
    public static func conflictsBar(_ n: Int) -> String {
        // TRANSLATORS: a bar of the main window.
        L10n.N("%d decision differs between your computers.", "%d decisions differ between your computers.", n)
    }

    /// syncctl.EndedText: why the instance is no longer in its group ("" none).
    public static func endedText(_ e: SyncGroupEnded?) -> String {
        switch e {
        case .removed?: return L10n.T("This computer was removed from the sync group.")
        case .replaced?: return L10n.T("The sync group got a new password. Join it again with the new password.")
        default: return ""
        }
    }

    /// syncctl.StatusLine: "Synced 2 minutes ago", the error, or nothing.
    public static func statusLine(_ st: SyncGroupStatus, now: Date) -> String {
        switch st.phase {
        case .locked:
            return L10n.T("Sync is locked")
        case .error:
            return L10n.T("Sync failed: %s", errorText(st.lastError))
        case .running:
            guard let last = st.lastSync else { return L10n.T("Not synced yet") }
            // TRANSLATORS: %s is a relative time such as "2 minutes ago".
            return L10n.T("Synced %s", Board.Text.relativeTime(last, now: now))
        default:
            return ""
        }
    }

    /// syncctl.ErrorText: the user's words for a failed round's lastError
    /// ("name (code): message"; the message is never shown).
    public static func errorText(_ lastError: String) -> String {
        let code = lastError.split(separator: " ", maxSplits: 1, omittingEmptySubsequences: false).first.map(String.init) ?? ""
        switch code {
        case "syncGroupCorrupt":
            return L10n.T("a file of the group is damaged or was changed")
        case "syncGroupFormatUnsupported":
            return L10n.T("a newer Malachi Mail changed the group")
        case "authFailed", "authRequired", "remoteAccessDenied":
            return L10n.T("the web storage refused the sign-in")
        case "remoteQuotaExceeded":
            return L10n.T("the web storage is full")
        default:
            return L10n.T("the web storage could not be reached")
        }
    }

    /// syncctl.DeviceLine: the line under a computer of the list.
    public static func deviceLine(_ d: SyncGroupDevice, now: Date) -> String {
        if d.this { return texts().thisDevice }
        guard let seen = d.lastSeen else { return "" }
        // TRANSLATORS: under a computer of the sync group; %s is a relative time such as "2 hours ago".
        return L10n.T("Last synced %s", Board.Text.relativeTime(seen, now: now))
    }

    /// syncctl.WaitingLine ("" none).
    public static func waitingLine(_ n: Int) -> String {
        guard n > 0 else { return "" }
        return L10n.N("%d change from another computer waits for mail this computer does not have yet.",
                      "%d changes from other computers wait for mail this computer does not have yet.", n)
    }

    /// syncctl.PasswordProblem: what is wrong with a new password and its
    /// repeat ("" nothing; an empty repeat is no problem yet).
    public static func passwordProblem(_ pw: String, again: String) -> String {
        let min = API.Limits.minSyncGroupPasswordRunes
        if pw.isEmpty { return "" }
        if pw.unicodeScalars.count < min {
            return L10n.N("Use at least %d character.", "Use at least %d characters.", min)
        }
        if pw.utf8.count > API.Limits.maxSyncGroupPasswordBytes {
            return L10n.T("The password is too long.")
        }
        if !again.isEmpty && again != pw {
            return L10n.T("The passwords differ.")
        }
        return ""
    }

    /// syncctl.VersionText: one side of a case's conflict in words.
    public static func versionText(kind: String, _ v: SyncConflictVersion, when: (Date) -> String) -> String {
        switch kind {
        case SyncConflictKind.state:
            if let s = v.state, let state = Board.State(rawValue: s.rawValue) {
                return Board.Text.stateName(state)
            }
            // TRANSLATORS: a side of a sync conflict: the state is left to the rules.
            return L10n.T("Decided by the rules")
        case SyncConflictKind.done:
            // TRANSLATORS: a side of a sync conflict: the case is done.
            return v.done ? L10n.T("Done") : L10n.T("Not done")
        case SyncConflictKind.remind:
            guard let r = v.remind else { return L10n.T("No reminder") }
            // TRANSLATORS: a side of a sync conflict; %s is when the case comes back.
            return L10n.T("Remind %s", when(r))
        default:
            return ""
        }
    }

    /// syncctl.KindText: what a conflict is about.
    public static func kindText(_ kind: String) -> String {
        switch kind {
        case SyncConflictKind.state: return Board.Text.stateLabel
        case SyncConflictKind.done: return L10n.T("Done")
        case SyncConflictKind.remind: return L10n.T("Reminder")
        case SyncConflictKind.setting: return L10n.C("sync conflict", "Setting")
        default: return ""
        }
    }

    /// syncctl.cleanName: a name another instance wrote, as one line of at
    /// most 60 characters, without control and direction characters.
    public static func cleanName(_ s: String) -> String {
        var scalars = String.UnicodeScalarView()
        for u in s.unicodeScalars {
            let v = u.value
            if v < 0x20 || v == 0x7f || (0x202a...0x202e).contains(v) || (0x2066...0x2069).contains(v) {
                scalars.append(" ")
            } else {
                scalars.append(u)
            }
        }
        // strings.Fields: split on Unicode white space.
        let words = String(scalars).unicodeScalars.split { $0.properties.isWhitespace }.map { String(String.UnicodeScalarView($0)) }
        let joined = words.joined(separator: " ")
        let all = Array(joined.unicodeScalars)
        guard all.count > 60 else { return joined }
        return String(String.UnicodeScalarView(all[..<59])) + "…"
    }
}
