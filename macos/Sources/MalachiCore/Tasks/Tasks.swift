// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The tasks' pure UI logic: a 1:1 port of the Go reference package
// ui/internal/tasks (docs/plans/tasks.md §5, wireframes W1–W5), which holds
// the msgids. This file is doc.go and text.go: the general texts, the
// lists' names and capsules, the errors by code, the read-only reasons
// and the states of W5.
//
// The Go functions take a Translator; here the translator is the global
// `L10n`, as in `Cal` and `Board`. Dates go through `Cal.Env` (its
// strftime writer and its zone). Strings from servers and other people
// (list names, titles, notes, subjects) are display text: cleaned again
// here, formatted into msgids, never interpreted as markup.

import Foundation

/// The tasks' pure logic and texts (Go package `tasks`).
public enum Tasks {
    /// tasks.Env: calendar.Env.
    public typealias Env = Cal.Env

    /// The value of the key calendar-view for the Tasks view (the fifth
    /// view beside `Cal.views`' four).
    public static let viewNick = "tasks"
}

// MARK: - Helpers of the port

extension Tasks {
    /// Go's `cmp.Compare` over values that compare.
    static func compare<T: Comparable>(_ a: T, _ b: T) -> Int {
        a < b ? -1 : a > b ? 1 : 0
    }

    /// Go's string comparison: by bytes.
    static func compareBytes(_ a: String, _ b: String) -> Int {
        let x = Array(a.utf8)
        let y = Array(b.utf8)
        for (p, q) in zip(x, y) where p != q {
            return p < q ? -1 : 1
        }
        return compare(x.count, y.count)
    }

    /// Go's `slices.SortStableFunc`.
    static func stableSorted<T>(_ a: [T], _ cmp: (T, T) -> Int) -> [T] {
        a.enumerated().sorted { x, y in
            let c = cmp(x.element, y.element)
            return c != 0 ? c < 0 : x.offset < y.offset
        }.map(\.element)
    }
}

// MARK: - text.go

extension Tasks {
    /// The Tasks view's segment, the sidebar's group heading and the
    /// window's title in the view.
    public static var viewTitle: String {
        // TRANSLATORS: the Calendar's fifth view beside Day, Week, Month and Agenda, and its sidebar group: the to-dos of the task lists.
        L10n.C("tasks", "Tasks")
    }

    /// Heads the sidebar's task lists under the smart groups.
    public static var listsHeading: String { L10n.T("Task Lists") }

    /// The name of the local list, which the daemon leaves to the client.
    public static var localListName: String { L10n.T("My Tasks") }

    /// Heads the local list's group in Settings → Calendar (W5).
    public static var localGroupTitle: String { L10n.T("This Computer") }

    /// The local list's line in Settings (W5).
    public static var localListNote: String { L10n.T("Only on this computer, never sent anywhere.") }

    /// Microsoft To Do's flagged e-mails list without a server name.
    public static var flaggedEmailsName: String { L10n.T("Flagged E-mails") }

    /// A list without a name.
    public static var untitledList: String { L10n.T("Untitled List") }

    /// A list's name for display: the local list's own name, else the
    /// server's cleaned, `flaggedEmailsName` or `untitledList` when empty.
    public static func listName(_ l: TaskList) -> String {
        if l.kind == .local || l.id == .local {
            return localListName
        }
        let n = Board.cleanLine(l.name, max: API.Limits.maxTaskListNameBytes)
        if !n.isEmpty {
            return n
        }
        if l.wellKnown == .flaggedEmails {
            return flaggedEmailsName
        }
        return untitledList
    }

    /// The kind capsule of a list or an account: LOCAL, M365, CALDAV; ""
    /// for an unknown kind.
    public static func capsule(_ k: TaskListKind) -> String {
        switch k {
        case .local: return L10n.T("LOCAL")
        case .graph: return "M365"
        case .caldav: return "CALDAV"
        default: return ""
        }
    }

