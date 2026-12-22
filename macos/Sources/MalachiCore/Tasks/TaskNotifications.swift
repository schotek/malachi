// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// notifications.go: a task's reminder (notify.taskAlert, W4): "Task: …",
// the due date and the list, with Done (only when the daemon says the
// task can be completed) and Snooze a Day. The title is plain text.

extension Tasks {
    /// How long Snooze a Day puts a reminder off.
    public static let snoozeMinutes = 24 * 60

    /// A reminder's notification.
    public static func alertNotification(_ a: TaskAlert, lists: [TaskList], now: Date, env: Env) -> Cal.Notification {
        let list = listOf(lists, a.listId).map(listWithCapsule) ?? ""
        return Cal.Notification(title: L10n.T("Task: %s", cleanTitle(a.title)),
                                body: Cal.Text.dots(alertDue(a.due, now: now, env: env), list))
    }

    /// The due date in a reminder: "Due today", "Due tomorrow", "Due Fri 11
    /// Dec", "Was due Fri 11 Dec"; "" without one.
    public static func alertDue(_ d: TaskDue?, now: Date, env: Env) -> String {
        guard let r = resolveDue(d, env.zone) else { return "" }
        let today = today(now, env)
        if r.day == today {
            return withTime(L10n.T("Due today"), r, env: env)
        }
        if r.day == Cal.addDays(today, 1, env.zone) {
            return withTime(L10n.T("Due tomorrow"), r, env: env)
        }
        if r.day < today {
            return L10n.T("Was due %s", shortDateText(r.day, now: now, env: env))
        }
        return withTime(L10n.T("Due %s", shortDateText(r.day, now: now, env: env)), r, env: env)
    }

    /// A reminder's button that completes the task.
    public static var markDone: String { L10n.C("task alert", "Done") }

    /// A reminder's button that puts it off by a day.
    public static var snoozeADay: String { L10n.T("Snooze a Day") }

    /// The reminders still to come of `tasks` after `now`, soonest first,
    /// at most `limit`: the open tasks with a `remindAt` after `now` (the
    /// times the daemon fires notify.taskAlert). For a client that cannot
    /// keep the daemon running and schedules the reminders itself (iOS),
    /// as the Android client wakes the daemon for the soonest one.
    public static func upcomingReminders(_ tasks: [TaskItem], now: Date, limit: Int) -> [TaskItem] {
        let open = tasks.filter { t in
            guard let at = t.remindAt else { return false }
            return !isClosed(t) && at > now
        }
        let sorted = open.sorted { a, b in
            let x = a.remindAt!, y = b.remindAt!
            return x != y ? x < y : compareBytes(a.id.rawValue, b.id.rawValue) < 0
        }
        return Array(sorted.prefix(max(limit, 0)))
    }

    /// The reminder the daemon would fire for `t` at its `remindAt`,
    /// without an id of the daemon's (a reminder the client scheduled
    /// itself); nil without a reminder. Done is offered as the daemon
    /// offers it: for a task that can be completed.
    public static func plannedAlert(_ t: TaskItem) -> TaskAlert? {
        guard let at = t.remindAt else { return nil }
        return TaskAlert(
            alertId: TaskAlertID(""), state: .due, taskId: t.id, listId: t.listId, accountId: t.accountId,
            title: t.title, due: t.due, remindAt: at, importance: t.importance,
            canComplete: canToggle(t) && !isClosed(t))
    }
}
