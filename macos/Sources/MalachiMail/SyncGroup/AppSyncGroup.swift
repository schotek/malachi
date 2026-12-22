// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The application's sync group (docs/api.md §4.25, docs/plans/
/// instance-sync.md; GTK window/syncgroup.go): one `SyncGroupController`
/// for the whole application, read by Settings → Sync and the main
/// window's bar, and the sync of the client's settings
/// (`SettingSync` over `Settings`). Both start on every connection;
/// notify.syncSettingsChanged goes to the settings, notify.syncGroupState
/// to the controller, notify.accountsChanged lists the web storage
/// accounts again. A change of the controller is shown on the next turn
/// of the main actor: the bar, the open sheet (presented over Settings
/// when it is open, else over the main window) and the observers (the
/// page). Passwords stay in the controller and the sheet's fields only,
/// never logged, and both empty them when the sheet goes.
@MainActor
final class AppSyncGroup {
    unowned let state: AppState
    let controller: SyncGroupController
    let settingSync: SettingSync

    private var tokens: [NotificationHub.Token] = []
    private var observers: [Int: @MainActor () -> Void] = [:]
    private var nextObserver = 0
    private var scheduled = false
    /// The open sheet, while it shows.
    private var sheet: SyncGroupSheetController?

    init(state: AppState) {
        self.state = state
        let when: (Date) -> String = { d in
            let f = DateFormatter()
            f.dateStyle = .medium
            f.timeStyle = .short
            return f.string(from: d)
        }
        controller = SyncGroupController(caller: state.client, deviceName: Self.deviceName(), when: when)
        settingSync = SettingSync(caller: state.client, values: state.settings)
        controller.onChange = { [weak self] in self?.schedule() }
        // Open Integrations is on the page, so Settings is open.
        controller.onOpenIntegrations = {
            PreferencesWindowController.open?.select(.integrations)
        }
        let controller = controller
        let settingSync = settingSync
        let hub = state.notifications
        tokens = [
            hub.addConnectionState { s in
                if AppState.isConnected(s) {
                    controller.start()
                    settingSync.start()
                }
            },
            hub.addSyncGroup { n in
                if settingSync.notify(n) {
                    return
                }
                if case .state(let st) = n {
                    controller.handleStatus(st)
                }
            },
            hub.addAccountsChanged { controller.handleAccountsChanged() },
        ]
        if AppState.isConnected(hub.connectionState) {
            controller.start()
            settingSync.start()
        }
    }

    /// This computer's proposed name: the name the system shows for it,
    /// else the first label of its host name.
    static func deviceName() -> String {
        if let name = Host.current().localizedName?.trimmingCharacters(in: .whitespacesAndNewlines), !name.isEmpty {
            return name
        }
        var host = ProcessInfo.processInfo.hostName.trimmingCharacters(in: .whitespacesAndNewlines)
        if let dot = host.firstIndex(of: "."), dot != host.startIndex {
            host = String(host[..<dot])
        }
        return host
    }

    /// Calls `f` after every shown change; the returned closure removes it.
    func observe(_ f: @escaping @MainActor () -> Void) -> @MainActor () -> Void {
        let id = nextObserver
        nextObserver += 1
        observers[id] = f
        return { [weak self] in self?.observers[id] = nil }
    }

    /// The bar's button: locked opens Unlock, conflicts the conflicts
    /// dialog, an ended group Settings → Sync.
    func barAction(_ bar: SyncGroupController.Bar) {
        switch bar.kind {
        case .locked:
            controller.unlock()
        case .conflicts:
            controller.resolve()
        case .ended:
            Integration.showPreferences(state).select(.sync)
        case .none:
            break
        }
    }

    /// Settings closes: a sheet over it goes with it. One that is not
    /// waiting for the daemon is cancelled; one that is comes back over
    /// the main window.
    func preferencesClosed(_ window: NSWindow?) {
        guard let sheet, let window, sheet.window?.sheetParent === window else { return }
        self.sheet = nil
        sheet.close()
        if !controller.state.busy {
            controller.cancel()
        }
        schedule()
    }

    // MARK: Showing

    private func schedule() {
        guard !scheduled else { return }
        scheduled = true
        Task { @MainActor [weak self] in
            guard let self else { return }
            self.scheduled = false
            self.render()
        }
    }

    private func render() {
        let st = controller.state
        showSheet(st)
        for f in observers.values {
            f()
        }
    }

    private func showSheet(_ st: SyncGroupController.State) {
        if let open = sheet, open.gone || open.kind != st.sheet {
            sheet = nil
            open.close()
        }
        guard st.sheet != .none else { return }
        if let open = sheet {
            open.update(st)
            return
        }
        guard let parent = sheetParent() else { return }
        let s = SyncGroupSheetController(controller: controller, state: st)
        s.onCancel = { [weak self, weak s] in
            guard let self, let s, self.sheet === s else { return }
            self.controller.cancel()
        }
        sheet = s
        guard let window = s.window else { return }
        parent.beginSheet(window) { _ in }
    }

    /// Settings when it is open, else the main window.
    private func sheetParent() -> NSWindow? {
        if let prefs = PreferencesWindowController.open?.window, prefs.isVisible, prefs.attachedSheet == nil {
            return prefs
        }
        guard let main = state.mainWindow?.window else { return nil }
        return main.attachedSheet == nil ? main : nil
    }
}
