// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The Calendar sidebar's Tasks group (W1, Omarchy CalendarSidebar.qml):
/// the heading, the smart groups with their open counts (red while Today
/// has overdue tasks), then Task Lists, each with its checkbox, its colour,
/// its name, the kind capsule and its open count. A click on a group or a
/// list's name shows it in the Tasks view; the checkbox shows or hides the
/// list. Everything is `Tasks.Sidebar` (`TasksController.sidebar`); names
/// are server text, shown through `stringValue` only.
@MainActor
enum TaskSidebarRows {
    /// Appends the group to `stack`; `viewShown`: the Tasks view shows (its
    /// scope's row is marked then).
    static func add(
        _ s: Tasks.Sidebar, to stack: NSStackView, viewShown: Bool, onScope: @escaping (Tasks.Scope) -> Void,
        onVisible: @escaping (TaskListID, Bool) -> Void
    ) {
        stack.addArrangedSubview(SidebarSectionHeading(text: s.heading, badge: ""))
        for g in s.groups {
            let row = TaskGroupRowView(g, selected: viewShown && g.selected)
            row.onClick = { onScope(g.scope) }
            stack.addArrangedSubview(row)
        }
        guard !s.lists.isEmpty else { return }
        if let last = stack.arrangedSubviews.last {
            stack.setCustomSpacing(10, after: last)
        }
        stack.addArrangedSubview(SidebarSectionHeading(text: s.listsHeading, badge: ""))
        for l in s.lists {
            let row = TaskListRowView(l, selected: viewShown && l.selected)
            row.onClick = { onScope(l.scope) }
            row.onToggle = { on in onVisible(l.id, on) }
            stack.addArrangedSubview(row)
        }
    }
}

/// A row of the sidebar that is clicked as a whole and marked while
/// selected (the calendar sidebar's look).
@MainActor
class TaskSidebarRowBase: NSView {
    var onClick: (() -> Void)?
    let selected: Bool

    init(selected: Bool) {
        self.selected = selected
        super.init(frame: .zero)
        heightAnchor.constraint(equalToConstant: SidebarMetrics.rowHeight).isActive = true
        setAccessibilityElement(true)
        setAccessibilityRole(.button)
        setAccessibilitySelected(selected)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    override func draw(_ dirtyRect: NSRect) {
        guard selected else { return }
        Tint.fg(alpha: 0.1).setFill()
        NSBezierPath(roundedRect: bounds, xRadius: 5, yRadius: 5).fill()
    }

    override func mouseDown(with event: NSEvent) {
        onClick?()
    }

    override func accessibilityPerformPress() -> Bool {
        onClick?()
        return true
    }
}

/// A smart group: its name and its count (Today's red with overdue tasks).
@MainActor
final class TaskGroupRowView: TaskSidebarRowBase {
    let title: String

    init(_ g: Tasks.GroupRow, selected: Bool) {
        title = g.title
        super.init(selected: selected)
        let icon = calendarSymbol(Self.symbol(g.scope.group), pointSize: SidebarMetrics.iconPointSize, color: .controlAccentColor)
        let label = calendarLabel(.systemFont(ofSize: SidebarMetrics.titleFontSize))
        label.stringValue = g.title
        label.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        let count = calendarLabel(.monospacedDigitSystemFont(ofSize: SidebarMetrics.captionFontSize, weight: .regular),
                                  color: g.overdue > 0 ? .systemRed : .secondaryLabelColor)
        count.stringValue = g.countShown ? String(g.count) : ""
        count.isHidden = !g.countShown
        let spacer = NSView()
        spacer.setContentHuggingPriority(.init(1), for: .horizontal)
        let row = NSStackView(views: [icon, label, spacer, count])
        row.orientation = .horizontal
        row.alignment = .centerY
        row.spacing = SidebarMetrics.cellSpacing
        row.detachesHiddenViews = true
        row.translatesAutoresizingMaskIntoConstraints = false
        addSubview(row)
        NSLayoutConstraint.activate([
            row.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 4),
            row.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -6),
            row.centerYAnchor.constraint(equalTo: centerYAnchor),
        ])
        setAccessibilityLabel(g.countShown ? Cal.Text.dot(g.title, String(g.count)) : g.title)
    }

    /// The SF Symbol of a smart group (macOS-only; Omarchy's groups have no
    /// icon in its look).
    static func symbol(_ g: TaskGroup) -> String {
        switch g {
        case .upcoming: "calendar"
        case .noDate: "tray"
        case .done: "checkmark.circle"
        case .open: "list.bullet"
        default: "star"
        }
    }
}

