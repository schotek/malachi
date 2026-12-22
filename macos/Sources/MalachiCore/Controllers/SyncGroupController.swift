// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation
import os

/// The daemon as the sync group's page calls it: `RPCClient`, or a fake
/// in the tests.
public protocol SyncGroupCaller: Sendable {
    func call<M: RPCMethod>(_ method: M.Type, _ params: M.Params, timeout: Duration?) async throws -> M.Result
}

extension RPCClient: SyncGroupCaller {}

/// Preferences → Sync and the main window's bars of the sync group
/// (docs/api.md §4.25; the design is docs/plans/instance-sync.md §7). A
/// 1:1 port of ui/internal/syncctl controller.go, tests included; the
/// texts and pure rules are `SyncGroup`.
///
/// The page by the group's phase. Without a web storage account: the
/// sentence and Open Integrations. Without a group: the storage account (a
/// choice when there are several) and Set Up Sync…, which asks the folder
/// (syncGroup.probe) and opens the sheet that creates a group (the password
/// twice) or joins the one there (the password once and what this
/// computer's own decisions become); both with the computer's name and
/// Remember for 30 days. A group that ended without Leave says why above
/// Set Up Sync…. Locked: Unlock…. Running or failing: the status line, the
/// computer's name, the computers with Remove…, Conflicts with Resolve…,
/// the waiting line, the key's date, Sync Now, Change Password…, Lock and
/// Leave the Sync Group….
///
/// With `onDemand` (a phone, whose daemon runs rounds only on demand;
/// docs/plans/instance-sync.md S15) the page only joins a group: Set Up
/// Sync… of a folder without a group says so (`State.noGroup`) instead of
/// opening the create sheet, join and the switches never share the
/// settings (the phone's client settings are not the gschema's), and after
/// a join `State.showNote` stays on until `dismissNote()`.
///
/// The state is one value (`state`), read anew on every `onChange`.
/// Passwords leave only in the calls' params and are dropped with their
/// sheet; nothing typed is logged.
@MainActor
public final class SyncGroupController {
    /// syncctl.Sheet.
    public enum Sheet: Int, Sendable, Equatable {
        case none, create, join, unlock, changePassword, remove, leave, conflicts
    }

    /// syncctl.Storage: a web storage account to choose.
    public struct Storage: Sendable, Equatable {
        public var id: AccountID
        public var name: String
    }

    /// syncctl.Device: a row of the computers.
    public struct Device: Sendable, Equatable {
        public var id: String
        public var name: String
        public var line: String
        public var this: Bool
        /// Remove… (not this computer).
        public var canRemove: Bool
    }

    /// syncctl.Conflict: a row of the conflicts dialog.
    public struct Conflict: Sendable, Equatable {
        public var id: String
        public var subject: String
        public var kind: String
        /// The setting's key (a setting conflict), "" for a case.
        public var key: String
        public var local: String
        public var remote: String
        public var remoteName: String
        public var remoteDevice: String
        /// The user's choice so far: "local", "remote" or "" none.
        public var take: String
    }

    /// An All as on “…” button: the computer and the button's text.
    public struct TakeAll: Sendable, Equatable {
        public var deviceId: String
        public var title: String
    }

    /// syncctl.Bar: a bar of the main window.
    public struct Bar: Sendable, Equatable {
        public enum Kind: Sendable, Equatable {
            case none
            /// The action opens Unlock.
            case locked
            /// The action opens the conflicts dialog.
            case conflicts
            /// The action opens Preferences → Sync.
            case ended
        }

        public var kind = Kind.none
        public var text = ""
        public var action = ""

        public init(kind: Kind = .none, text: String = "", action: String = "") {
            self.kind = kind
            self.text = text
            self.action = action
        }
    }

