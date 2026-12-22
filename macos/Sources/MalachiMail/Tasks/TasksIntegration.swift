// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

// The tasks of the macOS client (docs/plans/tasks.md; the Omarchy client,
// omarchy/gobridge/tasks*.go and its QML, is the reference). One task
// source per main window, made on the first ask, and its views: the Tasks
// view in the Calendar page (Tasks/TasksViewController, the sidebar's
// group TaskSidebarRows, the toolbar TasksToolbar), a task's detail
// (TaskDetailPopover) and the New Task / Edit Task window
// (TaskEditorWindowController), all thin over MalachiCore's `Tasks`,
// `TaskDataSource` and `TasksPageController`.
//
// The Tasks view is the Calendar mode with the page showing the tasks:
// `Board.Mode` has no value of its own for it. The mode switches have a
// Tasks segment after Calendar (`ModeSwitch.tasksIndex`), View ▸ Tasks
// (⌘⌃5) shows it, Calendar (its segment, ⌘3) goes back to the calendar's
// last view. Whether it shows is kept across restarts in the gschema key
// calendar-tasks-view (`Settings.calendarTasksView`), as the other clients
// keep it.
//
// HOOKS FOR THE OTHER PARTS (Mail and Board entry points, the assistant's
// proposal card, the calendar's task lines, Preferences and reminders):
//
//   state.tasks                          `AppTasks`: `samples`, the windows'
//                                        sources; the hub's tasks
//                                        notifications reach every source
//                                        first, then `state.notifications
//                                        .addTasks { … }` handlers (alerts,
//                                        proposalChanged)
//   state.taskSource(for: wc)            the window's `TaskDataSource`
//   wc.tasksPage                         the window's `TasksPageController`
//                                        (made and its source started on
//                                        the first ask): `openForm`,
//                                        `createTaskFromMessage(_:subject:)`,
//                                        `addTask(fromCase:annotated:item:)`,
//                                        `addTask(fromDueOf:annotated:)`,
//                                        `reveal(proposal:)`, `revealToday`,
//                                        `rangeTaskDays`/`weekLines`/
//                                        `monthLine` with
//                                        `onCalendarLinesChange` (unset here:
//                                        the calendar's lines set it),
//                                        `alertActivated` (reminders)
//   wc.openTaskEditor(form:onSaved:)     New Task with a prefilled
//                                        `Tasks.Form` (nothing is stored
//                                        before Save); the window comes up
//   wc.openTaskEditor(_ r:onSaved:)      New Task or Edit Task
//                                        (`Tasks.EditorRequest`)
//   wc.revealTasks(scope:task:)          the main window in the Tasks view
//                                        at `scope` (nil keeps it) with
//                                        `task` selected
//   wc.openTaskDetail(_ id:anchor:)      a task's detail beside `anchor`
//                                        (nil: its row, else the content)
//   wc.showTasks() / wc.hideTasks()      the Tasks view, or the calendar's
//   wc.tasksPageShown                    the Tasks view is on screen
//   wc.showTaskMessage(_ ref:)           Show in Mail of a task's message

/// The application's tasks: one source per main window (the daemon's over
/// the application's client, or the samples with MALACHI_TASKS_SAMPLES=1 or
/// MALACHI_CALENDAR_SAMPLES=1, whose writes are imitated), and the routing
/// of the tasks' notifications: every one reaches each window's source
/// (`handle(_:)`); notify.accountsChanged and the connection reach the
/// daemon's sources. A source not started yet ignores them.
@MainActor
final class AppTasks {
    /// MALACHI_TASKS_SAMPLES=1, or MALACHI_CALENDAR_SAMPLES=1 (read once).
    let samples = ProcessInfo.processInfo.environment[Tasks.samplesEnv] == "1"
        || InMemoryCalendarSource.samplesRequested
    private let client: RPCClient
    private struct Entry {
        weak var window: NSWindowController?
        let source: any TaskDataSource
    }
    private var entries: [ObjectIdentifier: Entry] = [:]
    private var tokens: [NotificationHub.Token] = []

    init(client: RPCClient, hub: NotificationHub) {
        self.client = client
        tokens = [
            hub.addTasks { [weak self] n in
                self?.sources.forEach { $0.handle(n) }
            },
            hub.addAccountsChanged { [weak self] in
                self?.daemonSources.forEach { $0.accountsChanged() }
            },
            hub.addConnectionState { [weak self] s in
                let connected: Bool
                switch s {
                case .connected, .infoFailed: connected = true
                case .connecting, .protocolMismatch, .otherDaemon, .unavailable, .stopping: connected = false
                }
                self?.daemonSources.forEach { $0.connectionChanged(connected: connected) }
            },
        ]
        NotificationCenter.default.addObserver(
            forName: NSApplication.willTerminateNotification, object: nil, queue: .main
        ) { [weak self] _ in
            MainActor.assumeIsolated {
                self?.daemonSources.forEach { $0.stop() }
            }
        }
    }

