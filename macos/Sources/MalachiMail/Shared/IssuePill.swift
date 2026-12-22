// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The colours of an issue's pills in the message list and on the issue
/// card (`Jira.StatusStyle`, the GTK classes status-todo,
/// status-in-progress, status-done): a status to do, or of no known
/// category, in grey, one in progress in blue, a done one in green; the
/// Internal badge of a service-desk comment in orange. The fills are the
/// system colours at low alpha, resolved when the pill draws, so they
/// follow the appearance.
@MainActor
enum IssuePill {
    typealias Colours = (text: NSColor, fill: NSColor)

    static func colours(_ style: Jira.StatusStyle) -> Colours {
        switch style {
        case .inProgress:
            return (.systemBlue, NSColor.systemBlue.withAlphaComponent(0.15))
        case .done:
            return (.systemGreen, NSColor.systemGreen.withAlphaComponent(0.15))
        default:
            return (.secondaryLabelColor, Tint.fg(alpha: 0.1))
        }
    }

    /// The tag of a bulk message: the grey of a status to do, the text a
    /// little stronger (style.go `bulk-pill`).
    static var bulkColours: Colours {
        (NSColor.labelColor.withAlphaComponent(0.75), Tint.fg(alpha: 0.1))
    }

    static var internalColours: Colours {
        (.systemOrange, NSColor.systemOrange.withAlphaComponent(0.15))
    }

    /// The Draft badge of a conversation with the user's unsent reply, red
    /// as in mail clients that show drafts in their threads (style.go
    /// `draft-pill`).
    static var draftColours: Colours {
        (.systemRed, NSColor.systemRed.withAlphaComponent(0.12))
    }

    /// The eWay pill of a message saved in eWay-CRM (`CRM.pillFor`).
    static var crmColours: Colours {
        (.systemTeal, NSColor.systemTeal.withAlphaComponent(0.14))
    }

    /// The Task pill of a message or conversation with an open linked task
    /// (`Tasks.messagePill`), in the accent colour as Omarchy's `rowTask`.
    static var taskColours: Colours {
        (.controlAccentColor, NSColor.controlAccentColor.withAlphaComponent(0.14))
    }

    /// Paints `pill` in `c`; on a selected row (`emphasized`) in the
    /// selection's text colour on a translucent fill, as the count badge.
    static func paint(_ pill: PillLabel, _ c: Colours, emphasized: Bool) {
        if emphasized {
            pill.textColor = .alternateSelectedControlTextColor
            pill.fill = NSColor.alternateSelectedControlTextColor.withAlphaComponent(0.2)
        } else {
            pill.textColor = c.text
            pill.fill = c.fill
        }
    }
}