    /// syncctl.Form: the open sheet's fields — whether a password is typed
    /// (never the password), the problem under them and the primary button.
    public struct Form: Sendable, Equatable {
        public var title = ""
        public var hasPassword = false
        public var hasAgain = false
        public var hasCurrent = false
        public var passwordProblem = ""
        /// The meter under a new password (none on sheets that ask an
        /// existing one).
        public var strength = SyncGroup.Strength.none
        public var strengthText = ""
        public var deviceName = ""
        public var remember = true
        public var initial = SyncGroupInitial.group
        public var newKey = false
        public var deleteFiles = false
        public var shareBoard = true
        public var shareSettings = true
        public var shareTasks = true
        /// The sheet asks the scopes (create and join).
        public var showShare = false
        public var body = ""
        public var primary = ""
        public var canSubmit = false
    }

    /// syncctl.State: everything the page, its sheets and the bars show.
    /// Every string is plain text, translated; device names and subjects
    /// come from other instances and mail.
    public struct State: Sendable, Equatable {
        public var phase = SyncGroupPhase.none
        /// The first status came.
        public var loaded = false
        public var storages: [Storage] = []
        public var storage: AccountID?
        public var noStorage = false
        public var canSetUp = false
        public var ended = ""
        public var statusLine = ""
        public var deviceName = ""
        public var devices: [Device] = []
        public var conflicts = 0
        /// The conflicts as a line ("" none).
        public var conflictsLine = ""
        public var waiting = ""
        public var keyNote = ""
        public var canSyncNow = false
        /// What this computer shares; showScopes: the switches are shown
        /// (a daemon that knows the scopes), showTasks: the switch of the
        /// tasks too (a daemon that shares them), canSetScopes: they may
        /// be turned.
        public var scopes = Scopes()
        public var showScopes = false
        public var showTasks = false
        public var canSetScopes = false
        public var progress = ""
        public var busy = false
        public var error = ""
        public var sheet = Sheet.none
        public var form = Form()
        public var conflictRows: [Conflict] = []
        public var takeAll: [TakeAll] = []
        public var canResolve = false
        public var bar = Bar()
        /// onDemand: the chosen folder holds no group (`Strings.onDemandNoGroup`, "" none).
        public var noGroup = ""
        /// onDemand: the note after a join, until `dismissNote()`.
        public var showNote = false
        public var texts = SyncGroup.texts()
    }

    /// The state changed; the views read `state` anew.
    public var onChange: (@MainActor () -> Void)?
    /// Open Integrations.
    public var onOpenIntegrations: (@MainActor () -> Void)?
    /// A status came from the daemon (a reply or a notification).
    public var onStatus: (@MainActor (SyncGroupStatus) -> Void)?

    private let caller: any SyncGroupCaller
    private let texts: SyncGroup.Strings
    private let errorText: (String, (any Error)?) -> String
    private let now: () -> Date
    private let when: (Date) -> String
    private let hostName: String
    private let onDemand: Bool
    private let log = Logger(subsystem: "io.github.schotek.Malachi", category: "syncgroup")

    private var closed = false
    private var op = 0
    /// The progress line; "" idle.
    private var busyLine = ""

    private var status: SyncGroupStatus?
    private var storages: [Storage] = []
    private var accounts: [AccountID: String] = [:]
    private var chosen: AccountID?
    private var errText = ""
    /// onDemand: the probe of the chosen folder found no group.
    private var noGroupFound = false
    /// onDemand: the note after a join is shown.
    private var note = false

    private var sheet = Sheet.none
    private var password = ""
    private var again = ""
    private var current = ""
    private var deviceName = ""
    private var remember = true
    private var initial = SyncGroupInitial.group
    private var removing = ""
    private var newKey = false
    private var deleteFiles = false
    private var shareBoard = true
    private var shareSettings = true
    private var shareTasks = true
    private var sheetErr = ""
    private var conflicts: [SyncConflict] = []
    private var takes: [String: String] = [:]

    /// The last round `activated()` asked for; while `activating`, one runs.
    private var activeAt: Date?
    /// Whether a round `activated()` asked for runs (for the tests too).
    private(set) var activating = false

    /// The least time between two rounds `activated()` asks for:
    /// switching between windows does not run a round each time.
    public static let activatedInterval: TimeInterval = 30

