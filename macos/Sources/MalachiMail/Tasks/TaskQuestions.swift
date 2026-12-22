// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The tasks' questions (`Cal.Question`) as sheets, in the event editor's
/// and the event detail's button orders: a Delete leads with Cancel (the
/// Return default, Escape too) and its confirmation destructive; the
/// editor's close leads with Save, then Cancel (Escape), Discard
/// destructive.
@MainActor
enum TaskQuestions {
    /// Delete Task's question.
    static func askDelete(_ q: Cal.Question, on window: NSWindow?) async -> Cal.Answer {
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = q.heading
        alert.informativeText = q.body
        let cancel = alert.addButton(withTitle: Cal.cancel)
        cancel.keyEquivalent = "\r"
        let confirm = alert.addButton(withTitle: mn(q.confirm))
        confirm.hasDestructiveAction = true
        confirm.keyEquivalent = ""
        if !q.alternative.isEmpty {
            alert.addButton(withTitle: mn(q.alternative)).keyEquivalent = ""
        }
        switch await run(alert, on: window, escape: cancel) {
        case .alertSecondButtonReturn: return .confirm
        case .alertThirdButtonReturn: return .alternative
        default: return .cancel
        }
    }

    /// The editor's Save / Discard / Cancel.
    static func askSave(_ q: Cal.Question, on window: NSWindow?) async -> Cal.Answer {
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = q.heading
        alert.informativeText = q.body
        alert.addButton(withTitle: mn(q.confirm)).keyEquivalent = "\r"
        let cancel = alert.addButton(withTitle: Cal.cancel)
        cancel.keyEquivalent = ""
        if !q.alternative.isEmpty {
            let alternative = alert.addButton(withTitle: mn(q.alternative))
            alternative.hasDestructiveAction = true
            alternative.keyEquivalent = ""
        }
        switch await run(alert, on: window, escape: cancel) {
        case .alertFirstButtonReturn: return .confirm
        case .alertThirdButtonReturn: return .alternative
        default: return .cancel
        }
    }

    /// A sheet on `window` (application-modal without one); Escape clicks
    /// `escape` (AppKit gives it only to a button titled "Cancel" in
    /// English).
    private static func run(_ alert: NSAlert, on window: NSWindow?, escape button: NSButton) async
        -> NSApplication.ModalResponse
    {
        let panel = alert.window
        let monitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak panel, weak button] event in
            let consumed = MainActor.assumeIsolated {
                guard let panel, let button, event.window === panel, event.keyCode == 53,
                      event.modifierFlags.intersection(.deviceIndependentFlagsMask).subtracting(.function).isEmpty
                else { return false }
                button.performClick(nil)
                return true
            }
            return consumed ? nil : event
        }
        defer {
            if let monitor {
                NSEvent.removeMonitor(monitor)
            }
        }
        if let window, window.isVisible, window.attachedSheet == nil {
            return await alert.beginSheetModal(for: window)
        }
        return alert.runModal()
    }
}
