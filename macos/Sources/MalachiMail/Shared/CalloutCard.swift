// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit

/// How serious a banner is: the colour of its symbol.
enum CalloutSeverity {
    /// A state to know about (a draft, a message waiting to be sent,
    /// blocked images): the symbol in the secondary label colour.
    case info
    /// Something to act on (no backend, a sign-in, a certificate, a failed
    /// send): the symbol in orange.
    case warning

    var tint: NSColor {
        switch self {
        case .info: return .secondaryLabelColor
        case .warning: return .systemOrange
        }
    }
}

/// The card of the Mac's banners (BannerView, RemoteBarView,
/// WizardBannerView): a rounded rectangle in a subtle system fill, inset
/// from the edges of the pane it sits in, in place of Adw.Banner's
/// accent-tinted strip across the whole width (a deviation, macos/README.md).
/// The fill is a dynamic colour, set in `updateLayer`, so it follows the
/// appearance.
@MainActor
final class CalloutCard: NSView {
    nonisolated static let cornerRadius: CGFloat = 10
    /// Around the card, inside the banner's own frame.
    nonisolated static let margins = NSEdgeInsets(top: 6, left: 8, bottom: 2, right: 8)
    /// Between the card's edge and its content.
    nonisolated static let padding = NSEdgeInsets(top: 6, left: 10, bottom: 6, right: 8)
    /// Between the symbol, the text and the buttons.
    nonisolated static let spacing: CGFloat = 8

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        translatesAutoresizingMaskIntoConstraints = false
        wantsLayer = true
        layer?.cornerRadius = Self.cornerRadius
        layer?.cornerCurve = .continuous
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    override var wantsUpdateLayer: Bool { true }

    /// A fill of the card's own in place of the system's (the bubble of
    /// the user's question in the assistant panel).
    var fill: NSColor? {
        didSet {
            needsDisplay = true
        }
    }

    override func updateLayer() {
        if let fill, !quiet, !outlined {
            layer?.backgroundColor = fill.cgColor
            layer?.borderWidth = 0
            return
        }
        layer?.backgroundColor = quiet ? NSColor.clear.cgColor
            : outlined ? Tint.cardFill.cgColor : NSColor.tertiarySystemFill.cgColor
        layer?.borderColor = Tint.cardBorder.cgColor
        layer?.borderWidth = outlined ? 1 : 0
        rule.backgroundColor = NSColor.separatorColor.cgColor
    }

    /// The message window's look of a card that stays a card (an
    /// invitation, an issue): the page's own background inside a hairline,
    /// rounded like the action card under the message.
    func useOutlineStyle() {
        outlined = true
        layer?.cornerRadius = 16
        for c in inside {
            c.constant = 10
        }
        needsDisplay = true
    }

    /// The constraints to the host's sides (`install`), which the quiet
    /// style replaces.
    private var sides: [NSLayoutConstraint] = []
    /// The margins over and under the card, and the padding over and
    /// under its content (`install`).
    private var outside: [NSLayoutConstraint] = []
    private var inside: [NSLayoutConstraint] = []
    private var outlined = false
    private var quiet = false
    private let rule = CALayer()
    /// The column of a message window's header: 900 pt at most, its text
    /// 24 pt in (`MessageHeaderView.inset`).
    private static let column: CGFloat = 900
    private static let columnInset: CGFloat = 24

    /// The message window's look: a row of the page rather than a card, as
    /// wide as the header's column with its text level with the header's,
    /// and a hairline under it.
    func useQuietStyle() {
        guard !quiet, let host = superview else { return }
        quiet = true
        layer?.cornerRadius = 0
        layer?.addSublayer(rule)
        // The row is the space between the hairline over it and its own:
        // no margin of the card's, and the same room over and under the
        // text, so the text stands in the middle of the row.
        for c in outside {
            c.constant = 0
        }
        for c in inside {
            c.constant = 9
        }
        NSLayoutConstraint.deactivate(sides)
        let out = Self.columnInset - Self.padding.left
        let fill = widthAnchor.constraint(equalTo: host.widthAnchor, constant: -2 * out)
        // Under a drag that resizes the window (510): the column's
        // cap would otherwise hold the window's width.
        fill.priority = NSLayoutConstraint.Priority(490)
        NSLayoutConstraint.activate([
            centerXAnchor.constraint(equalTo: host.centerXAnchor),
            widthAnchor.constraint(lessThanOrEqualToConstant: Self.column - 2 * out),
            leadingAnchor.constraint(greaterThanOrEqualTo: host.leadingAnchor, constant: out),
            fill,
        ])
        needsDisplay = true
        needsLayout = true
    }

    override func layout() {
        super.layout()
        guard quiet else { return }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        let x = Self.padding.left
        rule.frame = NSRect(x: x, y: isFlipped ? bounds.height - 1 : 0, width: max(0, bounds.width - 2 * x), height: 1)
        CATransaction.commit()
    }

    /// Puts `content` into a new card inside `host`, `margins` from its
    /// edges, the content `padding` from the card's.
    @discardableResult
    static func install(_ content: NSView, in host: NSView, margins: NSEdgeInsets = CalloutCard.margins) -> CalloutCard {
        let card = CalloutCard()
        content.translatesAutoresizingMaskIntoConstraints = false
        card.addSubview(content)
        host.addSubview(card)
        card.sides = [
            card.leadingAnchor.constraint(equalTo: host.leadingAnchor, constant: margins.left),
            host.trailingAnchor.constraint(equalTo: card.trailingAnchor, constant: margins.right),
        ]
        card.outside = [
            card.topAnchor.constraint(equalTo: host.topAnchor, constant: margins.top),
            host.bottomAnchor.constraint(equalTo: card.bottomAnchor, constant: margins.bottom),
        ]
        card.inside = [
            content.topAnchor.constraint(equalTo: card.topAnchor, constant: padding.top),
            card.bottomAnchor.constraint(equalTo: content.bottomAnchor, constant: padding.bottom),
        ]
        NSLayoutConstraint.activate(card.sides + card.outside + card.inside + [
            content.leadingAnchor.constraint(equalTo: card.leadingAnchor, constant: padding.left),
            card.trailingAnchor.constraint(equalTo: content.trailingAnchor, constant: padding.right),
        ])
        return card
    }

    /// The symbol at the start of a card: an SF Symbol of the body's size,
    /// decorative (the text beside it says the same).
    static func symbolView() -> NSImageView {
        let v = NSImageView()
        v.imageScaling = .scaleNone
        v.setAccessibilityElement(false)
        v.setContentHuggingPriority(.required, for: .horizontal)
        v.setContentCompressionResistancePriority(.required, for: .horizontal)
        return v
    }

    /// Shows `symbol` in `view`, coloured for `severity`.
    static func show(_ symbol: String, _ severity: CalloutSeverity, in view: NSImageView) {
        let config = NSImage.SymbolConfiguration(pointSize: 14, weight: .medium)
        view.image = NSImage(systemSymbolName: symbol, accessibilityDescription: nil)?.withSymbolConfiguration(config)
        view.contentTintColor = severity.tint
    }
}
