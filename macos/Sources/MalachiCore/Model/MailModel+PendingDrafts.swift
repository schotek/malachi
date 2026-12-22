// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

/// The model half of ui/internal/window/pending_drafts.go: the drafts the
/// list shows that have no copy in the folder yet (`PendingDraft`).
extension MailModel {
    /// Replaces the pending drafts with those of folder `k`'s first page and
    /// returns their rows, in the order given (newest first; pending_drafts.go
    /// `setPending`).
    public mutating func setPending(_ k: FolderKey, _ drafts: [Draft]) -> [MessageSummary] {
        pending = [:]
        guard !k.isUnified else { return [] }
        let sender = account(k.account).map(selfAddress)
        var rows: [MessageSummary] = []
        for var d in drafts {
            guard let id = d.id, !id.rawValue.isEmpty else { continue }
            if d.accountId.rawValue.isEmpty {
                d.accountId = k.account
            }
            let s = PendingDraft.summary(d, folder: k.folder, sender: sender)
            guard pending[s.id] == nil else { continue }
            pending[s.id] = d
            rows.append(s)
        }
        return rows
    }

    /// The draft whose row `id` is, while the list shows it
    /// (pending_drafts.go `pendingDraft`).
    public func pendingDraft(_ id: MessageID) -> Draft? {
        guard let d = pending[id], message(id) != nil else { return nil }
        return d
    }

    /// Whether the list shows a pending draft's row (pending_drafts.go
    /// `hasPending`).
    public var hasPending: Bool {
        pending.keys.contains { message($0) != nil }
    }

    /// Whether the list is the Drafts folder of account `acc`, not a search
    /// over it (pending_drafts.go `listsDraftsOf`).
    public func listsDrafts(of acc: AccountID) -> Bool {
        guard !search.active, let k = listFolder, !k.isUnified else { return false }
        return k.account == acc && folderRole(k) == .drafts
    }

    /// Whether the daemon can be asked about `s` as a message on the
    /// server: not a queued one (`inOutbox`) nor the row of a pending draft,
    /// which is no message at all. What the flags, the moves, the assistant
    /// and its panel take.
    public func isMail(_ s: MessageSummary) -> Bool {
        !PendingDraft.isRow(s.id) && !inOutbox(s)
    }
}
