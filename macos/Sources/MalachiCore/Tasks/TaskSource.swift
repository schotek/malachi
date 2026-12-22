// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksdata/source.go: the tasks' data seam, like
// `CalendarDataSource` for the calendar. The controllers (Controllers/
// Task*Controller.swift) get the task lists with their accounts and the
// smart groups' counts, the tasks of a query and single tasks here, and
// every write of the tasks contract (docs/api.md §4.23) goes through it.
//
// Two implementations: `DaemonTaskSource` over the daemon and
// `InMemoryTaskSource` over `Tasks.Samples` (MALACHI_TASKS_SAMPLES and the
// tests). As in the Swift calendar the reads and writes are async and
// throw the daemon's `RPCError` (or `Cal.SourceError.preview` over the
// samples); texts are not made here, the controllers make the sentences
// (`TasksOptions.errorMessage`).
//
// Notifications reach a source through `handle(_:)`: the application's hub
// decodes `TasksNotification(raw)` (API/TasksAPI.swift) and hands it on.

import Foundation

extension Tasks {
    /// The switch of the sample tasks, read once at start like
    /// MALACHI_CALENDAR_SAMPLES: "1" gives a window the samples instead of
    /// the daemon's source. A development aid, never the user's data.
    public static let samplesEnv = "MALACHI_TASKS_SAMPLES"

    /// The calendar's phases: loading, ready, unavailable, failed,
    /// unsupported (a daemon without tasks).
    public typealias Phase = Cal.Phase

    /// What the sidebar and Preferences show.
    public struct Snapshot: Sendable, Equatable {
        public var phase: Phase = .loading
        /// taskList.list's, in its order, with the visibility a pending
        /// `setVisible` asked for.
        public var lists: [TaskList] = []
        public var accounts: [TaskAccount] = []
        public var counts = TaskGroupCounts()
        /// account.list's (names and addresses for Preferences' groups and
        /// the consent banner).
        public var mailAccounts: [Account] = []

        public init(
            phase: Phase = .loading, lists: [TaskList] = [], accounts: [TaskAccount] = [],
            counts: TaskGroupCounts = TaskGroupCounts(), mailAccounts: [Account] = []
        ) {
            self.phase = phase
            self.lists = lists
            self.accounts = accounts
            self.counts = counts
            self.mailAccounts = mailAccounts
        }

        /// The list of `id`.
        public func list(_ id: TaskListID) -> TaskList? { lists.first { $0.id == id } }

        /// The tasks' state of an account.
        public func account(_ id: AccountID) -> TaskAccount? { accounts.first { $0.accountId == id } }

        /// account.list's account of `id`.
        public func mailAccount(_ id: AccountID) -> Account? { mailAccounts.first { $0.id == id } }

        /// An account's address, else its name, cleaned; "" for an
        /// unknown one.
        public func accountLabel(_ id: AccountID) -> String {
            let a = mailAccount(id)
            let e = Board.cleanLine(a?.config.email ?? "", max: 256)
            return e.isEmpty ? Board.cleanLine(a?.config.name ?? "", max: 256) : e
        }
    }

    /// What changed in a source, for its observers (Go `Change`).
    public enum SourceChange: Sendable, Equatable {
        /// The snapshot changed.
        case snapshot
        /// The tasks of the queries changed (a notification, a write, a
        /// check mark put in or back): ask again.
        case tasks
        /// One task changed (a write's answer, a conflict's server task).
        case task(TaskID)
        /// A reminder (notify.taskAlert).
        case alert(TaskAlert)
        /// A write without its own caller failed: a list's visibility put
        /// back (`task` nil) or a check mark put back (`task` set). The
        /// error is the daemon's (or the preview's).
        case error(RPCError?, task: TaskID?)
    }

    /// The error a query answers when the tasks changed under it: `.tasks`
    /// follows, and the caller asks again (Go `errSuperseded`).
    public static let superseded = RPCError(code: .cancelled, message: supersededWhy)

    /// Its technical English (`RPCError.message` is never shown).
    private static let supersededWhy = "superseded"

    /// Reports a query answered with `superseded` (or cancelled
    /// otherwise): nothing to show, the caller asks again on `.tasks`.
    public static func isSuperseded(_ error: any Error) -> Bool {
        (error as? RPCError)?.code == .cancelled || error is CancellationError
    }

    /// A query as one string (the cache's key): the page and the zone left
    /// out.
    public static func queryKey(_ q: TaskListParams) -> String {
        var q = q
        q.page = Page()
        q.timeZone = nil
        let enc = JSONCoding.encoder()
        enc.outputFormatting = [.sortedKeys]
        return (try? enc.encode(q)).map { String(decoding: $0, as: UTF8.self) } ?? ""
    }