    /// Whether any password is held (for the tests: none after a sheet).
    var holdsPasswords: Bool { !password.isEmpty || !again.isEmpty || !current.isEmpty }

    /// `deviceName` proposes this computer's name (its host name); `when`
    /// formats a moment in the user's words; `onDemand` is a device that
    /// only joins (see the type).
    public init(
        caller: any SyncGroupCaller, deviceName: String, now: @escaping () -> Date = { Date() },
        when: ((Date) -> String)? = nil, errorText: @escaping (String, (any Error)?) -> String = rpcErrorText,
        onDemand: Bool = false
    ) {
        self.onDemand = onDemand
        self.caller = caller
        self.texts = SyncGroup.texts()
        self.errorText = errorText
        self.now = now
        self.when = when ?? { d in
            let f = DateFormatter()
            f.dateFormat = "yyyy-MM-dd HH:mm"
            return f.string(from: d)
        }
        self.hostName = deviceName
    }

    /// Asks the status and the storage accounts.
    public func start() {
        refresh()
        loadStorages()
        changed()
    }

    /// The page went away; late replies are dropped.
    public func close() {
        closed = true
        op += 1
        clearSheet()
    }

    /// notify.syncGroupState.
    public func handleStatus(_ st: SyncGroupStatus) {
        setStatus(st)
        changed()
    }

    /// notify.accountsChanged: a storage account may have come or gone.
    public func handleAccountsChanged() { loadStorages() }

    /// The status the daemon reported last; nil before the first.
    public var currentStatus: SyncGroupStatus? { status }

    private func setStatus(_ st: SyncGroupStatus) {
        let old = status
        status = st
        if let id = st.storageAccountId, !id.rawValue.isEmpty {
            chosen = id
        }
        if st.phase != SyncGroupPhase.none {
            noGroupFound = false
        }
        if onDemand && sheet == .join && st.phase != SyncGroupPhase.none {
            clearSheet()
        }
        onStatus?(st)
        if sheet == .conflicts && st.conflicts == 0 {
            clearSheet()
        }
        if sheet == .conflicts && (old == nil || old?.conflicts != st.conflicts) {
            loadConflicts()
        }
        if sheet == .unlock && st.phase != .locked {
            clearSheet()
        }
    }

    private func refresh() {
        call(API.SyncGroupStatusMethod.self, EmptyParams(), owned: false) { [weak self] r in
            if case .success(let st) = r { self?.setStatus(st) }
        }
    }

    private func loadStorages() {
        call(API.AccountList.self, EmptyParams(), owned: false) { [weak self] r in
            guard let self, case .success(let res) = r else { return }
            self.storages = []
            self.accounts = [:]
            for a in res.accounts {
                let name = a.config.name.trimmingCharacters(in: .whitespacesAndNewlines)
                self.accounts[a.id] = name
                guard a.config.kind == .storage else { continue }
                var shown = name
                if shown.isEmpty, let s = a.config.storage {
                    shown = s.serverUrl
                }
                self.storages.append(Storage(id: a.id, name: shown))
            }
            if !self.storages.contains(where: { $0.id == self.chosen }) {
                self.chosen = self.storages.first?.id
            }
        }
    }

    // MARK: The page

    /// Picks the storage account of Set Up Sync….
    public func chooseStorage(_ id: AccountID) {
        guard !inGroup else { return }
        chosen = id
        noGroupFound = false
        changed()
    }

    /// The page's Open Integrations.
    public func openIntegrations() {
        onOpenIntegrations?()
    }

    /// Asks the folder of the chosen storage and opens the sheet that
    /// creates or joins its group.
    public func setUp() {
        guard busyLine.isEmpty, !inGroup, let chosen else { return }
        errText = ""
        noGroupFound = false
        busyLine = texts.checking
        call(API.SyncGroupProbe.self, SyncGroupProbeParams(storageAccountId: chosen), owned: true) { [weak self] r in
            guard let self else { return }
            switch r {
            case .failure(let e):
                self.errText = self.failure(self.texts.checking, e)
            case .success(let res) where res.hasGroup && !res.supported:
                self.errText = self.texts.unsupported
            case .success(let res) where res.hasGroup:
                self.openSheet(.join)
            case .success where self.onDemand:
                self.noGroupFound = true
            case .success:
                self.openSheet(.create)
            }
        }
        changed()
    }