    /// The task source of `window`, made on the first ask (not started:
    /// `start(_:)`).
    func source(for window: NSWindowController) -> any TaskDataSource {
        let key = ObjectIdentifier(window)
        if let e = entries[key], e.window != nil {
            return e.source
        }
        entries = entries.filter { $0.value.window != nil }
        let source: any TaskDataSource
        if samples {
            let s = InMemoryTaskSource.samples(now: Date())
            s.emulatesWrites = true
            source = s
        } else {
            source = DaemonTaskSource(client: client)
        }
        entries[key] = Entry(window: window, source: source)
        return source
    }

    /// Starts a daemon's source (the samples need nothing).
    func start(_ source: any TaskDataSource) {
        (source as? DaemonTaskSource)?.start()
    }

    private var sources: [any TaskDataSource] {
        entries.values.filter { $0.window != nil }.map(\.source)
    }

    private var daemonSources: [DaemonTaskSource] {
        sources.compactMap { $0 as? DaemonTaskSource }
    }
}

extension AppState {
    /// The task source of a main window (`MainWindowController.tasksPage`
    /// is made over it).
    func taskSource(for window: NSWindowController) -> any TaskDataSource {
        tasks.source(for: window)
    }
}

/// What the Tasks view keeps beside the window controller.
@MainActor
final class TasksWindowExtras {
    var page: TasksPageController?
    var toolbar: TasksToolbar?
    var detail: TaskDetailPopover?
    var editor: TaskEditorWindowController?
    /// The Tasks view is in the Calendar page as last applied.
    var applied = false
    /// ⌘⌃5, ⌘⌃1–4 and ⌘F of the Tasks view (`installTasksKeys`).
    var keyMonitor: Any?
    /// The minute's tick while the Tasks view shows.
    var tick: Timer?
    /// Where the next detail points (`openTaskDetail(_:anchor:)`).
    weak var pendingAnchor: NSView?
}

extension MainWindowController {
    /// The window's tasks, made (and their source started) on the first ask.
    var tasksPage: TasksPageController {
        if let p = tasksExtras.page {
            return p
        }
        let source = state.taskSource(for: self)
        state.tasks.start(source)
        var options = TasksOptions(env: calendarController.env, weekStart: calendarController.weekStart)
        options.use(state.settings)
        let p = TasksPageController(source: source, options: options, settings: state.settings)
        tasksExtras.page = p
        p.onChange = { [weak self] in self?.tasksDidChange() }
        p.onDetailChange = { [weak self] in self?.taskDetailChanged() }
        p.onEditorChange = { [weak self] in self?.taskEditorChanged() }
        p.onRaiseEditor = { [weak self] in self?.tasksExtras.editor?.present() }
        p.onQuestion = { [weak self] q in
            guard let self else { return .cancel }
            self.tasksExtras.detail?.holdOpen(true)
            defer { self.tasksExtras.detail?.holdOpen(false) }
            return await TaskQuestions.askDelete(q, on: self.window)
        }
        p.onMessage = { [weak self] m in self?.toasts.show(m.text) }
        p.onShowMessage = { [weak self] ref in self?.showTaskMessage(ref) }
        p.onSignIn = { [weak self] account in self?.tasksSignIn(account) }
        p.onShowInCalendar = { [weak self] in
            guard let self else { return }
            self.window?.makeKeyAndOrderFront(nil)
            if self.mode != .calendar {
                self.setMode(.calendar)
            }
        }
        p.onSetCalendarView = { [weak self] v in
            self?.calendarController.setView(v)
        }
        return p
    }

    /// The Tasks view is on screen (the Calendar mode with its Tasks view).
    var tasksPageShown: Bool {
        mode == .calendar && (tasksExtras.page?.shown ?? false)
    }

    /// The Tasks view's toolbar, made on first use.
    var tasksToolbar: TasksToolbar {
        if let t = tasksExtras.toolbar {
            return t
        }
        let t = TasksToolbar(page: tasksPage, showsAssistant: state.assistant.panelShown)
        t.onAssistant = { [weak self] in self?.toggleCalendarAssistant() }
        tasksExtras.toolbar = t
        return t
    }

    // MARK: Showing

