// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksctl/preferences.go: the tasks' part of
// Preferences → Calendar (W5) — per account the switch "Synchronize
// Tasks" and its lists (the checkbox shows a list, the default list is
// marked), the local list's group last, and the two display settings. As
// in the Omarchy client the tasks are a section of their own after the
// calendar's sections (docs/plans/tasks.md §17).

import Foundation

extension Tasks {
    /// An account's group of the tasks in Preferences.
    public struct AccountGroup: Sendable, Equatable {
        /// nil for the local group.
        public var accountId: AccountID?
        /// The account's address (else its name); the local group's title
        /// for it.
        public var title: String
        public var capsule: String
        /// The switch; `syncTitle` its row ("" for the local group).
        public var sync = false
        public var syncTitle = ""
        /// The account's state sentence ("" none); `consent` offers
        /// Allow Tasks….
        public var status = ""
        public var consent = false
        public var lists: [ListRow] = []
        /// The local list's line.
        public var note = ""
        public var local = false
    }
}

@MainActor
public final class TaskPreferencesController {
    public let source: any TaskDataSource
    public let options: TasksOptions

    public var onChange: (@MainActor () -> Void)?
    public var onError: (@MainActor (Tasks.Message) -> Void)?
    /// Starts the tasks' sign-in of an account.
    public var onSignIn: (@MainActor (AccountID) -> Void)?

    private var token: TaskObserverToken?

    public init(source: any TaskDataSource, options: TasksOptions) {
        self.source = source
        self.options = options
    }

    /// Follows the source.
    public func start() {
        guard token == nil else { return }
        token = source.observe { [weak self] c in
            if c == .snapshot { self?.onChange?() }
        }
    }

    public func stop() {
        token?.cancel()
        token = nil
    }

    /// The accounts' groups in the daemon's order, the local group last.
    public var groups: [Tasks.AccountGroup] {
        let snap = source.snapshot
        var out: [Tasks.AccountGroup] = snap.accounts.map { a in
            Tasks.AccountGroup(
                accountId: a.accountId, title: snap.accountLabel(a.accountId), capsule: Tasks.capsule(a.kind), sync: a.sync,
                syncTitle: Tasks.syncTasksTitle, status: Tasks.statusText(a), consent: a.status == .consentRequired,
                lists: snap.lists.filter { $0.accountId == a.accountId && $0.kind != .local }.map(Tasks.listRowOf))
        }
        for l in snap.lists where l.kind == .local || l.id == .local {
            out.append(Tasks.AccountGroup(
                title: Tasks.localGroupTitle, capsule: Tasks.capsule(.local), lists: [Tasks.listRowOf(l)],
                note: Tasks.localListNote, local: true))
        }
        return out
    }

    /// An account's switch: account.update with the tasks' part of its
    /// configuration (the credentials stay).
    public func setSync(_ id: AccountID, _ on: Bool) async {
        guard let acc = source.snapshot.mailAccount(id) else { return }
        var cfg = acc.config
        cfg.tasks = TasksConfig(sync: on)
        do {
            try await source.updateAccount(AccountUpdateParams(accountId: id, config: cfg))
        } catch {
            onError?(options.message(error))
        }
    }

    /// A list's checkbox.
    public func setVisible(_ id: TaskListID, _ on: Bool) { source.setVisible(id, on) }

    /// Makes a list the default; a read-only list or the flagged e-mails
    /// cannot be.
    public func setDefault(_ id: TaskListID) async {
        guard Tasks.listOf(Tasks.writableLists(source.snapshot.lists), id) != nil else { return }
        do {
            try await source.setDefault(id)
        } catch {
            onError?(options.message(error))
        }
    }

    /// Allow Tasks… of a group.
    public func signIn(_ id: AccountID) { onSignIn?(id) }

    /// "Tasks in Week and Month".
    public var tasksInCalendar: Bool { options.inCalendar }

    public func setTasksInCalendar(_ on: Bool) { options.setTasksInCalendar?(on) }

    /// "Hide Done Tasks" in days (`Tasks.hideDoneNever` keeps them).
    public var hideDoneDays: Int { options.hideDone }

    /// Its choices with their texts; the current value is among them even
    /// when it is none of `Tasks.hideDoneChoices`.
    public var hideDoneChoices: [(days: Int, title: String)] {
        var days = Tasks.hideDoneChoices
        let cur = hideDoneDays
        if !days.contains(cur) && cur > 0 {
            days.insert(cur, at: 0)
        }
        return days.map { ($0, Tasks.hideDoneChoice($0)) }
    }

    public func setHideDoneDays(_ days: Int) {
        guard days >= 0 else { return }
        options.setHideDoneDays?(days)
    }
}