    /// Opens the sheet that unlocks the group.
    public func unlock() {
        guard phase == .locked else { return }
        openSheet(.unlock)
        changed()
    }

    /// Opens Change Password….
    public func changePassword() {
        guard unlocked else { return }
        openSheet(.changePassword)
        changed()
    }

    /// Asks before removing the computer.
    public func remove(_ deviceId: String) {
        guard unlocked, let status, deviceId != status.deviceId,
              status.devices.contains(where: { $0.id == deviceId }) else { return }
        openSheet(.remove)
        removing = deviceId
        changed()
    }

    /// Asks before this computer leaves the group.
    public func leave() {
        guard inGroup else { return }
        openSheet(.leave)
        changed()
    }

    /// Forgets the key until the password is typed again.
    public func lock() {
        guard unlocked, busyLine.isEmpty else { return }
        busyLine = texts.lock
        call(API.SyncGroupLock.self, EmptyParams(), owned: true) { [weak self] r in
            guard let self else { return }
            switch r {
            case .success(let st): self.setStatus(st)
            case .failure(let e): self.errText = self.failure(self.texts.lock, e)
            }
        }
        changed()
    }

    /// Runs a round.
    public func syncNow() {
        guard unlocked, busyLine.isEmpty else { return }
        busyLine = texts.syncing
        call(API.SyncGroupNow.self, EmptyParams(), owned: true) { [weak self] r in
            guard let self else { return }
            switch r {
            case .success(let st): self.setStatus(st)
            case .failure(let e): self.errText = self.failure(self.texts.syncNow, e)
            }
        }
        changed()
    }

    /// A window of the app became active. In a group whose key is known it
    /// asks the daemon for a round (syncGroup.now), at most once in
    /// `activatedInterval` and never while another runs, so that what
    /// changed elsewhere while the app was in the background comes at
    /// once. Nothing shows: no progress line, and a failure only waits for
    /// the next round (the status says what went wrong).
    public func activated() {
        guard !closed, !activating, busyLine.isEmpty, unlocked else { return }
        let t = now()
        if let last = activeAt {
            let since = t.timeIntervalSince(last)
            if since < Self.activatedInterval && since >= 0 { return }
        }
        activeAt = t
        activating = true
        call(API.SyncGroupNow.self, EmptyParams(), owned: false) { [weak self] r in
            guard let self else { return }
            self.activating = false
            if case .success(let st) = r {
                self.setStatus(st)
            }
        }
    }

    /// Opens the conflicts dialog.
    public func resolve() {
        guard unlocked, let status, status.conflicts > 0 else { return }
        openSheet(.conflicts)
        loadConflicts()
        changed()
    }

    private func loadConflicts() {
        call(API.SyncGroupConflicts.self, EmptyParams(), owned: false) { [weak self] r in
            guard let self else { return }
            switch r {
            case .failure(let e):
                self.sheetErr = self.failure(self.texts.conflictsTitle, e)
            case .success(let res):
                self.conflicts = res.conflicts
                let ids = Set(res.conflicts.map(\.id))
                self.takes = self.takes.filter { ids.contains($0.key) }
            }
        }
    }

    // MARK: The sheets

    private func openSheet(_ s: Sheet) {
        clearSheet()
        sheet = s
        deviceName = hostName
        if let status, !status.deviceName.isEmpty {
            deviceName = status.deviceName
        }
        initial = .group
        remember = true
        shareBoard = true
        shareSettings = true
        shareTasks = true
    }

