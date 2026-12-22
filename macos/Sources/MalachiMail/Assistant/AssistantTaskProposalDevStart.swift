// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// DEVELOPMENT AID (MALACHI_START step `task-proposal`): the assistant
/// panel's card of proposed tasks alone in a window as wide as the panel,
/// over a made-up proposal (a task with a due date and its quote, an
/// important one without a date), dumped pending, with another list
/// chosen, after an accept (one added, one failed), while adding, done
/// and gone. Nothing is asked of the daemon; Edit… and Show in Tasks only
/// print what they would open.
@MainActor
enum DevelopmentTaskProposal {
    private static var kept: (NSWindow, AssistantTaskProposalView, TaskProposalStore)?

    static func run(state: AppState, print: @escaping @MainActor (String) -> Void) {
        let store = TaskProposalStore(client: state.client)
        var p = TaskProposal(id: "tp_dev", listId: "tl_work", note: "From the school's mail about the preparatory course.", items: [
            TaskProposalItem(
                task: TaskInput(title: "Send the application form", due: TaskDue(date: CalendarDay("2026-12-18"))),
                quote: "Please send us the signed application form by Friday 18 December."),
            TaskProposalItem(task: TaskInput(title: "Pay the course fee", importance: .high)),
        ])
        store.developmentSet("tp_dev", p)
        let lists = [
            TaskList(id: "tl_work", accountId: "acc_work", kind: .graph, name: "Work"),
            TaskList(id: "tl_home", kind: .local, name: "Home"),
        ]
        let hooks = AssistantTaskProposalView.Hooks(
            lists: { lists },
            edit: { form, _ in print("DEV: task-proposal edit '\(form.title)' list \(form.listId?.rawValue ?? "-")") },
            show: { p in
                let r = Tasks.proposalReveal(p)
                print("DEV: task-proposal show \(String(describing: r?.scope)) task \(r?.task.rawValue ?? "-")")
            })
        let card = AssistantTaskProposalView(.taskProposal("tp_dev"), store: store, hooks: hooks)
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 360, height: 600), styleMask: [.titled, .resizable],
            backing: .buffered, defer: false)
        window.isReleasedWhenClosed = false
        let content = NSView()
        window.contentView = content
        content.addSubview(card)
        NSLayoutConstraint.activate([
            card.leadingAnchor.constraint(equalTo: content.leadingAnchor, constant: 12),
            card.trailingAnchor.constraint(equalTo: content.trailingAnchor, constant: -12),
            card.topAnchor.constraint(equalTo: content.topAnchor, constant: 12),
        ])
        kept = (window, card, store)
        window.orderFront(nil)
        measure("pending", window, card, print)

        store.setList("tp_dev", "tl_home")
        measure("home chosen", window, card, print)
        if let edit = find(card, { ($0 as? NSButton)?.action == NSSelectorFromString("editItem:") }) as? NSButton {
            edit.performClick(nil)
        }

        p.listId = "tl_home"
        p.items[0].state = .created
        p.items[0].taskId = "t_dev"
        p.items[1].state = .failed
        p.items[1].error = EventProposalError(code: .offline)
        store.developmentSet("tp_dev", p)
        measure("accepted", window, card, print)

        p.items[1].state = .creating
        store.developmentSet("tp_dev", p)
        measure("adding", window, card, print)

        p.items[1].state = .edited
        store.developmentSet("tp_dev", p)
        measure("done", window, card, print)
        if let show = find(card, { ($0 as? NSButton)?.action == NSSelectorFromString("show:") }) as? NSButton {
            show.performClick(nil)
        }

        store.developmentSet("tp_dev", nil, phase: .missing)
        measure("gone", window, card, print)
        window.close()
        kept = nil
    }

    private static func find(_ v: NSView, _ match: (NSView) -> Bool) -> NSView? {
        if match(v) { return v }
        for sub in v.subviews {
            if let f = find(sub, match) { return f }
        }
        return nil
    }

    private static func measure(_ what: String, _ window: NSWindow, _ card: NSView, _ print: (String) -> Void) {
        window.contentView?.layoutSubtreeIfNeeded()
        var line = "LAYOUT: task-proposal \(what): card \(NSStringFromRect(card.frame))"
        func walk(_ v: NSView) {
            for sub in v.subviews where !sub.isHidden {
                let r = sub.convert(sub.bounds, to: card)
                if let b = sub as? NSPopUpButton {
                    line += "\n    popup '\(b.titleOfSelectedItem ?? "")' of \(b.numberOfItems) enabled \(b.isEnabled) \(NSStringFromRect(r))"
                } else if let b = sub as? NSButton {
                    line += "\n    button '\(b.title)' enabled \(b.isEnabled) \(NSStringFromRect(r))"
                } else if let f = sub as? NSTextField {
                    let text = f.stringValue.replacingOccurrences(of: "\n", with: " | ")
                    line += "\n    text '\(text.prefix(90))' \(NSStringFromRect(r))"
                } else if sub is NSProgressIndicator {
                    line += "\n    spinner \(NSStringFromRect(r))"
                } else {
                    walk(sub)
                }
            }
        }
        walk(card)
        print(line)
    }
}
