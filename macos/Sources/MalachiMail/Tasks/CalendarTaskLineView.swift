// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// A day's line of tasks in the Week, the Day and the Month (U5, W2; the
/// Omarchy client's CalendarTaskLine.qml): a dashed row in its list's
/// colour with the check box, the task's title (or the month's "3 tasks")
/// and the week's "+N tasks". The check box completes the task; a click on
/// the line opens its detail, the count line the Tasks view (`onOpen`).
/// Everything shown is the line's plain text (`Tasks.CellLine`).
@MainActor
final class CalendarTaskLineView: NSView {
    private(set) var line: Tasks.CellLine
    /// A click on the line (not its check box).
    var onOpen: ((CalendarTaskLineView) -> Void)?
    /// The check box of the line's task.
    var onToggle: ((TaskID) -> Void)?

    private let check = NSButton(checkboxWithTitle: "", target: nil, action: nil)
    private let title = calendarLabel(CalendarMetrics.smallFont)
    private let more = calendarLabel(CalendarMetrics.smallFont, color: .secondaryLabelColor)
    private var tint: NSColor = Tint.accent
    private var hovering = false {
        didSet { needsDisplay = true }
    }

    override var isFlipped: Bool { true }

    init(line: Tasks.CellLine) {
        self.line = line
        super.init(frame: .zero)
        check.controlSize = .mini
        check.target = self
        check.action = #selector(toggled(_:))
        more.setContentCompressionResistancePriority(.required, for: .horizontal)
        for v in [check, title, more] as [NSView] {
            addSubview(v)
        }
        setAccessibilityElement(true)
        setAccessibilityRole(.button)
        set(line)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    /// Shows `line` (the same view across a refresh).
    func set(_ line: Tasks.CellLine) {
        self.line = line
        let row = line.row
        tint = CalendarColor.color(row.flatMap { $0.color.isEmpty ? nil : $0.color })
        check.isHidden = row == nil
        check.state = row?.checked ?? false ? .on : .off
        check.isEnabled = row?.canToggle ?? false
        check.setAccessibilityLabel(line.text)
        let checked = row?.checked ?? line.allChecked
        var attrs: [NSAttributedString.Key: Any] = [
            .font: CalendarMetrics.smallFont,
            .foregroundColor: row?.overdue ?? false ? NSColor.systemRed : NSColor.labelColor,
        ]
        if checked {
            attrs[.strikethroughStyle] = NSUnderlineStyle.single.rawValue
        }
        title.attributedStringValue = NSAttributedString(string: line.text, attributes: attrs)
        more.stringValue = line.more
        more.isHidden = line.more.isEmpty
        let tip = TasksPageController.lineTooltip(line)
        toolTip = tip.isEmpty ? nil : tip
        setAccessibilityLabel(tip.isEmpty ? line.text : tip)
        needsLayout = true
        needsDisplay = true
    }

    override func layout() {
        super.layout()
        var x: CGFloat = 4
        let h = ceil(title.intrinsicContentSize.height)
        let y = (bounds.height - h) / 2
        if !check.isHidden {
            let s = check.fittingSize
            check.frame = NSRect(x: x, y: (bounds.height - s.height) / 2, width: s.width, height: s.height)
            x += s.width + 2
        }
        var right = bounds.width - 4
        if !more.isHidden {
            // The text's own width and the label's margins: its intrinsic
            // width came out short with the SDK 26+ look ("+3 úk…").
            let font = more.font ?? CalendarMetrics.smallFont
            let w = ceil((more.stringValue as NSString).size(withAttributes: [.font: font]).width) + 6
            more.frame = NSRect(x: max(x, right - w), y: y, width: min(w, max(0, right - x)), height: h)
            right = more.frame.minX - 4
        }
        title.frame = NSRect(x: x, y: y, width: max(0, right - x), height: h)
    }

    override func draw(_ dirtyRect: NSRect) {
        let r = bounds.insetBy(dx: 0.5, dy: 0.5)
        let path = NSBezierPath(roundedRect: r, xRadius: 3, yRadius: 3)
        tint.withAlphaComponent(hovering ? 0.22 : 0.12).setFill()
        path.fill()
        // Dashed: a task is not a block of time (U5).
        path.lineWidth = 1
        path.setLineDash([3, 2], count: 2, phase: 0)
        tint.withAlphaComponent(0.6).setStroke()
        path.stroke()
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        trackingAreas.forEach(removeTrackingArea)
        addTrackingArea(NSTrackingArea(
            rect: .zero, options: [.mouseEnteredAndExited, .activeInKeyWindow, .inVisibleRect], owner: self))
    }

    override func mouseEntered(with event: NSEvent) { hovering = true }
    override func mouseExited(with event: NSEvent) { hovering = false }

    override func resetCursorRects() {
        addCursorRect(bounds, cursor: .pointingHand)
    }

    override func mouseDown(with event: NSEvent) {
        onOpen?(self)
    }

    override func accessibilityPerformPress() -> Bool {
        onOpen?(self)
        return true
    }

    @objc private func toggled(_ sender: NSButton) {
        guard let id = line.row?.id else { return }
        // The line follows the source's answer, not the click.
        sender.state = line.row?.checked ?? false ? .on : .off
        onToggle?(id)
    }
}