    private func clearSheet() {
        sheet = .none
        password = ""
        again = ""
        current = ""
        removing = ""
        newKey = false
        deleteFiles = false
        sheetErr = ""
        takes = [:]
        conflicts = []
    }

    /// The sheet's (new) password field.
    public func setPassword(_ s: String) { password = s; sheetErr = ""; changed() }
    /// The repeat of the new password.
    public func setAgain(_ s: String) { again = s; sheetErr = ""; changed() }
    /// The current password (Change Password…, Remove with a new one).
    public func setCurrent(_ s: String) { current = s; sheetErr = ""; changed() }
    /// This computer's name.
    public func setDeviceName(_ s: String) { deviceName = s; changed() }
    /// Remember for 30 days.
    public func setRemember(_ on: Bool) { remember = on; changed() }

    /// What joining does with this computer's decisions.
    public func setInitial(_ i: SyncGroupInitial) {
        guard i.isValid else { return }
        initial = i
        changed()
    }

    /// The create and join sheets' Share the board.
    public func setShareBoard(_ on: Bool) { shareBoard = on; changed() }
    /// The create and join sheets' Share settings.
    public func setShareSettings(_ on: Bool) { shareSettings = on; changed() }
    /// The create and join sheets' Share tasks.
    public func setShareTasks(_ on: Bool) { shareTasks = on; changed() }

    /// syncctl.Scopes: what a computer shares with its group.
    public struct Scopes: Sendable, Equatable, Hashable {
        public var board: Bool
        public var settings: Bool
        public var tasks: Bool

        public init(board: Bool = false, settings: Bool = false, tasks: Bool = false) {
            self.board = board
            self.settings = settings
            self.tasks = tasks
        }

        /// syncctl.scopesOf.
        init(_ s: SyncGroupScopes) {
            self.init(board: s.board, settings: s.settings, tasks: s.tasksOn)
        }
    }

    /// Turns what this computer shares (syncGroup.setScopes): shown at
    /// once, a refusal takes it back with its sentence. Tasks go only to
    /// a daemon that shares them.
    public func setScopes(_ want: Scopes) {
        guard inGroup, busyLine.isEmpty, let old = status?.scopes else { return }
        guard want != Scopes(old) else { return }
        var next = SyncGroupScopes(board: want.board, settings: onDemand ? false : want.settings)
        if old.tasks != nil {
            next.tasks = want.tasks
        }
        status?.scopes = next
        errText = ""
        call(API.SyncGroupSetScopes.self, next, owned: false) { [weak self] r in
            guard let self else { return }
            switch r {
            case .failure(let e):
                if let now = self.status?.scopes, Scopes(now) == want {
                    self.status?.scopes = old
                }
                self.errText = self.failure(self.texts.whatIsShared, e)
            case .success(let st):
                self.setStatus(st)
            }
        }
        changed()
    }

    /// Remove…'s Change the password.
    public func setNewKey(_ on: Bool) { newKey = on; changed() }
    /// Leave's Delete this computer's files.
    public func setDeleteFiles(_ on: Bool) { deleteFiles = on; changed() }

    /// Picks a conflict's side ("local" or "remote").
    public func choose(_ id: String, take: String) {
        guard sheet == .conflicts, take == SyncConflictChoice.local || take == SyncConflictChoice.remote else { return }
        takes[id] = take
        changed()
    }

    /// Picks every conflict as on the computer (this one's id: local).
    public func chooseAll(_ deviceId: String) {
        guard sheet == .conflicts, let status else { return }
        for k in conflicts {
            if deviceId == status.deviceId {
                takes[k.id] = SyncConflictChoice.local
            } else if deviceId == k.remoteDevice {
                takes[k.id] = SyncConflictChoice.remote
            }
        }
        changed()
    }

    /// Closes the sheet (not while its call runs).
    public func cancel() {
        guard sheet != .none, busyLine.isEmpty else { return }
        clearSheet()
        changed()
    }

