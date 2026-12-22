// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The Tasks view of the Calendar as a whole, without widgets: the port of
// the Omarchy client's Go bridge (omarchy/gobridge/tasks.go,
// tasks_detail.go, tasks_links.go, the tasks' half of tasks_prefs.go and
// board_tasks.go), which the owner made the macOS client's reference for
// the tasks (docs/plans/tasks.md §17, §18). One per main window, over
// the window's `TaskDataSource`:
//
// - whether the Tasks view shows (`shown`), kept across restarts in the
//   gschema key calendar-tasks-view (`Settings.calendarTasksView`); the
//   calendar's own key calendar-view keeps the last of its four views;
// - the view's controller (`view`), made again when a display setting
//   changes (its sections are made with them), with the scope and the
//   selection kept;
// - the search of the tasks (⌘F in the view, task.search with the done
//   tasks), its sections and empty state;
// - the quick-add row's state;
// - the line under the view's name (`headerSubtitle`);
// - the tasks of the calendar's visible days, for the Week, Day and Month
//   lines (`rangeTaskDays`, `weekLines`, `monthLine`);
// - one detail and one editor at a time (a second editor asks the first
//   to close), the editor's saved new task selected in the view;
// - New Task from a message or a board case, waiting for the task lists
//   when they are still loading;
// - `reveal`: the Tasks view asked for from outside (the board's Today
//   line and a case's In Tasks mark, the assistant's card, a reminder's
//   notification);
// - the keys of the Calendar with the tasks (⌘⌃5 anywhere in the
//   Calendar, ⌘⌃1–4 leave the view, Escape closes the detail).
//
// The Omarchy client's deviations from GTK are kept (docs/plans/tasks.md
// §19): the view is remembered across restarts, a line of the calendar
// carries its list's colour (`Tasks.Row.color`), and "Show in Tasks" of a
// proposal opens the list the tasks went to with the first one selected.

import Foundation

@MainActor
public final class TasksPageController {
    /// task.search's answer at most (Omarchy `tasksSearchLimit`).
    public static let searchLimit = 200

    public let source: any TaskDataSource
    public let options: TasksOptions

    // MARK: Outputs

    /// The view's state changed (sidebar, sections, selection, search,
    /// quick-add, shown).
    public var onChange: (@MainActor () -> Void)?
    /// The tasks of the calendar's days changed: the Week, Day and Month
    /// ask `weekLines` / `monthLine` again.
    public var onCalendarLinesChange: (@MainActor () -> Void)?
    /// The detail opened, changed or closed (`detail`).
    public var onDetailChange: (@MainActor () -> Void)?
    /// The editor opened, changed or closed (`editor`).
    public var onEditorChange: (@MainActor () -> Void)?
    /// The open editor window comes to the front.
    public var onRaiseEditor: (@MainActor () -> Void)?
    /// A question (Delete, the editor's close); nil answers Cancel.
    public var onQuestion: (@MainActor (Cal.Question) async -> Cal.Answer)?
    /// A sentence for a toast.
    public var onMessage: (@MainActor (Tasks.Message) -> Void)?
    /// Show in Mail: the window turns to Mail with the message.
    public var onShowMessage: (@MainActor (MessageRef) -> Void)?
    /// Allow Tasks…: the tasks' sign-in of an account.
    public var onSignIn: (@MainActor (AccountID) -> Void)?
    /// The main window turns to the Calendar with the Tasks view (a
    /// reveal from the Board, the assistant or a notification).
    public var onShowInCalendar: (@MainActor () -> Void)?
    /// ⌘⌃1–4 in the Tasks view: the calendar's view to show instead.
    public var onSetCalendarView: (@MainActor (Cal.View) -> Void)?

    // MARK: State

    /// The view's controller (made on the first ask).
    public var view: TasksController {
        if let v = viewController { return v }
        makeView(scope: Tasks.defaultScope, selected: nil)
        return viewController!
    }

    private var viewController: TasksController?
    /// The Tasks view shows.
    public private(set) var shown: Bool
    private let storeShown: @MainActor (Bool) -> Void

