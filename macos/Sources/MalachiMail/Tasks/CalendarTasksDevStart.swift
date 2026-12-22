// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// DEVELOPMENT AID for the calendar's side of the tasks (`MALACHI_START`
/// steps, only from an isolated instance): `calendar-task-line` clicks the
/// first line of tasks of the Week, Day or Month on show and prints what
/// opened; `prefs-calendar-tasks` opens Settings → Calendar scrolled to
/// the tasks' sections and prints their frames and rows (`LAYOUT: shot
/// prefs-calendar-tasks window <n>`). Nothing is saved.
@MainActor
enum DevelopmentCalendarTasks {
    private static func print(_ line: String) {
        FileHandle.standardError.write(Data((line + "\n").utf8))
    }

    static func step(_ step: String, in main: MainWindowController) -> Bool {
        switch step {
        case "calendar-task-line": taskLine(main)
        case "prefs-calendar-tasks": prefs(main)
        default: return false
        }
        return true
    }

    private static func lines(_ v: NSView) -> [CalendarTaskLineView] {
        var out: [CalendarTaskLineView] = []
        func walk(_ v: NSView) {
            if let l = v as? CalendarTaskLineView, !l.isHiddenOrHasHiddenAncestor {
                out.append(l)
            }
            v.subviews.forEach(walk)
        }
        walk(v)
        return out
    }

    private static func taskLine(_ main: MainWindowController) {
        let shown = lines(main.calendarPage.content.view)
        print("LAYOUT: calendar-task-line lines \(shown.count) tasks-in-calendar \(main.state.settings.tasksInCalendar)")
        for l in shown {
            let f = l.convert(l.bounds, to: nil)
            print("LAYOUT: calendar-task-line '\(l.line.text)' more '\(l.line.more)' task \(l.line.row?.id.rawValue ?? "-")"
                + " frame \(NSStringFromRect(f)) tooltip '\(l.toolTip ?? "")'")
        }
        guard let first = shown.first else { return }
        _ = first.accessibilityPerformPress()
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.8) {
            MainActor.assumeIsolated {
                let detail = main.tasksExtras.detail
                print("LAYOUT: calendar-task-line opened detail \(detail?.popover.isShown ?? false)"
                    + " tasks view \(main.tasksPageShown)")
                print("LAYOUT: shot calendar-task-line window \(main.window?.windowNumber ?? 0)")
                DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) {
                    MainActor.assumeIsolated {
                        main.tasksExtras.page?.closeDetail()
                    }
                }
            }
        }
    }

    private static func prefs(_ main: MainWindowController) {
        let prefs = Integration.showPreferences(main.state)
        prefs.select(.calendar)
        guard let w = prefs.window else {
            print("LAYOUT: prefs-calendar-tasks no Settings window")
            return
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.2) {
            MainActor.assumeIsolated {
                let pane = prefs.calendarPane
                guard let part = pane.tasks else {
                    print("LAYOUT: prefs-calendar-tasks no tasks part")
                    return
                }
                part.host.scrollToVisible(part.host.bounds)
                @MainActor func frame(_ v: NSView) -> String {
                    guard let content = w.contentView else { return "?" }
                    return NSStringFromRect(v.convert(v.bounds, to: content))
                }
                print("LAYOUT: prefs-calendar-tasks part (\(frame(part.host))) sections \(part.sectionViews.count)"
                    + " groups \(part.controller.groups.count)")
                for s in part.sectionViews {
                    let titles = texts(s.view)
                    print("LAYOUT: prefs-calendar-tasks section '\(s.name)' (\(frame(s.view))) texts \(titles)")
                }
                print("LAYOUT: prefs-calendar-tasks display texts \(texts(part.host.arrangedSubviews.first ?? part.host))")
                print("LAYOUT: shot prefs-calendar-tasks window \(w.windowNumber)")
                DispatchQueue.main.asyncAfter(deadline: .now() + 4.0) {
                    MainActor.assumeIsolated {
                        w.close()
                    }
                }
            }
        }
    }

    private static func texts(_ v: NSView) -> [String] {
        var out: [String] = []
        func walk(_ v: NSView) {
            if v.isHidden { return }
            if let t = v as? NSTextField, !t.stringValue.isEmpty {
                out.append(t.stringValue)
            } else if let b = v as? NSButton, !b.title.isEmpty {
                out.append("[\(b.title)]")
            } else if let s = v as? NSSwitch {
                out.append(s.state == .on ? "(on)" : "(off)")
            } else if let b = v as? NSButton, b.cell?.className.contains("Button") ?? false {
                out.append(b.state == .on ? "[x]" : "[ ]")
            }
            v.subviews.forEach(walk)
        }
        walk(v)
        return out
    }
}
