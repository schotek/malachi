// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Tasks (docs/api.md §4.23, §4.13 board.linkTask, §4.18 task proposals,
// §5; backend/pkg/api/tasks.go; the design is docs/plans/tasks.md). The
// daemon keeps a cache of the task lists of connected services (Microsoft
// To Do lists of a graph account, VTODO collections of a caldav account)
// and one local list that lives on this computer only. Every string of a
// list or a task that comes from a server (list names, titles, notes) is
// untrusted display text: cleaned by the daemon and shown as plain text.

import Foundation

// MARK: Identifiers and enumerations

/// api.TaskListID: a task list ("tl_…"), opaque; `.local` is the local list.
public struct TaskListID: OpaqueID {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    /// api.TaskListLocal: the local list ("My Tasks"); it always exists,
    /// belongs to no account and cannot be renamed or removed.
    public static let local: TaskListID = "local"
}

/// api.TaskID: a task ("tk_…"), opaque; the daemon's own id, which stays
/// when the source changes its id.
public struct TaskID: OpaqueID {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }
}

/// api.TaskAlertID: one fired reminder of a task ("ta_…"), opaque.
public struct TaskAlertID: OpaqueID {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }
}

/// api.TaskListKind: where a task list comes from. Open enum: an unknown
/// value is a read-only list of an unknown source.
public struct TaskListKind: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    public static let local: TaskListKind = "local"
    /// A Microsoft To Do list of a graph account.
    public static let graph: TaskListKind = "graph"
    /// A VTODO collection of a caldav account.
    public static let caldav: TaskListKind = "caldav"
}

/// api.TaskListWellKnown: a Microsoft To Do built-in list ("" = none).
public struct TaskListWellKnown: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    public static let none: TaskListWellKnown = ""
    /// To Do's "Tasks".
    public static let `default`: TaskListWellKnown = "default"
    /// Outlook's flagged messages; read only, hidden by default.
    public static let flaggedEmails: TaskListWellKnown = "flaggedEmails"
}

/// api.TaskStatus: where a task stands. Open enum: an unknown value is open.
public struct TaskStatus: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    public static let open: TaskStatus = "open"
    public static let done: TaskStatus = "done"
    /// Closed without being done; read only.
    public static let cancelled: TaskStatus = "cancelled"
}

/// api.TaskImportance.
public struct TaskImportance: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    public static let low: TaskImportance = "low"
    public static let normal: TaskImportance = "normal"
    public static let high: TaskImportance = "high"
}

/// api.TaskReadOnlyReason: why a task cannot be changed (`Task.readOnly`)
/// or why a write was refused (`TaskListReadOnlyData`). Open enum.
public struct TaskReadOnlyReason: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    /// The list is read only.
    public static let list: TaskReadOnlyReason = "list"
    /// The task repeats; a write of one is `recurrenceUnsupported`.
    public static let recurring: TaskReadOnlyReason = "recurring"
    /// A VTODO assigned by someone else.
    public static let assigned: TaskReadOnlyReason = "assigned"
    /// The task is cancelled.
    public static let cancelled: TaskReadOnlyReason = "cancelled"
    /// A task of Microsoft To Do's flagged e-mails list.
    public static let flaggedEmails: TaskReadOnlyReason = "flaggedEmails"
}

/// api.TaskGroup: a smart group of task.list across the visible lists, by
/// the due date in the request's zone. Open tasks only, except `done`.
public struct TaskGroup: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    /// Due today or earlier (overdue included).
    public static let today: TaskGroup = "today"
    public static let overdue: TaskGroup = "overdue"
    public static let upcoming: TaskGroup = "upcoming"
    public static let noDate: TaskGroup = "noDate"
    /// Every open task.
    public static let open: TaskGroup = "open"
    /// Done and cancelled tasks, the most recently completed first.
    public static let done: TaskGroup = "done"
}

/// api.TaskSyncStatus: the state of an account's task synchronisation.
public struct TaskSyncStatus: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    public static let idle: TaskSyncStatus = "idle"
    public static let syncing: TaskSyncStatus = "syncing"
    public static let offline: TaskSyncStatus = "offline"
    public static let authRequired: TaskSyncStatus = "authRequired"
    /// Graph only: the sign-in lacks Tasks.ReadWrite.
    public static let consentRequired: TaskSyncStatus = "consentRequired"
    /// The account cannot have tasks; not an error of the account.
    public static let unavailable: TaskSyncStatus = "unavailable"
    public static let error: TaskSyncStatus = "error"
    /// `TasksConfig.sync` off.
    public static let disabled: TaskSyncStatus = "disabled"
}

