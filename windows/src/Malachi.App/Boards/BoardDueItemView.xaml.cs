// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/Board/BoardTodayViewController.swift
// (BoardDueItemView: init, pressed, calendarPressed, menu(for:)); GTK:
// dueItemButton (window/board_today.go). A deadline of the Today page; its
// texts are the view model's (Board.DueItem, cleaned by Core), set as
// TextBlock.Text. The calendar button at the trailing edge: Add to
// Calendar… shown while the pointer is over the row (DueItem.Offered),
// or the event made of the deadline, always shown (DueItem.DueEvent, Show in
// Calendar); the row's context menu is the case's (BoardCaseMenu), which
// has both for the keyboard.

using System;
using System.Linq;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Input;

namespace Malachi.App.Boards;

/// <summary>A deadline of the board's Today page.</summary>
public sealed partial class BoardDueItemView : UserControl
{
    private readonly BoardCaseId id;
    private readonly BoardActions? actions;

    // The calendar button: Add to Calendar… (shown under the pointer only),
    // the event made of the deadline (always shown), or none.
    private readonly CalendarButtonKind calendar;

    /// <summary>
    /// The deadline <paramref name="item"/>, red while <paramref name="overdue"/>;
    /// <paramref name="boardActions"/> (null: none) adds the calendar button
    /// and the case's context menu.
    /// </summary>
    public BoardDueItemView(Board.DueItem item, bool overdue, BoardActions? boardActions = null)
    {
        ArgumentNullException.ThrowIfNull(item);
        InitializeComponent();
        id = item.CaseId;
        actions = boardActions;
        calendar = item.DueEvent is not null && boardActions?.CanShowDeadlineEvent(item.CaseId) == true ? CalendarButtonKind.Linked
            : item.Offered && boardActions?.CanAddToCalendar(item.CaseId) == true ? CalendarButtonKind.Offered
            : CalendarButtonKind.None;
        if (calendar != CalendarButtonKind.None)
        {
            var linked = calendar == CalendarButtonKind.Linked;
            var title = linked ? Cal.ShowInCalendar : Board.Text.AddToCalendar;
            ToolTipService.SetToolTip(CalendarButton, linked ? Board.Text.InCalendar : title);
            AutomationProperties.SetName(CalendarButton, linked ? Board.Text.InCalendar + ". " + title : title); // Windows-only string: the separator
            CalendarIcon.Visibility = Show(!linked);
            LinkedIcon.Visibility = Show(linked);
            CalendarButton.Visibility = Show(linked);
            // Room for the button at the trailing edge.
            ItemButton.Padding = new Thickness(6, 4, 38, 4);
        }
        DueText.Text = item.Label;
        DueChip.Visibility = Show(item.Label.Length > 0);
        MarkText.Text = item.TitleIsAssistant ? Board.Text.AssistantMark : "";
        MarkText.Visibility = Show(item.TitleIsAssistant);
        TitleText.Text = item.Title;
        QuoteText.Text = item.Quote.Length == 0 ? "" : Board.Text.Quoted(item.Quote);
        QuoteText.Visibility = Show(item.Quote.Length > 0);
        PersonText.Text = item.Person;
        PersonText.Visibility = Show(item.Person.Length > 0);
        // BoardDueItemView's label: the title, the deadline, the person.
        var spoken = string.Join(". ", new[] { item.SpokenTitle, Board.Text.SpokenDue(item.Label), item.Person }.Where(s => s.Length > 0)); // Windows-only string: the separator
        AutomationProperties.SetName(ItemButton, spoken);
        VisualStateManager.GoToState(this, overdue ? "DueOverdue" : "DueNormal", false);
    }

    /// <summary>The deadline was clicked: its case is to be selected.</summary>
    public event EventHandler<BoardCaseId>? Chosen;

    private void OnClick(object sender, RoutedEventArgs e) => Chosen?.Invoke(this, id);

    // The calendar button: Show in Calendar for the event made of the
    // deadline, else Add to Calendar….
    private void OnCalendarClick(object sender, RoutedEventArgs e)
    {
        if (actions is null)
        {
            return;
        }
        if (actions.CanShowDeadlineEvent(id))
        {
            actions.ShowDeadlineEvent(id);
        }
        else
        {
            actions.AddToCalendar(id);
        }
    }

    private void OnPointerEntered(object sender, PointerRoutedEventArgs e)
    {
        if (calendar == CalendarButtonKind.Offered)
        {
            CalendarButton.Visibility = Visibility.Visible;
        }
    }

    private void OnPointerExited(object sender, PointerRoutedEventArgs e)
    {
        if (calendar == CalendarButtonKind.Offered)
        {
            CalendarButton.Visibility = Visibility.Collapsed;
        }
    }

    // A right-click, Shift+F10 or the menu key: the case's context menu.
    private void OnContextRequested(UIElement sender, ContextRequestedEventArgs e)
    {
        if (actions is null)
        {
            return;
        }
        e.Handled = true;
        var menu = BoardCaseMenu.ContextMenu(id, actions);
        if (e.TryGetPosition(Root, out var at))
        {
            menu.ShowAt(Root, new FlyoutShowOptions { Position = at });
        }
        else
        {
            menu.ShowAt(Root);
        }
    }

    private static Visibility Show(bool on) => on ? Visibility.Visible : Visibility.Collapsed;

    private enum CalendarButtonKind
    {
        None,
        Offered,
        Linked,
    }
}
