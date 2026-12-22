// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// A task's detail (W3, left; the Omarchy client's TaskDetail.qml, a card
/// beside the task's row as the event's detail): an `NSPopover`
/// (transient, 420 pt wide, at most 600 pt high) anchored to the row or the
/// line it was opened from, over the window's `TaskDetailController`
/// (`TasksPageController.detail`). One per window: the page has one detail
/// at a time.
///
/// It shows the check box with the title, why the task cannot be changed,
/// the rows List, Due, Remind, Repeat and Importance, the subtasks' count,
/// the notes as plain text with their http(s) links as buttons (each
/// through "Open this link?"), the message and the board case it came
/// from, and Edit Task, Show in Mail and Delete Task. The keys are
/// `Tasks.keys`' on this task: Space marks it done, Return and e edit, m
/// shows the message, ⌫ deletes after its question, Escape closes.
@MainActor
final class TaskDetailPopover: NSObject, NSPopoverDelegate {
    static let width: CGFloat = 420
    static let maxHeight: CGFloat = 600

    let popover = NSPopover()
    let controller: TaskDetailController
    let content: TaskDetailViewController
    /// The user closed the popover (a click elsewhere, Escape): the page's
    /// detail closes.
    var onClosed: (@MainActor () -> Void)?
    private var closing = false

    init(controller: TaskDetailController, openLink: @escaping @MainActor (String) -> Void) {
        self.controller = controller
        content = TaskDetailViewController(controller: controller)
        super.init()
        content.onLink = openLink
        content.onClose = { [weak self] in self?.popover.performClose(nil) }
        popover.behavior = .transient
        popover.animates = true
        popover.contentViewController = content
        popover.delegate = self
    }

    func show(relativeTo rect: NSRect, of view: NSView) {
        content.update()
        popover.contentSize = content.fittingSize
        popover.show(relativeTo: rect, of: view, preferredEdge: .maxX)
    }

    /// The controller changed.
    func update() {
        content.update()
        let size = content.fittingSize
        if popover.contentSize != size {
            popover.contentSize = size
        }
    }

    /// Closes it without telling `onClosed` (the page closed the detail).
    func close() {
        closing = true
        popover.close()
    }

    /// A question is up: the popover stays open meanwhile.
    func holdOpen(_ on: Bool) {
        popover.behavior = on ? .applicationDefined : .transient
        if !on, popover.isShown {
            content.takeKeyboard()
        }
    }

    func popoverDidShow(_ notification: Notification) {
        content.takeKeyboard()
    }

    func popoverDidClose(_ notification: Notification) {
        guard !closing else { return }
        closing = true
        onClosed?()
    }
}

/// The detail's content (Omarchy TaskDetail.qml), built from
/// `TaskDetailController.detail`; rebuilt only when it changes.
@MainActor
final class TaskDetailViewController: NSViewController {
    let controller: TaskDetailController
    var onLink: (@MainActor (String) -> Void)?
    var onClose: (@MainActor () -> Void)?

    private let stack = NSStackView()
    private var shown: Tasks.Detail??
    private var shownFailed: String?
    /// The labelled rows as built (the development hook).
    private(set) var rowLines: [String] = []

