// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksdata/daemon.go: the tasks from the daemon.
// taskList.list (with account.list) for the snapshot, loaded again on
// notify.tasksChanged and on demand, one load at a time (a request while
// one runs makes one more after it), retried with the board's back-off
// after a failure; task.list queries cached by their key and asked again
// after any change of the tasks; writes with their answers stored. A
// check mark and a list's visibility change at once and go back when the
// daemon refuses.
//
// It subscribes to nothing itself: the application's hub calls
// `handle(_:)` with each decoded `TasksNotification`, `accountsChanged()`
// on notify.accountsChanged and `connectionChanged(connected:)` when the
// connection comes and goes; `start()` loads the first time.

import Foundation
import os

/// The daemon as the tasks source calls it: `RPCClient`, or a caller over
/// a connection that comes and goes (iOS calls through its backend, which
/// reconnects), or a fake in the tests.
public protocol TaskCaller: Sendable {
    func call<M: RPCMethod>(_ method: M.Type, _ params: M.Params, timeout: Duration?) async throws -> M.Result
}

extension TaskCaller {
    /// A call with the client's default timeout.
    func call<M: RPCMethod>(_ method: M.Type, _ params: M.Params) async throws -> M.Result {
        try await call(method, params, timeout: nil)
    }
}

extension RPCClient: TaskCaller {}

@MainActor
public final class DaemonTaskSource: TaskDataSource {
    /// The tasks a query reads at most (pages of `maxTaskListLimit`).
    public static let maxTasks = 4 * API.Limits.maxTaskListLimit

    public private(set) var snapshot = Tasks.Snapshot()

    private let client: any TaskCaller
    private let zone: TimeZone
    private let now: @MainActor () -> Date
    private let sleep: Cal.Sleep
    private let retryDelay: @Sendable (Int) -> Duration
    private let log = Logger(subsystem: "io.github.schotek.Malachi", category: "tasks")
    private let observers = TaskObservers()

    private var base = Tasks.Snapshot()
    private var pendingVisible: [TaskListID: (token: Int, on: Bool)] = [:]
    private var pendingDone: [TaskID: (token: Int, on: Bool)] = [:]
    private var nextToken = 0

    private var queries: [String: [TaskItem]] = [:]
    /// The callers waiting for a query on its way, by key.
    private var queryWaiters: [String: [CheckedContinuation<[TaskItem], any Error>]] = [:]
    private var queryGeneration = 0
    private var tasks: [TaskID: TaskItem] = [:]

    private var started = false
    private var loadInFlight = false
    private var loadAgain = false
    private var wantAccounts = true
    private var connectionGeneration = 0
    private var retryTask: Task<Void, Never>?
    private var failures = 0
    private var calls = 0

    /// `zone` is the queries' zone; `now` the clock of a pending check
    /// mark's completedAt; `sleep` and `retryDelay` the back-off's.
    public init(
        client: any TaskCaller, zone: TimeZone = .current, now: @escaping @MainActor () -> Date = { Date() },
        sleep: @escaping Cal.Sleep = Cal.taskSleep,
        retryDelay: @escaping @Sendable (Int) -> Duration = DaemonBoardSource.retryDelay
    ) {
        self.client = client
        self.zone = zone
        self.now = now
        self.sleep = sleep
        self.retryDelay = retryDelay
    }

    /// No call and no load running: what the tests wait for.
    var isIdle: Bool { calls == 0 && !loadInFlight }
    /// A retry is armed (tests).
    var retryArmed: Bool { retryTask != nil }

    /// The queries' zone by its IANA name (Foundation names UTC "GMT";
    /// Go's zonename gives "UTC").
    private var zoneID: TimeZoneID { TimeZoneID(zone.identifier == "GMT" ? "UTC" : zone.identifier) }

    public func observe(_ f: @escaping @MainActor (Tasks.SourceChange) -> Void) -> TaskObserverToken {
        observers.add(f)
    }