/// api.BoardTaskSource: what of a board case a task was made from.
public struct BoardTaskSource: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    /// The annotation's deadline.
    public static let due: BoardTaskSource = "due"
    /// One of the annotation's to-dos (`BoardAnnotation.tasks`).
    public static let task: BoardTaskSource = "task"
}

extension Capability {
    /// api.CapabilityTasks: the account can have task lists (a graph
    /// account signed in by the daemon, a caldav account); it does not
    /// change with consent or sync state.
    public static let tasks: Capability = "tasks"
}

// MARK: Accounts

/// api.TasksConfig: the tasks part of a graph or caldav account
/// (`AccountConfig.tasks`).
public struct TasksConfig: Codable, Sendable, Equatable {
    public var sync: Bool

    public init(sync: Bool) {
        self.sync = sync
    }
}

extension Optional where Wrapped == TasksConfig {
    /// api.TasksConfig.TasksOn: nil is on for a caldav account and off for
    /// any other.
    public func tasksOn(_ kind: AccountKind) -> Bool {
        guard let c = self else { return kind == .caldav }
        return c.sync
    }
}

// MARK: Error data

/// api.TasksConsentRequiredData: `error.data` of `tasksConsentRequired`.
/// `signIn`: `account.oauthStart` with `tasks` can fix it.
public struct TasksConsentRequiredData: Codable, Sendable, Equatable {
    public var accountId: AccountID
    public var signIn: Bool

    public init(accountId: AccountID, signIn: Bool) {
        self.accountId = accountId
        self.signIn = signIn
    }
}

/// api.TaskConflictData: `error.data` of `taskConflict`, the server's
/// current version of the task.
public struct TaskConflictData: Codable, Sendable, Equatable {
    public var server: TaskItem

    public init(server: TaskItem) {
        self.server = server
    }
}

/// api.TaskListReadOnlyData: `error.data` of `taskListReadOnly`.
public struct TaskListReadOnlyData: Codable, Sendable, Equatable {
    public var reason: TaskReadOnlyReason

    public init(reason: TaskReadOnlyReason) {
        self.reason = reason
    }
}

extension RPCError {
    /// The data of a `tasksConsentRequired` error; nil for any other code
    /// or data of another shape.
    public var tasksConsentRequired: TasksConsentRequiredData? {
        guard code == .tasksConsentRequired else { return nil }
        return tasksData(TasksConsentRequiredData.self)
    }

    /// The server's task of a `taskConflict`; nil for any other code or
    /// data of another shape.
    public var taskConflict: TaskConflictData? {
        guard code == .taskConflict else { return nil }
        return tasksData(TaskConflictData.self)
    }

    /// The reason of a `taskListReadOnly`; nil for any other code or data
    /// of another shape.
    public var taskListReadOnly: TaskListReadOnlyData? {
        guard code == .taskListReadOnly else { return nil }
        return tasksData(TaskListReadOnlyData.self)
    }

    private func tasksData<T: Decodable>(_ type: T.Type) -> T? {
        guard let data, data.objectValue != nil, let raw = try? JSONCoding.encoder().encode(data) else { return nil }
        return try? JSONCoding.decoder().decode(T.self, from: raw)
    }
}

// MARK: Common types

/// api.TaskList: one task list.
public struct TaskList: Codable, Sendable, Equatable {
    public var id: TaskListID
    /// nil for the local list.
    public var accountId: AccountID?
    public var kind: TaskListKind
    /// The server's name; "" for the local list (clients name it).
    public var name: String
    /// "#rrggbb", lower case, always valid.
    public var color: String
    public var readOnly: Bool
    public var wellKnown: TaskListWellKnown?
    /// The user's choice; hidden lists are left out of the smart groups
    /// and the calendar's rows.
    public var visible: Bool
    /// New tasks go here when no list is named; exactly one list is.
    @DefaultFalse public var isDefault: Bool
    public var openCount: Int
    public var lastSyncAt: Date?