    init(controller: TaskDetailController) {
        self.controller = controller
        super.init(nibName: nil, bundle: nil)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    override func loadView() {
        let root = EventDetailRootView()
        root.onKey = { [weak self] e in self?.key(e) ?? false }
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 10
        stack.edgeInsets = NSEdgeInsets(top: 14, left: 14, bottom: 14, right: 14)
        stack.translatesAutoresizingMaskIntoConstraints = false
        let scroll = NSScrollView()
        scroll.drawsBackground = false
        scroll.hasVerticalScroller = true
        scroll.autohidesScrollers = true
        scroll.translatesAutoresizingMaskIntoConstraints = false
        let document = FlippedView()
        document.translatesAutoresizingMaskIntoConstraints = false
        document.addSubview(stack)
        scroll.documentView = document
        root.addSubview(scroll)
        NSLayoutConstraint.activate([
            root.widthAnchor.constraint(equalToConstant: TaskDetailPopover.width),
            scroll.topAnchor.constraint(equalTo: root.topAnchor),
            scroll.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            scroll.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            scroll.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            document.topAnchor.constraint(equalTo: scroll.contentView.topAnchor),
            document.leadingAnchor.constraint(equalTo: scroll.contentView.leadingAnchor),
            document.widthAnchor.constraint(equalTo: scroll.contentView.widthAnchor),
            stack.topAnchor.constraint(equalTo: document.topAnchor),
            stack.leadingAnchor.constraint(equalTo: document.leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: document.trailingAnchor),
            stack.bottomAnchor.constraint(equalTo: document.bottomAnchor),
        ])
        view = root
    }

    /// The popover's size: the content's height up to `maxHeight`.
    var fittingSize: NSSize {
        _ = view
        stack.layoutSubtreeIfNeeded()
        let h = min(TaskDetailPopover.maxHeight, max(80, stack.fittingSize.height))
        return NSSize(width: TaskDetailPopover.width, height: ceil(h))
    }

    func takeKeyboard() {
        view.window?.makeFirstResponder(view)
    }

    func update() {
        _ = view
        let d = controller.detail
        let failed = controller.failed
        guard shown != .some(d) || shownFailed != failed else { return }
        shown = .some(d)
        shownFailed = failed
        rebuild(d, failed: failed)
    }

    private func clear() {
        for v in stack.arrangedSubviews {
            stack.removeArrangedSubview(v)
            v.removeFromSuperview()
        }
        rowLines = []
    }

    private func add(_ v: NSView, fill: Bool = true) {
        stack.addArrangedSubview(v)
        if fill {
            v.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -28).isActive = true
        }
    }

    private func wrapping(_ text: String, font: NSFont = .systemFont(ofSize: NSFont.systemFontSize),
                          color: NSColor = .labelColor, selectable: Bool = false) -> NSTextField
    {
        let l = NSTextField(wrappingLabelWithString: "")
        l.stringValue = text
        l.font = font
        l.textColor = color
        l.isSelectable = selectable
        l.preferredMaxLayoutWidth = TaskDetailPopover.width - 28
        return l
    }

