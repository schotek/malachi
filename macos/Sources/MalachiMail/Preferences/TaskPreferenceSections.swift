// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The tasks' part of Settings → Calendar (docs/plans/tasks.md W5, §17;
/// the Omarchy client's omarchy/gobridge/tasks_prefs.go is the reference)
/// over `TaskPreferencesController`: sections of their own after the
/// calendar's sections, before Add CalDAV Calendar…. First the group Tasks
/// with "Tasks in Week and Month", "Hide Done Tasks" and the default list
/// as a row with a choice of the lists that can take a new task; then a
/// section per account (its name and kind capsule) with "Synchronize
/// Tasks", its state sentence with Allow Tasks… when the tasks' consent is
/// missing, and its lists, each with the check box that shows it, its
/// colour and "default"; the local list's section ("This Computer") last
/// with its note. Everything shown is the daemon's plain text. The rows are
/// rebuilt only when what they list changes; switches, check boxes and
/// choices follow in place.
@MainActor
final class TaskPreferenceSections: NSObject {
    let controller: TaskPreferencesController
    /// The part's column, added to the page.
    let host = prefsColumn(spacing: 24)

    private let displayGroup = PreferencesGroupView(title: Tasks.viewTitle)
    private let inCalendarSwitch = NSSwitch()
    private let hideDonePopup = NSPopUpButton(frame: .zero, pullsDown: false)
    private let defaultPopup = NSPopUpButton(frame: .zero, pullsDown: false)
    private var defaultRow: PreferenceRowView!
    private var hideDoneShown: [Int] = []
    private var defaultChoices: [Tasks.ListRow] = []

    private let accountsHost = prefsColumn(spacing: 24)
    private var shape: [String] = []
    private var groups: [Tasks.AccountGroup] = []
    private var syncSwitches: [(AccountID, NSSwitch)] = []
    private var listChecks: [(TaskListID, NSButton)] = []
    private var settingsTokens: [Settings.ChangeToken] = []
    private var syncing = false

    /// The account sections by account title (`MALACHI_START`).
    private(set) var sectionViews: [(name: String, view: NSView)] = []

    init(controller: TaskPreferencesController) {
        self.controller = controller
        super.init()
        build()
    }

    func start() {
        controller.onChange = { [weak self] in self?.render() }
        controller.start()
        if let settings = AppState.current?.settings {
            settingsTokens = [Settings.Key.tasksInCalendar, .tasksHideDoneDays].map { key in
                settings.onChange(key) { [weak self] in self?.render() }
            }
        }
        render()
    }

    func stop() {
        controller.stop()
        controller.onChange = nil
        settingsTokens.forEach { $0.cancel() }
        settingsTokens = []
    }

    // MARK: Building

    private func build() {
        inCalendarSwitch.target = self
        inCalendarSwitch.action = #selector(inCalendarChanged(_:))
        hideDonePopup.target = self
        hideDonePopup.action = #selector(hideDoneChanged(_:))
        defaultPopup.target = self
        defaultPopup.action = #selector(defaultChanged(_:))
        defaultRow = PreferenceRowView(
            title: Tasks.listsHeading, subtitle: Tasks.emptyBody(.nothing, key: ""), trailing: defaultPopup)
        displayGroup.setRows([
            PreferenceRowView(title: Tasks.tasksInCalendarTitle, trailing: inCalendarSwitch),
            PreferenceRowView(title: Tasks.hideDoneTitle, trailing: hideDonePopup),
            defaultRow,
        ])
        prefsAddFilling(displayGroup, to: host)
        prefsAddFilling(accountsHost, to: host)
    }

    // MARK: Rendering

    func render() {
        syncing = true
        defer { syncing = false }
        let c = controller
        let gs = c.groups
        inCalendarSwitch.state = c.tasksInCalendar ? .on : .off
        let choices = c.hideDoneChoices
        if hideDoneShown != choices.map(\.days) {
            hideDoneShown = choices.map(\.days)
            hideDonePopup.removeAllItems()
            hideDonePopup.addItems(withTitles: choices.map(\.title))
        }
        hideDonePopup.selectItem(at: hideDoneShown.firstIndex(of: c.hideDoneDays) ?? -1)

        // The default list: the lists that can take a new task.
        let writable = gs.flatMap(\.lists).filter { !$0.readOnly }
        if writable.map(\.id) != defaultChoices.map(\.id) || writable.map(\.title) != defaultChoices.map(\.title) {
            defaultPopup.removeAllItems()
            defaultPopup.addItems(withTitles: writable.map(\.title))
        }
        defaultChoices = writable
        defaultPopup.selectItem(at: writable.firstIndex { $0.isDefault } ?? -1)
        defaultRow.isHidden = writable.isEmpty

        renderGroups(gs)
    }

    /// What a group's rows list (the switches' and check boxes' values
    /// follow in place).
    private static func shape(_ gs: [Tasks.AccountGroup]) -> [String] {
        gs.map { g in
            ([g.accountId?.rawValue ?? "", g.title, g.capsule, g.syncTitle, g.status, "\(g.consent)", g.note, "\(g.local)"]
                + g.lists.map { "\($0.id.rawValue)\u{1f}\($0.title)\u{1f}\($0.color)\u{1f}\($0.isDefault)" })
                .joined(separator: "\u{1e}")
        }
    }