    public init(
        id: TaskListID, accountId: AccountID? = nil, kind: TaskListKind, name: String = "", color: String = "",
        readOnly: Bool = false, wellKnown: TaskListWellKnown? = nil, visible: Bool = true, isDefault: Bool = false,
        openCount: Int = 0, lastSyncAt: Date? = nil
    ) {
        self.id = id
        self.accountId = accountId
        self.kind = kind
        self.name = name
        self.color = color
        self.readOnly = readOnly
        self.wellKnown = wellKnown
        self.visible = visible
        self.isDefault = isDefault
        self.openCount = openCount
        self.lastSyncAt = lastSyncAt
    }
}

/// api.TaskAccount: an account with the `tasks` capability (taskList.list).
public struct TaskAccount: Codable, Sendable, Equatable {
    public var accountId: AccountID
    /// graph or caldav.
    public var kind: TaskListKind
    /// `TasksConfig` resolved.
    public var sync: Bool
    public var status: TaskSyncStatus
    public var lastSync: Date?
    public var error: RPCError?

    public init(
        accountId: AccountID, kind: TaskListKind, sync: Bool, status: TaskSyncStatus, lastSync: Date? = nil,
        error: RPCError? = nil
    ) {
        self.accountId = accountId
        self.kind = kind
        self.sync = sync
        self.status = status
        self.lastSync = lastSync
        self.error = error
    }
}

/// api.TaskGroupCounts: the open tasks of the visible lists in the smart
/// groups.
public struct TaskGroupCounts: Codable, Sendable, Equatable {
    public var today: Int
    public var overdue: Int
    public var upcoming: Int
    public var noDate: Int

    public init(today: Int = 0, overdue: Int = 0, upcoming: Int = 0, noDate: Int = 0) {
        self.today = today
        self.overdue = overdue
        self.upcoming = upcoming
        self.noDate = noDate
    }
}

/// api.TaskDue: a task's due date, a day with a time only where the source
/// carries one. As input, `date` "" removes the due date.
public struct TaskDue: Codable, Sendable, Equatable {
    public var date: CalendarDay
    /// "HH:MM" on `date`, in `timeZone` (nil or "" = floating); nil = the day.
    public var time: String?
    public var timeZone: TimeZoneID?

    public init(date: CalendarDay, time: String? = nil, timeZone: TimeZoneID? = nil) {
        self.date = date
        self.time = time
        self.timeZone = timeZone
    }
}

/// api.TaskReminder: a task's reminder as input; `at` nil removes it.
public struct TaskReminder: Codable, Sendable, Equatable {
    public var at: Date?

    public init(at: Date? = nil) {
        self.at = at
    }
}

/// api.TaskLink: the message a task was made from and the board case it
/// was made from. Links are the daemon's, never the server's.
public struct TaskLink: Codable, Sendable, Equatable {
    /// The account of the message and of the case.
    public var accountId: AccountID?
    /// The linked message's Message-ID header.
    public var rfcMessageId: String?
    /// A stored copy of that message; nil when none is stored.
    public var messageId: MessageID?
    /// For display (cleaned).
    public var subject: String?
    public var from: Address?
    /// The board case, while it exists.
    public var caseId: BoardCaseID?
    public var caseState: BoardState?
    @DefaultFalse public var caseDone: Bool

    public init(
        accountId: AccountID? = nil, rfcMessageId: String? = nil, messageId: MessageID? = nil, subject: String? = nil,
        from: Address? = nil, caseId: BoardCaseID? = nil, caseState: BoardState? = nil, caseDone: Bool = false
    ) {
        self.accountId = accountId
        self.rfcMessageId = rfcMessageId
        self.messageId = messageId
        self.subject = subject
        self.from = from
        self.caseId = caseId
        self.caseState = caseState
        self.caseDone = caseDone
    }
}

