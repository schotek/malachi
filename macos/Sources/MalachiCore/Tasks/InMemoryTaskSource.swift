// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksdata/memory.go: the sample tasks of
// MALACHI_TASKS_SAMPLES (`InMemoryTaskSource.samples`) and the
// controllers' tests. Reads answer from the data the daemon's way
// (`Tasks.filter`, `Tasks.countsOf`); writes answer the preview's error,
// unless `emulatesWrites` is on: then each write is recorded in `writes`,
// fails with the error a test put in `failures` (by method name), answers
// taskConflict with the stored task when the version does not match, or
// changes the data the simplest way. The lists' visibility always works:
// it only changes what is shown.

import Foundation

@MainActor
public final class InMemoryTaskSource: TaskDataSource {
    /// A write as the source received it.
    public enum Write: Sendable, Equatable {
        case setList(TaskListSetParams)
        case create(TaskCreateParams)
        case update(TaskUpdateParams)
        case complete(TaskCompleteParams)
        case delete(TaskDeleteParams)
        case snooze(TaskSnoozeAlertParams)
        case dismiss(TaskDismissAlertParams)
        case linkCase(BoardLinkTaskParams)
        case updateAccount(AccountUpdateParams)
    }

    public private(set) var snapshot: Tasks.Snapshot
    public private(set) var data: Tasks.Samples
    /// Writes change the data instead of answering the preview's error.
    public var emulatesWrites = false
    /// The writes received, in order.
    public private(set) var writes: [Write] = []
    /// The methods of the reads received, in order.
    public private(set) var reads: [String] = []
    /// The error a method answers, by its name (`API.TaskComplete.name`…).
    public var failures: [String: any Error] = [:]

    /// The technical English of the errors the emulated writes answer
    /// (`RPCError.message` is never shown).
    private static let noTask = "no task"
    private static let staleVersion = "version"
    private static let readOnlyList = "list"

    private let env: Tasks.Env
    private let now: @MainActor () -> Date
    private let observers = TaskObservers()
    private var next = 0

    public init(_ data: Tasks.Samples, zone: TimeZone = .current, now: @escaping @MainActor () -> Date = { Date() }) {
        self.data = data
        env = Tasks.Env.english(zone)
        self.now = now
        snapshot = Tasks.Snapshot()
        snapshot = snapshotOf(.ready)
    }

    /// The sample tasks of `now` in `zone`.
    public static func samples(now: Date, zone: TimeZone = .current) -> InMemoryTaskSource {
        InMemoryTaskSource(Tasks.sampleData(now: now, zone: zone), zone: zone, now: { now })
    }

    /// The observers installed (tests).
    public var observerCount: Int { observers.count }

    public func observe(_ f: @escaping @MainActor (Tasks.SourceChange) -> Void) -> TaskObserverToken {
        observers.add(f)
    }

    /// Nothing to ask.
    public func refresh() {}

    /// The data's snapshot with recounted lists and groups.
    private func snapshotOf(_ phase: Tasks.Phase) -> Tasks.Snapshot {
        var lists = data.lists
        for i in lists.indices {
            lists[i].openCount = data.tasks.filter { $0.listId == lists[i].id && !Tasks.isClosed($0) }.count
        }
        return Tasks.Snapshot(
            phase: phase, lists: lists, accounts: data.accounts,
            counts: Tasks.countsOf(data.tasks, lists: lists, now: now(), env: env), mailAccounts: data.mailAccounts)
    }

    /// Replaces the data in a phase.
    public func replace(_ data: Tasks.Samples, phase: Tasks.Phase) {
        self.data = data
        republish(phase)
        observers.notify(.tasks)
    }

    private func republish(_ phase: Tasks.Phase) {
        let s = snapshotOf(phase)
        guard s != snapshot else { return }
        snapshot = s
        observers.notify(.snapshot)
    }