    /// A list in one line, "Tasks (M365)".
    public static func listWithCapsule(_ l: TaskList) -> String {
        let name = listName(l)
        let c = capsule(l.kind)
        if c.isEmpty {
            return name
        }
        return L10n.T("%s (%s)", name, c)
    }

    /// A task without a title.
    public static var untitledTask: String { L10n.T("Untitled Task") }

    /// A task's title for display: cleaned, `untitledTask` when empty.
    static func cleanTitle(_ s: String) -> String {
        let t = Board.cleanLine(s, max: API.Limits.maxTaskTitleBytes)
        return t.isEmpty ? untitledTask : t
    }

    /// A task's notes for display: plain text with its line breaks,
    /// cleaned and capped.
    public static func cleanNotes(_ s: String) -> String {
        Board.cleanBlock(s, max: API.Limits.maxTaskNotesBytes)
    }

    /// The toolbar's +, the File menu item and the editor's title.
    public static var newTask: String { L10n.T("New Task") }

    /// The editor's title for an existing task.
    public static var editTask: String { L10n.T("Edit Task") }

    /// The placeholder of the quick-add row under the list.
    public static var quickAddPlaceholder: String { L10n.T("New Task…") }

    /// The message menu's item (U15, W4).
    public static var createTaskFromMessage: String { L10n.T("Create Task…") }

    /// The button beside a to-do the assistant wrote on a board case.
    public static var addToTasks: String { L10n.T("Add to Tasks…") }

    /// The button beside a case's deadline, next to Add to Calendar….
    public static var deadlineToTasks: String { L10n.T("To Tasks…") }

    /// Marks a to-do or a deadline the user made a task of.
    public static var inTasks: String { L10n.T("In Tasks") }

    /// `inTasks` when that task is done.
    public static var inTasksDone: String { L10n.T("In Tasks, done") }

    /// The pill of a message with an open linked task (U19).
    public static var taskPill: String { L10n.C("message list", "Task") }

    /// The detail's button to the linked message (the key m).
    public static var showInMail: String { L10n.T("Show in Mail") }

    /// What a write says over the sample data: the calendar's sentence.
    public static var previewOnly: String { Cal.Text.previewOnly }

    /// The sentence of an error code of the tasks; nil for a code the
    /// tasks have no sentence of (the caller's usual RPC text then).
    /// taskListReadOnly carries a reason (`readOnlyText`).
    public static func errorText(_ e: RPCError?) -> String? {
        guard let e else { return nil }
        switch e.code {
        case .taskNotFound: return L10n.T("The task no longer exists.")
        case .taskListNotFound: return L10n.T("The task list no longer exists.")
        case .taskConflict: return conflictText
        case .tasksConsentRequired: return L10n.T("Tasks need a new permission from Microsoft.")
        case .taskListReadOnly: return readOnlyText(e.taskListReadOnly?.reason)
        case .recurrenceUnsupported: return readOnlyText(.recurring)
        case .offline, .unavailable, .networkError:
            return L10n.T("The task could not be saved: the server is not reachable.")
        default: return nil
        }
    }

    /// A conflict's sentence (W5); the view offers Reload.
    public static var conflictText: String { L10n.T("The task was changed elsewhere meanwhile.") }

    /// The button of a conflict: the task as the server has it.
    public static var reload: String { L10n.C("tasks", "Reload") }

    /// The sentence of a refused check mark (W5).
    public static func toggleFailed(_ e: RPCError?) -> String {
        if let e {
            switch e.code {
            case .offline, .unavailable, .networkError:
                return L10n.T("The task could not be saved: the server is not reachable. The check mark was put back.")
            case .taskConflict:
                return conflictText
            default:
                break
            }
            if let t = errorText(e) {
                return t
            }
        }
        return L10n.T("The task could not be saved. The check mark was put back.")
    }

