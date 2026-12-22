// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// What the user can do with a case, in one place for the three ways to
/// ask: the List's toolbar (through the window's validated actions), the
/// panel's action bar and the detail's buttons, and the context menus of
/// rows and cards. Done, Remind, Archive, Unstar and Discard go to the
/// board controller; Reply and Show in Mail need the mail, so the window
/// installs them (`onReply`, `onShowInMail`, set from the application's
/// integration). Reply on a case with a suggested reply edits it inline
/// instead (`replyHost`, the page's `BoardReplyEditorHost`). The invented
/// sample cases (`samples`) have no message behind them: those show
/// `Board.Text.later` there, as the placeholders did. Swift-first, like
/// `Board`.
@MainActor
final class BoardActions {
    let controller: BoardController
    /// The board runs on the invented samples (`MALACHI_BOARD_SAMPLES`).
    let samples: Bool

    /// Reply to `target` in account `account` (a comment on an issue
    /// tracker's account).
    var onReply: (@MainActor (AccountID, Board.ReplyTarget) -> Void)?
    /// Switch to Mail and show the case's conversation.
    var onShowInMail: (@MainActor (Board.Case) -> Void)?
    /// Opens New Event filled from the case's deadline (the window links
    /// the event once saved); nil offers no Add to Calendar….
    var onAddToCalendar: (@MainActor (Board.Case) -> Void)?
    /// Shows the event in Calendar on the deadline's day (the deadline's
    /// In Calendar).
    var onShowEvent: (@MainActor (EventID, Date?) -> Void)?
    /// Asks before Discard deletes the draft; nil asks nothing.
    var confirmDiscard: (@MainActor () async -> Bool)?
    /// Asks before Delete with the case's subject (when Move to Trash
    /// asks); nil asks nothing.
    var confirmTrash: (@MainActor (String) async -> Bool)?
    /// A short message over the page.
    var onToast: (@MainActor (String) -> Void)?
    /// The board's Suggest Reply (the application's one); nil offers none.
    var suggestion: BoardReplyController?
    /// What the inline reply editor needs of the application (set by the
    /// window, also for the samples, whose development hook uses it).
    var inlineReply: BoardReplyEditorHost.Environment?
    /// The page's inline reply editor (the page owns it).
    weak var replyHost: BoardReplyEditorHost?
    /// What the detail's conversation cards need of Mail to show a
    /// message's HTML (set by the application; nil keeps them text).
    var mailBodies: BoardMailBodies?
    /// The window's tasks (`MainWindowController.tasksPage`) for Add to
    /// Tasks… at a to-do and To Tasks… at the deadline
    /// (Tasks/BoardTaskLinks.swift); nil offers neither.
    var tasksPage: (@MainActor () -> TasksPageController?)?

    init(controller: BoardController, samples: Bool) {
        self.controller = controller
        self.samples = samples
    }

    /// The case as the source has it.
    func boardCase(_ id: Board.CaseID) -> Board.Case? {
        controller.source.snapshot.cases.first { $0.id == id }
    }

    // MARK: What can be done

    /// Reply answers in a compose window, or edits the case's suggested
    /// reply inline.
    func canReply(_ id: Board.CaseID) -> Bool {
        guard let c = boardCase(id) else { return false }
        return samples || (c.reply != nil && onReply != nil) || replyHost?.editsInline(id) == true
    }

    /// Unstar is offered (`Board.canUnstar`: on the board because of a star,
    /// not done).
    func canUnstar(_ id: Board.CaseID) -> Bool {
        guard let c = boardCase(id) else { return false }
        return Board.canUnstar(c)
    }

    /// Archive moves the inbox messages where the account can and marks the
    /// case done; without anything to move it only marks it done (the
    /// toast says so, `Board.Text.archived`), which a done case is already.
    func canArchive(_ id: Board.CaseID) -> Bool {
        guard let c = boardCase(id) else { return false }
        return c.canArchive || !c.visibility.isDone
    }

    /// Delete moves the case's received messages to the trash where its
    /// account can delete (an issue tracker cannot), also on a done case.
    func canDelete(_ id: Board.CaseID) -> Bool {
        guard let c = boardCase(id) else { return false }
        return controller.source.snapshot.accounts.first { $0.id == c.account }?.canDelete ?? false
    }

    func canShowInMail(_ id: Board.CaseID) -> Bool {
        guard let c = boardCase(id) else { return false }
        return samples || ((c.reply != nil || c.latestMessage != nil) && onShowInMail != nil)
    }

    /// Add to Calendar… for the case's deadline (`Board.deadlineOffered`:
    /// one that counts, no event of it yet, not done); the samples offer
    /// it and say it is for later.
    func canAddToCalendar(_ id: Board.CaseID) -> Bool {
        guard let c = boardCase(id) else { return false }
        return Board.deadlineOffered(c, annotated: controller.source.snapshot.annotated)
            && (samples || onAddToCalendar != nil)
    }

    /// Show in Calendar for the event made of the case's deadline.
    func canShowDeadlineEvent(_ id: Board.CaseID) -> Bool {
        guard let c = boardCase(id) else { return false }
        return Board.deadlineLinked(c, annotated: controller.source.snapshot.annotated) != nil && onShowEvent != nil
    }

    func isSnoozed(_ id: Board.CaseID) -> Bool {
        boardCase(id)?.visibility.remindAt != nil
    }

    // MARK: Doing it

    /// Done, or Move Back to Board for a done case.
    func toggleDone(_ id: Board.CaseID) {
        guard let c = boardCase(id) else { return }
        if c.visibility.isDone {
            controller.reopen(id)
        } else {
            controller.markDone(id)
        }
    }

