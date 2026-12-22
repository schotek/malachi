// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/MainWindow/MainSplitViewController.swift
// (the inspector: the assistant panel folded first), MainToolbar.swift (the
// Assistant's items) and MainWindowController.swift (showAssistant); GTK:
// ui/internal/window/assistant.go (bindAssistantButton, syncAssistantActions)
// and assistant_panel.go (syncShown, updateToggle, reveal, followSelection).
// The main window's half of the Assistant (ui/internal/assistant): the ✦
// button of the message pane with the Assistant menu (the main window's has
// Summarize Unread in This Folder), shown while the Assistant is, and the
// assistant panel on the right (AssistantSplit) with its toggle beside the ✦
// button, shown while In App is chosen; a panel that may no longer be shown
// folds. With In App chosen the ✦ button has no menu and opens the panel
// (Assistant.ButtonOpensPanel). The panel follows the list's selection. Its
// width and whether it is a pane or an overlay follow the window's width
// (Core's PaneLayout).
//
// Windows differences: the panel is not resized by dragging (GTK's
// Adw.OverlaySplitView neither; macOS keeps a dragged width), and an overlay
// panel is closed by a click outside it or Escape, as WinUI's SplitView
// does (GTK's overlay closes on a click outside as well). An open inline
// panel takes its width from the three panes, whose layout (the sidebar
// folded below PaneLayout.SidebarBreakpoint) follows what it leaves them:
// GTK's breakpoints follow the window, and its panes' minimum widths keep
// the message pane's buttons whole, where WinUI would cut them off.

using System;
using Malachi.App.Assistants;
using Malachi.App.Preferences;
using Malachi.App.Reader;
using Malachi.App.Shell;
using Malachi.Core.Assistants;
using Malachi.Core.Presentation;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App;

/// <summary>The main window's Assistant: its menu and its panel.</summary>
public sealed partial class MainWindow
{
    private AssistantActions? assistantActions;
    private AssistantPanelHost? assistantHost;

    // The ✦ button's menu, its flyout while the button is a menu
    // (Assistant.ButtonOpensPanel says when it opens the panel instead).
    private AssistantMenu? assistantMenu;

    // The panel's pane state is being set from code, not by the toggle.
    private bool assistantSyncing;

    // The open panel beside the panes folds Mail's sidebar and has its room
    // (Core's PanelSidebar); panelIsPane is what the rule was last told.
    private readonly PanelSidebar panelSidebar = new();
    private bool panelIsPane;

    // The width the user dragged the panel to while it keeps the sidebar
    // folded, 0 for half of what the list leaves; as long as the window.
    private double assistantDragged;

    /// <summary>The Assistant's actions of the main window and its message windows (null before the Integration).</summary>
    internal AssistantActions? AssistantActions => assistantActions;

    /// <summary>
    /// The Integration and the reader exist: the ✦ menu, the panel and its
    /// conversation, following the application's Assistant state.
    /// </summary>
    internal void AttachAssistant(Integration integration, ReaderServices reader)
    {
        var actions = new AssistantActions(state, integration.List, reader);
        assistantActions = actions;
        var host = new AssistantPanelHost(state, this, integration, reader, AssistantPanelView);
        assistantHost = host;
        actions.Panel = host;

        var texts = Assistant.Texts();
        var menu = new AssistantMenu(
            state,
            // A message, a conversation or several rows, none of them in the
            // Outbox (selection.go: syncAssistantActions).
            canAsk: () => CanAsk(integration.List),
            ask: a => actions.Ask(a, this),
            setUp: () => PreferencesWindow.Show(state)?.ShowAi(),
            canSummarizeUnread: () => actions.CanSummarizeUnread,
            summarizeUnread: () => actions.SummarizeUnread(this),
            count: () => integration.List.SelectedRows.Count);
        assistantMenu = menu;
        // A message's context menu has the same items as a submenu.
        ListPane.AssistantMenu = menu;
        var button = MessageCommands.Assistant;
        button.Click += (_, _) => OnAssistantButtonClick();
        ToolTipService.SetToolTip(button, texts.Assistant);
        AutomationProperties.SetName(button, texts.Assistant);

        var toggle = MessageCommands.AssistantPanel;
        toggle.Checked += (_, _) => SetAssistantOpen(true);
        toggle.Unchecked += (_, _) => SetAssistantOpen(false);

        integration.List.SelectedMessageChanged += (_, _) => host.FollowSelection();
        integration.List.SelectionCleared += (_, _) => host.FollowSelection();
        // The quick action Summarize Unread in This Folder acts on the
        // sidebar's folder under the Assistant menu item's condition, and
        // follows it wherever the list's heading does (a folder selected,
        // the folders known) and with the search.
        AssistantPanelView.UnreadFolderAvailable = () => actions.CanSummarizeUnread;
        AssistantPanelView.SummarizeUnreadRequested = actions.SummarizeUnreadInPanel;
        integration.List.Mailbox.ListTitleChanged += (_, _) => AssistantPanelView.UpdateQuickActions();
        integration.List.SearchBarChanged += (_, _) => AssistantPanelView.UpdateQuickActions();
        AssistantPanelView.UpdateQuickActions();
        state.Assistant.Changed += (_, _) => SyncAssistant();
        SetupOwnWords();
        // The application asks again whenever it becomes active (macOS
        // AppDelegate): a Claude app may have been installed or registered.
        Activated += (_, e) =>
        {
            if (e.WindowActivationState != WindowActivationState.Deactivated)
            {
                state.Assistant.Refresh();
            }
        };
        Closed += (_, _) => host.Dispose();
        SyncAssistant();
        UpdateAssistantToggle();
        host.FollowSelection();
    }