/// api.Task: one task. Named apart from Swift's `Task`. In task.list and
/// task.search `notes` and `links` are absent (`hasNotes` says whether
/// there are notes); task.get and the writes return them.
public struct TaskItem: Codable, Sendable, Equatable {
    public var id: TaskID
    public var listId: TaskListID
    /// nil for a task of the local list.
    public var accountId: AccountID?
    public var title: String
    /// Plain text.
    public var notes: String?
    /// http(s) links found in `notes`.
    public var links: [String]?
    /// Lists only.
    @DefaultFalse public var hasNotes: Bool
    public var status: TaskStatus
    public var completedAt: Date?
    public var due: TaskDue?
    public var remindAt: Date?
    public var importance: TaskImportance
    /// A repeating task, read only.
    public var recurrence: Recurrence?
    /// Subtasks, kept and only counted.
    @DefaultZero public var subtaskCount: Int
    public var readOnly: Bool
    public var readOnlyReason: TaskReadOnlyReason?
    /// The server's version, opaque; the writes send it back.
    public var version: String
    public var created: Date?
    public var modified: Date?
    public var link: TaskLink?

    public init(
        id: TaskID, listId: TaskListID, accountId: AccountID? = nil, title: String, notes: String? = nil,
        links: [String]? = nil, hasNotes: Bool = false, status: TaskStatus = .open, completedAt: Date? = nil,
        due: TaskDue? = nil, remindAt: Date? = nil, importance: TaskImportance = .normal, recurrence: Recurrence? = nil,
        subtaskCount: Int = 0, readOnly: Bool = false, readOnlyReason: TaskReadOnlyReason? = nil, version: String = "",
        created: Date? = nil, modified: Date? = nil, link: TaskLink? = nil
    ) {
        self.id = id
        self.listId = listId
        self.accountId = accountId
        self.title = title
        self.notes = notes
        self.links = links
        self.hasNotes = hasNotes
        self.status = status
        self.completedAt = completedAt
        self.due = due
        self.remindAt = remindAt
        self.importance = importance
        self.recurrence = recurrence
        self.subtaskCount = subtaskCount
        self.readOnly = readOnly
        self.readOnlyReason = readOnlyReason
        self.version = version
        self.created = created
        self.modified = modified
        self.link = link
    }
}

/// api.TaskInput: a task as task.create and task.update take it. A nil
/// field is not given: create leaves it empty (importance normal), update
/// keeps its value.
public struct TaskInput: Codable, Sendable, Equatable {
    /// Required by task.create, never "".
    public var title: String?
    /// Plain text; "" removes.
    public var notes: String?
    /// `date` "" removes it.
    public var due: TaskDue?
    public var reminder: TaskReminder?
    public var importance: TaskImportance?

    public init(
        title: String? = nil, notes: String? = nil, due: TaskDue? = nil, reminder: TaskReminder? = nil,
        importance: TaskImportance? = nil
    ) {
        self.title = title
        self.notes = notes
        self.due = due
        self.reminder = reminder
        self.importance = importance
    }
}

/// api.TaskAlertState is api.EventAlertState.
public typealias TaskAlertState = EventAlertState

/// api.TaskAlert: a task reminder notify.taskAlert announces.
public struct TaskAlert: Codable, Sendable, Equatable {
    public var alertId: TaskAlertID
    /// due or dismissed.
    public var state: TaskAlertState
    public var taskId: TaskID
    public var listId: TaskListID
    public var accountId: AccountID?
    public var title: String
    public var due: TaskDue?
    public var remindAt: Date
    public var importance: TaskImportance
    /// The alert's Done button may complete the task.
    public var canComplete: Bool

    public init(
        alertId: TaskAlertID, state: TaskAlertState, taskId: TaskID, listId: TaskListID, accountId: AccountID? = nil,
        title: String, due: TaskDue? = nil, remindAt: Date, importance: TaskImportance = .normal, canComplete: Bool
    ) {
        self.alertId = alertId
        self.state = state
        self.taskId = taskId
        self.listId = listId
        self.accountId = accountId
        self.title = title
        self.due = due
        self.remindAt = remindAt
        self.importance = importance
        self.canComplete = canComplete
    }
}

// MARK: taskList.* and task.* (docs/api.md §4.23)

/// api.TaskListListParams: `timeZone` names "today" for `counts`; nil =
/// the daemon's zone.
public struct TaskListListParams: Codable, Sendable, Equatable {
    /// nil = the local list and every account.
    public var accountId: AccountID?
    public var timeZone: TimeZoneID?

    public init(accountId: AccountID? = nil, timeZone: TimeZoneID? = nil) {
        self.accountId = accountId
        self.timeZone = timeZone
    }
}

/// api.TaskListListResult.
public struct TaskListListResult: Codable, Sendable, Equatable {
    /// The local list first, then per account.
    @NullAsEmpty public var lists: [TaskList]
    @NullAsEmpty public var accounts: [TaskAccount]
    public var counts: TaskGroupCounts