    private func renderGroups(_ gs: [Tasks.AccountGroup]) {
        groups = gs
        let s = Self.shape(gs)
        if s != shape {
            shape = s
            rebuild(gs)
        }
        for (id, sw) in syncSwitches {
            sw.state = gs.first { $0.accountId == id }?.sync ?? false ? .on : .off
        }
        let visible = Dictionary(gs.flatMap(\.lists).map { ($0.id, $0.visible) }, uniquingKeysWith: { a, _ in a })
        for (id, check) in listChecks {
            check.state = visible[id] ?? false ? .on : .off
        }
    }

    private func rebuild(_ gs: [Tasks.AccountGroup]) {
        for v in accountsHost.arrangedSubviews {
            accountsHost.removeArrangedSubview(v)
            v.removeFromSuperview()
        }
        syncSwitches = []
        listChecks = []
        sectionViews = []
        for g in gs {
            let section = prefsColumn(spacing: 12)
            prefsAddFilling(header(g), to: section)
            let group = PreferencesGroupView(title: nil, description: g.note)
            var rows: [NSView] = []
            if !g.local, let id = g.accountId {
                let sw = NSSwitch()
                sw.target = self
                sw.action = #selector(syncChanged(_:))
                sw.tag = syncSwitches.count
                syncSwitches.append((id, sw))
                rows.append(PreferenceRowView(title: g.syncTitle, trailing: sw))
            }
            if g.consent, let id = g.accountId {
                let b = NSButton(title: Tasks.allowTasks, target: self, action: #selector(allowClicked(_:)))
                b.bezelStyle = .rounded
                b.keyEquivalent = ""
                b.identifier = NSUserInterfaceItemIdentifier(id.rawValue)
                rows.append(PreferenceRowView(title: g.status.isEmpty ? Tasks.allowTasks : g.status, trailing: b))
            } else if !g.status.isEmpty {
                rows.append(PreferenceRowView(title: g.status))
            }
            for l in g.lists {
                let row = prefsCalendarRow(
                    name: l.title, color: l.color, note: l.isDefault ? Tasks.defaultBadge : "", checked: l.visible,
                    canToggle: true, target: self, action: #selector(listToggled(_:)), tag: listChecks.count)
                if let check = Self.checkbox(in: row) {
                    listChecks.append((l.id, check))
                }
                rows.append(row)
            }
            group.setRows(rows)
            prefsAddFilling(group, to: section)
            prefsAddFilling(section, to: accountsHost)
            sectionViews.append((g.title, section))
        }
    }

    /// A section's heading: the account's address (the local group's
    /// title) and its kind capsule, as the calendar's sections.
    private func header(_ g: Tasks.AccountGroup) -> NSView {
        let name = NSTextField(labelWithString: g.title)
        name.font = .systemFont(ofSize: 15, weight: .semibold)
        name.lineBreakMode = .byTruncatingTail
        name.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        let badge = PillLabel()
        badge.font = Typo.sidebarKindBadge
        badge.textColor = .secondaryLabelColor
        badge.stringValue = g.capsule
        badge.isHidden = g.capsule.isEmpty
        let h = NSStackView()
        h.setViews([name, badge], in: .leading)
        h.orientation = .horizontal
        h.alignment = .centerY
        h.spacing = 8
        h.detachesHiddenViews = true
        return h
    }

    /// The check box of a list's row (`prefsCalendarRow`).
    private static func checkbox(in v: NSView) -> NSButton? {
        for s in v.subviews {
            if let b = s as? NSButton, b.action == #selector(listToggled(_:)) {
                return b
            }
            if let b = checkbox(in: s) {
                return b
            }
        }
        return nil
    }

    // MARK: Actions

    @objc private func inCalendarChanged(_ sender: Any?) {
        guard !syncing else { return }
        controller.setTasksInCalendar(inCalendarSwitch.state == .on)
        render()
    }

    @objc private func hideDoneChanged(_ sender: Any?) {
        guard !syncing else { return }
        let i = hideDonePopup.indexOfSelectedItem
        guard hideDoneShown.indices.contains(i) else { return }
        controller.setHideDoneDays(hideDoneShown[i])
        render()
    }

    @objc private func defaultChanged(_ sender: Any?) {
        guard !syncing else { return }
        let i = defaultPopup.indexOfSelectedItem
        guard defaultChoices.indices.contains(i) else { return }
        let id = defaultChoices[i].id
        Task { [weak self] in
            await self?.controller.setDefault(id)
            self?.render()
        }
    }

    @objc private func syncChanged(_ sender: NSSwitch) {
        guard !syncing, syncSwitches.indices.contains(sender.tag) else { return }
        let id = syncSwitches[sender.tag].0
        let on = sender.state == .on
        Task { [weak self] in
            await self?.controller.setSync(id, on)
            // A refusal shows the stored state again.
            self?.render()
        }
    }

    @objc private func listToggled(_ sender: NSButton) {
        guard !syncing, listChecks.indices.contains(sender.tag) else { return }
        controller.setVisible(listChecks[sender.tag].0, sender.state == .on)
    }

    @objc private func allowClicked(_ sender: NSButton) {
        guard let raw = sender.identifier?.rawValue, !raw.isEmpty else { return }
        controller.signIn(AccountID(rawValue: raw))
    }
}
