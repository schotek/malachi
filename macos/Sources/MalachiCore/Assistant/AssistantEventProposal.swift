// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

/// Port of ui/internal/assistant/event_proposal.go: the events the panel's
/// assistant proposed (propose_event; docs/plans/assistant-event-proposals.md).
/// The card's texts are `Cal.proposalCard`'s, the proposal itself the
/// daemon's, never the result's words.
extension Assistant {
    /// The bridge's tool that proposes events.
    public static let proposeEventTool = "propose_event"

    private static let eventProposalHead = Array("event proposal ".utf8)
    private static let eventProposalTail = Array(" is pending:".utf8)

    /// assistant.ParseEventProposalResult: the proposal a propose_event
    /// result names: only the first line, only with the bridge's exact
    /// head, an id of 1 to 64 ASCII letters, digits, "_" and "-".
    public static func parseEventProposalResult(_ text: String) -> String? {
        let b = Array(text.utf8)
        let lineEnd = b.firstIndex(of: 0x0A) ?? b.count
        let head = eventProposalHead, tail = eventProposalTail
        guard lineEnd >= head.count, b[0..<head.count].elementsEqual(head) else { return nil }
        let idStart = head.count
        var idEnd: Int?
        var i = idStart
        while i + tail.count <= lineEnd {
            if b[i..<(i + tail.count)].elementsEqual(tail) {
                idEnd = i
                break
            }
            i += 1
        }
        guard let idEnd, idEnd > idStart, idEnd - idStart <= 64 else { return nil }
        let rest = idEnd + tail.count
        guard rest == lineEnd || b[rest] == 0x20 else { return nil }
        for c in b[idStart..<idEnd] {
            let ok = (c >= 0x61 && c <= 0x7A) || (c >= 0x41 && c <= 0x5A) || (c >= 0x30 && c <= 0x39) || c == 0x5F || c == 0x2D
            if !ok { return nil }
        }
        return String(decoding: b[idStart..<idEnd], as: UTF8.self)
    }
}
