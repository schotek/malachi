// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The rules of the window's part of omarchy/gobridge/tasks.go (keyTasksView,
// storedTasksView, showTasks, hideTasks) and of macOS's
// MainWindowController+Mode.swift (setWindowMode) and
// MainWindowController+Calendar.swift (showCalendar); Windows-first as pure
// functions, the Go and Swift clients keep them in their windows.
//
// The Tasks view is remembered across starts in calendar-tasks-view
// (SettingsStore.CalendarTasksView): written true when the view shows, false
// when the user goes from it to the calendar; leaving the Calendar for Mail
// or the Board writes nothing. A window that opens in the Calendar opens the
// Tasks view while the key is true; the user choosing the Calendar from
// another mode (its segment, Ctrl+3, the menus) shows the calendar's last
// view and so writes false.

using Malachi.Core.Boards;

namespace Malachi.Core.Tasks;

public static partial class Tsk
{
    /// <summary>
    /// Whether a window that opens in <paramref name="start"/> shows the Tasks
    /// view: the Calendar while calendar-tasks-view (<paramref name="stored"/>)
    /// says the view was shown last.
    /// </summary>
    public static bool OpensTasksView(Board.Mode start, bool stored) =>
        start == Board.Mode.Calendar && stored;

    /// <summary>
    /// Whether the user choosing the Calendar from <paramref name="from"/>
    /// forgets a stored Tasks view (writes calendar-tasks-view false): from
    /// another mode while it is stored; from the Calendar itself the window
    /// hides a shown Tasks view, which writes it.
    /// </summary>
    public static bool CalendarChosenForgetsTasksView(Board.Mode from, bool stored) =>
        from != Board.Mode.Calendar && stored;
}