    public init(lists: [TaskList] = [], accounts: [TaskAccount] = [], counts: TaskGroupCounts = TaskGroupCounts()) {
        self.lists = lists
        self.accounts = accounts
        self.counts = counts
    }
}

/// api.TaskListSetParams: a nil field keeps its value; `isDefault` takes
/// true only.
public struct TaskListSetParams: Codable, Sendable, Equatable {
    public var listId: TaskListID
    public var visible: Bool?
    public var isDefault: Bool?

    public init(listId: TaskListID, visible: Bool? = nil, isDefault: Bool? = nil) {
        self.listId = listId
        self.visible = visible
        self.isDefault = isDefault
    }
}

/// api.TaskListSetResult.
public struct TaskListSetResult: Codable, Sendable, Equatable {
    public var list: TaskList

    public init(list: TaskList) {
        self.list = list
    }
}

/// api.TaskListParams: a `group`, or a range of due dates `from`–`to`
/// (`to` exclusive) for the calendar's rows. `listIds` narrows to these
/// lists (nil = every visible list; `includeHidden` adds the hidden ones).
public struct TaskListParams: Codable, Sendable, Equatable {
    public var group: TaskGroup?
    public var from: CalendarDay?
    public var to: CalendarDay?
    public var listIds: [TaskListID]?
    public var includeHidden: Bool?
    /// nil = the daemon's zone.
    public var timeZone: TimeZoneID?
    public var page: Page

    public init(
        group: TaskGroup? = nil, from: CalendarDay? = nil, to: CalendarDay? = nil, listIds: [TaskListID]? = nil,
        includeHidden: Bool? = nil, timeZone: TimeZoneID? = nil, page: Page = Page()
    ) {
        self.group = group
        self.from = from
        self.to = to
        self.listIds = listIds
        self.includeHidden = includeHidden
        self.timeZone = timeZone
        self.page = page
    }
}

/// api.TaskListResult.
public struct TaskListResult: Codable, Sendable, Equatable {
    @NullAsEmpty public var tasks: [TaskItem]
    public var page: PageInfo

    public init(tasks: [TaskItem] = [], page: PageInfo) {
        self.tasks = tasks
        self.page = page
    }
}

/// api.TaskGetParams.
public struct TaskGetParams: Codable, Sendable, Equatable {
    public var taskId: TaskID

    public init(taskId: TaskID) {
        self.taskId = taskId
    }
}

/// The result of task.get, task.create, task.update and task.complete:
/// the task, with its notes and links.
public struct TaskResult: Codable, Sendable, Equatable {
    public var task: TaskItem

    public init(task: TaskItem) {
        self.task = task
    }
}

/// api.TaskCreateParams: `listId` nil = the default list; `message` links
/// the task to a stored message.
public struct TaskCreateParams: Codable, Sendable, Equatable {
    public var listId: TaskListID?
    public var task: TaskInput
    public var message: MessageRef?

    public init(listId: TaskListID? = nil, task: TaskInput, message: MessageRef? = nil) {
        self.listId = listId
        self.task = task
        self.message = message
    }
}

/// api.TaskUpdateParams.
public struct TaskUpdateParams: Codable, Sendable, Equatable {
    public var taskId: TaskID
    public var version: String
    public var task: TaskInput

    public init(taskId: TaskID, version: String, task: TaskInput) {
        self.taskId = taskId
        self.version = version
        self.task = task
    }
}

/// api.TaskCompleteParams: `done` false opens a done task again; `version`
/// nil = no check against the cached version (a notification's Done).
public struct TaskCompleteParams: Codable, Sendable, Equatable {
    public var taskId: TaskID
    public var done: Bool
    public var version: String?

    public init(taskId: TaskID, done: Bool, version: String? = nil) {
        self.taskId = taskId
        self.done = done
        self.version = version
    }
}

/// api.TaskDeleteParams.
public struct TaskDeleteParams: Codable, Sendable, Equatable {
    public var taskId: TaskID
    public var version: String

    public init(taskId: TaskID, version: String) {
        self.taskId = taskId
        self.version = version
    }
}