    /// <summary>
    /// Quitting, before the connection closes: the panel's conversation ends
    /// for good, so the stop of a session the daemon runs over an ai account
    /// reaches the daemon (AppState.StopAssistantSessionsAsync). Idempotent;
    /// the window's Closed closes it again.
    /// </summary>
    internal void CloseAssistantConversation() => assistantHost?.Controller.Close();

    // assistant.go syncAssistantActions: something is selected and nothing
    // of it is queued in the Outbox or a draft without a copy yet (not on
    // the server).
    private static bool CanAsk(Core.Controllers.ListController list)
    {
        var rows = list.SelectedRows;
        if (rows.Count == 0)
        {
            return false;
        }
        foreach (var row in rows)
        {
            if (!list.Mailbox.Model.IsMail(row.Message))
            {
                return false;
            }
        }
        return true;
    }

    /// <summary>Unfolds the assistant panel, the main window brought forward (assistant_panel.go reveal).</summary>
    internal void RevealAssistant()
    {
        state.ShowMainWindow();
        // The panel is the mail's: the board and the calendar give way (Board.ModeFor).
        ApplyModeRequest(Core.Boards.Board.Request.RevealAssistant);
        SetAssistantOpen(true);
    }

    // The ✦ button with In App chosen (Assistant.ButtonOpensPanel; GTK
    // openAssistantPanel): the panel unfolds and its question field, under
    // the quick actions, takes the keyboard; an open panel stays open and
    // only gets the keyboard (its toggle folds it). The state is asked for
    // again, as the menu asks when it opens. With a Claude app the button
    // has its flyout, and the click only opens it.
    private void OnAssistantButtonClick()
    {
        if (MessageCommands.Assistant.Flyout is not null)
        {
            return;
        }
        OpenAssistantPanelFocused();
    }

    /// <summary>
    /// The ✦ button of the chat's quick-reply bar (docs/plans/chat-view.md
    /// Q15): what the toolbar's ✦ does (macOS <c>showAssistant(from:)</c>,
    /// GTK bindAssistantButton): with In App chosen
    /// (Assistant.ButtonOpensPanel) the panel unfolds with its question
    /// field focused, otherwise the toolbar's Assistant menu pops up over
    /// <paramref name="anchor"/> (above it: the bar is at the bottom of the
    /// pane). Nothing while the Assistant is not shown.
    /// </summary>
    internal void ShowAssistantFrom(FrameworkElement anchor)
    {
        ArgumentNullException.ThrowIfNull(anchor);
        var assistant = state.Assistant;
        if (!assistant.Shown)
        {
            return;
        }
        if (Assistant.ButtonOpensPanel(assistant.Settings.AssistantTarget, hasPanel: true))
        {
            OpenAssistantPanelFocused();
            return;
        }
        assistantMenu?.Flyout.ShowAt(anchor, new Microsoft.UI.Xaml.Controls.Primitives.FlyoutShowOptions
        {
            Placement = Microsoft.UI.Xaml.Controls.Primitives.FlyoutPlacementMode.TopEdgeAlignedRight,
        });
    }