    /// The sheet's primary button.
    public func submit() {
        let f = form()
        guard f.canSubmit, busyLine.isEmpty else { return }
        let primary = f.primary
        let done: @MainActor (Result<SyncGroupStatus, any Error>) -> Void = { [weak self] r in
            guard let self else { return }
            switch r {
            case .failure(let e):
                self.sheetErr = self.failure(primary, e)
            case .success(let st):
                self.clearSheet()
                self.setStatus(st)
            }
        }
        let name = deviceName.trimmingCharacters(in: .whitespacesAndNewlines)
        switch sheet {
        case .create:
            guard let chosen else { return }
            busyLine = texts.create
            call(API.SyncGroupCreate.self, SyncGroupCreateParams(
                storageAccountId: chosen, password: password, deviceName: name, remember: remember, scopes: shareScopes),
                 owned: true, done)
        case .join:
            guard let chosen else { return }
            busyLine = texts.join
            call(API.SyncGroupJoin.self, SyncGroupJoinParams(
                storageAccountId: chosen, password: password, deviceName: name, initial: initial, remember: remember,
                scopes: shareScopes), owned: true) { [weak self] r in
                if case .success = r, self?.onDemand == true {
                    self?.note = true
                }
                done(r)
            }
        case .unlock:
            busyLine = texts.unlock
            call(API.SyncGroupUnlock.self, SyncGroupUnlockParams(password: password, remember: remember), owned: true, done)
        case .changePassword:
            busyLine = texts.save
            call(API.SyncGroupChangePassword.self, SyncGroupChangePasswordParams(oldPassword: current, newPassword: password),
                 owned: true) { [weak self] r in
                if case .success = r {
                    self?.refresh() // ask anew for the key's date
                }
                done(r)
            }
        case .remove:
            var p = SyncGroupRemoveDeviceParams(deviceId: removing)
            if newKey {
                p.password = current
                p.newPassword = password
            }
            busyLine = texts.remove
            call(API.SyncGroupRemoveDevice.self, p, owned: true, done)
        case .leave:
            busyLine = texts.leaveAction
            call(API.SyncGroupLeave.self, SyncGroupLeaveParams(deleteMyFiles: deleteFiles), owned: true) { [weak self] r in
                guard let self else { return }
                switch r {
                case .failure(let e):
                    self.sheetErr = self.failure(primary, e)
                case .success:
                    self.clearSheet()
                    self.refresh()
                }
            }
        case .conflicts:
            let choices = conflicts.compactMap { k -> SyncConflictChoice? in
                guard let t = takes[k.id], !t.isEmpty else { return nil }
                return SyncConflictChoice(id: k.id, take: t)
            }
            busyLine = texts.resolve
            call(API.SyncGroupResolve.self, SyncGroupResolveParams(choices: choices), owned: true) { [weak self] r in
                guard let self else { return }
                switch r {
                case .failure(let e):
                    self.sheetErr = self.failure(self.texts.conflictsTitle, e)
                case .success(let st):
                    self.setStatus(st)
                    if st.conflicts > 0 {
                        self.loadConflicts()
                        return
                    }
                    self.clearSheet()
                }
            }
        case .none:
            return
        }
        changed()
    }

    /// The sheet's Share switches as create and join send them; a device
    /// on demand shares the board and the tasks, never its settings.
    private var shareScopes: SyncGroupScopes {
        if onDemand {
            return SyncGroupScopes(board: true, settings: false, tasks: true)
        }
        return SyncGroupScopes(board: shareBoard, settings: shareSettings, tasks: shareTasks)
    }

    /// The note after a join was read.
    public func dismissNote() {
        guard note else { return }
        note = false
        changed()
    }

    // MARK: The state

    private var phase: SyncGroupPhase { status?.phase ?? SyncGroupPhase.none }
    private var inGroup: Bool { phase != SyncGroupPhase.none }
    private var unlocked: Bool { phase == .running || phase == .error }

