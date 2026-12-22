// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksctl/view.go: the Tasks view (W1) — the
// sidebar's group, the list's sections for the chosen scope, the
// selection (kept across every refresh by id, else the next row), the
// check boxes, the quick-add row, the keys, and what opens from here (the
// detail, the editor, the message in Mail).

import Foundation

extension Tasks {
    /// A Microsoft account whose tasks need a new permission (W5).
    public struct Consent: Sendable, Equatable {
        public var accountId: AccountID
        public var text: String
        /// Allow Tasks…; `signIn` false means the sign-in is not the
        /// daemon's (`advice` says where).
        public var button: String
        public var signIn: Bool
        public var advice: String
    }

    /// Why the view has no rows.
    public struct Empty: Sendable, Equatable {
        public var kind: EmptyKind
        public var title: String
        public var body: String
    }
}

@MainActor
public final class TasksController {
    public let source: any TaskDataSource
    public let options: TasksOptions

    // MARK: Outputs

    /// The sidebar, the sections, the selection or the state changed.
    public var onChange: (@MainActor () -> Void)?
    /// Asks (Delete); nil answers Cancel.
    public var onQuestion: (@MainActor (Cal.Question) async -> Cal.Answer)?
    /// Shows a refused write.
    public var onError: (@MainActor (Tasks.Message) -> Void)?
    /// Opens a task's detail; `onOpenEditor` the editor.
    public var onOpenDetail: (@MainActor (TaskID) -> Void)?
    public var onOpenEditor: (@MainActor (Tasks.EditorRequest) -> Void)?
    /// Shows a message in Mail.
    public var onShowMessage: (@MainActor (MessageRef) -> Void)?
    /// Starts the tasks' sign-in of an account (Allow Tasks…).
    public var onSignIn: (@MainActor (AccountID) -> Void)?

    // MARK: State

    public private(set) var scope: Tasks.Scope
    public private(set) var sections: [Tasks.Section] = []
    public private(set) var selected: TaskID?
    private var tasks: [TaskItem] = []
    private var loaded = false
    private var failure: (any Error)?
    private var order: [TaskID] = []
    private var generation = 0
    private var loading = 0
    private var token: TaskObserverToken?

    public init(source: any TaskDataSource, options: TasksOptions, scope: Tasks.Scope = Tasks.defaultScope) {
        self.source = source
        self.options = options
        self.scope = scope
    }

    /// No load is on its way (tests).
    var isIdle: Bool { loading == 0 }

    /// Observes the source and loads the scope.
    public func start() {
        guard token == nil else { return }
        token = source.observe { [weak self] c in self?.sourceChanged(c) }
        load()
    }

    /// Stops observing.
    public func stop() {
        token?.cancel()
        token = nil
        generation += 1
    }

    private func sourceChanged(_ c: Tasks.SourceChange) {
        switch c {
        case .snapshot:
            rebuild()
            notify()
            if !loaded && source.snapshot.phase == .ready {
                load()
            }
        case .tasks:
            load()
        case .error(let e, let task):
            if task != nil {
                onError?(Tasks.Message(text: Tasks.toggleFailed(e), reload: e?.code == .taskConflict))
            }
        case .task, .alert:
            break
        }
    }

    private func notify() { onChange?() }

    /// Asks the scope's queries: the cached answers at once, then the
    /// source's.
    private func load() {
        generation += 1
        let g = generation
        let qs = Tasks.queries(scope)
        if let all = cached(qs) {
            tasks = all
            loaded = true
            failure = nil
            rebuild()
            notify()
        }
        loading += 1
        Task {
            defer { loading -= 1 }
            var all: [TaskItem] = []
            var failed: (any Error)?
            for q in qs {
                do {
                    all += try await source.tasks(q)
                } catch {
                    if Tasks.isSuperseded(error) { return }
                    if failed == nil { failed = error }
                }
            }
            guard g == generation else { return }
            if let failed {
                failure = failed
                if !loaded { notify() }
                return
            }
            tasks = all
            loaded = true
            failure = nil
            rebuild()
            notify()
        }
    }

    private func cached(_ qs: [TaskListParams]) -> [TaskItem]? {
        var all: [TaskItem] = []
        for q in qs {
            guard let ts = source.cachedTasks(q) else { return nil }
            all += ts
        }
        return all
    }