    // MARK: What the application calls

    public func start() {
        started = true
        refresh()
    }

    /// Forgets every running call and the retry.
    public func stop() {
        started = false
        connectionGeneration += 1
        loadInFlight = false
        loadAgain = false
        cancelRetry()
        dropQueries()
    }

    /// notify.accountsChanged: the snapshot again with the accounts.
    public func accountsChanged() {
        guard started else { return }
        wantAccounts = true
        load()
    }

    public func connectionChanged(connected: Bool) {
        guard started else { return }
        connectionGeneration += 1
        loadInFlight = false
        loadAgain = false
        cancelRetry()
        failures = 0
        if connected {
            dropQueries()
            observers.notify(.tasks)
            refresh()
            return
        }
        base.phase = .unavailable
        publish()
    }

    public func refresh() {
        guard started else { return }
        wantAccounts = true
        load()
    }

    public func handle(_ n: TasksNotification) {
        guard started else { return }
        switch n {
        case .changed:
            dropQueries()
            observers.notify(.tasks)
            load()
        case .alert(let a):
            observers.notify(.alert(a))
        case .proposalChanged:
            break
        }
    }

    /// Forgets the cached queries and answers every query on its way with
    /// `Tasks.superseded`.
    private func dropQueries() {
        queries = [:]
        queryGeneration += 1
        let waiting = queryWaiters
        queryWaiters = [:]
        for (_, ws) in waiting {
            for w in ws {
                w.resume(throwing: Tasks.superseded)
            }
        }
    }

    // MARK: The snapshot

    private func load() {
        guard started else { return }
        guard !loadInFlight else {
            loadAgain = true
            return
        }
        cancelRetry()
        loadInFlight = true
        let accounts = wantAccounts || base.mailAccounts.isEmpty
        wantAccounts = false
        let generation = connectionGeneration
        let client = client
        let zone = zoneID
        Task { [weak self] in
            var gotAccounts: [Account]?
            var lists: TaskListListResult?
            var failure: (any Error)?
            do {
                if accounts {
                    gotAccounts = try await client.call(API.AccountList.self, EmptyParams()).accounts
                }
                lists = try await client.call(API.TaskListList.self, TaskListListParams(timeZone: zone))
            } catch {
                failure = error
            }
            guard let self, generation == self.connectionGeneration, self.started else { return }
            self.loadInFlight = false
            self.apply(accounts: gotAccounts, lists: lists, failure: failure, askedAccounts: accounts)
            if self.loadAgain {
                self.loadAgain = false
                self.load()
            }
        }
    }

    private func apply(accounts: [Account]?, lists: TaskListListResult?, failure: (any Error)?, askedAccounts: Bool) {
        if let accounts { base.mailAccounts = accounts }
        if let lists {
            base.lists = lists.lists
            base.accounts = lists.accounts
            base.counts = lists.counts
        }
        guard let failure else {
            failures = 0
            base.phase = .ready
            publish()
            return
        }
        log.info("tasks load failed: \(String(describing: failure), privacy: .public)")
        wantAccounts = wantAccounts || (askedAccounts && accounts == nil)
        base.phase = DaemonCalendarSource.phase(of: failure)
        publish()
        if base.phase == .failed {
            armRetry()
        }
    }

    private func armRetry() {
        guard retryTask == nil else { return }
        failures += 1
        let delay = retryDelay(failures)
        let sleep = sleep
        retryTask = Task { [weak self] in
            await sleep(delay)
            guard let self, !Task.isCancelled else { return }
            self.retryTask = nil
            self.load()
        }
    }

    private func cancelRetry() {
        retryTask?.cancel()
        retryTask = nil
    }

    /// The snapshot from `base` and the pending visibility; the observers
    /// hear of it when it changed.
    private func publish() {
        var s = base
        for i in s.lists.indices {
            if let p = pendingVisible[s.lists[i].id] {
                s.lists[i].visible = p.on
            }
        }
        guard s != snapshot else { return }
        snapshot = s
        observers.notify(.snapshot)
    }

