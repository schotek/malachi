// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

/// Port of the parser of ui/internal/assistantpanel/task_proposals.go: the
/// tasks the panel's assistant proposed (propose_task, docs/plans/tasks.md
/// U17). The card's texts are `Tasks.proposalCardOf`'s, the proposal
/// itself the daemon's, never the result's words.
extension Assistant {
    /// The bridge's tool that proposes tasks.
    public static let proposeTaskTool = "propose_task"

    /// assistantpanel.ParseTaskProposalResult: the proposal a propose_task
    /// result names (its first line: "task proposal tp_… is pending: …"),
    /// read as `parseEventProposalResult` reads an event proposal's.
    public static func parseTaskProposalResult(_ text: String) -> String? {
        let b = Array(text.utf8)
        let lineEnd = b.firstIndex(of: 0x0A) ?? b.count
        let head = Array("task proposal ".utf8), tail = Array(" is pending:".utf8)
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
