// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The card under the message of a message window, the counterpart of the
/// compose window's action card: Archive and Move to Trash at its start,
/// then Forward, Reply All and Reply, the suggested action, where the
/// compose window has Send. The Assistant has no button here: it is in
/// the main window, beside its panel. The buttons act through the
/// responder chain on the window's message (`MessageWindowController`),
/// which also tells the card what the message allows (`apply`).
@MainActor
final class MessageActionCard: NSView {
    private let archive: NSButton
    private let trash: NSButton
    private let forward: NSButton
    private let replyAll: NSButton
    private let reply: NSButton
    /// Under this width Forward and Reply All are their icons alone.
    private static let compactWidth: CGFloat = 600
    private var compact = false
    private let spacer = NSView()
    /// The card reaches the column's start (off: it hugs its buttons).
    private var stretch: NSLayoutConstraint?

    init() {
        archive = ComposePane.cardButton("mail-archive", L10n.T("Archive"), nil, Action.archive)
        trash = ComposePane.cardButton("user-trash", L10n.T("Move to Trash"), nil, Action.moveToTrash)
        archive.image = Self.glyph(Icon.archive)
        trash.image = Self.glyph(Icon.trash)
        forward = Self.capsule(L10n.T("Forward"), Icon.forward, Action.forward)
        replyAll = Self.capsule(L10n.T("Reply All"), Icon.replyAll, Action.replyAll)
        reply = Self.capsule(L10n.T("Reply"), Icon.reply, Action.reply)
        reply.bezelColor = .controlAccentColor
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false

        spacer.setContentHuggingPriority(NSLayoutConstraint.Priority(1), for: .horizontal)
        let row = NSStackView(views: [archive, trash, spacer, forward, replyAll, reply])
        row.orientation = .horizontal
        row.alignment = .centerY
        row.spacing = 6
        row.edgeInsets = NSEdgeInsets(top: 8, left: 8, bottom: 8, right: 8)
        row.translatesAutoresizingMaskIntoConstraints = false

        let card = NSBox()
        card.boxType = .custom
        card.titlePosition = .noTitle
        card.cornerRadius = 16
        card.borderWidth = 1
        card.borderColor = Tint.cardBorder
        card.fillColor = Tint.cardFill
        card.contentViewMargins = .zero
        card.translatesAutoresizingMaskIntoConstraints = false
        addSubview(card)
        // As wide as the column of the header and the body over it
        // (`MessageHeaderView.inset` in from a 900 pt column).
        let inset = MessageHeaderView.inset
        let column = NSLayoutGuide()
        addLayoutGuide(column)
        let fill = column.widthAnchor.constraint(equalTo: widthAnchor, constant: -2 * inset)
        // Under a drag that resizes the window (510): the column's
        // cap would otherwise hold the window's width.
        fill.priority = NSLayoutConstraint.Priority(490)
        let stretch = card.leadingAnchor.constraint(equalTo: column.leadingAnchor)
        self.stretch = stretch
        var constraints = [
            column.centerXAnchor.constraint(equalTo: centerXAnchor),
            column.widthAnchor.constraint(lessThanOrEqualToConstant: 900 - 2 * inset),
            column.leadingAnchor.constraint(greaterThanOrEqualTo: leadingAnchor, constant: inset),
            fill,
            card.topAnchor.constraint(equalTo: topAnchor, constant: 6),
            bottomAnchor.constraint(equalTo: card.bottomAnchor, constant: 14),
            card.trailingAnchor.constraint(equalTo: column.trailingAnchor),
            card.leadingAnchor.constraint(greaterThanOrEqualTo: column.leadingAnchor),
            stretch,
        ]
        if let content = card.contentView {
            content.addSubview(row)
            constraints += [
                row.topAnchor.constraint(equalTo: content.topAnchor),
                row.bottomAnchor.constraint(equalTo: content.bottomAnchor),
                row.leadingAnchor.constraint(equalTo: content.leadingAnchor),
                row.trailingAnchor.constraint(equalTo: content.trailingAnchor),
            ]
        }
        NSLayoutConstraint.activate(constraints)
        setContentHuggingPriority(.required, for: .vertical)
        setContentCompressionResistancePriority(.required, for: .vertical)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    /// What the message allows: an action its account does not have at all
    /// is not there, one it cannot take right now is off; Reply reads
    /// Comment for an issue.
    func apply(_ f: ActionFlags, trashTitle: String) {
        let all: [(NSButton, MessageActionKind, Bool)] = [
            (archive, .archive, f.archive), (trash, .trash, f.trash),
            (forward, .forward, f.forward), (replyAll, .replyAll, f.replyAll), (reply, .reply, f.reply),
        ]
        for (button, kind, on) in all {
            button.isHidden = f.unsupported.contains(kind)
            button.isEnabled = on
        }
        trash.toolTip = trashTitle
        trash.setAccessibilityLabel(trashTitle)
        let label = Jira.replyLabel(comment: f.comment)
        reply.title = label
        reply.toolTip = label + " (⌘R)" // macOS-only string
        let start = !archive.isHidden || !trash.isHidden
        spacer.isHidden = !start
        stretch?.isActive = start
    }

    override func layout() {
        super.layout()
        let narrow = bounds.width < Self.compactWidth
        guard narrow != compact else { return }
        compact = narrow
        for b in [forward, replyAll] {
            b.imagePosition = narrow ? .imageOnly : .imageLeading
        }
    }

    private static func glyph(_ image: NSImage) -> NSImage {
        image.withSymbolConfiguration(NSImage.SymbolConfiguration(pointSize: 17, weight: .regular)) ?? image
    }

    /// A capsule with an icon and a title, as the compose window's Send.
    private static func capsule(_ title: String, _ image: NSImage, _ action: Selector) -> NSButton {
        let b = NSButton(title: title, image: image, target: nil, action: action)
        b.bezelStyle = .rounded
        b.controlSize = .large
        if #available(macOS 26.0, *) {
            b.borderShape = .capsule
        }
        b.imagePosition = .imageLeading
        b.imageScaling = .scaleProportionallyDown
        b.toolTip = title
        b.setAccessibilityLabel(title)
        b.setContentHuggingPriority(.required, for: .horizontal)
        b.setContentCompressionResistancePriority(.required, for: .horizontal)
        return b
    }
}
