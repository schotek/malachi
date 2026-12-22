// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksctl/editor.go: the New Task / Edit Task window
// (W3, right) — the form and what the user changed in it, Save
// (task.create and then board.linkTask for a task made from a case;
// task.update with only the changed fields), a conflict that Reload
// resolves by taking the server's task and putting the user's changed
// fields back over it, and the question when the window closes with
// changes. The Omarchy client's editor has no Delete; neither has this.

import Foundation

@MainActor
public final class TaskEditorController {
    public let source: any TaskDataSource
    public let options: TasksOptions
    /// The task being edited; nil for New Task.
    public let taskId: TaskID?

    public var onChange: (@MainActor () -> Void)?
    /// The close question (Save, Discard, Cancel); nil answers Cancel.
    public var onQuestion: (@MainActor (Cal.Question) async -> Cal.Answer)?
    public var onError: (@MainActor (Tasks.Message) -> Void)?
    /// The saved task; `onClose` closes the window.
    public var onSaved: (@MainActor (TaskItem) -> Void)?
    public var onClose: (@MainActor () -> Void)?

    public private(set) var task: TaskItem?
    private var orig: Tasks.Form
    /// The form now.
    public private(set) var form: Tasks.Form
    /// The fields the user changed (the list is none of them).
    private var changed: Tasks.Changed = []
    public private(set) var saving = false
    /// A Save refused because the task changed elsewhere; Reload resolves
    /// it.
    public private(set) var conflict = false
    private var loadError: (any Error)?
    public private(set) var closed = false

    /// New Task with `form` (`Tasks.newForm`, `fromMessage`, …).
    public init(source: any TaskDataSource, options: TasksOptions, form: Tasks.Form) {
        self.source = source
        self.options = options
        taskId = nil
        orig = form
        self.form = form
    }

    /// Edit Task of `id`; `start()` loads it.
    public init(source: any TaskDataSource, options: TasksOptions, taskId: TaskID) {
        self.source = source
        self.options = options
        self.taskId = taskId
        orig = Tasks.newForm(nil)
        form = orig
    }

    /// Loads the task being edited (nothing for a new one).
    public func start() async {
        guard let id = taskId else { return }
        // A cached task without its notes (from a list) is not enough.
        if let t = source.cachedTask(id), !(t.notes ?? "").isEmpty || !t.hasNotes {
            take(t)
            notify()
        }
        do {
            let t = try await source.task(id, reload: true)
            guard !closed else { return }
            if changed.isEmpty {
                take(t)
            } else {
                task = t
            }
            notify()
        } catch {
            guard !closed else { return }
            loadError = error
            notify()
        }
    }

    /// `t` is the task being edited, its form the original.
    private func take(_ t: TaskItem) {
        task = t
        orig = Tasks.formOf(t, now: options.now(), env: options.env)
        form = orig
    }

    private func notify() {
        if !closed { onChange?() }
    }

    /// Edit Task (else New Task).
    public var editing: Bool { taskId != nil }

    /// The window's title.
    public var title: String { editing ? Tasks.editTask : Tasks.newTask }

    /// The form can be shown (a task being edited arrived).
    public var ready: Bool { !editing || task != nil }

    /// The load's error ("" none).
    public var loadFailed: String { options.errorMessage(loadError) }

    /// The List field's choices.
    public var lists: [TaskList] { Tasks.listChoices(form, lists: source.snapshot.lists, editing: editing) }

    /// The Remind field's choices with their texts.
    public var reminderChoices: [(choice: Tasks.ReminderChoice, title: String)] {
        Tasks.reminderChoices(form).map { ($0, Tasks.reminderChoiceTitle($0, form: form, now: options.now(), env: options.env)) }
    }

    /// The list keeps a due time (else the time field is off).
    public var keepsTime: Bool {
        guard let id = form.listId, let l = source.snapshot.list(id) else { return true }
        return Tasks.keepsTime(l)
    }

    /// The read-only Repeat field and its note ("" none).
    public var repeatField: (text: String, note: String) {
        guard let t = task else { return (Tasks.noRepeat, "") }
        return (Tasks.repeatText(t, now: options.now(), env: options.env), t.recurrence != nil ? Tasks.repeatFieldNote : "")
    }

    /// The Due field's text.
    public var dueText: String { Tasks.dueFieldText(form, env: options.env) }

    private func edit(_ f: Tasks.Changed, _ change: (inout Tasks.Form) -> Void) {
        guard !saving else { return }
        change(&form)
        changed.formUnion(f)
        notify()
    }

    public func setTitle(_ s: String) { edit(.title) { $0.title = s } }

