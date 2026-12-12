// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit

/// A button with a title in the system's large bezel, as Forward and Reply
/// All of the action card under a message (`MessageActionCard`): the
/// assistant panel's quick actions and the buttons of its transcript. An
/// ordinary button otherwise. Its frame is larger than the bezel it draws,
/// so a `FlowView` that holds it spaces by alignment rectangles
/// (`usesAlignmentRects`).
@MainActor
final class CapsuleButton: NSButton {
    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        bezelStyle = .rounded
        controlSize = .large
        if #available(macOS 26.0, *) {
            borderShape = .capsule
        }
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }
}