    /// A notification only tells the observers.
    public func handle(_ n: TasksNotification) {
        switch n {
        case .changed: observers.notify(.tasks)
        case .alert(let a): observers.notify(.alert(a))
        case .proposalChanged: break
        }
    }

    // MARK: Reads

    public func tasks(_ q: TaskListParams) async throws -> [TaskItem] {
        reads.append(API.TasksList.name)
        if let e = failures[API.TasksList.name] { throw e }
        return cachedTasks(q) ?? []
    }

    /// Always the data.
    public func cachedTasks(_ q: TaskListParams) -> [TaskItem]? {
        Tasks.filter(data.tasks, lists: snapshot.lists, q, now: now(), env: env)
    }

    public func task(_ id: TaskID, reload: Bool) async throws -> TaskItem {
        reads.append(API.TaskGet.name)
        if let e = failures[API.TaskGet.name] { throw e }
        guard let t = cachedTask(id) else { throw RPCError(code: .taskNotFound, message: Self.noTask) }
        return t
    }

    public func cachedTask(_ id: TaskID) -> TaskItem? { data.tasks.first { $0.id == id } }

    private func index(_ id: TaskID) -> Int? { data.tasks.firstIndex { $0.id == id } }

    /// A plain substring of the title or the notes.
    public func search(_ p: TaskSearchParams) async throws -> TaskSearchResult {
        reads.append(API.TaskSearch.name)
        let q = p.query.trimmingCharacters(in: .whitespaces).lowercased()
        var out: [TaskItem] = []
        for var t in data.tasks {
            if q.isEmpty || (!(p.includeDone ?? false) && Tasks.isClosed(t))
                || (!(p.listIds ?? []).isEmpty && !(p.listIds ?? []).contains(t.listId)) {
                continue
            }
            if t.title.lowercased().contains(q) || (t.notes ?? "").lowercased().contains(q) {
                t.notes = nil
                t.links = nil
                out.append(t)
            }
        }
        return TaskSearchResult(tasks: out, total: out.count)
    }

    // MARK: Writes

    /// Always works.
    public func setVisible(_ id: TaskListID, _ visible: Bool) {
        writes.append(.setList(TaskListSetParams(listId: id, visible: visible)))
        for i in data.lists.indices where data.lists[i].id == id {
            data.lists[i].visible = visible
        }
        republish(snapshot.phase)
        observers.notify(.tasks)
    }

    /// The common start of a write: recorded, refused over the samples or
    /// by a failure.
    private func write(_ method: String, _ w: Write) throws {
        guard emulatesWrites else { throw Cal.SourceError.preview }
        writes.append(w)
        if let e = failures[method] { throw e }
    }

    /// A new version and modification time.
    private func bump(_ i: Int) {
        data.tasks[i].version = String((Int(data.tasks[i].version) ?? 0) + 1)
        data.tasks[i].modified = now()
    }

    /// taskConflict with the stored task when `version` is not its.
    private func conflict(_ i: Int, _ version: String?) -> RPCError? {
        guard let version, !version.isEmpty, version != data.tasks[i].version else { return nil }
        return RPCError(code: .taskConflict, message: Self.staleVersion, data: Self.json(TaskConflictData(server: data.tasks[i])))
    }

    nonisolated static func json<T: Encodable>(_ v: T) -> JSONValue? {
        guard let raw = try? JSONCoding.encoder().encode(v) else { return nil }
        return try? JSONCoding.decoder().decode(JSONValue.self, from: raw)
    }

    private func changed() {
        republish(snapshot.phase)
        observers.notify(.tasks)
    }

    public func setDefault(_ id: TaskListID) async throws {
        try write(API.TaskListSet.name, .setList(TaskListSetParams(listId: id, isDefault: true)))
        for i in data.lists.indices {
            data.lists[i].isDefault = data.lists[i].id == id
        }
        republish(snapshot.phase)
    }

