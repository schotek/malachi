// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The tasks' reminders as desktop notifications (docs/plans/tasks.md W4;
/// Omarchy omarchy/gobridge/tasks_prefs.go `taskAlert`): a due
/// notify.taskAlert is a notification "Task: …" with the due date and the
/// list (`Tasks.alertNotification`), Done when the daemon says the task
/// may be completed, then Snooze a Day; a dismissed one (by any client, or
/// snoozed) is withdrawn. Off with Settings → Notifications. The click shows
/// the task's detail in the Tasks view, Done completes it, both dismiss the
/// reminder; Snooze a Day puts it off by a day
/// (`TasksPageController.alertActivated`, over the main window's tasks).
@MainActor
enum TaskReminders {
    /// The hub's handler, for the application's life.
    fileprivate static var token: NotificationHub.Token?
}

extension Integration {
    func wireTaskNotifications() {
        TaskReminders.token?.cancel()
        TaskReminders.token = state.notifications.addTasks { [weak self] n in
            guard case .alert(let a) = n else { return }
            self?.taskAlert(a)
        }
        notifications.onTaskAlert = { [weak self] action, target in
            guard let self, let mainWindow = self.mainWindow else { return }
            if action == .open {
                NSApp.activate()
            }
            let page = mainWindow.tasksPage
            Task {
                await page.alertActivated(target.alertId, task: target.taskId, action: action)
            }
        }
    }

    private func taskAlert(_ a: TaskAlert) {
        guard a.state == .due else {
            notifications.withdrawTaskAlert(a.alertId)
            return
        }
        guard state.settings.desktopNotifications, let mainWindow else { return }
        let page = mainWindow.tasksPage
        let text = Tasks.alertNotification(a, lists: page.source.snapshot.lists, now: page.options.now(), env: page.options.env)
        notifications.presentTaskAlert(a, text: text)
    }
}
