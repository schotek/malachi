// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// keys.go: the Tasks view's keys as data (W1): single keys work only
// outside text fields and never search by typing (n, e, d and m stay
// keys); the view's own key is Primary+Control+5 beside the calendar's
// Primary+Control+1–4 (⌘⌃5 on macOS), with the modifier rules of
// `Cal.Press`. The week's and the month's task line take Space and Return
// too (W2).

extension Tasks {
    /// Whether typing in the Tasks view starts a search: no.
    public static let typeToSearch = false

    /// What a key of the Tasks view does.
    public enum KeyAction: Int, Sendable, CaseIterable {
        /// Shows the Tasks view (Primary+Control+5, Calendar mode).
        case tasksView
        /// New Task (n).
        case new
        /// Checks or unchecks the selected task (Space).
        case toggle
        /// The selected task's detail (Return).
        case detail
        /// The editor of the selected task (e).
        case edit
        /// The editor at the selected task's Due field (d).
        case due
        /// Deletes the selected task after its question (Delete).
        case delete
        /// Shows the selected task's message in Mail (m).
        case showInMail
        /// Move among the rows (↑ k, ↓ j).
        case selectPrevious, selectNext
        /// Closes the detail, else leaves the quick-add field.
        case escape
    }

    /// A shortcut of the Tasks view.
    public struct Key: Sendable, Equatable {
        public var action: KeyAction
        /// Lower case, or nil with `special`.
        public var rune: Character?
        public var special: Cal.Special = .none
        public var primary = false
        public var control = false
        /// Not while the keyboard is in a text field.
        public var outsideText = false
        /// Needs a selected task.
        public var selection = false
        /// The shortcut's text; `hint` the key bar's short one ("" none).
        public var title = ""
        public var hint = ""
    }

    /// The Tasks view's shortcuts in the shortcuts window's order.
    public static var keys: [Key] {
        [
            Key(action: .new, rune: "n", outsideText: true, title: newTask, hint: L10n.C("key hint", "new")),
            Key(action: .toggle, rune: " ", outsideText: true, selection: true, title: L10n.T("Mark Task Done or Not Done"),
                hint: L10n.C("key hint", "done")),
            Key(action: .detail, special: .return, outsideText: true, selection: true, title: L10n.T("Show Task Details"),
                hint: L10n.C("key hint", "detail")),
            Key(action: .edit, rune: "e", outsideText: true, selection: true, title: editTask, hint: L10n.C("key hint", "edit")),
            Key(action: .due, rune: "d", outsideText: true, selection: true, title: L10n.T("Change Due Date"),
                hint: L10n.C("key hint", "due date")),
            Key(action: .delete, special: .delete, outsideText: true, selection: true, title: L10n.T("Delete Task"),
                hint: L10n.C("key hint", "delete")),
            Key(action: .showInMail, rune: "m", outsideText: true, selection: true, title: showInMail,
                hint: L10n.C("key hint", "in Mail")),
            Key(action: .tasksView, rune: "5", primary: true, control: true, title: viewTitle, hint: L10n.C("key hint", "this view")),
            Key(action: .selectPrevious, special: .up, outsideText: true, title: L10n.T("Select Previous Task")),
            Key(action: .selectPrevious, rune: "k", outsideText: true, title: L10n.T("Select Previous Task")),
            Key(action: .selectNext, special: .down, outsideText: true, title: L10n.T("Select Next Task")),
            Key(action: .selectNext, rune: "j", outsideText: true, title: L10n.T("Select Next Task")),
            Key(action: .escape, special: .escape),
        ]
    }

    /// The key bar's name of a key: the letter, "Space", "Enter",
    /// "Delete", "Ctrl+Shift+5" (the macOS views write their own symbols).
    public static func keyLabel(_ k: Key) -> String {
        if k.rune == " " {
            return L10n.C("key", "Space")
        }
        switch k.special {
        case .return: return L10n.C("key", "Enter")
        case .delete: return L10n.C("key", "Delete")
        case .escape: return "Esc"
        default: break
        }
        let r = k.rune.map(String.init) ?? ""
        if k.primary && k.control {
            return "Ctrl+Shift+" + r
        }
        return r
    }

    /// The state a key acts in.
    public struct KeyContext: Sendable, Equatable {
        /// The Tasks view is shown (else only `.tasksView` works, in
        /// Calendar mode).
        public var inTasks = false
        /// The main window is in Calendar mode.
        public var inCalendar = false
        public var inText = false
        public var selected = false

        public init(inTasks: Bool = false, inCalendar: Bool = false, inText: Bool = false, selected: Bool = false) {
            self.inTasks = inTasks
            self.inCalendar = inCalendar
            self.inText = inText
            self.selected = selected
        }
    }

    /// The action of a press in `ctx`; nil when the key is not the Tasks
    /// view's there.
    public static func keyFor(_ p: Cal.Press, _ ctx: KeyContext) -> KeyAction? {
        let r = p.rune
        if let r, r.isASCII, r.isUppercase {
            return nil
        }
        for k in keys where matches(p, k, r) {
            if k.action == .tasksView {
                return ctx.inCalendar ? k.action : nil
            }
            if !ctx.inTasks || k.outsideText && ctx.inText || k.selection && !ctx.selected {
                return nil
            }
            return k.action
        }
        return nil
    }

    /// `Cal.Press`'s rule: on Linux and Windows Shift stands for Control; a
    /// single key takes no modifier.
    static func matches(_ p: Cal.Press, _ k: Key, _ r: Character?) -> Bool {
        guard k.rune == r, k.special == p.special, k.primary == p.primary else { return false }
        if p.shiftModifier {
            return !p.alt && !p.control && k.control == p.shift
        }
        return !p.shift && !p.alt && k.control == p.control
    }

    /// One hint of the key bar: "key what".
    public struct KeyHint: Sendable, Equatable {
        public var key: String
        public var text: String
    }

    /// The key bar's hints.
    public static var keyHints: [KeyHint] {
        keys.filter { !$0.hint.isEmpty }.map { KeyHint(key: keyLabel($0), text: $0.hint) }
    }
}