    private func form() -> Form {
        let t = texts
        var f = Form()
        f.deviceName = deviceName
        f.remember = remember
        f.initial = initial
        f.newKey = newKey
        f.deleteFiles = deleteFiles
        f.hasPassword = !password.isEmpty
        f.hasAgain = !again.isEmpty
        f.hasCurrent = !current.isEmpty
        f.shareBoard = shareBoard
        f.shareSettings = shareSettings
        f.shareTasks = shareTasks
        f.showShare = !onDemand && (sheet == .create || sheet == .join)
        let trimmed = deviceName.trimmingCharacters(in: .whitespacesAndNewlines)
        let named = !trimmed.isEmpty && trimmed.utf8.count <= API.Limits.maxSyncGroupDeviceName
        func newOK() -> Bool {
            f.passwordProblem = SyncGroup.passwordProblem(password, again: again)
            f.strength = SyncGroup.passwordStrength(password)
            f.strengthText = SyncGroup.strengthText(f.strength)
            return !password.isEmpty && again == password && f.passwordProblem.isEmpty
        }
        let typed = !password.isEmpty && password.utf8.count <= API.Limits.maxSyncGroupPasswordBytes
        switch sheet {
        case .create:
            f.title = t.createTitle
            f.primary = t.create
            f.body = t.passwordWarning
            f.canSubmit = newOK() && named
        case .join:
            f.title = t.joinTitle
            f.primary = t.join
            f.canSubmit = typed && named
        case .unlock:
            f.title = t.unlockTitle
            f.primary = t.unlock
            f.canSubmit = typed
        case .changePassword:
            f.title = t.changePasswordTitle
            f.primary = t.save
            f.body = t.passwordWarning
            f.canSubmit = !current.isEmpty && newOK() && password != current
        case .remove:
            f.title = SyncGroup.fill(t.removeTitle, deviceNameOf(removing))
            f.primary = t.remove
            f.body = t.removeBody
            f.canSubmit = !newKey || (!current.isEmpty && newOK())
        case .leave:
            f.title = t.leaveTitle
            f.primary = t.leaveAction
            f.body = t.leaveBody
            f.canSubmit = true
        case .conflicts:
            f.title = t.conflictsTitle
            f.primary = t.resolve
            f.body = t.conflictsIntro
            f.canSubmit = !takes.isEmpty
        case .none:
            break
        }
        if f.primary.hasSuffix("…") {
            f.primary = String(f.primary.dropLast())
        }
        return f
    }

    private func deviceNameOf(_ id: String) -> String {
        status?.devices.first { $0.id == id }.map { SyncGroup.cleanName($0.name) } ?? ""
    }

