// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The sync group's bar at the top of the main window, in every mode
/// (`SyncGroupController.State.bar`; GTK `sync_group_banner`): locked
/// (Enter Password… opens Unlock), conflicts (Resolve… opens the conflicts
/// dialog) or a group that ended without Leave (Set Up opens Settings →
/// Sync). The card and its symbol are the update banner's; the text is
/// plain text.
@MainActor
final class SyncBannerView: NSView {
    /// The button was clicked, with the bar it belongs to.
    var onAction: (@MainActor (SyncGroupController.Bar) -> Void)?
    /// Called after the bar was shown or hidden.
    var onShownChange: (@MainActor (Bool) -> Void)?

    private(set) var bar = SyncGroupController.Bar()
    private let symbolView = CalloutCard.symbolView()
    private let titleLabel = NSTextField(wrappingLabelWithString: "")
    private let button = NSButton(title: "", target: nil, action: nil)

    init() {
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        isHidden = true
        titleLabel.font = Typo.body
        titleLabel.isSelectable = false
        titleLabel.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        titleLabel.setContentHuggingPriority(.defaultLow, for: .horizontal)
        button.bezelStyle = .push
        button.controlSize = .regular
        button.bezelColor = .controlAccentColor
        button.target = self
        button.action = #selector(clicked(_:))
        button.setContentCompressionResistancePriority(.required, for: .horizontal)
        button.setContentHuggingPriority(.required, for: .horizontal)
        let stack = NSStackView(views: [symbolView, titleLabel, button])
        stack.orientation = .horizontal
        stack.distribution = .fill
        stack.alignment = .centerY
        stack.spacing = CalloutCard.spacing
        _ = CalloutCard.install(stack, in: self)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    /// Shows `b` (hidden when its kind is none).
    func show(_ b: SyncGroupController.Bar) {
        let shown = b.kind != .none
        guard b != bar || isHidden == shown else { return }
        bar = b
        switch b.kind {
        case .locked:
            CalloutCard.show("lock", .warning, in: symbolView)
        case .conflicts:
            CalloutCard.show("exclamationmark.triangle", .warning, in: symbolView)
        case .ended, .none:
            CalloutCard.show("arrow.triangle.2.circlepath", .info, in: symbolView)
        }
        titleLabel.stringValue = b.text
        button.title = b.action
        if isHidden == shown {
            isHidden = !shown
            onShownChange?(shown)
        }
    }

    @objc private func clicked(_ sender: NSButton) {
        onAction?(bar)
    }
}