/// api.TaskSearchParams: `query` 1–256 bytes; `limit` nil = 50, ≤ 200.
public struct TaskSearchParams: Codable, Sendable, Equatable {
    public var query: String
    public var listIds: [TaskListID]?
    public var includeDone: Bool?
    public var limit: Int?

    public init(query: String, listIds: [TaskListID]? = nil, includeDone: Bool? = nil, limit: Int? = nil) {
        self.query = query
        self.listIds = listIds
        self.includeDone = includeDone
        self.limit = limit
    }
}

/// api.TaskSearchResult.
public struct TaskSearchResult: Codable, Sendable, Equatable {
    @NullAsEmpty public var tasks: [TaskItem]
    /// ≤ 1000.
    public var total: Int

    public init(tasks: [TaskItem] = [], total: Int = 0) {
        self.tasks = tasks
        self.total = total
    }
}

/// api.TaskSnoozeAlertParams: `minutes` 1–1440.
public struct TaskSnoozeAlertParams: Codable, Sendable, Equatable {
    public var alertId: TaskAlertID
    public var minutes: Int

    public init(alertId: TaskAlertID, minutes: Int) {
        self.alertId = alertId
        self.minutes = minutes
    }
}

/// api.TaskDismissAlertParams.
public struct TaskDismissAlertParams: Codable, Sendable, Equatable {
    public var alertId: TaskAlertID

    public init(alertId: TaskAlertID) {
        self.alertId = alertId
    }
}

// MARK: board.linkTask (docs/api.md §4.13)

/// api.BoardTaskLink: a task made of one of an annotation's to-dos;
/// `item` indexes `BoardAnnotation.tasks`.
public struct BoardTaskLink: Codable, Sendable, Equatable {
    public var item: Int
    public var taskId: TaskID
    /// The task is done (or cancelled).
    @DefaultFalse public var done: Bool

    public init(item: Int, taskId: TaskID, done: Bool = false) {
        self.item = item
        self.taskId = taskId
        self.done = done
    }
}

/// api.BoardLinkTaskParams: the user made a task of the case's deadline
/// (`source` due) or of its to-do number `item` (`source` task).
public struct BoardLinkTaskParams: Codable, Sendable, Equatable {
    public var caseId: BoardCaseID
    public var taskId: TaskID
    public var source: BoardTaskSource
    public var item: Int?

    public init(caseId: BoardCaseID, taskId: TaskID, source: BoardTaskSource, item: Int? = nil) {
        self.caseId = caseId
        self.taskId = taskId
        self.source = source
        self.item = item
    }
}

/// api.BoardLinkTaskResult.
public struct BoardLinkTaskResult: Codable, Sendable, Equatable {
    public var `case`: BoardCase

    public init(case: BoardCase) {
        self.case = `case`
    }
}

// MARK: Tasks an assistant proposed (docs/api.md §4.18)

/// api.TaskProposalInput: one task the assistant proposes. `quote`, with
/// `message`, is the sentence the due date comes from.
public struct TaskProposalInput: Codable, Sendable, Equatable {
    public var task: TaskInput
    public var quote: String?
    public var message: MessageRef?

    public init(task: TaskInput, quote: String? = nil, message: MessageRef? = nil) {
        self.task = task
        self.quote = quote
        self.message = message
    }
}

/// api.TaskProposalItem: one task of a proposal; state, error and the
/// actions are those of event proposals.
public struct TaskProposalItem: Codable, Sendable, Equatable {
    /// Texts cleaned.
    public var task: TaskInput
    public var quote: String?
    public var message: MessageRef?
    public var state: EventProposalItemState
    /// Created.
    public var taskId: TaskID?
    /// Failed.
    public var error: EventProposalError?

    public init(
        task: TaskInput, quote: String? = nil, message: MessageRef? = nil, state: EventProposalItemState = .pending,
        taskId: TaskID? = nil, error: EventProposalError? = nil
    ) {
        self.task = task
        self.quote = quote
        self.message = message
        self.state = state
        self.taskId = taskId
        self.error = error
    }
}

/// api.TaskProposal: 1 to 10 tasks into one list.
public struct TaskProposal: Codable, Sendable, Equatable {
    /// "tp_…".
    public var id: String
    public var createdAt: Date?
    public var expiresAt: Date?
    public var listId: TaskListID
    public var note: String?
    @NullAsEmpty public var items: [TaskProposalItem]

