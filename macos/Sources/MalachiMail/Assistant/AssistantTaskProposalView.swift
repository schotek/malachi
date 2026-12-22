// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// Tasks the assistant proposed (`AssistantPanelController.Content
/// .taskProposal`, docs/plans/tasks.md U17; the Omarchy client's card,
/// omarchy/gobridge/assistant_tasks.go and AssistantItem.qml, is the
/// reference): the card of `Tasks.proposalCardOf` over the
/// `TaskProposalStore`'s proposal (never the model's words). Each task with
/// its due date, the quoted sentence it comes from and its importance,
/// Edit… per task, a list popup, Add / Dismiss; after the user acted each
/// task's line and Show in Tasks. Every string is plain text
/// (`stringValue`). `AssistantEventProposalView` is its model.
@MainActor
final class AssistantTaskProposalView: NSView, AssistantItemView {
    /// What the card needs from the application.
    struct Hooks {
        /// The task lists known (the main window's task source).
        var lists: @MainActor () -> [TaskList] = { [] }
        /// Calls `f` when the lists may have changed; the card keeps the
        /// token it returns.
        var observeLists: @MainActor (@escaping @MainActor () -> Void) -> Any? = { _ in nil }
        /// Edit…: New Task prefilled with the task; `saved` runs after it
        /// was created.
        var edit: @MainActor (Tasks.Form, @escaping @MainActor () -> Void) -> Void = { _, _ in }
        /// Show in Tasks: the list the tasks went to with the first added
        /// task selected.
        var show: @MainActor (TaskProposal) -> Void = { _ in }
    }

    private let symbol = CalloutCard.symbolView()
    private let title = assistantLabel(size: 12, color: .secondaryLabelColor)
    private let note = assistantLabel(size: 12, color: .secondaryLabelColor)
    private let listLabel = NSTextField(labelWithString: "")
    private let listPopup = NSPopUpButton(frame: .zero, pullsDown: false)
    private let listLine: NSStackView
    private let itemsColumn = NSStackView()
    private let addButton = CapsuleButton(title: "", target: nil, action: nil)
    private let dismissButton = CapsuleButton(title: "", target: nil, action: nil)
    private let showButton = CapsuleButton(title: "", target: nil, action: nil)
    private let spinner = NSProgressIndicator()
    private let status = assistantLabel(size: 12, color: .secondaryLabelColor)
    /// Add, Dismiss, the spinner and Show in Tasks: a wrapping row, the
    /// Czech labels do not fit the panel's card on one line.
    private let buttons = FlowView(spacing: 6, lineSpacing: 6)

    private var id: String
    private weak var store: TaskProposalStore?
    private let hooks: Hooks
    private var token: BoardObserverToken?
    private var listsToken: Any?
    private var listIDs: [TaskListID] = []
    private var listTitles: [String] = []
    private var shownCard: Tasks.ProposalCard?