    /// The server's task in a conflict's data; nil for another error or
    /// one without it.
    public static func conflictTask(_ error: (any Error)?) -> TaskItem? {
        guard let s = (error as? RPCError)?.taskConflict?.server, !s.id.rawValue.isEmpty else { return nil }
        return s
    }

    /// A tasksConsentRequired's data; nil for another error (an empty one
    /// for its code without readable data).
    public static func consentData(_ error: (any Error)?) -> TasksConsentRequiredData? {
        guard let e = error as? RPCError, e.code == .tasksConsentRequired else { return nil }
        return e.tasksConsentRequired ?? TasksConsentRequiredData(accountId: "", signIn: false)
    }

    /// `t` checked (done) or unchecked (open) at `now` (Go `checked`).
    static func checked(_ t: TaskItem, done: Bool, now: Date) -> TaskItem {
        var t = t
        if done {
            t.status = .done
            t.completedAt = now
        } else {
            t.status = .open
            t.completedAt = nil
        }
        return t
    }
}

/// Removes a handler installed by `TaskDataSource.observe`.
public typealias TaskObserverToken = BoardObserverToken

/// The tasks' data and writes (Go `tasksdata.DataSource`). Every observer
/// is called on the main actor, in the order it was added.
@MainActor
public protocol TaskDataSource: AnyObject {
    var snapshot: Tasks.Snapshot { get }
    func observe(_ f: @escaping @MainActor (Tasks.SourceChange) -> Void) -> TaskObserverToken
    func refresh()
    /// A tasks notification of the daemon.
    func handle(_ n: TasksNotification)

    // MARK: Reads

    /// A task.list query (every page; the source adds the zone), with the
    /// check marks pending. Throws `Tasks.superseded` when the tasks
    /// changed meanwhile.
    func tasks(_ q: TaskListParams) async throws -> [TaskItem]
    /// The last answer to `q`, with the check marks pending.
    func cachedTasks(_ q: TaskListParams) -> [TaskItem]?
    /// task.get (from the cache unless `reload`).
    func task(_ id: TaskID, reload: Bool) async throws -> TaskItem
    /// The last task.get or write of `id`.
    func cachedTask(_ id: TaskID) -> TaskItem?
    func search(_ p: TaskSearchParams) async throws -> TaskSearchResult

    // MARK: Writes

    /// Shows or hides a list at once and puts it back when the daemon
    /// refuses (`.error`).
    func setVisible(_ id: TaskListID, _ visible: Bool)
    func setDefault(_ id: TaskListID) async throws
    func create(_ p: TaskCreateParams) async throws -> TaskItem
    /// Stores the server's task of a conflict (`.task`) before it throws.
    func update(_ p: TaskUpdateParams) async throws -> TaskItem
    /// Checks or unchecks `t` at once (`.tasks`) and puts the mark back
    /// when the daemon refuses (`.tasks`); with `reportsError` the
    /// observers also hear `.error` with the task (Go's `done == nil`).
    func complete(_ t: TaskItem, done: Bool, reportsError: Bool) async throws -> TaskItem
    func delete(_ p: TaskDeleteParams) async throws
    func snoozeAlert(_ p: TaskSnoozeAlertParams) async throws
    func dismissAlert(_ p: TaskDismissAlertParams) async throws
    /// board.linkTask after a task was made from a case.
    func linkCase(_ p: BoardLinkTaskParams) async throws
    /// account.update (the tasks' sync switch).
    func updateAccount(_ p: AccountUpdateParams) async throws
}

extension TaskDataSource {
    public func task(_ id: TaskID) async throws -> TaskItem { try await task(id, reload: false) }

    /// A check box without its own caller: done or open at once, and an
    /// `.error` with the task when the daemon refuses.
    public func toggle(_ t: TaskItem, done: Bool) {
        Task { _ = try? await self.complete(t, done: done, reportsError: true) }
    }
}

/// The observers of a tasks source, called in the order they were added.
@MainActor
final class TaskObservers {
    private var handlers: [Int: @MainActor (Tasks.SourceChange) -> Void] = [:]
    private var next = 0

    var count: Int { handlers.count }

    func add(_ f: @escaping @MainActor (Tasks.SourceChange) -> Void) -> TaskObserverToken {
        let id = next
        next += 1
        handlers[id] = f
        return TaskObserverToken { [weak self] in
            self?.handlers[id] = nil
        }
    }

    func notify(_ c: Tasks.SourceChange) {
        for id in handlers.keys.sorted() {
            handlers[id]?(c)
        }
    }
}