    public init(
        id: String, createdAt: Date? = nil, expiresAt: Date? = nil, listId: TaskListID, note: String? = nil,
        items: [TaskProposalItem] = []
    ) {
        self.id = id
        self.createdAt = createdAt
        self.expiresAt = expiresAt
        self.listId = listId
        self.note = note
        self.items = items
    }
}

/// api.AssistantTaskProposeParams: the bridge's; clients do not call it.
public struct AssistantTaskProposeParams: Codable, Sendable, Equatable {
    public var listId: TaskListID?
    public var note: String?
    public var items: [TaskProposalInput]

    public init(listId: TaskListID? = nil, note: String? = nil, items: [TaskProposalInput]) {
        self.listId = listId
        self.note = note
        self.items = items
    }
}

/// api.AssistantTaskProposalGetParams.
public struct AssistantTaskProposalGetParams: Codable, Sendable, Equatable {
    public var id: String

    public init(id: String) {
        self.id = id
    }
}

/// The result of taskPropose, taskProposalGet and taskProposalResolve.
public struct AssistantTaskProposalResult: Codable, Sendable, Equatable {
    public var proposal: TaskProposal

    public init(proposal: TaskProposal) {
        self.proposal = proposal
    }
}

/// api.AssistantTaskProposalResolveParams: `items` are indexes (nil =
/// every item the action applies to); `listId`, with accept, is the list
/// the user chose on the card.
public struct AssistantTaskProposalResolveParams: Codable, Sendable, Equatable {
    public var id: String
    public var action: EventProposalAction
    public var items: [Int]?
    public var listId: TaskListID?

    public init(id: String, action: EventProposalAction, items: [Int]? = nil, listId: TaskListID? = nil) {
        self.id = id
        self.action = action
        self.items = items
        self.listId = listId
    }
}

// MARK: Notifications (docs/api.md §5)

/// api.TasksChangedNotification: the lists or tasks of an account changed.
/// `accountId` nil for the local list; no `listIds` = any list of it.
public struct TasksChangedNotification: Codable, Sendable, Equatable {
    public var accountId: AccountID?
    public var listIds: [TaskListID]?

    public init(accountId: AccountID? = nil, listIds: [TaskListID]? = nil) {
        self.accountId = accountId
        self.listIds = listIds
    }
}

/// api.TaskAlertNotification.
public struct TaskAlertNotification: Codable, Sendable, Equatable {
    public var alert: TaskAlert

    public init(alert: TaskAlert) {
        self.alert = alert
    }
}

/// api.TaskProposalChangedNotification: clients showing the proposal run
/// assistant.taskProposalGet.
public struct TaskProposalChangedNotification: Codable, Sendable, Equatable {
    public var id: String

    public init(id: String) {
        self.id = id
    }
}

/// A decoded tasks notification. `DaemonNotification` reads these three as
/// `.unknown`; the tasks code decodes the raw notification with this, like
/// `CalendarNotification`.
public enum TasksNotification: Sendable, Equatable {
    /// The lists or tasks of an account changed.
    case changed(TasksChangedNotification)
    /// A task reminder is due or was dismissed.
    case alert(TaskAlert)
    /// A task proposal's items changed state.
    case proposalChanged(TaskProposalChangedNotification)

    /// Decodes the params of a raw notification by its method; nil for a
    /// method that is not a tasks one. Throws when a tasks method carries
    /// params of the wrong shape.
    public init?(_ raw: RPCNotification) throws {
        switch raw.method {
        case API.Notify.tasksChanged:
            // Missing or null params mean "everything".
            let e = try JSONCoding.decoder().decode(OptionalParamsEnvelope<TasksChangedNotification>.self, from: raw.line)
            self = .changed(e.params ?? TasksChangedNotification())
        case API.Notify.taskAlert:
            self = .alert(try raw.params(TaskAlertNotification.self).alert)
        case API.Notify.taskProposalChanged:
            self = .proposalChanged(try raw.params(TaskProposalChangedNotification.self))
        default:
            return nil
        }
    }
}

// MARK: Methods

extension API {
    public enum TaskListList: RPCMethod {
        public typealias Params = TaskListListParams
        public typealias Result = TaskListListResult
        public static let name = "taskList.list"
    }

    public enum TaskListSet: RPCMethod {
        public typealias Params = TaskListSetParams
        public typealias Result = TaskListSetResult
        public static let name = "taskList.set"
    }

