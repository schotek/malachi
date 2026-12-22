// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// Settings → Sync (GTK syncgroup_page.go, `sync_page` in
/// preferences.blp; docs/plans/instance-sync.md §7) over the application's
/// sync group (`AppSyncGroup`): the page by the group's phase as
/// `SyncGroupController.State` says it. Without a web storage account the
/// sentence and Open Integrations; without a group the storage account (a
/// choice when there are several), why an earlier group ended and Set Up
/// Sync…; in a group the status line with Sync Now (or Unlock… while
/// locked), this computer's name, the conflicts with Resolve…, the changes
/// that wait, the remembered key, the computers with Remove…, the switches
/// of what is shared (for a daemon that knows them) and Change Password…,
/// Lock and Leave the Sync Group…; the progress and the last error under
/// them. Every text is the controller's; names of other computers are
/// plain text (`stringValue`).
@MainActor
final class SyncPaneViewController: PreferencesPaneViewController {
    private var group: AppSyncGroup?
    private var removeObserver: (@MainActor () -> Void)?

    private let intro = PrefsWrappingLabel("", color: .secondaryLabelColor)

    // Without a group.
    private let setupGroup = PreferencesGroupView()
    private let openIntegrations = NSButton(title: "", target: nil, action: nil)
    private let storagePopup = NSPopUpButton()
    private let setupButton = NSButton(title: "", target: nil, action: nil)
    private var noStorageRow: PreferenceRowView!
    private var storageRow: PreferenceRowView!
    private var endedRow: PreferenceRowView!
    private var setupRow: PreferenceRowView!

    // The group.
    private let statusGroup = PreferencesGroupView()
    private let unlockButton = NSButton(title: "", target: nil, action: nil)
    private let syncNowButton = NSButton(title: "", target: nil, action: nil)
    private let resolveButton = NSButton(title: "", target: nil, action: nil)
    private var statusRow: PreferenceRowView!
    private var deviceRow: PreferenceRowView!
    private var conflictsRow: PreferenceRowView!
    private var waitingRow: PreferenceRowView!
    private var keyRow: PreferenceRowView!

    private var devicesGroup: PreferencesGroupView!
    private var sharedGroup: PreferencesGroupView!
    private let shareBoard = NSSwitch()
    private let shareSettings = NSSwitch()
    private let shareTasks = NSSwitch()
    private var shareTasksRow: PreferenceRowView!

    // The actions.
    private let actionsColumn = prefsColumn(spacing: 10)
    private let actionsRow = NSStackView()
    private let changePasswordButton = NSButton(title: "", target: nil, action: nil)
    private let lockButton = NSButton(title: "", target: nil, action: nil)
    private let leaveButton = NSButton(title: "", target: nil, action: nil)
    private let progressRow = NSStackView()
    private let progressSpinner = NSProgressIndicator()
    private let progressLabel = NSTextField(labelWithString: "")
    private let errorLabel = PrefsWrappingLabel("", size: 12, color: .systemRed)

    /// The storage accounts the popup lists, and what it was built for.
    private var storages: [AccountID] = []
    private var storagesKey = ""
    /// What the computers' rows were built for.
    private var devicesKey = ""
    /// A widget is being set from the state (its handler passes).
    private var setting = false

    /// The window closed: the page stops following the group, and a sheet
    /// over the window goes with it.
    var closed = false {
        didSet {
            guard closed, !oldValue else { return }
            removeObserver?()
            removeObserver = nil
            group?.preferencesClosed(view.window)
        }
    }