    /// The search's text ("" none), its answer and whether it arrived.
    public private(set) var search = ""
    public private(set) var found: [TaskItem] = []
    public private(set) var hasFound = false
    private var searchGeneration = 0

    /// A quick-add waits for its answer; `quickAddSerial` grows with each
    /// task it made (the field empties).
    public private(set) var quickAddBusy = false
    public private(set) var quickAddSerial = 0

    private var rangeKey = ""
    private var rangeTasks: [TaskItem] = []
    private var rangeWant = ""

    public private(set) var detail: TaskDetailController?
    public private(set) var editor: TaskEditorController?
    /// Grows with each editor opened and with each form it is given anew
    /// (ready, reloaded): the window takes the form again then.
    public private(set) var editorSerial = 0
    /// The field the editor opens at.
    public private(set) var editorFocus: Tasks.FieldLabel = .title
    private var editorReady = false

    private var pendingLists: (@MainActor ([TaskList]) -> Void)?
    private var token: TaskObserverToken?
    private var stopped = false

    /// `shown` and `storeShown` are the stored "Tasks view shows"
    /// (`Settings.calendarTasksView`).
    public init(
        source: any TaskDataSource, options: TasksOptions, shown: Bool = false,
        storeShown: @escaping @MainActor (Bool) -> Void = { _ in }
    ) {
        self.source = source
        self.options = options
        self.shown = shown
        self.storeShown = storeShown
        token = source.observe { [weak self] c in self?.sourceChanged(c) }
    }

    /// Over the application's settings: the stored view and both display
    /// settings.
    public convenience init(source: any TaskDataSource, options: TasksOptions, settings: Settings) {
        var o = options
        o.use(settings)
        self.init(source: source, options: o, shown: settings.calendarTasksView, storeShown: { settings.calendarTasksView = $0 })
    }

    /// Ends everything (the window closes).
    public func stop() {
        stopped = true
        closeDetail()
        if editor != nil {
            editor = nil
            onEditorChange?()
        }
        viewController?.stop()
        token?.cancel()
        token = nil
    }

    private func sourceChanged(_ c: Tasks.SourceChange) {
        switch c {
        case .tasks:
            rangeKey = ""
            rangeWant = ""
            if !search.isEmpty { runSearch() }
            onCalendarLinesChange?()
        case .snapshot:
            runPendingLists()
            onCalendarLinesChange?()
            changed()
        default:
            break
        }
    }

    private func changed() {
        if !stopped { onChange?() }
    }

    /// (Re)makes the view's controller over `scope` with `selected`.
    private func makeView(scope: Tasks.Scope, selected: TaskID?) {
        viewController?.stop()
        let c = TasksController(source: source, options: options, scope: scope)
        c.onChange = { [weak self] in self?.changed() }
        c.onQuestion = { [weak self] q in await self?.ask(q) ?? .cancel }
        c.onError = { [weak self] m in self?.message(m) }
        c.onOpenDetail = { [weak self] id in self?.openDetail(id) }
        c.onOpenEditor = { [weak self] r in self?.openEditor(r) }
        c.onShowMessage = { [weak self] m in self?.onShowMessage?(m) }
        c.onSignIn = { [weak self] a in self?.onSignIn?(a) }
        viewController = c
        c.start()
        if let selected { c.select(selected) }
    }

    private func ask(_ q: Cal.Question) async -> Cal.Answer {
        guard let onQuestion else { return .cancel }
        return await onQuestion(q)
    }

    private func message(_ m: Tasks.Message) {
        if !m.text.isEmpty { onMessage?(m) }
    }

    // MARK: Shown

    /// The Tasks view chosen (its button in the window's bar, ⌘⌃5, the
    /// sidebar's groups).
    public func show() {
        _ = view
        if !shown {
            shown = true
            storeShown(true)
        }
        changed()
    }

    /// Another view chosen: the detail closes, the search ends.
    public func hide() {
        guard shown else { return }
        shown = false
        storeShown(false)
        closeDetail()
        clearSearch()
        changed()
    }

