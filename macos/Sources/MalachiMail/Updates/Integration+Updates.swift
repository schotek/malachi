// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

extension Integration {
    /// The update check's banner across the top of the main window, in
    /// every mode (Mail, Board, Calendar): it follows the application's
    /// `UpdateController`, and its buttons act through `AppState`. None
    /// where the app shows no update check (`Distribution.offersUpdates`).
    func wireUpdates() {
        guard state.settings.distribution.offersUpdates, let mainWindow, let stack = bannerStack() else { return }
        let banner = UpdateBannerView()
        stack.add(banner)
        banner.onShownChange = { [weak stack] _ in
            stack?.changed()
        }
        banner.onAction = { [weak self, weak mainWindow] action, b in
            self?.state.performUpdate(action, banner: b, from: mainWindow?.window)
        }
        banner.bind(state.updates)
    }

    /// The main window's banner slot, holding the banners one above the
    /// other; made and installed on first use.
    func bannerStack() -> MainBannerStack? {
        if let banners {
            return banners
        }
        guard let mainWindow else { return nil }
        let stack = MainBannerStack()
        let content = mainWindow.content
        content.install(banner: stack)
        stack.onShownChange = { [weak content] shown in
            content?.showBanner(shown)
            content?.view.needsLayout = true
        }
        banners = stack
        return stack
    }
}
