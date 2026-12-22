// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

// Create Task… of Mail (docs/plans/tasks.md U15; the Omarchy client's
// ActionsController::taskMessage and MailApp::createTaskFromMessage are
// the reference): New Task prefilled from the one selected message of the
// main window's list (a conversation row's newest folder member), its
// subject the title, wholly selected, the message a removable link;
// nothing is stored before Save. Not in the outbox or the drafts, not for
// an issue's event, not in a message window (as Omarchy). The list's
// context menu, Message ▸ Create Task… and More Actions send it; the Task
// pill of a row with an open linked task is MessageCellView's.

extension MainWindowController {
    /// The message Create Task… acts on; nil where it is not offered.
    var taskMessage: MessageSummary? {
        guard mode == .mail, let mac = messageActions as? MessageActionsController else { return nil }
        let rows = mac.list.selectedRows
        guard rows.count == 1, let s = rows.first?.message else { return nil }
        let drafts = mac.actions.mailbox.model.inDrafts(s)
        return Tasks.offersFromMessage(s, outbox: mac.flags.outbox, drafts: drafts) ? s : nil
    }

    /// Create Task…: New Task prefilled from `taskMessage`.
    @objc func createTask(_ sender: Any?) {
        guard let s = taskMessage else { return }
        tasksPage.createTaskFromMessage(MessageRef(accountId: s.accountId, messageId: s.id), subject: s.subject)
    }

    /// File ▸ New Task (⌃⌘N), in every mode.
    @objc func newTask(_ sender: Any?) {
        tasksPage.newTask(inTasks: tasksPageShown)
    }
}