    /// The sections, the selection reconciled.
    private func rebuild() {
        let snap = source.snapshot
        sections = Tasks.sections(tasks, scope: scope, options: Tasks.SectionOptions(
            now: options.now(), env: options.env, weekStart: options.weekStart, hideDoneDays: options.hideDone,
            lists: snap.lists))
        let o = Tasks.rowOrder(sections)
        selected = Tasks.reconcile(previous: order, now: o, selected: selected)
        order = o
    }

    /// Shows a smart group or a list (the sidebar); the selection goes.
    public func setScope(_ s: Tasks.Scope) {
        guard s != scope else { return }
        scope = s
        selected = nil
        order = []
        tasks = []
        loaded = false
        failure = nil
        sections = []
        notify()
        load()
    }

    /// The sidebar's Tasks group.
    public var sidebar: Tasks.Sidebar {
        let snap = source.snapshot
        return Tasks.sidebarOf(snap.lists, counts: snap.counts, selected: scope)
    }

    /// A list's checkbox in the sidebar.
    public func setVisible(_ id: TaskListID, _ visible: Bool) {
        source.setVisible(id, visible)
    }

    /// The view's heading: the group's or the list's name.
    public var title: String {
        if let id = scope.list, let l = source.snapshot.list(id) {
            return Tasks.listName(l)
        }
        return Tasks.groupTitle(scope.group)
    }

    /// Why the view has no rows; nil when it has some.
    public var empty: Tasks.Empty? {
        guard sections.isEmpty else { return nil }
        // The load failed: `failed` says why there is no row, and nothing
        // is loading any more.
        if !loaded, failure != nil { return nil }
        let snap = source.snapshot
        var kind = Tasks.EmptyKind.nothing
        if snap.phase == .unavailable {
            kind = .noBackend
        } else if !loaded {
            kind = .loading
        } else if let id = scope.list, let l = snap.list(id), !l.visible {
            kind = .hidden
        }
        // No key in the text, unlike Omarchy and GTK: a bare letter is no
        // Mac shortcut to teach, and the hidden empty list may not have the
        // keyboard. New Task is the toolbar's + and File ▸ New Task (⌃⌘N).
        return Tasks.Empty(kind: kind, title: Tasks.emptyTitle(kind, scope), body: Tasks.emptyBody(kind, key: ""))
    }

    /// The error of the last load that failed ("" none).
    public var failed: String { options.errorMessage(failure) }

    /// The banners of the accounts whose tasks need a permission.
    public var consents: [Tasks.Consent] {
        let snap = source.snapshot
        return snap.accounts.filter { $0.status == .consentRequired }.map { a in
            var c = Tasks.Consent(
                accountId: a.accountId, text: Tasks.consentBanner(snap.accountLabel(a.accountId)), button: Tasks.allowTasks,
                signIn: true, advice: "")
            if snap.mailAccount(a.accountId)?.config.graph?.source == .goa {
                c.signIn = false
                c.button = ""
                c.advice = Tasks.consentOnline
            }
            return c
        }
    }

    /// A consent banner's button.
    public func signIn(_ id: AccountID) { onSignIn?(id) }

    /// Selects a row (nil none).
    public func select(_ id: TaskID?) {
        if let id, Tasks.findRow(sections, id) == nil { return }
        guard id != selected else { return }
        selected = id
        notify()
    }

    /// ↑/↓ (and k/j).
    public func moveSelection(_ delta: Int) {
        select(Tasks.moveSelection(order, current: selected, delta: delta))
    }

    /// The row of `id`.
    public func row(_ id: TaskID?) -> Tasks.Row? {
        guard let id else { return nil }
        return Tasks.findRow(sections, id)
    }

    /// A row's check box: done or not done at once, back with a sentence
    /// when the daemon refuses (`onError` through the source's `.error`).
    public func toggle(_ id: TaskID?) {
        guard let r = row(id), r.canToggle else { return }
        source.toggle(r.task, done: !r.checked)
    }

    /// Asks and deletes a task.
    public func delete(_ id: TaskID?) async {
        guard let r = row(id), Tasks.canDelete(r.task) else { return }
        await TasksController.deleteTask(r.task, source: source, options: options, ask: onQuestion, fail: onError)
    }