    // MARK: Reads

    /// `ts` with the pending check marks.
    private func overlay(_ ts: [TaskItem]) -> [TaskItem] {
        guard !pendingDone.isEmpty else { return ts }
        let at = now()
        return ts.map { t in pendingDone[t.id].map { Tasks.checked(t, done: $0.on, now: at) } ?? t }
    }

    public func tasks(_ q: TaskListParams) async throws -> [TaskItem] {
        let key = Tasks.queryKey(q)
        let first = queryWaiters[key] == nil
        if first {
            queryWaiters[key] = []
            fetch(q, key: key)
        }
        let all = try await withCheckedThrowingContinuation { (c: CheckedContinuation<[TaskItem], any Error>) in
            queryWaiters[key, default: []].append(c)
        }
        return overlay(all)
    }

    /// Reads every page of `q` up to `maxTasks` and answers its waiters.
    private func fetch(_ q: TaskListParams, key: String) {
        let generation = queryGeneration
        var q = q
        q.timeZone = zoneID
        q.page = Page(limit: API.Limits.maxTaskListLimit)
        let client = client
        calls += 1
        Task { [weak self] in
            var all: [TaskItem] = []
            var failure: (any Error)?
            do {
                while true {
                    let r = try await client.call(API.TasksList.self, q)
                    all += r.tasks
                    guard let next = r.page.nextCursor, !next.isEmpty, all.count < Self.maxTasks else { break }
                    q.page.cursor = next
                }
            } catch {
                failure = error
            }
            guard let self else { return }
            self.calls -= 1
            guard generation == self.queryGeneration else { return }
            let ws = self.queryWaiters[key] ?? []
            self.queryWaiters[key] = nil
            if let failure {
                self.log.info("task.list failed: \(String(describing: failure), privacy: .public)")
                for w in ws { w.resume(throwing: failure) }
            } else {
                self.queries[key] = all
                for w in ws { w.resume(returning: all) }
            }
        }
    }

    public func cachedTasks(_ q: TaskListParams) -> [TaskItem]? {
        queries[Tasks.queryKey(q)].map(overlay)
    }

    public func task(_ id: TaskID, reload: Bool) async throws -> TaskItem {
        if !reload, let t = tasks[id] {
            return overlay([t])[0]
        }
        do {
            let t = try await counted { try await self.client.call(API.TaskGet.self, TaskGetParams(taskId: id)).task }
            tasks[id] = t
            return overlay([t])[0]
        } catch {
            if (error as? RPCError)?.code == .taskNotFound {
                tasks[id] = nil
            }
            throw error
        }
    }

    public func cachedTask(_ id: TaskID) -> TaskItem? {
        tasks[id].map { overlay([$0])[0] }
    }

    public func search(_ p: TaskSearchParams) async throws -> TaskSearchResult {
        try await counted { try await self.client.call(API.TaskSearch.self, p) }
    }

    // MARK: Writes

    /// The tasks changed: the queries are asked again, the counts loaded.
    private func changed() {
        dropQueries()
        observers.notify(.tasks)
        load()
    }

    /// Keeps a task a write or a conflict returned.
    private func store(_ t: TaskItem) {
        guard !t.id.rawValue.isEmpty else { return }
        tasks[t.id] = t
        observers.notify(.task(t.id))
    }

    public func setVisible(_ id: TaskListID, _ visible: Bool) {
        guard let l = snapshot.list(id), l.visible != visible else { return }
        nextToken += 1
        let token = nextToken
        pendingVisible[id] = (token, visible)
        publish()
        Task {
            var answer: TaskList?
            var failure: (any Error)?
            do {
                answer = try await counted {
                    try await self.client.call(API.TaskListSet.self, TaskListSetParams(listId: id, visible: visible)).list
                }
            } catch {
                failure = error
            }
            guard pendingVisible[id]?.token == token else { return }
            pendingVisible[id] = nil
            if let answer {
                replaceList(answer)
                publish()
                changed()
                return
            }
            log.info("taskList.set failed: \(String(describing: failure), privacy: .public)")
            publish()
            observers.notify(.error(failure as? RPCError, task: nil))
        }
    }

