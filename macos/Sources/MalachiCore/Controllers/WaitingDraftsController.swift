// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation
import os

/// The drafts an assistant wrote that wait for the user: the hint in the
/// main window's status bar (ui/internal/window/waiting_drafts.go
/// `refreshWaitingDrafts`, `showWaitingDrafts`; what a click does is
/// `PendingDraft.waitingOpens`). The list is the daemon's (draft.list with
/// `assistant`): the application asks for it whenever the accounts were
/// listed and after every notify.draftsChanged, in every mode.
@MainActor
public final class WaitingDraftsController {
    /// The waiting drafts, newest first; empty while nothing is known.
    public private(set) var drafts: [Draft] = []
    /// `drafts` were replaced.
    public var onChange: (@MainActor () -> Void)?

    private let mailbox: MailboxController
    private var gen = 0
    private let log = Logger(subsystem: "io.github.schotek.Malachi", category: "drafts")

    public init(mailbox: MailboxController) {
        self.mailbox = mailbox
    }

    /// The hint (`PendingDraft.waitingText`); "" hides it.
    public var text: String { PendingDraft.waitingText(drafts) }
    /// What a click on it does.
    public var tooltip: String { PendingDraft.waitingTooltip(drafts) }

    /// Asks the daemon which drafts wait. A daemon from before the list
    /// refuses the call: no hint.
    public func refresh() {
        gen += 1
        let my = gen
        mailbox.perform(API.DraftList.self, DraftListParams(accountId: "", assistant: true)) { [weak self] outcome in
            guard let self, my == self.gen else { return }
            switch outcome {
            case .success(let res):
                self.show(res.drafts)
            case .failure(let err):
                self.log.debug("draft.list assistant: \(String(describing: err), privacy: .public)")
                self.show([])
            }
        }
    }

    /// Without a daemon nothing is known until the accounts are listed
    /// again.
    public func handleConnection(_ state: ConnectionController.ConnectionState) {
        switch state {
        case .unavailable, .protocolMismatch, .otherDaemon, .stopping:
            gen += 1
            show([])
        case .connecting, .connected, .infoFailed:
            break
        }
    }

    private func show(_ list: [Draft]) {
        drafts = list
        onChange?()
    }
}