    init(_ content: AssistantPanelController.Content, store: TaskProposalStore?, hooks: Hooks) {
        if case .taskProposal(let id) = content {
            self.id = id
        } else {
            self.id = ""
        }
        self.store = store
        self.hooks = hooks
        listLine = NSStackView(views: [listLabel, listPopup])
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        CalloutCard.show("checklist", .info, in: symbol)
        listLabel.font = .systemFont(ofSize: 12)
        listLabel.textColor = .secondaryLabelColor
        listPopup.controlSize = .small
        listPopup.font = .systemFont(ofSize: 12)
        listPopup.target = self
        listPopup.action = #selector(listChosen(_:))
        listLine.orientation = .horizontal
        listLine.alignment = .centerY
        listLine.spacing = 6
        itemsColumn.orientation = .vertical
        itemsColumn.alignment = .leading
        itemsColumn.spacing = 10
        for (b, action) in [(addButton, #selector(add(_:))), (dismissButton, #selector(dismiss(_:))),
                            (showButton, #selector(show(_:)))] {
            b.target = self
            b.action = action
        }
        spinner.style = .spinning
        spinner.controlSize = .small
        spinner.isDisplayedWhenStopped = false
        buttons.usesAlignmentRects = true
        for v in [addButton, dismissButton, spinner, showButton] as [NSView] {
            buttons.addView(v)
        }
        let head = NSStackView(views: [symbol, title])
        head.orientation = .horizontal
        head.alignment = .centerY
        head.spacing = CalloutCard.spacing
        // As Omarchy: the tasks, then the list they go to, then the buttons.
        let column = NSStackView(views: [head, note, itemsColumn, listLine, status, buttons])
        column.orientation = .vertical
        column.alignment = .leading
        column.spacing = 8
        for v in [note, itemsColumn, status, buttons] {
            v.widthAnchor.constraint(equalTo: column.widthAnchor).isActive = true
        }
        CalloutCard.install(column, in: self, margins: NSEdgeInsets()).useOutlineStyle()
        token = store?.observe { [weak self] in self?.refresh() }
        listsToken = hooks.observeLists { [weak self] in self?.refresh() }
        refresh()
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    func accepts(_ content: AssistantPanelController.Content) -> Bool {
        if case .taskProposal = content { return true }
        return false
    }

    func update(_ content: AssistantPanelController.Content) {
        guard case .taskProposal(let id) = content, id != self.id else { return }
        self.id = id
        shownCard = nil
        refresh()
    }

    private var env: Tasks.Env { Cal.Env(zone: .current, locale: .current) }

    private func refresh() {
        guard let store else { return }
        let (proposal, phase) = store.proposal(id)
        guard phase == .ready, let proposal else {
            title.stringValue = phase == .missing ? Tasks.proposalExpired : L10n.T("Loading…")
            for v in [note, listLine, itemsColumn, status, buttons] as [NSView] {
                v.isHidden = true
            }
            return
        }
        let c = Tasks.proposalCardOf(proposal, now: Date(), env: env)
        let controls = Tasks.proposalControls(c, lists: hooks.lists(), chosen: store.list(id))
        title.stringValue = c.title
        note.stringValue = c.note
        note.isHidden = c.note.isEmpty
        renderLists(controls)
        listLabel.stringValue = c.listLabel
        if c != shownCard {
            renderItems(c)
        }
        shownCard = c
        itemsColumn.isHidden = false
        status.stringValue = c.status
        status.isHidden = c.status.isEmpty
        addButton.title = c.add
        addButton.isHidden = !controls.showAdd
        addButton.isEnabled = c.canAdd
        dismissButton.title = c.dismiss
        dismissButton.isHidden = !controls.showDismiss
        dismissButton.isEnabled = c.canDismiss
        showButton.title = controls.showInTasks
        showButton.isHidden = controls.showInTasks.isEmpty
        // Hidden, not only stopped: it would hold its place before Show in
        // Tasks.
        spinner.isHidden = !c.busy
        if c.busy { spinner.startAnimation(nil) } else { spinner.stopAnimation(nil) }
        buttons.isHidden = addButton.isHidden && dismissButton.isHidden && showButton.isHidden && !c.busy
        buttons.needsLayout = true
        buttons.invalidateIntrinsicContentSize()
    }

    /// The list popup: the writable lists ("List · CAPSULE"), the chosen
    /// one selected; it works while Add does and there is a choice.
    private func renderLists(_ controls: Tasks.ProposalControls) {
        let ids = controls.lists.map(\.id)
        let titles = controls.lists.map { Tasks.listWithCapsule($0) }
        if ids != listIDs || titles != listTitles {
            listIDs = ids
            listTitles = titles
            listPopup.removeAllItems()
            for t in titles {
                listPopup.addItem(withTitle: t)
            }
        }
        if let chosen = controls.list, let i = listIDs.firstIndex(of: chosen) {
            listPopup.selectItem(at: i)
        }
        listPopup.isEnabled = controls.listEnabled
        listLine.isHidden = listIDs.isEmpty
    }

    private func renderItems(_ c: Tasks.ProposalCard) {
        for v in itemsColumn.arrangedSubviews {
            itemsColumn.removeArrangedSubview(v)
            v.removeFromSuperview()
        }
        for v in c.items {
            let block = itemBlock(v)
            itemsColumn.addArrangedSubview(block)
            block.widthAnchor.constraint(equalTo: itemsColumn.widthAnchor).isActive = true
        }
    }

    /// One task: its title with Edit…, its due date with the quoted
    /// sentence it comes from and its importance, its line after the user
    /// acted.
    private func itemBlock(_ v: Tasks.ProposalItemView) -> NSView {
        let name = assistantLabel(v.title, size: 13)
        name.font = .boldSystemFont(ofSize: 13)
        let edit = CapsuleButton(title: Tasks.proposalEdit, target: self, action: #selector(editItem(_:)))
        edit.tag = v.index
        edit.isHidden = !v.canEdit
        let head = NSStackView(views: [name, edit])
        head.orientation = .horizontal
        head.alignment = .firstBaseline
        head.spacing = 6
        name.setContentHuggingPriority(.init(1), for: .horizontal)
        var rows: [NSView] = [head]
        for line in [v.due, v.quote, v.importance] where !line.isEmpty {
            rows.append(assistantLabel(line, size: 12))
        }
        if !v.state.isEmpty {
            rows.append(assistantLabel(v.state, size: 12, color: v.failed ? .systemRed : .secondaryLabelColor))
        }
        let block = NSStackView(views: rows)
        block.orientation = .vertical
        block.alignment = .leading
        block.spacing = 2
        for r in rows {
            r.widthAnchor.constraint(equalTo: block.widthAnchor).isActive = true
        }
        return block
    }

    // MARK: Actions

    @objc private func listChosen(_ sender: Any?) {
        let i = listPopup.indexOfSelectedItem
        guard listIDs.indices.contains(i) else { return }
        store?.setList(id, listIDs[i])
    }

    @objc private func add(_ sender: Any?) {
        store?.add(id) { error in
            if error != nil {
                NSSound.beep()
            }
        }
    }

    @objc private func dismiss(_ sender: Any?) {
        store?.dismiss(id)
    }

    /// Edit…: New Task with the task in the card's list; once saved the
    /// proposal hears the task was made in the editor.
    @objc private func editItem(_ sender: NSButton) {
        guard let store, let p = store.proposal(id).proposal else { return }
        let index = sender.tag
        guard let shownCard, shownCard.items.contains(where: { $0.index == index && $0.canEdit }),
              let form = Tasks.fromProposalItem(p, index: index, list: store.list(id) ?? p.listId, now: Date(), env: env)
        else { return }
        let proposalID = id
        hooks.edit(form) { [weak store] in
            store?.edited(proposalID, index: index)
        }
    }

    /// Show in Tasks.
    @objc private func show(_ sender: Any?) {
        guard let p = store?.proposal(id).proposal else { return }
        hooks.show(p)
    }
}