    /// task.list (named apart from the `TaskList` record).
    public enum TasksList: RPCMethod {
        public typealias Params = TaskListParams
        public typealias Result = TaskListResult
        public static let name = "task.list"
    }

    public enum TaskGet: RPCMethod {
        public typealias Params = TaskGetParams
        public typealias Result = TaskResult
        public static let name = "task.get"
    }

    public enum TaskCreate: RPCMethod {
        public typealias Params = TaskCreateParams
        public typealias Result = TaskResult
        public static let name = "task.create"
    }

    public enum TaskUpdate: RPCMethod {
        public typealias Params = TaskUpdateParams
        public typealias Result = TaskResult
        public static let name = "task.update"
    }

    public enum TaskComplete: RPCMethod {
        public typealias Params = TaskCompleteParams
        public typealias Result = TaskResult
        public static let name = "task.complete"
    }

    public enum TaskDelete: RPCMethod {
        public typealias Params = TaskDeleteParams
        public typealias Result = EmptyResult
        public static let name = "task.delete"
    }

    public enum TaskSearch: RPCMethod {
        public typealias Params = TaskSearchParams
        public typealias Result = TaskSearchResult
        public static let name = "task.search"
    }

    public enum TaskSnoozeAlert: RPCMethod {
        public typealias Params = TaskSnoozeAlertParams
        public typealias Result = EmptyResult
        public static let name = "task.snoozeAlert"
    }

    public enum TaskDismissAlert: RPCMethod {
        public typealias Params = TaskDismissAlertParams
        public typealias Result = EmptyResult
        public static let name = "task.dismissAlert"
    }

    public enum BoardLinkTask: RPCMethod {
        public typealias Params = BoardLinkTaskParams
        public typealias Result = BoardLinkTaskResult
        public static let name = "board.linkTask"
    }

    public enum AssistantTaskPropose: RPCMethod {
        public typealias Params = AssistantTaskProposeParams
        public typealias Result = AssistantTaskProposalResult
        public static let name = "assistant.taskPropose"
    }

    public enum AssistantTaskProposalGet: RPCMethod {
        public typealias Params = AssistantTaskProposalGetParams
        public typealias Result = AssistantTaskProposalResult
        public static let name = "assistant.taskProposalGet"
    }

    /// Accepting creates every task server-first (45 s each, at most
    /// `maxTaskProposalItems`).
    public enum AssistantTaskProposalResolve: RPCMethod {
        public typealias Params = AssistantTaskProposalResolveParams
        public typealias Result = AssistantTaskProposalResult
        public static let name = "assistant.taskProposalResolve"
        public static let timeout: Duration = .seconds(15 + 45 * API.Limits.maxTaskProposalItems)
    }

    /// The tasks' methods, which end methods.go's table.
    static let taskMethods: [any RPCMethod.Type] = [
        TaskListList.self, TaskListSet.self,
        TasksList.self, TaskGet.self, TaskCreate.self, TaskUpdate.self, TaskComplete.self,
        TaskDelete.self, TaskSearch.self, TaskSnoozeAlert.self, TaskDismissAlert.self,
        BoardLinkTask.self,
        AssistantTaskPropose.self, AssistantTaskProposalGet.self, AssistantTaskProposalResolve.self,
    ]
}

extension API.Limits {
    /// pkg/api/tasks.go.
    public static let maxTaskTitleBytes = 1024
    public static let maxTaskNotesBytes = 32 << 10
    public static let maxTaskListNameBytes = 256
    public static let maxTaskListsPerAccount = 200
    public static let maxTasksPerList = 50000
    public static let defaultTaskListLimit = 100
    public static let maxTaskListLimit = 500
    public static let maxTaskListDays = 400
    public static let defaultTaskSearchLimit = 50
    public static let maxTaskSearchResults = 200
    public static let maxTaskSearchQueryBytes = 256
    public static let maxTaskLinkSubjectBytes = 256
    public static let maxTaskSnoozeMinutes = 1440
    public static let maxTaskProposalItems = 10
    public static let maxTaskProposals = 20
    public static let maxTaskProposalNote = 300
    /// api.TaskProposalLifetime, in seconds.
    public static let taskProposalLifetime: TimeInterval = 24 * 3600
}
