// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// Events the assistant proposed (`AssistantPanelController.Content
/// .eventProposal`, docs/plans/assistant-event-proposals.md §5): the card of
/// `Cal.proposalCard` over the `EventProposalStore`'s proposal (never the
/// model's words). A calendar popup, each event with its time, rule,
/// left-out days, place, alerts and a disclosure of its dates, Edit… per
/// event, and Add / Dismiss; after the user acted, each event's line and
/// Show in Calendar. Every string is plain text (`stringValue`).
@MainActor
final class AssistantEventProposalView: NSView, AssistantItemView {
    /// A choice of the calendar popup.
    struct CalendarChoice: Equatable {
        var id: CalendarID
        var title: String
        var color: String
    }

    /// What the card needs from the application.
    struct Hooks {
        /// The writable calendars (the main window's calendar source).
        var calendars: @MainActor () -> [CalendarChoice] = { [] }
        /// Edit…: the event in a New Event window in that calendar;
        /// `saved` runs after it was created.
        var edit: @MainActor (EventInput, CalendarID?, @escaping @MainActor () -> Void) -> Void = { _, _, _ in }
        /// Show in Calendar of an added event.
        var show: @MainActor (Assistant.CalendarRef) -> Void = { _ in }
    }

    private let symbol = CalloutCard.symbolView()
    private let title = assistantLabel(size: 12, color: .secondaryLabelColor)
    private let note = assistantLabel(size: 12, color: .secondaryLabelColor)
    private let calendarLabel = NSTextField(labelWithString: "")
    private let calendarPopup = NSPopUpButton(frame: .zero, pullsDown: false)
    private let calendarLine: NSStackView
    private let itemsColumn = NSStackView()
    private let addButton = CapsuleButton(title: "", target: nil, action: nil)
    private let dismissButton = CapsuleButton(title: "", target: nil, action: nil)
    private let showButton = CapsuleButton(title: "", target: nil, action: nil)
    private let spinner = NSProgressIndicator()
    private let status = assistantLabel(size: 12, color: .secondaryLabelColor)
    private let buttons: NSStackView

    private var id: String
    private weak var store: EventProposalStore?
    private let hooks: Hooks
    private var token: BoardObserverToken?
    private var calendarIDs: [CalendarID] = []
    /// Item indexes whose dates are unfolded.
    private var unfolded: Set<Int> = []
    private var shownCard: Cal.ProposalCard?

