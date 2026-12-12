// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit

/// One action of the case panel's group.
enum BoardCaseAction: CaseIterable {
    case done, remind, archive, trash
}

/// The case panel's actions on the case (Done, Remind…, Archive, Delete)
/// as one joined control: a plain surface with a hairline border, the
/// actions side by side with a hairline between them. Reply, which acts on
/// the conversation, stays outside it.
final class BoardCaseActionGroup: NSView {
    static let height: CGFloat = 28
    private static let radius: CGFloat = 8
    private static let padding: CGFloat = 12
    private static let iconWidth: CGFloat = 36

    private let stack = NSStackView()
    private var buttons: [BoardCaseAction: BoardGroupButton] = [:]
    /// The hairline before each action but the first.
    private var dividers: [BoardCaseAction: NSView] = [:]
    private var widths: [BoardCaseAction: NSLayoutConstraint] = [:]

    init(target: AnyObject, action: Selector) {
        super.init(frame: .zero)
        wantsLayer = true
        translatesAutoresizingMaskIntoConstraints = false
        stack.orientation = .horizontal
        stack.spacing = 0
        stack.alignment = .centerY
        stack.translatesAutoresizingMaskIntoConstraints = false
        addSubview(stack)
        for a in BoardCaseAction.allCases {
            if a != BoardCaseAction.allCases.first {
                let line = HairlineView()
                line.translatesAutoresizingMaskIntoConstraints = false
                NSLayoutConstraint.activate([
                    line.widthAnchor.constraint(equalToConstant: 1),
                    line.heightAnchor.constraint(equalToConstant: 16),
                ])
                dividers[a] = line
                stack.addArrangedSubview(line)
            }
            let b = BoardGroupButton()
            b.target = target
            b.action = action
            b.translatesAutoresizingMaskIntoConstraints = false
            let w = b.widthAnchor.constraint(equalToConstant: Self.iconWidth)
            NSLayoutConstraint.activate([w, b.heightAnchor.constraint(equalToConstant: Self.height)])
            widths[a] = w
            buttons[a] = b
            stack.addArrangedSubview(b)
        }
        NSLayoutConstraint.activate([
            stack.leadingAnchor.constraint(equalTo: leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: trailingAnchor),
            stack.topAnchor.constraint(equalTo: topAnchor),
            stack.bottomAnchor.constraint(equalTo: bottomAnchor),
        ])
        setContentHuggingPriority(.required, for: .horizontal)
        setContentCompressionResistancePriority(.required, for: .horizontal)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    override var wantsUpdateLayer: Bool { true }

    override func updateLayer() {
        guard let layer else { return }
        layer.cornerRadius = Self.radius
        layer.masksToBounds = true
        effectiveAppearance.performAsCurrentDrawingAppearance {
            layer.backgroundColor = NSColor.controlBackgroundColor.cgColor
            layer.borderColor = NSColor.separatorColor.cgColor
        }
        layer.borderWidth = 1
    }

    /// The button of `a`, which tells which action was clicked.
    func button(_ a: BoardCaseAction) -> NSButton? { buttons[a] }

    func action(of sender: Any?) -> BoardCaseAction? {
        buttons.first { $0.value === sender as AnyObject }?.key
    }

    /// Sets one action: its title, symbol, whether only the symbol shows
    /// (the title is then its tooltip and spoken label) and whether it acts.
    func set(_ a: BoardCaseAction, title: String, symbol: String, iconOnly: Bool, enabled: Bool) {
        guard let b = buttons[a] else { return }
        b.title = iconOnly ? "" : title
        b.image = Icon.symbol(symbol, description: title)
        b.imagePosition = iconOnly ? .imageOnly : .imageLeading
        b.imageHugsTitle = true
        b.toolTip = iconOnly ? title : nil
        b.setAccessibilityLabel(title)
        b.isEnabled = enabled
        widths[a]?.constant = width(of: b, iconOnly: iconOnly)
    }

    private func width(of b: NSButton, iconOnly: Bool) -> CGFloat {
        iconOnly ? Self.iconWidth : ceil(b.intrinsicContentSize.width) + 2 * Self.padding
    }

    /// Shows only `shown`, in the group's order.
    func show(_ shown: [BoardCaseAction]) {
        var first = true
        for a in BoardCaseAction.allCases {
            let on = shown.contains(a)
            buttons[a]?.isHidden = !on
            dividers[a]?.isHidden = !on || first
            if on {
                first = false
            }
        }
    }

    /// The group's width with `shown`.
    func width(showing shown: [BoardCaseAction]) -> CGFloat {
        shown.reduce(CGFloat(shown.count - 1)) { $0 + (widths[$1]?.constant ?? 0) }
    }
}

/// A hairline between two actions of the group.
private final class HairlineView: NSView {
    override var wantsUpdateLayer: Bool { true }

    override init(frame: NSRect) {
        super.init(frame: frame)
        wantsLayer = true
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    override func updateLayer() {
        effectiveAppearance.performAsCurrentDrawingAppearance {
            layer?.backgroundColor = NSColor.separatorColor.cgColor
        }
    }
}

/// An action of the group: borderless, with a light fill under the
/// pointer and a darker one while pressed.
private final class BoardGroupButton: NSButton {
    private var hovered = false {
        didSet { needsDisplay = true }
    }

    override init(frame: NSRect) {
        super.init(frame: frame)
        isBordered = false
        bezelStyle = .regularSquare
        setButtonType(.momentaryChange)
        font = NSFont.systemFont(ofSize: NSFont.systemFontSize)
        contentTintColor = .labelColor
        wantsLayer = true
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        trackingAreas.forEach(removeTrackingArea)
        addTrackingArea(NSTrackingArea(
            rect: .zero, options: [.mouseEnteredAndExited, .activeInKeyWindow, .inVisibleRect], owner: self))
    }

    override func mouseEntered(with event: NSEvent) {
        hovered = true
    }

    override func mouseExited(with event: NSEvent) {
        hovered = false
    }

    override var isEnabled: Bool {
        didSet {
            contentTintColor = isEnabled ? .labelColor : .tertiaryLabelColor
            needsDisplay = true
        }
    }

    override func draw(_ dirtyRect: NSRect) {
        if isEnabled, hovered || isHighlighted {
            (isHighlighted ? NSColor.quaternaryLabelColor : NSColor.quaternarySystemFill).setFill()
            bounds.fill()
        }
        super.draw(dirtyRect)
    }
}
