// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// DEVELOPMENT AID for the tasks' entry points of Mail and the Board
/// (`MALACHI_START`, only from an isolated instance, as every step):
/// `create-task` opens New Task prefilled from an invented message (as
/// Create Task… does) and prints the editor's lines and the Message menu's
/// item; `board-tasks` (after `board:list`, with MALACHI_BOARD_SAMPLES=1)
/// selects the first case with the assistant's to-dos and prints their
/// marks and the detail's Add to Tasks… / To Tasks… buttons;
/// `board-tasks-today` (after `board:today`) prints the block of today's
/// tasks. Nothing is saved: `create-task` closes its window unasked at
/// the next step's start.
@MainActor
enum DevelopmentTaskLinks {
    private static func print(_ line: String) {
        FileHandle.standardError.write(Data((line + "\n").utf8))
    }

    private static func r(_ v: NSView) -> String {
        let f = v.convert(v.bounds, to: nil)
        return String(format: "(%.0f,%.0f %.0fx%.0f)", f.minX, f.minY, f.width, f.height)
    }

    static func step(_ step: String, in main: MainWindowController) -> Bool {
        switch step {
        case "create-task": createTask(main)
        case "board-tasks": boardTasks(main)
        case "board-tasks-today": today(main)
        default: return false
        }
        return true
    }

    private static func walk(_ v: NSView, _ fn: (NSView) -> Void) {
        fn(v)
        v.subviews.forEach { walk($0, fn) }
    }

    // MARK: create-task

    private static func createTask(_ main: MainWindowController) {
        main.tasksExtras.editor?.closeUnasked()
        let item = NSApp.mainMenu?.items.lazy.compactMap(\.submenu).flatMap(\.items).first { $0.action == Action.createTask }
        print("LAYOUT: create-task menu item '\(item?.title ?? "none")' main window answers \(main.responds(to: Action.createTask))"
            + " selection offers \(main.taskMessage != nil)")
        let ref = MessageRef(accountId: AccountID(rawValue: "acc_dev"), messageId: MessageID(rawValue: "msg_dev"))
        main.tasksPage.createTaskFromMessage(ref, subject: "Re: Quarterly report for the board")
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) {
            guard let wc = main.tasksExtras.editor else {
                print("LAYOUT: create-task no window")
                return
            }
            for l in wc.developmentLines {
                print("LAYOUT: create-task \(l)")
            }
            print("LAYOUT: shot create-task window \(wc.window?.windowNumber ?? 0)")
        }
    }

    // MARK: board-tasks

    private static func boardTasks(_ main: MainWindowController) {
        let board = main.board
        let annotated = board.source.snapshot.annotated
        let cases = board.source.snapshot.cases
        guard let c = cases.first(where: { !(Board.taskItems($0, annotated: annotated) ?? []).isEmpty }) else {
            print("LAYOUT: board-tasks no case with to-dos (annotated \(annotated), \(cases.count) cases)")
            return
        }
        board.select(c.id)
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) {
            let actions = main.boardActions
            if let d = board.view.detail {
                for (i, it) in actions.taskItems(d).enumerated() {
                    print("LAYOUT: board-tasks item \(i) '\(it.text)' index \(it.item.map(String.init) ?? "-")"
                        + " offered \(it.offered) mark '\(it.inTasks)'")
                }
                print("LAYOUT: board-tasks due offered \(actions.canAddDueTask(d.id)) mark '\(Tasks.markText(actions.dueTaskMark(d.id)))'")
            }
            if let content = main.window?.contentView {
                walk(content) { v in
                    if let b = v as? NSButton, [Tasks.addToTasks, Tasks.deadlineToTasks].contains(b.title), !b.isHiddenOrHasHiddenAncestor {
                        print("LAYOUT: board-tasks button '\(b.title)' tag \(b.tag) \(r(b))")
                    }
                }
            }
            print("LAYOUT: shot board-tasks window \(main.window?.windowNumber ?? 0)")
        }
    }

    // MARK: board-tasks-today

    private static func today(_ main: MainWindowController) {
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) {
            guard let content = main.window?.contentView else { return }
            var found = false
            walk(content) { v in
                if let block = v as? BoardTodayTasksBlock {
                    found = true
                    print("LAYOUT: board-tasks-today block \(r(block)) shown \(block.isShown) height \(block.preferredHeight)"
                        + " \(block.developmentLine)")
                }
                if let strip = v as? BoardTodayCalendarStrip {
                    print("LAYOUT: board-tasks-today strip \(r(strip)) shown \(strip.isShown) calendar \(strip.calendarShown)"
                        + " height \(strip.preferredHeight)")
                }
            }
            if !found {
                print("LAYOUT: board-tasks-today no block (not on Today?)")
            }
            print("LAYOUT: shot board-tasks-today window \(main.window?.windowNumber ?? 0)")
        }
    }
}
