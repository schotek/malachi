// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/tasksctl/options.go: what the tasks' controllers
// (the Tasks view, a task's detail, the New Task / Edit Task window and
// the tasks' part of Preferences → Calendar) are made with, and the
// sentence of a refused write. Pure: a view reads the controllers'
// models, calls their methods and answers their hooks (`onChange`,
// `onQuestion`, `onError`, …). Questions are asked the Swift calendar's
// way: `Cal.Question` answered by an async `Cal.Answer`.

import Foundation

extension Tasks {
    /// A sentence a controller wants shown (a toast or a banner); `reload`
    /// offers the button that shows the server's task (a conflict).
    public struct Message: Sendable, Equatable {
        public var text: String
        public var reload = false

        public init(text: String, reload: Bool = false) {
            self.text = text
            self.reload = reload
        }
    }

    /// What the Tasks view asks the client to open in the editor.
    public struct EditorRequest: Sendable, Equatable {
        /// The task to edit; nil for a new task with `form`.
        public var taskId: TaskID?
        public var form: Form
        /// The field the editor opens at (`.due` for the key d).
        public var focus: FieldLabel

        public init(taskId: TaskID? = nil, form: Form = Form(listId: nil), focus: FieldLabel = .title) {
            self.taskId = taskId
            self.form = form
            self.focus = focus
        }
    }
}

/// The tasks' controllers' options (Go `tasksctl.Options`).
public struct TasksOptions {
    public var env: Tasks.Env
    public var now: @MainActor () -> Date
    /// The locale's first day (This Week).
    public var weekStart: Cal.Weekday
    /// The two display settings of Preferences (W5), kept by the client
    /// (`Settings.tasksInCalendar`, `tasksHideDoneDays`); nil getters mean
    /// the defaults.
    public var tasksInCalendar: (@MainActor () -> Bool)?
    public var setTasksInCalendar: (@MainActor (Bool) -> Void)?
    public var hideDoneDays: (@MainActor () -> Int)?
    public var setHideDoneDays: (@MainActor (Int) -> Void)?

    public init(
        env: Tasks.Env = Cal.Env(zone: .current, locale: .current), now: @escaping @MainActor () -> Date = { Date() },
        weekStart: Cal.Weekday = .monday, tasksInCalendar: (@MainActor () -> Bool)? = nil,
        setTasksInCalendar: (@MainActor (Bool) -> Void)? = nil, hideDoneDays: (@MainActor () -> Int)? = nil,
        setHideDoneDays: (@MainActor (Int) -> Void)? = nil
    ) {
        self.env = env
        self.now = now
        self.weekStart = weekStart
        self.tasksInCalendar = tasksInCalendar
        self.setTasksInCalendar = setTasksInCalendar
        self.hideDoneDays = hideDoneDays
        self.setHideDoneDays = setHideDoneDays
    }

    /// Both display settings through the application's `Settings`.
    @MainActor
    public mutating func use(_ settings: Settings) {
        tasksInCalendar = { settings.tasksInCalendar }
        setTasksInCalendar = { settings.tasksInCalendar = $0 }
        hideDoneDays = { settings.tasksHideDoneDays }
        setHideDoneDays = { settings.tasksHideDoneDays = $0 }
    }

    /// The "hide done tasks" setting.
    @MainActor var hideDone: Int { hideDoneDays?() ?? Tasks.defaultHideDoneDays }

    /// The "tasks in week and month" setting.
    @MainActor var inCalendar: Bool { tasksInCalendar?() ?? Tasks.defaultTasksInCalendar }

    /// A refused write's sentence: the tasks' own, the preview's, else the
    /// generic one naming the Tasks view ("" for no error).
    public func errorMessage(_ error: (any Error)?) -> String {
        guard let error else { return "" }
        if let e = error as? Cal.SourceError, e == .preview {
            return Tasks.previewOnly
        }
        if let e = error as? RPCError, let t = Tasks.errorText(e) {
            return t
        }
        return rpcErrorText(Tasks.viewTitle, error)
    }

    /// `error` as a `Tasks.Message`, with `reload` for a conflict.
    func message(_ error: (any Error)?) -> Tasks.Message {
        Tasks.Message(text: errorMessage(error), reload: (error as? RPCError)?.code == .taskConflict)
    }
}