    /// A display setting changed (here or elsewhere): the view's sections
    /// are made again, the calendar's lines asked again.
    public func displaySettingsChanged() {
        if let c = viewController {
            makeView(scope: c.scope, selected: c.selected)
            changed()
        }
        rangeKey = ""
        rangeWant = ""
        onCalendarLinesChange?()
    }

    /// The line under the view's name in the window's bar: the scope and
    /// its open tasks, the search's results while it shows.
    public var headerSubtitle: String {
        let open = search.isEmpty ? Tasks.openRows(view.sections) : Tasks.openTasks(found)
        return Tasks.headerSubtitle(view.title, open: open)
    }

    /// The badge naming a row's list (`Tasks.listBadge`): in a smart
    /// group and in the search's results, "" in a single list.
    public func listBadge(_ r: Tasks.Row) -> String {
        Tasks.listBadge(r, scope: view.scope, searching: !search.isEmpty)
    }

    // MARK: The search

    /// The search field's text in the Tasks view.
    public func setSearch(_ text: String) {
        let t = Board.cleanLine(text, max: API.Limits.maxTaskSearchQueryBytes)
        guard t != search else { return }
        if t.isEmpty {
            clearSearch()
            return
        }
        search = t
        runSearch()
    }

    /// The search's answer is on its way.
    public var searching: Bool { !search.isEmpty && !hasFound }

    private func runSearch() {
        searchGeneration += 1
        let g = searchGeneration
        hasFound = false
        let q = search
        changed()
        Task {
            var out: [TaskItem] = []
            do {
                out = try await source.search(TaskSearchParams(query: q, includeDone: true, limit: Self.searchLimit)).tasks
            } catch {
                guard g == searchGeneration else { return }
                message(Tasks.Message(text: options.errorMessage(error)))
            }
            guard g == searchGeneration else { return }
            found = out
            hasFound = true
            changed()
        }
    }

    /// Ends the search.
    public func clearSearch() {
        guard !search.isEmpty || hasFound else { return }
        searchGeneration += 1
        search = ""
        found = []
        hasFound = false
        changed()
    }

    /// The sections the view lists: the search's results while it shows,
    /// else the scope's.
    public var sections: [Tasks.Section] {
        guard !search.isEmpty else { return view.sections }
        return Tasks.sections(found, scope: Tasks.listScope("search"), options: Tasks.SectionOptions(
            now: options.now(), env: options.env, weekStart: options.weekStart, hideDoneDays: Tasks.hideDoneNever,
            lists: source.snapshot.lists))
    }

    /// The empty state: the search's "No tasks match" once it answered
    /// with nothing, else the view's.
    public var empty: Tasks.Empty? {
        guard !search.isEmpty else { return view.empty }
        guard hasFound, sections.isEmpty else { return nil }
        return Tasks.Empty(kind: .nothing, title: Tasks.noSearchResults, body: "")
    }

    // MARK: Quick add

    /// The quick-add row works: a list to add to, no search.
    public var quickAddEnabled: Bool { view.newForm().listId != nil && search.isEmpty }

    /// The quick-add row's Enter; false when nothing was asked.
    @discardableResult
    public func quickAdd(_ title: String) async -> Bool {
        let t = Board.cleanLine(title, max: API.Limits.maxTaskTitleBytes)
        guard !quickAddBusy, view.newForm().listId != nil, !t.isEmpty else { return false }
        quickAddBusy = true
        changed()
        let made = (try? await view.quickAdd(t)) ?? false
        quickAddBusy = false
        if made { quickAddSerial += 1 }
        changed()
        return made
    }

    // MARK: Tasks wherever they show

    /// A task the view, the search or the calendar's lines show.
    public func taskOf(_ id: TaskID) -> TaskItem? {
        if let r = viewController?.row(id) { return r.task }
        if let t = found.first(where: { $0.id == id }) { return t }
        if let t = rangeTasks.first(where: { $0.id == id }) { return t }
        return source.cachedTask(id)
    }