    private func rebuild(_ d: Tasks.Detail?, failed: String) {
        clear()
        guard let d else {
            // The task is on its way (or could not be read).
            add(wrapping(failed.isEmpty ? "…" : failed, color: failed.isEmpty ? .secondaryLabelColor : .systemRed))
            return
        }
        // The check, the title, and the way out.
        let check = NSButton(checkboxWithTitle: "", target: self, action: #selector(toggle))
        check.allowsMixedState = true
        check.state = d.cancelled ? .mixed : d.checked ? .on : .off
        check.isEnabled = d.canToggle
        check.setAccessibilityLabel(d.title)
        check.setContentCompressionResistancePriority(.required, for: .horizontal)
        let title = wrapping(d.title, font: .systemFont(ofSize: NSFont.systemFontSize + 3, weight: .semibold),
                             color: d.checked || d.cancelled ? .secondaryLabelColor : .labelColor, selectable: true)
        title.preferredMaxLayoutWidth = TaskDetailPopover.width - 90
        title.setContentHuggingPriority(.init(1), for: .horizontal)
        let close = NSButton(image: Icon.symbol("xmark", size: .small, description: L10n.T("Close")),
                             target: self, action: #selector(closeClicked))
        close.isBordered = false
        close.toolTip = L10n.T("Close")
        close.setContentCompressionResistancePriority(.required, for: .horizontal)
        let top = NSStackView(views: [check, title, close])
        top.orientation = .horizontal
        top.alignment = .firstBaseline
        top.spacing = 8
        add(top)

        if !d.readOnly.isEmpty {
            add(wrapping(d.readOnly, font: .systemFont(ofSize: NSFont.smallSystemFontSize), color: .secondaryLabelColor))
        }

        let grid = NSGridView(numberOfColumns: 2, rows: 0)
        grid.rowSpacing = 6
        grid.columnSpacing = 12
        for r in d.rows {
            let label = calendarLabel(.systemFont(ofSize: NSFont.systemFontSize), color: .secondaryLabelColor)
            label.stringValue = r.label
            label.alignment = .right
            let value = wrapping(r.value, color: r.warn ? .systemRed : .labelColor, selectable: true)
            value.preferredMaxLayoutWidth = TaskDetailPopover.width - 150
            var cell: NSView = value
            if !r.color.isEmpty {
                let line = NSStackView(views: [TaskDotView(color: CalendarColor.color(r.color), size: 9), value])
                line.orientation = .horizontal
                line.alignment = .centerY
                line.spacing = 6
                cell = line
            }
            grid.addRow(with: [label, cell])
            rowLines.append("\(r.label): \(r.value)")
        }
        grid.column(at: 0).xPlacement = .trailing
        grid.column(at: 0).width = 96
        grid.rowAlignment = .firstBaseline
        add(grid)

        if !d.subtasks.isEmpty {
            add(wrapping(d.subtasks, color: .secondaryLabelColor))
        }

        if !d.notes.isEmpty {
            add(wrapping(d.notesLabel, font: Typo.sidebarHeading, color: .secondaryLabelColor))
            add(wrapping(d.notes, selectable: true))
            for link in d.links {
                let b = NSButton(title: link, target: self, action: #selector(linkClicked(_:)))
                b.isBordered = false
                b.contentTintColor = .linkColor
                b.lineBreakMode = .byTruncatingMiddle
                b.alignment = .left
                b.toolTip = link
                b.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
                add(b)
            }
        }

        if let m = d.message {
            var lines = [wrapping(m.label, font: Typo.sidebarHeading, color: .secondaryLabelColor)]
            lines.append(wrapping(m.subject))
            if !m.line.isEmpty {
                lines.append(wrapping(m.line, color: .secondaryLabelColor))
            }
            if !m.note.isEmpty {
                lines.append(wrapping(m.note, font: .systemFont(ofSize: NSFont.smallSystemFontSize), color: .secondaryLabelColor))
            }
            let col = NSStackView(views: lines)
            col.orientation = .vertical
            col.alignment = .leading
            col.spacing = 2
            add(col)
        }

        if let c = d.boardCase {
            var lines = [wrapping(c.label, font: Typo.sidebarHeading, color: .secondaryLabelColor)]
            if !c.state.isEmpty {
                lines.append(wrapping(c.state, color: .secondaryLabelColor))
            }
            if !c.subject.isEmpty {
                lines.append(wrapping(c.subject))
            }
            let col = NSStackView(views: lines)
            col.orientation = .vertical
            col.alignment = .leading
            col.spacing = 2
            add(col)
        }

        if !failed.isEmpty {
            add(wrapping(failed, color: .systemRed))
        }

        // The foot: Edit Task, Show in Mail, and Delete Task apart.
        let edit = NSButton(title: Tasks.editTask, target: self, action: #selector(editClicked))
        edit.isEnabled = d.canEdit
        let mail = NSButton(title: Tasks.showInMail, target: self, action: #selector(mailClicked))
        mail.isEnabled = d.canShowInMail
        let delete = NSButton(title: Tasks.keyTitle(.delete), target: self, action: #selector(deleteClicked))
        delete.isEnabled = d.canDelete
        delete.hasDestructiveAction = true
        for b in [edit, mail, delete] {
            b.bezelStyle = .push
            b.controlSize = .regular
        }
        let spacer = NSView()
        spacer.setContentHuggingPriority(.init(1), for: .horizontal)
        let foot = NSStackView(views: [edit, mail, spacer, delete])
        foot.orientation = .horizontal
        foot.spacing = 8
        add(foot)
    }

    // MARK: Actions

    @objc private func toggle() {
        Task { await controller.toggle() }
    }

    @objc private func editClicked() {
        controller.edit()
    }

    @objc private func mailClicked() {
        controller.showInMail()
    }

    @objc private func deleteClicked() {
        Task { await controller.delete() }
    }

    @objc private func closeClicked() {
        onClose?()
    }

    @objc private func linkClicked(_ sender: NSButton) {
        onLink?(sender.title)
    }

    /// Space, Return and e, m, ⌫ and Escape on this task.
    private func key(_ event: NSEvent) -> Bool {
        let p = EventDetailViewController.press(event)
        if p.special == .escape {
            onClose?()
            return true
        }
        guard let d = controller.detail,
              let a = Tasks.keyFor(p, Tasks.KeyContext(inTasks: true, inCalendar: true, selected: true))
        else { return false }
        switch a {
        case .toggle where d.canToggle: toggle()
        case .detail where d.canEdit, .edit where d.canEdit: editClicked()
        case .showInMail where d.canShowInMail: mailClicked()
        case .delete where d.canDelete: deleteClicked()
        default: return false
        }
        return true
    }
}

/// A top-down document view.
@MainActor
private final class FlippedView: NSView {
    override var isFlipped: Bool { true }
}
