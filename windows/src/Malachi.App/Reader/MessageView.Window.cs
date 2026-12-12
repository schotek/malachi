// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/MessageView/MessageViewController.swift
// (the window layout: the quiet banners, the outlined cards, the action
// card under the message), MessageHeaderView.swift and AddressHeaderView.swift
// (no subject, the date at the end of the From row, the ruled address rows),
// Shared/CalloutCard.swift (useQuietStyle, useOutlineStyle) and
// Windows/MessageActionCard.swift; no GTK counterpart yet (macOS first).
//
// A message in its own window is drawn like the compose window. The view is
// the pane's (MessageView.xaml); for ReaderMode.Window this file moves its
// parts once, when the view is made:
//
// - the eWay-CRM button, the star and More Actions leave the view for the
//   window's title bar (TakeTitleCommands), whose title is the subject, so
//   the subject is not repeated in the header;
// - the date stands at the end of the From row, and the From, To and Cc
//   rows are ruled by hairlines (a rule shows while the row under it does);
// - the invitation card and the issue card are outlined on the page's
//   background;
// - the notes about the message (the outbox, a bulk message, blocked remote
//   images, pictures kept on the server) stand under the header as quiet
//   rows of the header's column, a hairline under each, their buttons as
//   links: the outbox's row is Notes' own (the pane's InfoBar is hidden),
//   the three bars move into Notes and lose their fill;
// - the action card under the message shows (MessageView.xaml ActionCard):
//   its buttons follow the window's commands (WireCommands, ShowFlags), it
//   hugs its buttons when the message has neither Archive nor Trash, and
//   Forward and Reply All lose their labels in a narrow window (Core's
//   MessageActionCard).
//
// The pane of the main window and an attached message's window keep their
// look: nothing here runs for them.

using Malachi.Core.Model;
using Malachi.Core.Presentation;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App.Reader;

/// <summary>The look of a message view in a message window.</summary>
public sealed partial class MessageView
{
    // The address rows are ruled (a message window).
    private bool ruled;

    /// <summary>
    /// The commands of a message window's title bar (the eWay-CRM button,
    /// the star, More Actions): the view lets go of the panel and keeps
    /// driving its buttons.
    /// </summary>
    internal UIElement TakeTitleCommands()
    {
        TitleCommandsHolder.Child = null;
        return TitleCommands;
    }

    // The window's look, once.
    private void BuildWindowLook()
    {
        // The title bar says the subject.
        SubjectLabel.Visibility = Visibility.Collapsed;

        // The date at the end of the From row; the rows ruled, the rules'
        // own margins in place of the grid's spacing.
        Headers.Children.Remove(DateLabel);
        AddressGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetRow(DateLabel, 0);
        Grid.SetColumn(DateLabel, 2);
        DateLabel.VerticalAlignment = VerticalAlignment.Top;
        DateLabel.Margin = new Thickness(0, 4, 0, 0);
        AddressGrid.Children.Add(DateLabel);
        AddressGrid.RowSpacing = 0;
        ruled = true;
        SyncRules();

        // The cards that stay cards: outlined.
        InvitationCard.UseOutlineStyle();
        IssueCard.UseOutlineStyle();

        // The notes: rows of the page under the header.
        OutboxBanner.Visibility = Visibility.Collapsed;
        var link = (Style)Resources["NoteLinkButtonStyle"];
        Root.Children.Remove(BulkBar);
        Notes.Children.Add(BulkBar);
        BulkBar.UseQuietStyle(link);
        foreach (var bar in new[] { RemoteBar, PicturesBar })
        {
            Root.Children.Remove(bar);
            Notes.Children.Add(bar);
            bar.Background = null;
            bar.Padding = new Thickness(0, 9, 0, 9);
        }
        RemoteLoad.Style = link;
        RemoteTrust.Style = link;
        PicturesDownload.Style = link;
        Notes.Visibility = Visibility.Visible;

        ActionCardHost.Visibility = Visibility.Visible;
    }

    // A rule shows while the row under it does (FillAddressRow hides a row
    // without addresses).
    private void SyncRules()
    {
        ToRule.Visibility = ruled ? ToLabel.Visibility : Visibility.Collapsed;
        CcRule.Visibility = ruled ? CcLabel.Visibility : Visibility.Collapsed;
    }

    // The action card for the message's flags (MessageActionCard.apply): it
    // reaches the column's start only with something standing there.
    private void ShowActionCard(ActionFlags f)
    {
        ActionCard.HorizontalAlignment = MessageActionCard.Hugs(f) ? HorizontalAlignment.Right : HorizontalAlignment.Stretch;
    }

    // In a narrow window Forward and Reply All are their icons alone (their
    // names and tooltips stay).
    private void OnActionCardSizeChanged(object sender, SizeChangedEventArgs e)
    {
        var labels = MessageActionCard.Compact(e.NewSize.Width) ? Visibility.Collapsed : Visibility.Visible;
        ForwardLabel.Visibility = labels;
        ReplyAllLabel.Visibility = labels;
    }
}