    private func replaceList(_ l: TaskList) {
        for i in base.lists.indices where base.lists[i].id == l.id {
            base.lists[i] = l
        }
    }

    public func setDefault(_ id: TaskListID) async throws {
        let l = try await counted {
            try await self.client.call(API.TaskListSet.self, TaskListSetParams(listId: id, isDefault: true)).list
        }
        for i in base.lists.indices {
            base.lists[i].isDefault = base.lists[i].id == id
        }
        replaceList(l)
        publish()
    }

    public func create(_ p: TaskCreateParams) async throws -> TaskItem {
        let t = try await counted { try await self.client.call(API.TaskCreate.self, p).task }
        store(t)
        changed()
        return t
    }

    public func update(_ p: TaskUpdateParams) async throws -> TaskItem {
        do {
            let t = try await counted { try await self.client.call(API.TaskUpdate.self, p).task }
            store(t)
            changed()
            return t
        } catch {
            if let s = Tasks.conflictTask(error) {
                store(s)
            }
            throw error
        }
    }

    public func complete(_ t: TaskItem, done: Bool, reportsError: Bool) async throws -> TaskItem {
        nextToken += 1
        let token = nextToken
        pendingDone[t.id] = (token, done)
        observers.notify(.tasks)
        var answer: TaskItem?
        var failure: (any Error)?
        do {
            answer = try await counted {
                try await self.client.call(API.TaskComplete.self, TaskCompleteParams(taskId: t.id, done: done, version: t.version)).task
            }
        } catch {
            failure = error
        }
        var mine = false
        if pendingDone[t.id]?.token == token {
            pendingDone[t.id] = nil
            mine = true
        }
        if let failure {
            log.info("task.complete failed: \(String(describing: failure), privacy: .public)")
            if let s = Tasks.conflictTask(failure) {
                store(s)
            }
            if mine {
                observers.notify(.tasks)
                if reportsError {
                    observers.notify(.error(failure as? RPCError, task: t.id))
                }
            }
            throw failure
        }
        let out = answer!
        store(out)
        if mine {
            changed()
        }
        return out
    }

    public func delete(_ p: TaskDeleteParams) async throws {
        do {
            _ = try await counted { try await self.client.call(API.TaskDelete.self, p) }
            tasks[p.taskId] = nil
            changed()
        } catch {
            if let s = Tasks.conflictTask(error) {
                store(s)
            }
            throw error
        }
    }

    public func snoozeAlert(_ p: TaskSnoozeAlertParams) async throws {
        _ = try await counted { try await self.client.call(API.TaskSnoozeAlert.self, p) }
    }

    public func dismissAlert(_ p: TaskDismissAlertParams) async throws {
        _ = try await counted { try await self.client.call(API.TaskDismissAlert.self, p) }
    }

    public func linkCase(_ p: BoardLinkTaskParams) async throws {
        _ = try await counted { try await self.client.call(API.BoardLinkTask.self, p) }
    }

    /// account.update; the snapshot is loaded again after it (the keyring
    /// may prompt: the save timeout).
    public func updateAccount(_ p: AccountUpdateParams) async throws {
        _ = try await counted { try await self.client.call(API.AccountUpdate.self, p, timeout: RPCTimeouts.save) }
        wantAccounts = true
        changed()
    }

    /// Runs a call counted for `isIdle`.
    private func counted<R>(_ f: @MainActor () async throws -> R) async throws -> R {
        calls += 1
        defer { calls -= 1 }
        return try await f()
    }
}
