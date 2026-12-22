// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksctl/detail.go: a task's detail (W3, left) —
// task.get with the notes and the link, kept current while it is open,
// closed when the task is gone. `keyHints` is the Omarchy bridge's
// (omarchy/gobridge/tasks_detail.go taskDetailState): the key bar shows
// only the keys that work on this task.

import Foundation

@MainActor
public final class TaskDetailController {
    public let source: any TaskDataSource
    public let options: TasksOptions
    public let taskId: TaskID

    public var onChange: (@MainActor () -> Void)?
    /// The task is gone (deleted here or elsewhere): the detail closes.
    public var onClose: (@MainActor () -> Void)?
    public var onQuestion: (@MainActor (Cal.Question) async -> Cal.Answer)?
    public var onError: (@MainActor (Tasks.Message) -> Void)?
    public var onOpenEditor: (@MainActor (Tasks.EditorRequest) -> Void)?
    public var onShowMessage: (@MainActor (MessageRef) -> Void)?

    public private(set) var task: TaskItem?
    private var failure: (any Error)?
    private var token: TaskObserverToken?
    public private(set) var closed = false
    private var loading = 0

    public init(source: any TaskDataSource, options: TasksOptions, taskId: TaskID) {
        self.source = source
        self.options = options
        self.taskId = taskId
    }

    var isIdle: Bool { loading == 0 }

    /// Loads the task and follows its changes.
    public func start() {
        guard token == nil, !closed else { return }
        task = source.cachedTask(taskId)
        token = source.observe { [weak self] c in
            guard let self else { return }
            switch c {
            case .task(let id) where id == self.taskId:
                if let t = self.source.cachedTask(self.taskId) {
                    self.task = t
                    self.notify()
                }
            case .tasks:
                self.load()
            default:
                break
            }
        }
        load()
    }

    private func load() {
        loading += 1
        Task {
            defer { loading -= 1 }
            do {
                let t = try await source.task(taskId, reload: true)
                guard !closed else { return }
                task = t
                failure = nil
                notify()
            } catch {
                guard !closed else { return }
                if (error as? RPCError)?.code == .taskNotFound {
                    close()
                    return
                }
                failure = error
                notify()
            }
        }
    }

    /// Stops following the task and tells `onClose`.
    public func close() {
        guard !closed else { return }
        closed = true
        token?.cancel()
        token = nil
        onClose?()
    }

    private func notify() {
        if !closed { onChange?() }
    }

    /// The detail's content; nil before the task arrived.
    public var detail: Tasks.Detail? {
        task.map { Tasks.detailOf($0, lists: source.snapshot.lists, now: options.now(), env: options.env) }
    }

    /// The load's error ("" none).
    public var failed: String { options.errorMessage(failure) }

    /// The key bar's hints of the keys that work on this task (Omarchy
    /// tasks_detail.go): Space, e, m and Delete as the detail allows them.
    public var keyHints: [Tasks.KeyHint] {
        guard let d = detail else { return [] }
        return Tasks.keys.compactMap { k in
            let ok: Bool
            switch k.action {
            case .toggle: ok = d.canToggle
            case .edit: ok = d.canEdit
            case .showInMail: ok = d.canShowInMail
            case .delete: ok = d.canDelete
            default: ok = false
            }
            return ok ? Tasks.KeyHint(key: Tasks.keyLabel(k), text: k.hint) : nil
        }
    }

    /// The check box (Space).
    public func toggle() async {
        guard let t = task, Tasks.canToggle(t) else { return }
        do {
            var nt = try await source.complete(t, done: !Tasks.isClosed(t), reportsError: false)
            guard !closed else { return }
            if (nt.notes ?? "").isEmpty && (nt.links ?? []).isEmpty, let keep = task {
                nt.notes = keep.notes
                nt.links = keep.links
            }
            task = nt
            notify()
        } catch {
            onError?(Tasks.Message(text: Tasks.toggleFailed(error as? RPCError), reload: (error as? RPCError)?.code == .taskConflict))
            notify()
        }
    }

    /// Opens the editor (e).
    public func edit() {
        guard let t = task, Tasks.canEdit(t) else { return }
        onOpenEditor?(Tasks.EditorRequest(taskId: taskId, focus: .title))
    }

    /// Shows the message the task was made from (m).
    public func showInMail() {
        guard let l = task?.link, let m = l.messageId, !m.rawValue.isEmpty, let a = l.accountId else { return }
        onShowMessage?(MessageRef(accountId: a, messageId: m))
    }

    /// Asks and deletes the task; the detail closes after.
    public func delete() async {
        guard let t = task, Tasks.canDelete(t) else { return }
        if await TasksController.deleteTask(t, source: source, options: options, ask: onQuestion, fail: onError) {
            close()
        }
    }
}
