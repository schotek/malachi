// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

extension Integration {
    /// The sync group's bar across the top of the main window, in every
    /// mode, under the update check's (GTK `sync_group_banner`): it
    /// follows the application's sync group, its button opens Unlock, the
    /// conflicts dialog or Settings → Sync.
    func wireSyncGroup() {
        guard let group = state.syncGroup, let stack = bannerStack() else { return }
        let banner = SyncBannerView()
        stack.add(banner)
        banner.onShownChange = { [weak stack] _ in
            stack?.changed()
        }
        banner.onAction = { [weak group] bar in
            group?.barAction(bar)
        }
        let controller = group.controller
        syncBarObserver = group.observe { [weak banner] in
            banner?.show(controller.state.bar)
        }
        banner.show(controller.state.bar)
    }
}