    init(_ content: AssistantPanelController.Content, store: EventProposalStore?, hooks: Hooks) {
        if case .eventProposal(let id) = content {
            self.id = id
        } else {
            self.id = ""
        }
        self.store = store
        self.hooks = hooks
        calendarLine = NSStackView(views: [calendarLabel, calendarPopup])
        buttons = NSStackView(views: [addButton, dismissButton, spinner, showButton])
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        CalloutCard.show("calendar.badge.plus", .info, in: symbol)
        calendarLabel.font = .systemFont(ofSize: 12)
        calendarLabel.textColor = .secondaryLabelColor
        calendarPopup.controlSize = .small
        calendarPopup.font = .systemFont(ofSize: 12)
        calendarPopup.target = self
        calendarPopup.action = #selector(calendarChosen(_:))
        calendarLine.orientation = .horizontal
        calendarLine.alignment = .centerY
        calendarLine.spacing = 6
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
        buttons.orientation = .horizontal
        buttons.spacing = 6
        let head = NSStackView(views: [symbol, title])
        head.orientation = .horizontal
        head.alignment = .centerY
        head.spacing = CalloutCard.spacing
        let column = NSStackView(views: [head, note, calendarLine, itemsColumn, status, buttons])
        column.orientation = .vertical
        column.alignment = .leading
        column.spacing = 8
        for v in [note, itemsColumn, status] {
            v.widthAnchor.constraint(equalTo: column.widthAnchor).isActive = true
        }
        CalloutCard.install(column, in: self, margins: NSEdgeInsets()).useOutlineStyle()
        token = store?.observe { [weak self] in self?.refresh() }
        refresh()
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    func accepts(_ content: AssistantPanelController.Content) -> Bool {
        if case .eventProposal = content { return true }
        return false
    }

    func update(_ content: AssistantPanelController.Content) {
        guard case .eventProposal(let id) = content, id != self.id else { return }
        self.id = id
        unfolded = []
        shownCard = nil
        refresh()
    }

    private var env: Cal.Env { Cal.Env(zone: .current, locale: .current) }

    private func refresh() {
        guard let store else { return }
        let (proposal, phase) = store.proposal(id)
        guard phase == .ready, let proposal else {
            title.stringValue = phase == .missing ? Cal.proposalExpired : L10n.T("Loading…")
            for v in [note, calendarLine, itemsColumn, status, buttons] as [NSView] {
                v.isHidden = true
            }
            return
        }
        let c = Cal.proposalCard(proposal, env: env)
        title.stringValue = c.title
        note.stringValue = c.note
        note.isHidden = c.note.isEmpty
        renderCalendars(chosen: store.calendar(id), locked: !c.canAdd)
        calendarLabel.stringValue = c.calendarLabel
        if c != shownCard {
            renderItems(c, proposal)
        }
        shownCard = c
        status.stringValue = c.status
        status.isHidden = c.status.isEmpty
        addButton.title = c.add
        addButton.isHidden = !c.canAdd && !c.busy
        addButton.isEnabled = c.canAdd
        dismissButton.title = c.dismiss
        dismissButton.isHidden = !c.canDismiss && !c.busy
        dismissButton.isEnabled = c.canDismiss
        showButton.title = c.showInCalendar
        showButton.isHidden = c.showInCalendar.isEmpty || c.busy
        if c.busy { spinner.startAnimation(nil) } else { spinner.stopAnimation(nil) }
        buttons.isHidden = addButton.isHidden && dismissButton.isHidden && showButton.isHidden && !c.busy
        itemsColumn.isHidden = false
    }

    /// The calendar popup: the writable calendars, the chosen one selected.
    /// The proposal's own calendar stays a choice even when the source has
    /// not listed it (yet).
    private func renderCalendars(chosen: CalendarID?, locked: Bool) {
        var choices = hooks.calendars()
        if let chosen, !choices.contains(where: { $0.id == chosen }) {
            choices.insert(CalendarChoice(id: chosen, title: chosen.rawValue, color: ""), at: 0)
        }
        if choices.map(\.id) != calendarIDs {
            calendarIDs = choices.map(\.id)
            calendarPopup.removeAllItems()
            for c in choices {
                calendarPopup.addItem(withTitle: c.title)
            }
        }
        if let chosen, let i = calendarIDs.firstIndex(of: chosen) {
            calendarPopup.selectItem(at: i)
        }
        calendarPopup.isEnabled = !locked && calendarIDs.count > 1
        calendarLine.isHidden = calendarIDs.isEmpty
    }

    private func renderItems(_ c: Cal.ProposalCard, _ p: EventProposal) {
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

    /// One event: its title with Edit…, the lines that are not empty, the
    /// dates' disclosure and its line after the user acted.
    private func itemBlock(_ v: Cal.ProposalItemView) -> NSView {
        let name = assistantLabel(v.title, size: 13)
        name.font = .boldSystemFont(ofSize: 13)
        let edit = CapsuleButton(title: Cal.proposalEdit, target: self, action: #selector(editItem(_:)))
        edit.tag = v.index
        edit.isHidden = !v.canEdit
        let head = NSStackView(views: [name, edit])
        head.orientation = .horizontal
        head.alignment = .firstBaseline
        head.spacing = 6
        name.setContentHuggingPriority(.init(1), for: .horizontal)
        var rows: [NSView] = [head]
        for line in [v.when, v.repeatText, v.except, v.location, v.alerts] where !line.isEmpty {
            rows.append(assistantLabel(line, size: 12))
        }
        if !v.dates.isEmpty {
            let open = unfolded.contains(v.index)
            // A flat button with a chevron: a disclosure bezel shows only
            // its triangle, not the title.
            let toggle = NSButton(title: v.dates, target: self, action: #selector(toggleDates(_:)))
            toggle.isBordered = false
            toggle.image = NSImage(systemSymbolName: open ? "chevron.down" : "chevron.right", accessibilityDescription: nil)
            toggle.imagePosition = .imageLeading
            toggle.imageHugsTitle = true
            toggle.contentTintColor = .controlAccentColor
            toggle.tag = v.index
            toggle.font = .systemFont(ofSize: 12)
            toggle.setAccessibilityExpanded(open)
            rows.append(toggle)
            if open {
                let list = (v.dateList + (v.more.isEmpty ? [] : [v.more])).joined(separator: "\n")
                rows.append(assistantLabel(list, size: 12, color: .secondaryLabelColor))
            }
        }
        if !v.state.isEmpty {
            rows.append(assistantLabel(v.state, size: 12, color: v.failed ? .systemRed : .secondaryLabelColor))
        }
        if !v.warning.isEmpty {
            rows.append(assistantLabel(v.warning, size: 12, color: .systemOrange))
        }
        let block = NSStackView(views: rows)
        block.orientation = .vertical
        block.alignment = .leading
        block.spacing = 2
        for r in rows where r !== head {
            if r is NSTextField {
                r.widthAnchor.constraint(equalTo: block.widthAnchor).isActive = true
            }
        }
        head.widthAnchor.constraint(equalTo: block.widthAnchor).isActive = true
        return block
    }

    // MARK: Actions

    @objc private func calendarChosen(_ sender: Any?) {
        let i = calendarPopup.indexOfSelectedItem
        guard calendarIDs.indices.contains(i) else { return }
        store?.setCalendar(id, calendarIDs[i])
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

    @objc private func toggleDates(_ sender: NSButton) {
        if unfolded.contains(sender.tag) {
            unfolded.remove(sender.tag)
        } else {
            unfolded.insert(sender.tag)
        }
        shownCard = nil
        refresh()
    }

    @objc private func editItem(_ sender: NSButton) {
        guard let store, let p = store.proposal(id).proposal, p.items.indices.contains(sender.tag) else { return }
        let index = sender.tag
        let proposalID = id
        hooks.edit(p.items[index].event, store.calendar(id)) { [weak store] in
            store?.edited(proposalID, index: index)
        }
    }

    /// Show in Calendar: the first added event at its first date.
    @objc private func show(_ sender: Any?) {
        guard let p = store?.proposal(id).proposal,
              let it = p.items.first(where: { $0.state == .created && $0.eventId != nil }),
              let eventID = it.eventId else { return }
        let first = it.occurrences.first
        hooks.show(Assistant.CalendarRef(eventID: eventID.rawValue, start: first?.start, date: first?.startDate))
    }
}
