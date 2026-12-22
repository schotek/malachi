// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The Board → Today block of today's tasks under "Today in Calendar"
/// (`Tasks.blockOf`; Omarchy BoardPage.qml `boardTodayTasks` over
/// board_tasks.go): the heading "TASKS TODAY" with "+N" for the tasks it
/// does not show and "Tasks ›" at the right, then a row for every open
/// task that is overdue or due today (at most `Tasks.blockShown`, the
/// overdue first): the list's colour dot, the title, the list's name as a
/// capsule and the due text, red when overdue. A row shows the Tasks
/// view's Today group with its task selected, "Tasks ›" the Today group.
/// It takes the heading, rows and metrics of `BoardTodayCalendarStrip`, so
/// the two blocks look alike. Hidden (`isShown` false) while no open task
/// is overdue or due today. The model is `TaskTodayStripController` over
/// the window's task source; the calendar strip places the block under its
/// rows. Every text is a cleaned plain string, shown through `title` and
/// `stringValue`.
@MainActor
final class BoardTodayTasksBlock: NSView {
    /// Visibility or the rows changed: the strip measures itself again.
    var onChange: (@MainActor () -> Void)?
    /// A row (its task) or "Tasks ›" (nil): the Tasks view's Today group.
    var onOpen: (@MainActor (TaskID?) -> Void)?

    private(set) var isShown = false

    private var controller: TaskTodayStripController?
    private var rowCount = 0
    private let heading = NSTextField(labelWithString: "")
    private let more = NSTextField(labelWithString: "")
    private let openButton = NSButton()
    private let stack = NSStackView()

    private typealias M = BoardTodayCalendarStrip

    /// The height the strip gives the block (0 while hidden).
    var preferredHeight: CGFloat {
        isShown ? M.headingHeight + CGFloat(rowCount) * M.rowHeight + M.bottom : 0
    }

    init() {
        super.init(frame: .zero)
        heading.font = .systemFont(ofSize: Typo.captionSize, weight: .semibold)
        heading.textColor = Tint.secondary
        heading.isSelectable = false
        heading.lineBreakMode = .byTruncatingTail
        heading.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        heading.translatesAutoresizingMaskIntoConstraints = false

        more.font = Typo.caption
        more.textColor = Tint.secondary
        more.isSelectable = false
        more.setContentCompressionResistancePriority(.required, for: .horizontal)
        more.translatesAutoresizingMaskIntoConstraints = false

        openButton.title = Tasks.viewTitle + " ›"
        openButton.isBordered = false
        openButton.bezelStyle = .inline
        openButton.font = .systemFont(ofSize: Typo.captionSize, weight: .medium)
        openButton.contentTintColor = Tint.accent
        openButton.setAccessibilityLabel(Tasks.viewTitle)
        openButton.target = self
        openButton.action = #selector(openToday(_:))
        openButton.setContentCompressionResistancePriority(.required, for: .horizontal)
        openButton.translatesAutoresizingMaskIntoConstraints = false

        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 0
        stack.translatesAutoresizingMaskIntoConstraints = false

        addSubview(heading)
        addSubview(more)
        addSubview(openButton)
        addSubview(stack)
        NSLayoutConstraint.activate([
            heading.leadingAnchor.constraint(equalTo: leadingAnchor, constant: M.padding),
            heading.topAnchor.constraint(equalTo: topAnchor, constant: 8),
            openButton.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -M.padding),
            openButton.centerYAnchor.constraint(equalTo: heading.centerYAnchor),
            more.trailingAnchor.constraint(equalTo: openButton.leadingAnchor, constant: -8),
            more.centerYAnchor.constraint(equalTo: heading.centerYAnchor),
            more.leadingAnchor.constraint(greaterThanOrEqualTo: heading.trailingAnchor, constant: 8),
            stack.topAnchor.constraint(equalTo: topAnchor, constant: M.headingHeight),
            stack.leadingAnchor.constraint(equalTo: leadingAnchor, constant: M.padding),
            stack.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -M.padding),
        ])
        isHidden = true
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    /// Follows the window's tasks from now on (once per source).
    func attach(_ page: TasksPageController) {
        guard controller?.source !== page.source else { return }
        controller?.stop()
        let c = TaskTodayStripController(source: page.source, options: page.options)
        controller = c
        c.onChange = { [weak self] in self?.update() }
        c.start()
        update()
    }

    /// The rows for the development dump.
    var developmentLine: String {
        guard let b = controller?.block else { return "none" }
        let rows = b.rows.map { "\($0.title) [\($0.listName)] '\($0.due)'\($0.overdue ? " overdue" : "")" }
        return "'\(controller?.heading ?? "")' rows \(rows) more '\(b.more)' open '\(openButton.title)'"
    }

    private func update() {
        let block = controller?.block
        for v in stack.arrangedSubviews {
            stack.removeArrangedSubview(v)
            v.removeFromSuperview()
        }
        if let block {
            heading.stringValue = controller?.heading ?? ""
            heading.setAccessibilityLabel(block.title)
            more.stringValue = block.more
            more.isHidden = block.more.isEmpty
            for r in block.rows {
                let v = BoardTodayTaskRow(r)
                v.onOpen = { [weak self] id in self?.onOpen?(id) }
                stack.addArrangedSubview(v)
                v.widthAnchor.constraint(equalTo: stack.widthAnchor).isActive = true
            }
        }
        rowCount = block?.rows.count ?? 0
        let shown = block != nil
        if shown != isShown {
            isShown = shown
            isHidden = !shown
        }
        onChange?()
    }

    @objc private func openToday(_ sender: Any?) {
        onOpen?(nil)
    }
}