    /// Why a task cannot be changed.
    public static func readOnlyText(_ r: TaskReadOnlyReason?) -> String {
        switch r {
        case .list?: return L10n.T("This task list cannot be changed.")
        case .recurring?:
            return L10n.T("Repeating tasks can only be read in Malachi Mail for now. Change or complete them where they were made.")
        case .assigned?: return L10n.T("Someone else assigned this task; it can be changed only where it was assigned.")
        case .cancelled?: return L10n.T("This task was cancelled.")
        case .flaggedEmails?: return L10n.T("Flagged e-mails can only be read here; change them in Outlook.")
        default: return L10n.T("This task cannot be changed.")
        }
    }

    /// The account's switch row.
    public static var syncTasksTitle: String { L10n.T("Synchronize Tasks") }

    /// Marks the default list in Settings.
    public static var defaultBadge: String { L10n.C("task list", "default") }

    // MARK: States (W5)

    /// The banner of a Microsoft account whose sign-in lacks the tasks'
    /// permission; `who` is the account's address or name.
    public static func consentBanner(_ who: String) -> String {
        L10n.T("The tasks of the account %s need a new permission from Microsoft.", who)
    }

    /// The consent banner's button (account.oauthStart with tasks).
    public static var allowTasks: String { L10n.T("Allow Tasks…") }

    /// The advice for a sign-in the daemon does not own.
    public static var consentOnline: String { L10n.T("Allow task access in the account’s own sign-in settings.") }

    /// An account's line when its mailbox cannot have tasks.
    public static var unavailableText: String { L10n.T("Tasks are not available for this account.") }

    /// An account's state in Settings → Calendar; "" when there is nothing
    /// to say (idle, syncing, disabled).
    public static func statusText(_ a: TaskAccount) -> String {
        switch a.status {
        case .offline: return L10n.T("Tasks are offline.")
        case .authRequired: return L10n.T("Tasks need a new sign-in.")
        case .consentRequired: return L10n.T("Tasks need a new permission from Microsoft.")
        case .unavailable: return unavailableText
        case .error: return L10n.T("The tasks could not be synchronised.")
        default: return ""
        }
    }

    /// Why the Tasks view has nothing to show.
    public enum EmptyKind: Sendable, Equatable, CaseIterable {
        /// The scope has no task.
        case nothing
        /// The first task.list has not answered.
        case loading
        /// The daemon is not reachable.
        case noBackend
        /// The list chosen in the sidebar is hidden.
        case hidden
    }

    /// An empty state's heading for the scope.
    public static func emptyTitle(_ k: EmptyKind, _ s: Scope) -> String {
        switch k {
        case .loading: return L10n.T("Loading Tasks…")
        case .noBackend: return L10n.T("Tasks Unavailable")
        case .hidden: return L10n.T("This List Is Hidden")
        case .nothing: break
        }
        if s.list != nil {
            return L10n.T("No Tasks in This List")
        }
        switch s.group {
        case .upcoming: return L10n.T("Nothing Upcoming")
        case .noDate: return L10n.T("No Tasks without a Date")
        case .done: return L10n.T("No Done Tasks")
        default: return L10n.T("Nothing for Today")
        }
    }

    /// An empty state's explanation; `key` is the client's label of the
    /// New Task key ("n"), "" for a client without one.
    public static func emptyBody(_ k: EmptyKind, key: String) -> String {
        switch k {
        case .loading: return ""
        case .noBackend: return L10n.T("The Malachi Mail backend is not running.")
        case .hidden: return L10n.T("Show it with its checkbox in the sidebar.")
        case .nothing: break
        }
        if key.isEmpty {
            return L10n.T("New tasks go to the default list.")
        }
        return L10n.T("%s adds a task to the default list.", key)
    }

    /// The placeholder of the Tasks view's search field.
    public static var searchTasks: String { L10n.T("Search Tasks") }

    /// The Tasks view's empty state when the search found no task.
    public static var noSearchResults: String { L10n.T("No tasks match the search.") }
}
