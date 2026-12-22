// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// DEVELOPMENT AID for the tasks' `MALACHI_START` steps (only from an
/// isolated instance, as every step): `tasks` shows the Calendar's Tasks
/// view, `task-detail` its first row's detail, `task-editor` an empty New
/// Task window, `task-editor:edit` Edit Task of the first task that can be
/// edited. Each prints `LAYOUT:` lines (and `LAYOUT: shot <step> window
/// <n>`); the general dump after the step adds the page's frames. Nothing
/// is saved: a step closes the windows the one before opened, unasked.
@MainActor
enum DevelopmentTasks {
    private static func print(_ line: String) {
        FileHandle.standardError.write(Data((line + "\n").utf8))
    }

    private static func r(_ v: NSView) -> String {
        let f = v.convert(v.bounds, to: nil)
        return String(format: "(%.0f,%.0f %.0fx%.0f)", f.minX, f.minY, f.width, f.height)
    }

    static func step(_ step: String, in main: MainWindowController) -> Bool {
        switch step {
        case "tasks": tasks(main)
        case "task-detail": detail(main)
        case "task-editor": editor(main, edit: false)
        case "task-editor:edit": editor(main, edit: true)
        default: return DevelopmentCalendarTasks.step(step, in: main)
        }
        return true
    }

    private static func closeOpened(_ main: MainWindowController) {
        main.tasksExtras.page?.closeDetail()
        main.tasksExtras.editor?.closeUnasked()
    }

    /// The Tasks view's own lines for the general dump.
    static func pageLayout(_ main: MainWindowController) -> [String] {
        let p = main.tasksPage
        var lines = [
            "LAYOUT: tasks title '\(main.window?.title ?? "")' subtitle '\(main.window?.subtitle ?? "")'"
                + " (Omarchy: \"Tasks\", \"Today · N tasks\") header '\(p.headerSubtitle)'",
            "LAYOUT: tasks scope \(p.view.scope.key) sections \(p.sections.map { "\($0.title)=\($0.rows.count)" }.joined(separator: ", "))"
                + " selected \(p.view.selected?.rawValue ?? "-") samples \(main.state.tasks.samples)",
            "LAYOUT: tasks switch index \(main.modeSwitchIndex) toolbar \(main.window?.toolbar?.identifier ?? "")",
        ]
        if let tb = main.tasksExtras.toolbar {
            let ids = tb.toolbar.items.map(\.itemIdentifier.rawValue).joined(separator: ", ")
            lines.append("LAYOUT: tasks toolbar items \(ids)")
            if let mode = tb.modeItem {
                lines.append("LAYOUT: tasks mode switch segments \(mode.subitems.count) selected \(mode.selectedIndex)")
            }
        }
        let side = main.calendarPage.sidebar.view
        var rows: [String] = []
        func walk(_ v: NSView) {
            if let g = v as? TaskGroupRowView {
                rows.append("group '\(g.title)' \(r(g)) selected \(g.selected)")
            } else if let l = v as? TaskListRowView {
                rows.append("list '\(l.title)' \(r(l)) selected \(l.selected)")
            } else if v is MiniMonthView, !v.isHiddenOrHasHiddenAncestor {
                rows.append("MINI MONTH SHOWN \(r(v))")
            }
            v.subviews.forEach(walk)
        }
        walk(side)
        lines += rows.map { "LAYOUT: tasks sidebar \($0)" }
        return lines
    }

    // MARK: tasks

    private static func tasks(_ main: MainWindowController) {
        closeOpened(main)
        main.showTasks()
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.8) {
            print("LAYOUT: tasks shown \(main.tasksPageShown) mode \(main.mode.nick)")
            for l in main.calendarPage.tasksContent.developmentFrames {
                print("LAYOUT:" + l)
            }
            print("LAYOUT: shot tasks window \(main.window?.windowNumber ?? 0)")
        }
    }

    // MARK: task-detail

    private static func detail(_ main: MainWindowController) {
        closeOpened(main)
        main.showTasks()
        let p = main.tasksPage
        guard let first = Tasks.rowOrder(p.sections).first else {
            print("LAYOUT: task-detail no task listed")
            return
        }
        p.view.select(first)
        main.openTaskDetail(first)
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) {
            guard let d = main.tasksExtras.detail, d.popover.isShown, let w = d.content.view.window else {
                print("LAYOUT: task-detail no popover (detail \(p.detail != nil))")
                return
            }
            print(String(format: "LAYOUT: task-detail window %ld frame %@ content %@ (Omarchy width 420)",
                         w.windowNumber, NSStringFromRect(w.frame), NSStringFromSize(d.popover.contentSize)))
            if let row = main.calendarPage.tasksContent.rowView(for: first) {
                print("LAYOUT: task-detail anchored to row \(r(row))")
            }
            for line in d.content.rowLines {
                print("LAYOUT: task-detail row \(line)")
            }
            print("LAYOUT: task-detail keys \(d.controller.keyHints.map { "\($0.key) \($0.text)" }.joined(separator: ", "))")
            print("LAYOUT: shot task-detail window \(main.window?.windowNumber ?? 0)")
        }
    }

    // MARK: task-editor

    private static func editor(_ main: MainWindowController, edit: Bool) {
        closeOpened(main)
        let p = main.tasksPage
        if edit {
            let all = p.sections.flatMap(\.rows)
            guard let row = all.first(where: { Tasks.canEdit($0.task) }) else {
                print("LAYOUT: task-editor:edit no task to edit (MALACHI_TASKS_SAMPLES=1)")
                return
            }
            main.openTaskEditor(Tasks.EditorRequest(taskId: row.id))
        } else {
            main.openTaskEditor(form: p.view.newForm())
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) {
            guard let wc = main.tasksExtras.editor else {
                print("LAYOUT: task-editor no window")
                return
            }
            let name = edit ? "task-editor:edit" : "task-editor"
            print("LAYOUT: \(name) (Omarchy 620x620, minimum 480x400)")
            for l in wc.developmentLines {
                print("LAYOUT: \(name) \(l)")
            }
            print("LAYOUT: shot \(name) window \(wc.window?.windowNumber ?? 0)")
        }
    }
}