    /// A check box: the view's rows through its controller, the search's
    /// and the calendar's lines through the source.
    @discardableResult
    public func toggle(_ id: TaskID) -> Bool {
        if search.isEmpty, let c = viewController, c.row(id) != nil {
            c.toggle(id)
            return true
        }
        guard let t = taskOf(id), Tasks.canToggle(t) else { return false }
        Task {
            do {
                _ = try await source.complete(t, done: !Tasks.isClosed(t), reportsError: false)
            } catch {
                message(Tasks.Message(text: Tasks.toggleFailed(error as? RPCError)))
            }
        }
        return true
    }

    /// Delete Task of a row, a result or a line (after its question).
    public func delete(_ id: TaskID) async {
        guard let t = taskOf(id), Tasks.canDelete(t) else { return }
        if let c = viewController, c.row(id) != nil {
            await c.delete(id)
            return
        }
        await TasksController.deleteTask(t, source: source, options: options, ask: onQuestion, fail: { [weak self] in self?.message($0) })
    }

    /// Show in Mail; a task whose message Malachi Mail does not keep says
    /// so instead.
    @discardableResult
    public func showInMail(_ id: TaskID) -> Bool {
        guard let t = taskOf(id), let l = t.link else { return false }
        guard let m = l.messageId, !m.rawValue.isEmpty, let a = l.accountId else {
            message(Tasks.Message(text: Tasks.messageNotStored))
            return false
        }
        onShowMessage?(MessageRef(accountId: a, messageId: m))
        return true
    }

    /// A row's context menu (`Tasks.rowMenu`) and what each item runs.
    public func menu(_ row: Tasks.Row) -> [Tasks.MenuItem] { Tasks.rowMenu(row) }

    public func run(_ action: Tasks.MenuAction, task id: TaskID) {
        switch action {
        case .toggle: toggle(id)
        case .edit: openEditor(Tasks.EditorRequest(taskId: id, focus: .title))
        case .showInMail: showInMail(id)
        case .delete: Task { await delete(id) }
        }
    }

    // MARK: The calendar's lines

    /// The tasks of [from, to) by day; nil while they load or with
    /// "Tasks in Week and Month" off. The first ask for a range starts its
    /// load, whose answer tells `onCalendarLinesChange`.
    public func rangeTaskDays(from: Date, to: Date) -> [CalendarDay: [TaskItem]]? {
        guard options.inCalendar else { return nil }
        let q = Tasks.rangeQuery(from: from, to: to, env: options.env)
        let key = (q.from?.rawValue ?? "") + "/" + (q.to?.rawValue ?? "")
        if let ts = source.cachedTasks(q) {
            rangeKey = key
            rangeTasks = ts
        } else if rangeWant != key {
            rangeWant = key
            Task {
                do {
                    let ts = try await source.tasks(q)
                    guard rangeWant == key else { return }
                    rangeKey = key
                    rangeTasks = ts
                } catch {
                    guard rangeWant == key, !Tasks.isSuperseded(error) else { return }
                }
                onCalendarLinesChange?()
            }
        }
        guard rangeKey == key else { return nil }
        return Tasks.byDay(rangeTasks, env: options.env)
    }

    /// The lines of the days of the Week or the Day, one per day (nil
    /// none at all).
    public func weekLines(days: [Date]) -> [Tasks.CellLine?]? {
        guard let first = days.first, let last = days.last,
              let by = rangeTaskDays(from: first, to: Cal.addDays(last, 1, options.env.zone))
        else { return nil }
        let lists = source.snapshot.lists
        let out = days.map { d in
            Tasks.weekCell(by[Cal.dateOf(d, options.env.zone)] ?? [], lists: lists, now: options.now(), env: options.env)
        }
        return out.contains { $0 != nil } ? out : nil
    }