/// A task list: its checkbox (shown or hidden), its colour (filled while
/// shown), its name, the kind capsule (LOCAL, M365, CALDAV) and its count.
@MainActor
final class TaskListRowView: TaskSidebarRowBase {
    var onToggle: ((Bool) -> Void)?
    let title: String
    private let check = NSButton(checkboxWithTitle: "", target: nil, action: nil)

    init(_ l: Tasks.ListRow, selected: Bool) {
        title = l.title
        super.init(selected: selected)
        check.state = l.visible ? .on : .off
        check.target = self
        check.action = #selector(toggled)
        check.setAccessibilityLabel(l.title)
        let dot = TaskDotView(color: CalendarColor.color(l.color.isEmpty ? nil : l.color), filled: l.visible, size: 10)
        let name = calendarLabel(.systemFont(ofSize: SidebarMetrics.titleFontSize),
                                 color: l.visible ? .labelColor : .secondaryLabelColor)
        name.stringValue = l.title
        name.setContentCompressionResistancePriority(.init(300), for: .horizontal)
        let kind = PillLabel()
        kind.font = Typo.sidebarKindBadge
        kind.textColor = .secondaryLabelColor
        kind.stringValue = l.capsule
        kind.isHidden = l.capsule.isEmpty
        kind.setContentCompressionResistancePriority(.init(250), for: .horizontal)
        let spacer = NSView()
        spacer.setContentHuggingPriority(.init(1), for: .horizontal)
        let count = calendarLabel(.monospacedDigitSystemFont(ofSize: SidebarMetrics.captionFontSize, weight: .regular),
                                  color: .secondaryLabelColor)
        count.stringValue = l.openCount > 0 ? String(l.openCount) : ""
        count.isHidden = l.openCount <= 0
        let row = NSStackView(views: [check, dot, name, kind, spacer, count])
        row.orientation = .horizontal
        row.alignment = .centerY
        row.spacing = 5
        row.detachesHiddenViews = true
        row.translatesAutoresizingMaskIntoConstraints = false
        addSubview(row)
        NSLayoutConstraint.activate([
            row.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 2),
            row.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -6),
            row.centerYAnchor.constraint(equalTo: centerYAnchor),
        ])
        check.setContentCompressionResistancePriority(.required, for: .horizontal)
        row.setClippingResistancePriority(.init(300), for: .horizontal)
        toolTip = l.capsule.isEmpty ? l.title : Cal.Text.dot(l.title, l.capsule)
        setAccessibilityLabel(toolTip)
    }

    @objc private func toggled() {
        onToggle?(check.state == .on)
    }
}

/// A list's colour as a dot: filled, or a ring (a hidden list).
@MainActor
final class TaskDotView: NSView {
    private let color: NSColor
    private let filled: Bool

    init(color: NSColor, filled: Bool = true, size: CGFloat = 8) {
        self.color = color
        self.filled = filled
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        NSLayoutConstraint.activate([
            widthAnchor.constraint(equalToConstant: size),
            heightAnchor.constraint(equalToConstant: size),
        ])
        setContentCompressionResistancePriority(.required, for: .horizontal)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    override func draw(_ dirtyRect: NSRect) {
        let path = NSBezierPath(ovalIn: bounds.insetBy(dx: 0.5, dy: 0.5))
        if filled {
            color.setFill()
            path.fill()
        } else {
            color.setStroke()
            path.lineWidth = 1
            path.stroke()
        }
    }
}