    /// The Tasks view (its segment, View ▸ Tasks, ⌘⌃5): the window turns to
    /// the Calendar with it.
    func showTasks() {
        let p = tasksPage
        if mode != .calendar {
            // The page comes in with the view already chosen.
            p.show()
            setMode(.calendar)
            return
        }
        p.show()
    }

    /// The calendar's last view instead of the Tasks view.
    func hideTasks() {
        tasksExtras.page?.hide()
    }

    /// The Calendar page came into the window (`showCalendar`): the tasks'
    /// group in its sidebar and the Tasks view as the user left it.
    func enterTasks() {
        let page = calendarPage
        if page.tasks == nil {
            page.tasks = tasksPage
            page.sidebar.onTasksScope = { [weak self] scope in self?.showTasksScope(scope) }
        }
        tasksExtras.applied = !tasksPageShown
        applyTasks()
    }

    /// The window leaves the Calendar: the detail closes, the tick stops.
    func leaveTasks() {
        tasksExtras.page?.closeDetail()
        tasksExtras.tick?.invalidate()
        tasksExtras.tick = nil
        tasksExtras.applied = false
    }

    /// A group or a list of the sidebar: the Tasks view with it.
    private func showTasksScope(_ scope: Tasks.Scope) {
        let p = tasksPage
        p.clearSearch()
        p.view.setScope(scope)
        showTasks()
    }

    /// The Tasks view in or out of the page, as the page controller says.
    private func applyTasks() {
        guard mode == .calendar, let window else { return }
        let want = tasksPageShown
        guard want != tasksExtras.applied else { return }
        tasksExtras.applied = want
        calendarPage.setTasks(shown: want)
        installCalendarToolbar()
        if want {
            tasksToolbar.update()
            focusTasks()
            startTasksTick()
        } else {
            tasksExtras.tick?.invalidate()
            tasksExtras.tick = nil
            let content = calendarPage.contentContainer.content?.view ?? calendarPage.contentContainer.view
            window.makeFirstResponder(content.acceptsFirstResponder ? content : nil)
        }
        syncModeSwitches()
        applyTitle()
        refreshTouchBar()
    }

    /// The list takes the keyboard.
    func focusTasks() {
        calendarPage.tasksContent.takeKeyboard()
    }

    private func startTasksTick() {
        guard tasksExtras.tick == nil else { return }
        tasksExtras.tick = Timer.scheduledTimer(withTimeInterval: 60, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated {
                self?.tasksExtras.page?.tick()
            }
        }
    }

    /// After every change of the page controller.
    private func tasksDidChange() {
        guard tasksExtras.page != nil else { return }
        applyTasks()
        guard mode == .calendar, let page = calendarExtras.page else { return }
        page.sidebar.update()
        if tasksPageShown {
            page.tasksContent.update()
            tasksExtras.toolbar?.update()
            applyTitle()
        }
    }

    /// Reveals the Tasks view at `scope` (nil keeps it) with `task` selected.
    func revealTasks(scope: Tasks.Scope?, task: TaskID?) {
        tasksPage.reveal(scope: scope, task: task)
    }

    // MARK: The editor

    /// New Task with `form`, prefilled (Create Task… of a message, Add to
    /// Tasks… of a case, the assistant's Edit…): nothing is stored before
    /// Save; `onSaved` hears the created task.
    func openTaskEditor(form: Tasks.Form, onSaved: (@MainActor (TaskItem) -> Void)? = nil) {
        tasksPage.openForm(form, onSaved: onSaved)
    }

    /// New Task (no `taskId`) or Edit Task.
    func openTaskEditor(_ r: Tasks.EditorRequest, onSaved: (@MainActor (TaskItem) -> Void)? = nil) {
        tasksPage.openEditor(r, onSaved: onSaved)
    }

    /// The page's editor changed: its window comes, follows or goes.
    private func taskEditorChanged() {
        guard let p = tasksExtras.page else { return }
        guard let c = p.editor else {
            tasksExtras.editor?.closeUnasked()
            tasksExtras.editor = nil
            return
        }
        if let wc = tasksExtras.editor, wc.controller === c {
            wc.refresh()
            return
        }
        tasksExtras.editor?.closeUnasked()
        let wc = TaskEditorWindowController(controller: c, page: p)
        tasksExtras.editor = wc
        if let main = window {
            wc.window?.setFrameTopLeftPoint(NSPoint(x: main.frame.midX - TaskEditorWindowController.defaultSize.width / 2,
                                                    y: main.frame.maxY - 80))
        } else {
            wc.window?.center()
        }
        wc.refresh()
        wc.present()
    }

    // MARK: The detail