    /// Asks the delete question of `t` and deletes it; true once it is
    /// gone (Go `deleteTask`; also the Omarchy bridge's deleteTaskAsked for
    /// a search result or a calendar line).
    @discardableResult
    public static func deleteTask(
        _ t: TaskItem, source: any TaskDataSource, options: TasksOptions,
        ask: (@MainActor (Cal.Question) async -> Cal.Answer)?, fail: (@MainActor (Tasks.Message) -> Void)?
    ) async -> Bool {
        guard let ask else { return false }
        let q = Tasks.deleteQuestion(t, lists: source.snapshot.lists)
        guard await ask(q) == .confirm else { return false }
        do {
            try await source.delete(TaskDeleteParams(taskId: t.id, version: t.version))
        } catch {
            if (error as? RPCError)?.code != .taskNotFound {
                fail?(options.message(error))
                return false
            }
        }
        return true
    }

    /// Opens a task's detail (Return).
    public func openDetail(_ id: TaskID?) {
        guard let id, row(id) != nil else { return }
        onOpenDetail?(id)
    }

    /// Opens a task in the editor at `focus` (e, d).
    public func edit(_ id: TaskID?, focus: Tasks.FieldLabel = .title) {
        guard let r = row(id), Tasks.canEdit(r.task) else { return }
        onOpenEditor?(Tasks.EditorRequest(taskId: r.id, focus: focus))
    }

    /// Shows the task's message (m).
    public func showInMail(_ id: TaskID?) {
        guard let r = row(id), let l = r.task.link, let m = l.messageId, !m.rawValue.isEmpty, let a = l.accountId else { return }
        onShowMessage?(MessageRef(accountId: a, messageId: m))
    }

    /// New Task's form in the scope: the list's, else the default list;
    /// due today in the Today group.
    public func newForm() -> Tasks.Form {
        let lists = source.snapshot.lists
        let writable = Tasks.writableLists(lists)
        var id = Tasks.defaultList(lists)
        if let s = scope.list, Tasks.listOf(writable, s) != nil {
            id = s
        }
        if id.flatMap({ Tasks.listOf(writable, $0) }) == nil {
            id = writable.first?.id
        }
        var f = Tasks.newForm(id)
        if scope.list == nil && scope.group == .today {
            f.dueDate = Cal.dateOf(options.now(), options.env.zone)
        }
        return f
    }

    /// Opens New Task (n, +).
    public func newTask() {
        onOpenEditor?(Tasks.EditorRequest(form: newForm(), focus: .title))
    }

    /// Creates a task with `title` in the scope's list (the row under the
    /// list, W1): the words are never read for a date. False when nothing
    /// was asked (an empty title, no list); a refused create goes to
    /// `onError` and throws.
    @discardableResult
    public func quickAdd(_ title: String) async throws -> Bool {
        var f = newForm()
        f.title = title.trimmingCharacters(in: .whitespaces)
        guard !f.title.isEmpty, let list = f.listId else { return false }
        let input = f.input(now: options.now(), env: options.env)
        do {
            let t = try await source.create(TaskCreateParams(listId: list, task: input))
            selected = t.id
            rebuild()
            notify()
            return true
        } catch {
            onError?(options.message(error))
            throw error
        }
    }

    /// Acts on a key press of the view; `inText`: the keyboard is in a text
    /// field. False when the key is not the view's.
    public func handleKey(_ p: Cal.Press, inText: Bool = false) -> Bool {
        guard let a = Tasks.keyFor(p, Tasks.KeyContext(inTasks: true, inCalendar: true, inText: inText, selected: selected != nil))
        else { return false }
        let id = selected
        switch a {
        case .tasksView, .escape:
            return false
        case .new: newTask()
        case .toggle: toggle(id)
        case .detail: openDetail(id)
        case .edit: edit(id, focus: .title)
        case .due: edit(id, focus: .due)
        case .delete: Task { await delete(id) }
        case .showInMail: showInMail(id)
        case .selectPrevious: moveSelection(-1)
        case .selectNext: moveSelection(1)
        }
        return true
    }

    /// Makes the sections again from the tasks it has (a display setting
    /// changed, as "Hide done tasks").
    public func rebuildSections() {
        rebuild()
        notify()
    }
}