    /// The line of a Month's cell of `day`, from the days `by` that
    /// `rangeTaskDays` gave for the month's grid.
    public func monthLine(_ day: Date, in by: [CalendarDay: [TaskItem]]) -> Tasks.CellLine? {
        Tasks.monthCell(by[Cal.dateOf(day, options.env.zone)] ?? [], lists: source.snapshot.lists, now: options.now(), env: options.env)
    }

    /// A line's tooltip: the task, its due text and its list.
    public static func lineTooltip(_ line: Tasks.CellLine) -> String {
        guard let r = line.row else { return "" }
        var t = r.title
        if !r.due.isEmpty { t = Cal.Text.dot(t, r.due) }
        if !r.listName.isEmpty { t = Cal.Text.dot(t, r.listName) }
        return t
    }

    // MARK: The detail

    /// Opens a task's detail (a row's Return or click, a calendar line).
    public func openDetail(_ id: TaskID) {
        if detail?.taskId == id {
            onDetailChange?()
            return
        }
        closeDetail()
        let c = TaskDetailController(source: source, options: options, taskId: id)
        c.onChange = { [weak self] in self?.onDetailChange?() }
        c.onClose = { [weak self, weak c] in
            guard let self, self.detail === c else { return }
            self.detail = nil
            self.onDetailChange?()
        }
        c.onQuestion = { [weak self] q in await self?.ask(q) ?? .cancel }
        c.onError = { [weak self] m in self?.message(m) }
        c.onOpenEditor = { [weak self] r in
            self?.closeDetail()
            self?.openEditor(r)
        }
        c.onShowMessage = { [weak self] m in
            self?.closeDetail()
            self?.onShowMessage?(m)
        }
        detail = c
        c.start()
        onDetailChange?()
    }

    public func closeDetail() {
        guard let c = detail else { return }
        detail = nil
        c.close()
        onDetailChange?()
    }

    // MARK: The editor

    /// Opens the editor: the window of the same task comes to the front; a
    /// window of another task is asked to close first (it may ask).
    public func openEditor(_ r: Tasks.EditorRequest, onSaved: (@MainActor (TaskItem) -> Void)? = nil) {
        if let e = editor {
            if let id = r.taskId, e.taskId == id {
                onRaiseEditor?()
                return
            }
            Task {
                if await e.close() {
                    openEditor(r, onSaved: onSaved)
                } else {
                    onRaiseEditor?()
                }
            }
            return
        }
        let c: TaskEditorController
        if let id = r.taskId {
            c = TaskEditorController(source: source, options: options, taskId: id)
        } else {
            c = TaskEditorController(source: source, options: options, form: r.form)
        }
        editorSerial += 1
        editorFocus = r.focus
        editorReady = c.ready
        c.onChange = { [weak self, weak c] in
            guard let self, let c, self.editor === c else { return }
            if !self.editorReady && c.ready {
                self.editorReady = true
                self.editorSerial += 1
            }
            self.onEditorChange?()
        }
        c.onQuestion = { [weak self] q in await self?.ask(q) ?? .cancel }
        c.onError = { [weak self] m in self?.message(m) }
        c.onSaved = { [weak self] t in
            if r.taskId == nil { self?.viewController?.select(t.id) }
            onSaved?(t)
        }
        c.onClose = { [weak self, weak c] in
            guard let self, self.editor === c else { return }
            self.editor = nil
            self.onEditorChange?()
        }
        editor = c
        Task { await c.start() }
        onEditorChange?()
        onRaiseEditor?()
    }

    /// The editor's Reload: the server's task with my fields, given to the
    /// window anew.
    public func reloadEditor() async {
        guard let e = editor else { return }
        await e.reload()
        editorSerial += 1
        onEditorChange?()
    }

    // MARK: New Task from elsewhere (tasks_links.go, board_tasks.go)

    /// Runs `body` with the task lists once the source has read them (at
    /// once when it has, or failed to: the editor then says what is
    /// missing); a second call while they load replaces the first.
    public func withTaskLists(_ body: @escaping @MainActor ([TaskList]) -> Void) {
        let snap = source.snapshot
        if snap.phase != .loading {
            body(snap.lists)
            return
        }
        pendingLists = body
    }