    /// Binds the page to the application's sync group.
    func configure(_ group: AppSyncGroup?) {
        self.group = group
        removeObserver?()
        removeObserver = group?.observe { [weak self] in self?.render() }
        if isViewLoaded {
            render()
        }
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        let t = SyncGroup.texts()
        intro.stringValue = t.pageIntro
        prefsAddFilling(intro, to: contentStack)

        func button(_ b: NSButton, _ title: String, _ action: Selector) {
            b.title = title
            b.bezelStyle = .rounded
            b.target = self
            b.action = action
        }
        button(openIntegrations, t.openIntegrations, #selector(openIntegrationsClicked(_:)))
        button(setupButton, t.setUp, #selector(setUpClicked(_:)))
        button(unlockButton, t.unlock, #selector(unlockClicked(_:)))
        button(syncNowButton, t.syncNow, #selector(syncNowClicked(_:)))
        button(resolveButton, t.resolve, #selector(resolveClicked(_:)))
        button(changePasswordButton, t.changePassword, #selector(changePasswordClicked(_:)))
        button(lockButton, t.lock, #selector(lockClicked(_:)))
        button(leaveButton, t.leave, #selector(leaveClicked(_:)))
        leaveButton.hasDestructiveAction = true
        storagePopup.target = self
        storagePopup.action = #selector(storageChosen(_:))

        noStorageRow = PreferenceRowView(title: t.noStorage, trailing: openIntegrations)
        storageRow = PreferenceRowView(title: t.storageLabel, trailing: storagePopup)
        endedRow = PreferenceRowView(title: "")
        setupRow = PreferenceRowView(title: t.setUp, trailing: setupButton)
        setupGroup.setRows([noStorageRow, storageRow, endedRow, setupRow])
        addGroup(setupGroup)

        let statusButtons = NSStackView(views: [unlockButton, syncNowButton])
        statusButtons.orientation = .horizontal
        statusButtons.spacing = 8
        statusButtons.detachesHiddenViews = true
        statusRow = PreferenceRowView(title: "", trailing: statusButtons)
        deviceRow = PreferenceRowView(title: t.thisComputer)
        conflictsRow = PreferenceRowView(title: t.conflictsLabel, trailing: resolveButton)
        waitingRow = PreferenceRowView(title: "")
        keyRow = PreferenceRowView(title: "")
        statusGroup.setRows([statusRow, deviceRow, conflictsRow, waitingRow, keyRow])
        addGroup(statusGroup)

        devicesGroup = PreferencesGroupView(title: t.devices)
        addGroup(devicesGroup)

        sharedGroup = PreferencesGroupView(title: t.whatIsShared)
        shareTasksRow = PreferenceRowView(title: t.shareTasks, subtitle: t.whatIsSharedTasks, trailing: shareTasks)
        for s in [shareBoard, shareSettings, shareTasks] {
            s.target = self
            s.action = #selector(scopesToggled(_:))
        }
        sharedGroup.setRows([
            PreferenceRowView(title: t.shareBoard, subtitle: t.whatIsSharedBoard, trailing: shareBoard),
            PreferenceRowView(title: t.shareSettings, subtitle: t.whatIsSharedSettings, trailing: shareSettings),
            shareTasksRow,
        ])
        addGroup(sharedGroup)

        actionsRow.orientation = .horizontal
        actionsRow.spacing = 8
        actionsRow.detachesHiddenViews = true
        for b in [changePasswordButton, lockButton, leaveButton] {
            actionsRow.addArrangedSubview(b)
        }
        progressSpinner.style = .spinning
        progressSpinner.controlSize = .small
        progressSpinner.isIndeterminate = true
        progressSpinner.isDisplayedWhenStopped = false
        progressLabel.font = .systemFont(ofSize: 12)
        progressLabel.textColor = .secondaryLabelColor
        progressLabel.lineBreakMode = .byTruncatingTail
        progressRow.orientation = .horizontal
        progressRow.spacing = 6
        progressRow.addArrangedSubview(progressSpinner)
        progressRow.addArrangedSubview(progressLabel)
        actionsColumn.detachesHiddenViews = true
        actionsColumn.addArrangedSubview(actionsRow)
        actionsColumn.addArrangedSubview(progressRow)
        prefsAddFilling(errorLabel, to: actionsColumn)
        prefsAddFilling(actionsColumn, to: contentStack)
        contentStack.detachesHiddenViews = true
        render()
    }

    // MARK: Showing

    private func render() {
        guard isViewLoaded, !closed, let group else { return }
        setting = true
        defer { setting = false }
        let st = group.controller.state
        let noStorage = st.loaded && st.noStorage
        let setUp = st.loaded && !st.noStorage && st.phase == .none
        let inGroup = st.loaded && !st.noStorage && st.phase != .none
        let unlocked = st.phase == .running || st.phase == .error

        // Without a group.
        setupGroup.isHidden = !(noStorage || setUp)
        setupGroup.setRow(noStorageRow, hidden: !noStorage)
        showStorages(st)
        setupGroup.setRow(storageRow, hidden: !(setUp && !st.storages.isEmpty))
        endedRow.title = st.ended
        setupGroup.setRow(endedRow, hidden: !(setUp && !st.ended.isEmpty))
        setupGroup.setRow(setupRow, hidden: !setUp)
        setupButton.isEnabled = st.canSetUp

        // The group.
        statusGroup.isHidden = !inGroup
        statusRow.title = st.statusLine
        statusGroup.setRow(statusRow, hidden: st.statusLine.isEmpty)
        unlockButton.isHidden = st.phase != .locked
        unlockButton.isEnabled = !st.busy
        syncNowButton.isHidden = !unlocked
        syncNowButton.isEnabled = st.canSyncNow
        deviceRow.subtitle = st.deviceName
        statusGroup.setRow(deviceRow, hidden: st.deviceName.isEmpty)
        conflictsRow.subtitle = st.bar.kind == .conflicts ? st.bar.text : ""
        statusGroup.setRow(conflictsRow, hidden: st.conflicts == 0)
        resolveButton.isEnabled = unlocked && !st.busy
        waitingRow.title = st.waiting
        statusGroup.setRow(waitingRow, hidden: st.waiting.isEmpty)
        keyRow.title = st.keyNote
        statusGroup.setRow(keyRow, hidden: st.keyNote.isEmpty)

        devicesGroup.isHidden = !(inGroup && !st.devices.isEmpty)
        showDevices(st)

        sharedGroup.isHidden = !inGroup
        shareBoard.isHidden = !st.showScopes
        shareSettings.isHidden = !st.showScopes
        shareBoard.isEnabled = st.canSetScopes
        shareSettings.isEnabled = st.canSetScopes
        // The tasks' row only with a daemon that shares them.
        sharedGroup.setRow(shareTasksRow, hidden: !(st.showScopes && st.showTasks))
        shareTasks.isEnabled = st.canSetScopes
        if st.showScopes {
            shareBoard.state = st.scopes.board ? .on : .off
            shareSettings.state = st.scopes.settings ? .on : .off
            shareTasks.state = st.scopes.tasks ? .on : .off
        }

        changePasswordButton.isHidden = !(inGroup && unlocked)
        lockButton.isHidden = !(inGroup && unlocked)
        leaveButton.isHidden = !inGroup
        actionsRow.isHidden = !inGroup
        for b in [changePasswordButton, lockButton, leaveButton] {
            b.isEnabled = !st.busy
        }
        progressLabel.stringValue = st.progress
        progressRow.isHidden = st.progress.isEmpty
        if st.progress.isEmpty {
            progressSpinner.stopAnimation(nil)
        } else {
            progressSpinner.startAnimation(nil)
        }
        // The error of a sheet shows on the sheet.
        let pageError = st.sheet == .none ? st.error : ""
        errorLabel.stringValue = pageError
        errorLabel.isHidden = pageError.isEmpty
        actionsColumn.isHidden = !(inGroup || !st.progress.isEmpty || !pageError.isEmpty)
    }

    /// Fills the storage popup when the accounts changed and selects the
    /// chosen one.
    private func showStorages(_ st: SyncGroupController.State) {
        var key = ""
        for s in st.storages {
            key += s.id.rawValue + "\u{0}" + s.name + "\u{1}"
        }
        if key != storagesKey {
            storagesKey = key
            storages = st.storages.map(\.id)
            storagePopup.removeAllItems()
            for s in st.storages {
                // addItem(withTitle:) would merge equal names; each is
                // its own item.
                let item = NSMenuItem(title: s.name, action: nil, keyEquivalent: "")
                storagePopup.menu?.addItem(item)
            }
        }
        if let i = storages.firstIndex(where: { $0 == st.storage }), storagePopup.indexOfSelectedItem != i {
            storagePopup.selectItem(at: i)
        }
        storagePopup.isEnabled = !st.busy && storages.count > 1
    }

    /// Builds the computers' rows when they changed.
    private func showDevices(_ st: SyncGroupController.State) {
        var key = st.texts.remove
        for d in st.devices {
            key += "\u{1}" + d.id + "\u{0}" + d.name + "\u{0}" + d.line
            key += (d.this ? "t" : "") + (d.canRemove ? "r" : "")
        }
        guard key != devicesKey else { return }
        devicesKey = key
        var rows: [NSView] = []
        for d in st.devices {
            var trailing: NSView?
            if d.canRemove {
                let b = SyncRemoveButton()
                b.title = st.texts.remove
                b.bezelStyle = .rounded
                b.deviceId = d.id
                b.target = self
                b.action = #selector(removeClicked(_:))
                trailing = b
            }
            rows.append(PreferenceRowView(title: d.name, subtitle: d.line, trailing: trailing))
        }
        devicesGroup.setRows(rows)
    }

    // MARK: Actions

    private var live: Bool { !setting && !closed }

    @objc private func openIntegrationsClicked(_ sender: Any?) {
        guard live else { return }
        group?.controller.openIntegrations()
    }

    @objc private func setUpClicked(_ sender: Any?) {
        guard live else { return }
        group?.controller.setUp()
    }

    @objc private func storageChosen(_ sender: NSPopUpButton) {
        guard live else { return }
        let i = sender.indexOfSelectedItem
        guard storages.indices.contains(i) else { return }
        group?.controller.chooseStorage(storages[i])
    }

    @objc private func unlockClicked(_ sender: Any?) {
        guard live else { return }
        group?.controller.unlock()
    }

    @objc private func syncNowClicked(_ sender: Any?) {
        guard live else { return }
        group?.controller.syncNow()
    }

    @objc private func resolveClicked(_ sender: Any?) {
        guard live else { return }
        group?.controller.resolve()
    }

    @objc private func changePasswordClicked(_ sender: Any?) {
        guard live else { return }
        group?.controller.changePassword()
    }

    @objc private func lockClicked(_ sender: Any?) {
        guard live else { return }
        group?.controller.lock()
    }

    @objc private func leaveClicked(_ sender: Any?) {
        guard live else { return }
        group?.controller.leave()
    }

    @objc private func removeClicked(_ sender: SyncRemoveButton) {
        guard live else { return }
        group?.controller.remove(sender.deviceId)
    }

    @objc private func scopesToggled(_ sender: Any?) {
        guard live else { return }
        group?.controller.setScopes(SyncGroupController.Scopes(
            board: shareBoard.state == .on, settings: shareSettings.state == .on, tasks: shareTasks.state == .on))
    }
}

/// A computer's Remove… button: the computer it removes.
@MainActor
private final class SyncRemoveButton: NSButton {
    var deviceId = ""
}
