// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit

/// The banners across the top of the main window (the update check's, the
/// sync group's), one above the other in the content's single banner slot
/// (`MainContentViewController.install(banner:)`): the slot shows while any
/// of them does. Each banner hides itself and calls `changed()`.
@MainActor
final class MainBannerStack: NSView {
    /// Called with whether any banner shows, after a change.
    var onShownChange: (@MainActor (Bool) -> Void)?

    private let stack = NSStackView()
    private var shown = false

    init() {
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 0
        stack.detachesHiddenViews = true
        stack.translatesAutoresizingMaskIntoConstraints = false
        addSubview(stack)
        NSLayoutConstraint.activate([
            stack.topAnchor.constraint(equalTo: topAnchor),
            stack.bottomAnchor.constraint(equalTo: bottomAnchor),
            stack.leadingAnchor.constraint(equalTo: leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: trailingAnchor),
        ])
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    /// Adds a banner under the ones added before.
    func add(_ banner: NSView) {
        banner.translatesAutoresizingMaskIntoConstraints = false
        stack.addArrangedSubview(banner)
        banner.widthAnchor.constraint(equalTo: stack.widthAnchor).isActive = true
        changed()
    }

    /// A banner showed or hid itself.
    func changed() {
        let any = stack.arrangedSubviews.contains { !$0.isHidden }
        guard any != shown else { return }
        shown = any
        onShownChange?(any)
    }
}