    private func runPendingLists() {
        guard let body = pendingLists, source.snapshot.phase != .loading else { return }
        pendingLists = nil
        body(source.snapshot.lists)
    }

    /// New Task with `form`: nothing is stored before Save.
    public func openForm(_ form: Tasks.Form, onSaved: (@MainActor (TaskItem) -> Void)? = nil) {
        openEditor(Tasks.EditorRequest(form: form), onSaved: onSaved)
    }

    /// File ▸ New Task (⌃⌘N): over the Tasks view (`inTasks`) the form of
    /// its scope, as + and n; elsewhere an empty one in the default list,
    /// without a date from a scope the user does not see.
    public func newTask(inTasks: Bool) {
        withTaskLists { [weak self] lists in
            guard let self else { return }
            if inTasks {
                self.view.newTask()
                return
            }
            let writable = Tasks.writableLists(lists)
            let byDefault = Tasks.defaultList(lists).flatMap { Tasks.listOf(writable, $0) }
            self.openForm(Tasks.newForm((byDefault ?? writable.first)?.id))
        }
    }

    /// Create Task… of a message: the subject is the title, selected, and
    /// the message a removable link.
    public func createTaskFromMessage(_ ref: MessageRef, subject: String) {
        withTaskLists { [weak self] lists in
            self?.openForm(Tasks.fromMessage(subject: subject, ref: ref, lists: lists))
        }
    }

    /// Add to Tasks… of a board case's to-do `item`; false when it is not
    /// offered.
    @discardableResult
    public func addTask(fromCase c: Board.Case, annotated: Bool, item: Int) -> Bool {
        guard Tasks.caseItemMark(c, annotated: annotated, item: item).offered else { return false }
        withTaskLists { [weak self] lists in
            if let f = Tasks.fromCaseItem(c, annotated: annotated, item: item, lists: lists) {
                self?.openForm(f)
            }
        }
        return true
    }

    /// To Tasks… of a board case's deadline; false when it is not offered.
    @discardableResult
    public func addTask(fromDueOf c: Board.Case, annotated: Bool) -> Bool {
        guard Tasks.caseDueMark(c, annotated: annotated).offered else { return false }
        let env = options.env
        withTaskLists { [weak self] lists in
            if let f = Tasks.fromCaseDue(c, annotated: annotated, lists: lists, env: env) {
                self?.openForm(f)
            }
        }
        return true
    }

    // MARK: Reveal

    /// The Tasks view asked for from outside the Calendar (the board's
    /// Today block, the assistant's card, a reminder): the window turns to
    /// it, `scope` (nil: the one on show) with `task` selected.
    public func reveal(scope: Tasks.Scope?, task: TaskID?) {
        guard !stopped else { return }
        onShowInCalendar?()
        if let scope {
            view.setScope(scope)
            clearSearch()
        }
        show()
        if let task { view.select(task) }
    }

    /// "Show in Tasks" of a proposal card: the list the tasks went to with
    /// the first added selected; false while none was added.
    @discardableResult
    public func reveal(proposal p: TaskProposal) -> Bool {
        guard let r = Tasks.proposalReveal(p) else { return false }
        reveal(scope: r.scope, task: r.task)
        return true
    }

    /// A click on a board case's mark In Tasks (In Tasks, done): the task
    /// in the Open (Done) group; false when the mark names no task.
    @discardableResult
    public func reveal(caseMark m: Tasks.CaseMark) -> Bool {
        guard let r = Tasks.caseMarkReveal(m) else { return false }
        reveal(scope: r.scope, task: r.task)
        return true
    }

    /// A click on the board's block of today's tasks.
    public func revealToday(_ task: TaskID?) {
        reveal(scope: Tasks.todayScope, task: task)
    }

    // MARK: Keys