/// A row of the block: the list's colour dot, the title, the list's name
/// as a capsule (cut with "…" past `TaskRowView.badgeMaxWidth`) and the
/// due text, red when overdue; a click shows the task.
@MainActor
private final class BoardTodayTaskRow: NSView {
    var onOpen: (@MainActor (TaskID) -> Void)?
    private let id: TaskID

    init(_ r: Tasks.Row) {
        id = r.id
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false

        let dot = BoardTodayCalendarDot(color: CalendarColor.color(r.color))
        dot.toolTip = r.listName.isEmpty ? nil : r.listName

        let title = NSTextField(labelWithString: "")
        title.stringValue = r.title
        title.font = Typo.body
        title.textColor = .labelColor
        title.lineBreakMode = .byTruncatingTail
        title.maximumNumberOfLines = 1
        title.isSelectable = false
        title.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        title.setContentHuggingPriority(.defaultLow, for: .horizontal)

        var views: [NSView] = [dot, title]
        if !r.listName.isEmpty {
            let pill = PillLabel()
            pill.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
            pill.textColor = .secondaryLabelColor
            pill.lineBreakMode = .byTruncatingTail
            pill.stringValue = r.listName
            pill.toolTip = r.listName
            pill.setContentCompressionResistancePriority(.init(220), for: .horizontal)
            pill.widthAnchor.constraint(lessThanOrEqualToConstant: TaskRowView.badgeMaxWidth).isActive = true
            views.append(pill)
        }
        if !r.due.isEmpty {
            let due = NSTextField(labelWithString: "")
            due.stringValue = r.due
            due.font = Typo.caption
            due.textColor = r.overdue ? .systemRed : Tint.secondary
            due.maximumNumberOfLines = 1
            due.isSelectable = false
            due.setContentCompressionResistancePriority(.required, for: .horizontal)
            due.setContentHuggingPriority(.required, for: .horizontal)
            views.append(due)
        }
        let h = NSStackView(views: views)
        h.orientation = .horizontal
        h.alignment = .centerY
        h.spacing = 8
        h.distribution = .fill
        h.translatesAutoresizingMaskIntoConstraints = false
        addSubview(h)
        NSLayoutConstraint.activate([
            heightAnchor.constraint(equalToConstant: BoardTodayCalendarStrip.rowHeight),
            h.leadingAnchor.constraint(equalTo: leadingAnchor),
            h.trailingAnchor.constraint(equalTo: trailingAnchor),
            h.centerYAnchor.constraint(equalTo: centerYAnchor),
        ])
        setAccessibilityElement(true)
        setAccessibilityRole(.button)
        setAccessibilityLabel([r.title, r.listName, r.due].filter { !$0.isEmpty }.joined(separator: ", "))
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    override func resetCursorRects() {
        addCursorRect(bounds, cursor: .pointingHand)
    }

    /// The row takes the click, not its labels.
    override func hitTest(_ point: NSPoint) -> NSView? {
        frame.contains(point) ? self : nil
    }

    override func mouseDown(with event: NSEvent) {
        onOpen?(id)
    }

    override func accessibilityPerformPress() -> Bool {
        onOpen?(id)
        return true
    }
}