    public func create(_ p: TaskCreateParams) async throws -> TaskItem {
        try write(API.TaskCreate.name, .create(p))
        let lid = p.listId ?? Tasks.defaultList(snapshot.lists) ?? .local
        guard let l = snapshot.list(lid), !l.readOnly else {
            throw RPCError(code: .taskListReadOnly, message: Self.readOnlyList, data: Self.json(TaskListReadOnlyData(reason: .list)))
        }
        next += 1
        let at = now()
        var t = TaskItem(
            id: Tasks.sampleID(next), listId: lid, accountId: l.accountId, title: "", status: .open, importance: .normal,
            version: "1", created: at, modified: at)
        Self.apply(&t, p.task)
        if let m = p.message {
            t.link = TaskLink(accountId: m.accountId, rfcMessageId: "sample@example.invalid", messageId: m.messageId)
        }
        data.tasks.append(t)
        changed()
        return t
    }

    /// Changes `t` by the patch `p`.
    nonisolated static func apply(_ t: inout TaskItem, _ p: TaskInput) {
        if let s = p.title { t.title = s }
        if let n = p.notes {
            t.notes = n
            t.hasNotes = !n.isEmpty
        }
        if let d = p.due {
            t.due = d.date.rawValue.isEmpty ? nil : d
        }
        if let r = p.reminder { t.remindAt = r.at }
        if let i = p.importance { t.importance = i }
    }

    public func update(_ p: TaskUpdateParams) async throws -> TaskItem {
        try write(API.TaskUpdate.name, .update(p))
        guard let i = index(p.taskId) else { throw RPCError(code: .taskNotFound, message: Self.noTask) }
        if let e = conflict(i, p.version) {
            observers.notify(.task(p.taskId))
            throw e
        }
        Self.apply(&data.tasks[i], p.task)
        bump(i)
        let out = data.tasks[i]
        observers.notify(.task(out.id))
        changed()
        return out
    }

    public func complete(_ t: TaskItem, done: Bool, reportsError: Bool) async throws -> TaskItem {
        var failure: (any Error)?
        var i: Int?
        do {
            try write(API.TaskComplete.name, .complete(TaskCompleteParams(taskId: t.id, done: done, version: t.version)))
            i = index(t.id)
            if i == nil {
                failure = RPCError(code: .taskNotFound, message: Self.noTask)
            } else if let e = conflict(i!, t.version) {
                failure = e
            }
        } catch {
            failure = error
        }
        if let failure {
            observers.notify(.tasks)
            if reportsError {
                observers.notify(.error(failure as? RPCError, task: t.id))
            }
            throw failure
        }
        data.tasks[i!] = Tasks.checked(data.tasks[i!], done: done, now: now())
        bump(i!)
        let out = data.tasks[i!]
        changed()
        return out
    }

    public func delete(_ p: TaskDeleteParams) async throws {
        try write(API.TaskDelete.name, .delete(p))
        if let i = index(p.taskId) {
            if let e = conflict(i, p.version) { throw e }
            data.tasks.remove(at: i)
        }
        changed()
    }

    public func snoozeAlert(_ p: TaskSnoozeAlertParams) async throws {
        try write(API.TaskSnoozeAlert.name, .snooze(p))
    }

    public func dismissAlert(_ p: TaskDismissAlertParams) async throws {
        try write(API.TaskDismissAlert.name, .dismiss(p))
    }

    public func linkCase(_ p: BoardLinkTaskParams) async throws {
        try write(API.BoardLinkTask.name, .linkCase(p))
    }

    /// The tasks' switch of an account.
    public func updateAccount(_ p: AccountUpdateParams) async throws {
        try write(API.AccountUpdate.name, .updateAccount(p))
        if let sync = p.config.tasks?.sync {
            for i in data.accounts.indices where data.accounts[i].accountId == p.accountId {
                data.accounts[i].sync = sync
                data.accounts[i].status = sync ? .idle : .disabled
            }
        }
        changed()
    }
}