    /// Chooses the list of a new task; a list without due times drops the
    /// time.
    public func setList(_ id: TaskListID) {
        guard !editing else { return }
        let drops = source.snapshot.list(id).map { !Tasks.keepsTime($0) } ?? false
        edit([]) { f in
            f.listId = id
            if drops { f.setDueTime("") }
        }
    }

    /// The due date ("" none).
    public func setDueDate(_ d: CalendarDay) { edit([.due, .reminder]) { $0.setDueDate(d) } }

    /// The due time ("" the day).
    public func setDueTime(_ t: String) { edit([.due, .reminder]) { $0.setDueTime(t) } }

    public func setReminder(_ r: Tasks.ReminderChoice) { edit(.reminder) { $0.reminder = r } }

    public func setImportance(_ i: TaskImportance) { edit(.importance) { $0.importance = i } }

    public func setNotes(_ s: String) { edit(.notes) { $0.notes = s } }

    /// The ✕ of "From message".
    public func removeMessage() { edit(.message) { $0.removeMessage() } }

    /// Save would send changes.
    public var dirty: Bool {
        guard editing else { return !changed.isEmpty }
        return task != nil && !Tasks.emptyPatch(form.patch(orig, now: options.now(), env: options.env))
    }

    /// What Save refuses, as sentences.
    public var problems: [String] { Tasks.validate(form, lists: validLists).map(Tasks.problemText) }

    /// The lists the form may name: an edited task's own list counts as
    /// writable unless the task is read only.
    private var validLists: [TaskList] {
        let lists = source.snapshot.lists
        guard editing, let t = task, !t.readOnly else { return lists }
        return lists.map { l in
            var l = l
            if l.id == t.listId { l.readOnly = false }
            return l
        }
    }

    /// Save works.
    public var canSave: Bool {
        ready && !saving && !conflict && Tasks.validate(form, lists: validLists).isEmpty && !(editing && task?.readOnly == true)
    }

    /// Saves (⌘↩) and closes the window after a successful save; false
    /// when nothing was saved.
    @discardableResult
    public func save() async -> Bool {
        guard await saveKeepingOpen() else { return false }
        closeWindow()
        return true
    }

    private func saveKeepingOpen() async -> Bool {
        guard canSave else { return false }
        let now = options.now()
        if let id = taskId, let t = task {
            let patch = form.patch(orig, now: now, env: options.env)
            if Tasks.emptyPatch(patch) { return true }
            saving = true
            notify()
            do {
                let saved = try await source.update(TaskUpdateParams(taskId: id, version: t.version, task: patch))
                return finished(saved)
            } catch {
                return failed(error)
            }
        }
        saving = true
        notify()
        let f = form
        do {
            let saved = try await source.create(
                TaskCreateParams(listId: f.listId, task: f.input(now: now, env: options.env), message: f.message))
            if var p = f.boardCase {
                p.taskId = saved.id
                do {
                    try await source.linkCase(p)
                } catch {
                    onError?(options.message(error))
                }
            }
            return finished(saved)
        } catch {
            return failed(error)
        }
    }

    private func finished(_ t: TaskItem) -> Bool {
        saving = false
        onSaved?(t)
        changed = []
        if editing { take(t) }
        return true
    }

    private func failed(_ error: any Error) -> Bool {
        saving = false
        if (error as? RPCError)?.code == .taskConflict {
            conflict = true
        }
        onError?(options.message(error))
        notify()
        return false
    }

    /// Resolves a conflict: the server's task, with the fields the user
    /// changed put back over it; Save then sends them against its version.
    public func reload() async {
        guard let id = taskId else { return }
        if let server = source.cachedTask(id) {
            reload(from: server)
            return
        }
        do {
            reload(from: try await source.task(id, reload: true))
        } catch {
            onError?(options.message(error))
        }
    }

    private func reload(from server: TaskItem) {
        let mine = form
        task = server
        orig = Tasks.formOf(server, now: options.now(), env: options.env)
        form = Tasks.merge(server: orig, mine: mine, changed: changed)
        conflict = false
        notify()
    }

    /// Escape or the window's close button: with changes it asks Save,
    /// Discard or Cancel. True when the window goes.
    @discardableResult
    public func close() async -> Bool {
        if saving { return false }
        guard dirty, let onQuestion else {
            closeWindow()
            return true
        }
        switch await onQuestion(Tasks.closeQuestion(editing: editing)) {
        case .confirm:
            guard canSave, await saveKeepingOpen() else { return false }
            closeWindow()
            return true
        case .alternative:
            closeWindow()
            return true
        case .cancel:
            return false
        }
    }

    private func closeWindow() {
        guard !closed else { return }
        closed = true
        onClose?()
    }
}