    /// The page now.
    public var state: State {
        let t = texts
        let at = now()
        var s = State()
        s.phase = phase
        s.loaded = status != nil
        s.storages = storages
        s.storage = chosen
        s.busy = !busyLine.isEmpty
        s.progress = busyLine
        s.error = errText
        s.sheet = sheet
        s.texts = t
        s.noStorage = storages.isEmpty && !inGroup
        s.showNote = note
        guard let st = status else { return s }
        if !inGroup {
            s.canSetUp = chosen != nil && busyLine.isEmpty
            s.ended = SyncGroup.endedText(st.ended)
            if noGroupFound {
                s.noGroup = t.onDemandNoGroup
            }
        } else {
            s.statusLine = SyncGroup.statusLine(st, now: at)
            s.deviceName = SyncGroup.cleanName(st.deviceName)
            s.conflicts = st.conflicts
            if st.conflicts > 0 {
                s.conflictsLine = SyncGroup.conflictsBar(st.conflicts)
            }
            s.waiting = SyncGroup.waitingLine(st.waiting)
            if st.keyRemembered, let exp = st.keyExpires {
                s.keyNote = SyncGroup.fill(t.keyRememberedNote, when(exp))
            }
            s.canSyncNow = unlocked && busyLine.isEmpty
            if let scopes = st.scopes {
                s.scopes = Scopes(scopes)
                s.showScopes = true
                s.showTasks = scopes.tasks != nil
                s.canSetScopes = busyLine.isEmpty
            }
            s.devices = st.devices.map { d in
                Device(id: d.id, name: SyncGroup.cleanName(d.name), line: SyncGroup.deviceLine(d, now: at),
                       this: d.this, canRemove: !d.this && unlocked)
            }
        }
        if sheet != .none {
            s.form = form()
            if !sheetErr.isEmpty {
                s.error = sheetErr
            }
        }
        if sheet == .conflicts {
            var seen: Set<String> = []
            s.takeAll.append(TakeAll(deviceId: st.deviceId, title: SyncGroup.fill(t.takeAll, SyncGroup.cleanName(st.deviceName))))
            for k in conflicts {
                let name = SyncGroup.cleanName(k.remoteName)
                var row = Conflict(
                    id: k.id, subject: SyncGroup.cleanName(k.subject), kind: SyncGroup.kindText(k.kind), key: "",
                    local: SyncGroup.versionText(kind: k.kind, k.local, when: when),
                    remote: SyncGroup.versionText(kind: k.kind, k.remote, when: when),
                    remoteName: name, remoteDevice: k.remoteDevice, take: takes[k.id] ?? "")
                if k.kind == SyncConflictKind.setting {
                    row.key = k.key
                    row.subject = SyncGroup.settingName(k.key)
                    let v = SyncGroup.settingValues(key: k.key, local: k.local.value, remote: k.remote.value, accounts: accounts)
                    row.local = v.local
                    row.remote = v.remote
                }
                s.conflictRows.append(row)
                if !seen.contains(k.remoteDevice) {
                    seen.insert(k.remoteDevice)
                    s.takeAll.append(TakeAll(deviceId: k.remoteDevice, title: SyncGroup.fill(t.takeAll, name)))
                }
            }
            s.canResolve = s.form.canSubmit && busyLine.isEmpty
        }
        if st.phase == .locked {
            s.bar = Bar(kind: .locked, text: t.lockedBar, action: t.enterPassword)
        } else if st.conflicts > 0 {
            s.bar = Bar(kind: .conflicts, text: SyncGroup.conflictsBar(st.conflicts), action: t.conflictsAction)
        } else if let ended = st.ended {
            s.bar = Bar(kind: .ended, text: SyncGroup.endedText(ended), action: t.setUp)
        }
        return s
    }

    // MARK: Calls

    /// Calls `method` and runs `done` on the main actor, unless the page
    /// closed or (owned) another owned call started since. Owned calls
    /// hold the busy line.
    private func call<M: RPCMethod>(
        _ method: M.Type, _ params: M.Params, owned: Bool,
        _ done: @escaping @MainActor (Result<M.Result, any Error>) -> Void
    ) {
        guard !closed else { return }
        if owned {
            op += 1
        }
        let current = op
        let caller = caller
        Task { [weak self] in
            let result: Result<M.Result, any Error>
            do {
                result = .success(try await caller.call(method, params, timeout: nil))
            } catch {
                result = .failure(error)
            }
            guard let self, !self.closed, !owned || current == self.op else { return }
            if owned {
                self.busyLine = ""
            }
            done(result)
            self.changed()
        }
    }

    /// The sentence for a failed call: the password and the group's own
    /// errors in the page's words, others by the client.
    private func failure(_ what: String, _ error: any Error) -> String {
        if let e = error as? RPCError {
            switch e.code {
            case .syncGroupWrongPassword:
                return L10n.T("The password is not right.")
            case .syncGroupExists:
                return L10n.T("The folder already holds a sync group: join it instead.")
            case .syncGroupFormatUnsupported:
                return texts.unsupported
            case .syncGroupCorrupt, .syncGroupNotFound:
                return SyncGroup.errorText(e.code.name + " (\(e.code.rawValue)): " + e.message)
            default:
                break
            }
        }
        let w = what.hasSuffix("…") ? String(what.dropLast()) : what
        let s = errorText(w, error)
        if !s.isEmpty { return s }
        log.info("sync group call failed")
        return L10n.T("Sync failed.")
    }

    private func changed() {
        if !closed {
            onChange?()
        }
    }
}
