// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiCore/Assistant/AssistantPanelSidebar.swift
// (Assistant.PanelSidebar); GTK: ui/internal/assistant/panel_sidebar.go
// (PanelSidebar). The main window's Assistant panel and Mail's sidebar of
// accounts and folders.

using System;

namespace Malachi.Core.Assistants;

/// <summary>
/// The rule between the main window's Assistant panel and Mail's sidebar of
/// accounts and folders (assistant.PanelSidebar). A panel that opens beside
/// the panes hides the sidebar, the list moves to the window's leading edge
/// at the width it had, and the message and the panel share what the list
/// leaves, half each, until the user drags the divider between them.
/// Closing the panel brings back a sidebar the panel hid, never one that
/// was hidden before it opened. A sidebar the user shows or hides themself
/// while the panel is open is theirs from then on: the panel goes back to
/// its own width and closing it changes nothing.
/// </summary>
/// <remarks>
/// The rule is for a panel that is a pane of its own; a panel that only
/// overlays the panes (a narrow window) hides nothing. A new one is a closed
/// panel.
/// </remarks>
public sealed class PanelSidebar
{
    /// <summary>Whether the panel keeps the sidebar hidden.</summary>
    public bool Holds { get; private set; }

    /// <summary>
    /// The panel opens as a pane; <paramref name="sidebarShown"/> says
    /// whether the sidebar shows then. True when the sidebar is to be hidden.
    /// </summary>
    public bool Opened(bool sidebarShown)
    {
        Holds = sidebarShown;
        return sidebarShown;
    }

    /// <summary>The panel closes, or stops being a pane; true when the sidebar is to come back.</summary>
    public bool Closed()
    {
        var back = Holds;
        Holds = false;
        return back;
    }

    /// <summary>The user shows or hides the sidebar themself.</summary>
    public void Toggled() => Holds = false;

    /// <summary>
    /// The open panel's width. While it keeps the sidebar hidden it is half
    /// of <paramref name="room"/>, what the list leaves the message and the
    /// panel (the window less the list and the dividers), or
    /// <paramref name="dragged"/>, the width the user gave it by its
    /// divider (0: none); otherwise <paramref name="own"/>, the panel's
    /// width beside all three panes. Either is held between
    /// <paramref name="minimum"/> and what leaves the message
    /// <paramref name="messageMinimum"/> of the room; a room too small for
    /// both gives the panel its minimum.
    /// </summary>
    public double Width(double own, double room, double dragged, double minimum, double messageMinimum)
    {
        var w = own;
        if (Holds)
        {
            w = dragged > 0 ? dragged : Math.Floor(room / 2);
        }
        return Math.Min(Math.Max(w, minimum), Math.Max(minimum, room - messageMinimum));
    }
}