    func remind(_ id: Board.CaseID, until: Date?) {
        controller.remind(id, until: until)
    }

    func archive(_ id: Board.CaseID) {
        guard canArchive(id) else { return }
        controller.archive(id)
    }

    /// Delete (`board.trash`), after `confirmTrash`; the toast offers Undo
    /// as Archive's.
    func trash(_ id: Board.CaseID) {
        guard canDelete(id), let c = boardCase(id) else { return }
        guard let confirmTrash else {
            controller.trash(id)
            return
        }
        // The case's subject, cleaned as the detail's title (a hostile
        // string, shown as text).
        let subject = Board.cleanLine(c.subject, max: 300)
        Task { @MainActor [weak self] in
            guard await confirmTrash(subject), let self, self.canDelete(id) else { return }
            self.controller.trash(id)
        }
    }

    /// With a suggested reply its inline editor takes the keyboard (the
    /// case is selected for it); otherwise, also when that reply could not
    /// be opened, a compose window answers.
    func reply(_ id: Board.CaseID) {
        guard let c = boardCase(id) else { return }
        if let replyHost, replyHost.editsInline(id) {
            replyHost.focusReply(id)
            return
        }
        guard let target = c.reply, let onReply else {
            if samples {
                onToast?(Board.Text.later)
            }
            return
        }
        onReply(c.account, target)
    }

    /// Removes the star that keeps the case hot (`board.unflag`).
    func unstar(_ id: Board.CaseID) {
        guard canUnstar(id) else { return }
        controller.unflag(id)
    }

    /// Deletes the samples' suggested reply, after the question the compose
    /// window asks before discarding a message (the daemon's board discards
    /// from the inline editor's own Discard).
    func discardDraft(_ id: Board.CaseID) {
        guard let confirmDiscard else {
            controller.discardDraft(id)
            return
        }
        Task { @MainActor [weak self] in
            guard await confirmDiscard(), let self else { return }
            self.controller.discardDraft(id)
        }
    }

    func showInMail(_ id: Board.CaseID) {
        guard let c = boardCase(id) else { return }
        guard !samples, let onShowInMail, c.reply != nil || c.latestMessage != nil else {
            if samples {
                onToast?(Board.Text.later)
            }
            return
        }
        onShowInMail(c)
    }

    /// Add to Calendar…: New Event filled from the case's deadline. Nothing
    /// is created until that window is saved.
    func addToCalendar(_ id: Board.CaseID) {
        guard canAddToCalendar(id), let c = boardCase(id) else { return }
        guard !samples, let onAddToCalendar else {
            onToast?(Board.Text.later)
            return
        }
        onAddToCalendar(c)
    }

    /// Show in Calendar: the event made of the case's deadline.
    func showDeadlineEvent(_ id: Board.CaseID) {
        guard let c = boardCase(id),
              let event = Board.deadlineLinked(c, annotated: controller.source.snapshot.annotated)
        else { return }
        onShowEvent?(event, c.annotation?.due)
    }

    // MARK: Suggest Reply

    /// The detail's Suggest Reply control for case `id` (Core's view),
    /// titled ✦ Suggest Follow-up where the reply nudges the user's own
    /// message (`Board.isFollowUp`).
    func suggestReplyView(_ id: Board.CaseID) -> Board.SuggestReplyView {
        guard let suggestion, let c = suggestable(id) else { return .hidden }
        return suggestion.view(for: c, in: controller.source.snapshot, samples: samples)
    }

    /// ✦ Suggest Reply for case `id` with the user's `instruction`.
    func suggestReply(_ id: Board.CaseID, instruction: String) {
        guard let suggestion, let c = suggestable(id) else { return }
        suggestion.start(c, instruction: instruction)
    }

    /// The case as Suggest Reply sees it: a suggested reply deleted
    /// elsewhere (`BoardReplyEditorHost.draftGone`) counts as none, so a
    /// new one can be asked for; the new link replaces the old.
    private func suggestable(_ id: Board.CaseID) -> Board.Case? {
        guard var c = boardCase(id) else { return nil }
        if c.draft != nil, replyHost?.draftGone(id) == true {
            c.draft = nil
        }
        return c
    }

    /// Stop of the suggested reply under way.
    func stopSuggestedReply() {
        suggestion?.cancel()
    }

    // MARK: Menus

    /// Remind…'s menu: the presets with their time under the title, and
    /// for a snoozed case the item that ends the remind.
    func remindMenu(for id: Board.CaseID) -> NSMenu {
        let menu = NSMenu()
        for preset in controller.remindPresets() {
            // The title with its time under it where the menu can show a
            // subtitle; else the whole item on one line (`label`).
            let item: NSMenuItem
            if #available(macOS 14.4, *) {
                item = BoardMenuAction.item(preset.title) { [weak self] in
                    self?.remind(id, until: preset.date)
                }
                item.subtitle = preset.when
            } else {
                item = BoardMenuAction.item(preset.label) { [weak self] in
                    self?.remind(id, until: preset.date)
                }
            }
            item.setAccessibilityLabel(preset.label)
            menu.addItem(item)
        }
        if isSnoozed(id) {
            menu.addItem(.separator())
            menu.addItem(BoardMenuAction.item(Board.Text.remindNoMore) { [weak self] in
                self?.remind(id, until: nil)
            })
        }
        return menu
    }

    /// Pops `menu` up under `view`, as the state pill's menu does.
    static func popUp(_ menu: NSMenu, under view: NSView) {
        menu.popUp(positioning: nil, at: NSPoint(x: 0, y: view.isFlipped ? view.bounds.maxY + 4 : -4), in: view)
    }
}
