// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

// The Board's ways into the tasks (docs/plans/tasks.md U11, U16, W4; the
// Omarchy client's omarchy/gobridge/board_tasks.go is the reference):
// beside each to-do the assistant noted on a case, Add to Tasks… until the
// user made a task of it, then the mark In Tasks (or In Tasks, done);
// beside the deadline To Tasks… next to Add to Calendar…, the same in the
// case's menu (Add Deadline to Tasks…). Each opens New Task prefilled over
// the window's tasks (`TasksPageController.addTask`); the source links the
// case (board.linkTask) after Save and the next board.get carries the
// mark. A click on a mark shows its task in the Tasks view, in the Open
// group (Done for a done task; `Tasks.caseMarkReveal`), as GTK and Windows
// do (Omarchy shows only text).

extension BoardActions {
    private var annotated: Bool { controller.source.snapshot.annotated }

    /// The detail's to-dos (`Board.Detail.tasks`) with their marks.
    func taskItems(_ d: Board.Detail) -> [Tasks.CaseTaskItem] {
        Tasks.caseTaskItems(d.tasks, case: boardCase(d.id), annotated: annotated, canOpen: tasksPage != nil)
    }

    /// The mark of the case's deadline.
    func dueTaskMark(_ id: Board.CaseID) -> Tasks.CaseMark {
        boardCase(id).map { Tasks.caseDueMark($0, annotated: annotated) } ?? Tasks.CaseMark()
    }

    /// The mark of the case's to-do `item` (an index into the
    /// annotation's tasks, `Tasks.CaseTaskItem.item`).
    func itemTaskMark(_ id: Board.CaseID, item: Int) -> Tasks.CaseMark {
        boardCase(id).map { Tasks.caseItemMark($0, annotated: annotated, item: item) } ?? Tasks.CaseMark()
    }

    /// A mark In Tasks can be clicked: the window has its tasks.
    var canShowCaseTask: Bool { tasksPage != nil }

    /// A click on a mark In Tasks (In Tasks, done): the window in the
    /// Tasks view with the task selected (`TasksPageController.reveal(caseMark:)`).
    func showCaseTask(_ m: Tasks.CaseMark) {
        guard m.task != nil, let page = tasksPage?() else { return }
        page.reveal(caseMark: m)
    }

    /// To Tasks… is offered at the case's deadline.
    func canAddDueTask(_ id: Board.CaseID) -> Bool {
        tasksPage != nil && dueTaskMark(id).offered
    }

    /// To Tasks… of the case's deadline: New Task filled from it.
    func addTaskFromDue(_ id: Board.CaseID) {
        guard canAddDueTask(id), let c = boardCase(id), let page = tasksPage?() else { return }
        page.addTask(fromDueOf: c, annotated: annotated)
    }

    /// Add to Tasks… of the case's to-do `item` (an index into the
    /// annotation's tasks, `Tasks.CaseTaskItem.item`).
    func addTaskFromItem(_ id: Board.CaseID, item: Int) {
        guard let c = boardCase(id), let page = tasksPage?() else { return }
        page.addTask(fromCase: c, annotated: annotated, item: item)
    }
}

/// The views of the tasks' marks on the Board.
@MainActor
enum BoardTaskMark {
    /// "✓ In Tasks" in green, as the deadline's In Calendar.
    static func view(_ text: String) -> NSView {
        let mark = NSTextField(labelWithString: text)
        mark.font = Typo.caption
        mark.textColor = .systemGreen
        mark.isSelectable = false
        let check = NSImageView(image: Icon.symbol("checkmark.circle", size: .small, description: nil))
        check.contentTintColor = .systemGreen
        let row = NSStackView(views: [check, mark])
        row.spacing = 3
        row.setAccessibilityElement(true)
        row.setAccessibilityRole(.staticText)
        row.setAccessibilityLabel(text)
        return row
    }

    /// The same mark as a link to its task (`BoardActions.showCaseTask`):
    /// borderless as the detail's other inline actions, in green.
    static func button(_ text: String, target: AnyObject, action: Selector) -> NSButton {
        let b = NSButton(title: text, target: target, action: action)
        b.isBordered = false
        b.bezelStyle = .inline
        b.setButtonType(.momentaryChange)
        b.font = Typo.caption
        b.contentTintColor = .systemGreen
        b.image = Icon.symbol("checkmark.circle", size: .small, description: nil)
        b.imagePosition = .imageLeading
        b.toolTip = Tasks.viewTitle
        b.setAccessibilityLabel(text)
        return b
    }
}