    // The panel unfolds and its question field takes the keyboard (the ✦
    // button with In App chosen). Not OpenAssistantPanel of
    // MainWindow.EventDetail.cs, which only reveals the panel (and in the
    // Calendar brings the window to Mail first).
    private void OpenAssistantPanelFocused()
    {
        if (!state.Assistant.PanelShown)
        {
            return;
        }
        state.Assistant.Refresh();
        RevealAssistant();
        // After the panel has unfolded.
        DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, AssistantPanelView.FocusInput);
    }

    // The ✦ button while the Assistant is shown, the panel's toggle while the
    // panel may be; a panel that may not be folds. The ✦ button is the menu,
    // or the panel's opener while In App is chosen.
    private void SyncAssistant()
    {
        var assistant = state.Assistant;
        MessageCommands.Assistant.Visibility = assistant.Shown ? Visibility.Visible : Visibility.Collapsed;
        var opensPanel = Assistant.ButtonOpensPanel(assistant.Settings.AssistantTarget, hasPanel: true);
        MessageCommands.Assistant.Flyout = opensPanel ? null : assistantMenu?.Flyout;
        var panel = assistant.PanelShown;
        MessageCommands.AssistantPanel.Visibility = panel ? Visibility.Visible : Visibility.Collapsed;
        if (!panel)
        {
            SetAssistantOpen(false);
        }
        // The message pane's buttons changed, and with them what it needs.
        ApplyLayout();
    }

    private void SetAssistantOpen(bool open)
    {
        if (open && !state.Assistant.PanelShown)
        {
            open = false;
        }
        if (assistantSyncing)
        {
            return;
        }
        assistantSyncing = true;
        AssistantSplit.IsPaneOpen = open;
        MessageCommands.AssistantPanel.IsChecked = open;
        assistantSyncing = false;
        UpdateAssistantToggle();
        if (Root.ActualWidth > 0)
        {
            layout.Resize(LayoutWidth(Root.ActualWidth));
        }
        ApplyLayout();
    }

    // The width the three panes are laid out for: the window's, less an
    // open inline panel at its own width (a panel that folded the sidebar
    // has another width, but the panes are still measured as beside it at
    // its own, so that the list keeps the width it had).
    private double LayoutWidth(double window) =>
        AssistantSplit.IsPaneOpen && PaneLayout.AssistantInline(window) ? window - PaneLayout.AssistantWidth(window) : window;

    // An overlay panel closed by a click outside it or Escape.
    private void OnAssistantPaneClosed(SplitView sender, object args)
    {
        if (!assistantSyncing)
        {
            SetAssistantOpen(false);
        }
    }

    private void UpdateAssistantToggle()
    {
        var t = Assistant.PanelTexts();
        var text = AssistantSplit.IsPaneOpen ? t.Hide : t.Show;
        ToolTipService.SetToolTip(MessageCommands.AssistantPanel, text);
        AutomationProperties.SetName(MessageCommands.AssistantPanel, text);
    }

    // The panel's place for the window's width: a pane of its own beside
    // the others wider than PaneLayout.AssistantBreakpoint, otherwise an
    // overlay; its width a share of the window's.
    private void ApplyAssistantLayout()
    {
        var width = Root.ActualWidth;
        if (width <= 0)
        {
            return;
        }
        var inline = PaneLayout.AssistantInline(width);
        AssistantSplit.DisplayMode = inline ? SplitViewDisplayMode.Inline : SplitViewDisplayMode.Overlay;
        SyncPanelSidebar(AssistantSplit.IsPaneOpen && inline);
        var own = PaneLayout.AssistantWidth(width);
        var held = PanelFoldsSidebar;
        AssistantSizer.Visibility = held ? Visibility.Visible : Visibility.Collapsed;
        if (!held)
        {
            AssistantSplit.OpenPaneLength = own;
            return;
        }
        // The list as wide as beside the sidebar and the panel at its own
        // width; the message and the panel share the rest, half each, or
        // as the panel's sizer was dragged.
        var messageMinimum = Math.Max(PaneLayout.MessageMinimum, MessageCommands.MinimumWidth);
        var beside = PaneLayout.Widths(layout.Mode, width - own, state.Settings.FolderPaneWidth, state.Settings.MessageListWidth, messageMinimum);
        var room = width - beside.List;
        AssistantSizer.Minimum = PaneLayout.AssistantMinimum;
        AssistantSizer.Maximum = Math.Max(PaneLayout.AssistantMinimum, room - messageMinimum);
        AssistantSplit.OpenPaneLength = panelSidebar.Width(own, room, assistantDragged, PaneLayout.AssistantMinimum, messageMinimum);
    }

    // The panel's sizer (MainWindow.xaml AssistantSizer): a drag gives the
    // held panel its width, a double tap goes back to the half.
    private void InitializeAssistantSizer()
    {
        AssistantSizer.IsTabStop = false;
        AssistantSizer.ManipulationCompleted += (_, _) =>
        {
            if (PanelFoldsSidebar)
            {
                assistantDragged = AssistantSplit.OpenPaneLength;
                ApplyLayout();
            }
        };
        AssistantSizer.DoubleTapped += (_, _) =>
        {
            assistantDragged = 0;
            ApplyLayout();
        };
    }

    // The panel keeps the wide layout's sidebar folded: the list and the
    // message stand at the window's edge at the widths they had. A folded
    // sidebar of a narrower layout is an overlay and gives no room.
    private bool PanelFoldsSidebar => panelSidebar.Holds && layout.SidebarInline;

    // Tells the rule when the panel becomes a pane beside the others and
    // when it stops being one (closed, or an overlay in a narrower window).
    private void SyncPanelSidebar(bool pane)
    {
        if (pane == panelIsPane)
        {
            return;
        }
        panelIsPane = pane;
        if (pane)
        {
            panelSidebar.Opened(sidebarShown: !mailSidebarFolded);
        }
        else
        {
            panelSidebar.Closed();
        }
    }
}