    /// A key of the Calendar with the tasks: ⌘⌃5 shows the Tasks view
    /// anywhere in the Calendar; while it shows, its keys go to its
    /// controller, ⌘⌃1–4 leave it for another view, Escape closes its
    /// detail, nothing else of the calendar's keys runs there. `taken`:
    /// the key was used; `handled`: the tasks decided (no calendar key).
    public func handleKey(_ p: Cal.Press, inText: Bool = false) -> (taken: Bool, handled: Bool) {
        if Tasks.keyFor(p, Tasks.KeyContext(inCalendar: true, inText: inText)) == .tasksView {
            show()
            return (true, true)
        }
        guard shown else { return (false, false) }
        if p.primary && (p.shift || p.control), let r = p.rune, let n = r.wholeNumberValue, (1...4).contains(n) {
            hide()
            onSetCalendarView?(Cal.views[n - 1])
            return (true, true)
        }
        if p.special == .escape {
            if detail != nil {
                closeDetail()
                return (true, true)
            }
            return (false, true)
        }
        if !search.isEmpty {
            // The results: their actions come from the window's selection.
            return (false, true)
        }
        return (view.handleKey(p, inText: inText), true)
    }

    // MARK: Reminders (tasks_prefs.go)

    /// What a reminder's notification was answered with.
    public enum AlertAction: Sendable, Equatable {
        /// The click: the task's detail in the Tasks view.
        case open
        /// Done.
        case done
        /// Snooze a Day.
        case snooze
    }

    /// A reminder's notification answered: the click shows the task's
    /// detail (dismissed), Done completes it (dismissed), Snooze a Day
    /// snoozes it.
    public func alertActivated(_ alert: TaskAlertID, task: TaskID, action: AlertAction) async {
        switch action {
        case .open:
            try? await source.dismissAlert(TaskDismissAlertParams(alertId: alert))
            onShowInCalendar?()
            show()
            openDetail(task)
        case .done:
            try? await source.dismissAlert(TaskDismissAlertParams(alertId: alert))
            guard let t = try? await source.task(task, reload: true), Tasks.canToggle(t), !Tasks.isClosed(t) else { return }
            _ = try? await source.complete(t, done: true, reportsError: false)
        case .snooze:
            try? await source.snoozeAlert(TaskSnoozeAlertParams(alertId: alert, minutes: Tasks.snoozeMinutes))
        }
    }

    /// The minute ticked: the view's day may have changed.
    public func tick() {
        viewController?.rebuildSections()
        onDetailChange?()
    }
}

/// The board's block of today's tasks on the Today page (Omarchy
/// board_tasks.go todayTasks, `Tasks.blockOf`): task.list of the Today
/// group over the window's source, kept current; a row and the heading's
/// button go to `TasksPageController.revealToday`.
@MainActor
public final class TaskTodayStripController {
    public let source: any TaskDataSource
    public let options: TasksOptions
    public var onChange: (@MainActor () -> Void)?

    /// The block; nil while it is not shown (no task, still loading).
    public private(set) var block: Tasks.Block?
    private var token: TaskObserverToken?
    private var loading = false

    public init(source: any TaskDataSource, options: TasksOptions) {
        self.source = source
        self.options = options
    }

    var isIdle: Bool { !loading }

    public func start() {
        guard token == nil else { return }
        token = source.observe { [weak self] c in
            switch c {
            case .snapshot, .tasks, .task: self?.update()
            default: break
            }
        }
        update()
    }

    public func stop() {
        token?.cancel()
        token = nil
    }

    private static let query = TaskListParams(group: .today)

    /// The heading as the board draws it, in capitals.
    public var heading: String { block.map { $0.title.uppercased() } ?? "" }

    private func update() {
        if let hit = source.cachedTasks(Self.query) {
            show(hit)
            return
        }
        guard !loading else { return }
        loading = true
        Task {
            defer { loading = false }
            guard let ts = try? await source.tasks(Self.query), token != nil else { return }
            show(ts)
        }
    }

    private func show(_ ts: [TaskItem]) {
        let b = Tasks.blockOf(ts, lists: source.snapshot.lists, now: options.now(), env: options.env)
        guard b != block else { return }
        block = b
        onChange?()
    }
}