    /// A task's detail beside `anchor` (nil: its row in the Tasks view,
    /// else the content's middle).
    func openTaskDetail(_ id: TaskID, anchor: NSView? = nil) {
        tasksExtras.pendingAnchor = anchor
        tasksPage.openDetail(id)
    }

    /// The page's detail changed: the popover comes, follows or goes.
    private func taskDetailChanged() {
        guard let p = tasksExtras.page else { return }
        guard let c = p.detail else {
            tasksExtras.detail?.close()
            tasksExtras.detail = nil
            return
        }
        if let d = tasksExtras.detail, d.controller === c, d.popover.isShown {
            d.update()
            return
        }
        tasksExtras.detail?.close()
        let anchor = tasksExtras.pendingAnchor
            ?? (tasksPageShown ? calendarPage.tasksContent.rowView(for: c.taskId) : nil)
        tasksExtras.pendingAnchor = nil
        let view: NSView
        let rect: NSRect
        if let anchor, anchor.window === window {
            view = anchor
            // Beside the row's title, not at the end of a row as wide as
            // the window.
            rect = anchor is TaskRowView
                ? NSRect(x: 0, y: 0, width: min(anchor.bounds.width, 440), height: anchor.bounds.height)
                : anchor.bounds
        } else if mode == .calendar {
            view = calendarPage.contentContainer.view
            rect = NSRect(x: view.bounds.midX - 1, y: view.bounds.midY - 1, width: 2, height: 2)
        } else {
            p.closeDetail()
            return
        }
        let d = TaskDetailPopover(controller: c) { [weak self] url in
            guard let self else { return }
            (self.messageActions as? any MessageActionDelegate)?.openLink(url, links: [], from: self.window)
        }
        d.onClosed = { [weak self, weak c] in
            guard let self, let c, self.tasksExtras.page?.detail === c else { return }
            self.tasksExtras.detail = nil
            self.tasksExtras.page?.closeDetail()
        }
        tasksExtras.detail = d
        d.show(relativeTo: rect, of: view)
    }

    // MARK: Show in Mail and Allow Tasks…

    /// Show in Mail of a task's message: Mail with the message revealed
    /// (as an invitation's Show in Mail).
    func showTaskMessage(_ ref: MessageRef) {
        tasksExtras.detail?.close()
        showInvitationInMail(ref)
    }

    /// Allow Tasks… of a consent banner: the re-sign-in with the tasks'
    /// scope, its page in the browser; the daemon completes the sign-in
    /// and its notifications load the tasks again.
    private func tasksSignIn(_ account: AccountID) {
        guard let sync = (content.statusBar as? StatusBarViewController)?.sync else { return }
        let client = state.client
        Task { [weak self] in
            switch await sync.requestSignInURL(client: client, accountId: account, fallbackURL: nil, tasks: true) {
            case .open(let url):
                openInBrowser(url) { [weak self] text in self?.toasts.show(text) }
            case .failed(let text):
                self?.toasts.show(text)
            }
        }
    }

    // MARK: Keys

    /// ⌘⌃5 anywhere in the window shows the Tasks view (by the physical
    /// key, as ⌘1–3); while it shows, ⌘⌃1–4 leave it for a calendar view
    /// and ⌘F gives the keyboard to its search field (the rest of its keys
    /// are the list's). Only for this window, without a sheet or a modal
    /// window up.
    func installTasksKeys() -> Any? {
        NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
            let consumed = MainActor.assumeIsolated {
                self?.handleTasksKey(event) ?? false
            }
            return consumed ? nil : event
        }
    }

    /// The digit of a number-row key code, layout-independent.
    private static func digit(_ code: UInt16) -> Character? {
        switch code {
        case 0x12: "1"
        case 0x13: "2"
        case 0x14: "3"
        case 0x15: "4"
        case 0x17: "5"
        default: nil
        }
    }

    private func handleTasksKey(_ event: NSEvent) -> Bool {
        guard let window, event.window === window, window.attachedSheet == nil, NSApp.modalWindow == nil else {
            return false
        }
        let mods = event.modifierFlags.intersection([.command, .shift, .option, .control])
        if mods == [.command, .control], let d = Self.digit(event.keyCode) {
            if d == "5" {
                showTasks()
                return true
            }
            guard tasksPageShown else { return false }
            let r = tasksPage.handleKey(Cal.Press(rune: d, primary: true, control: true))
            return r.taken
        }
        if tasksPageShown, mods == .command, event.charactersIgnoringModifiers == "f" {
            tasksToolbar.focusSearch()
            return true
        }
        return false
    }
}
