// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/Compose/ComposeHeaderView.swift
// (setCcBccVisible, the plain rows of the compose window); GTK:
// ui/internal/compose/compose.go (setCcBccVisible, showCcBcc). The rules
// are Core's (ComposeHeaderRules); the compose pane reads the fields and
// decides. The recipient rows are RecipientTokenBoxes: an unparsable entry
// shows as a red badge there, which replaces validateRow's red row. There
// is no From line: the board's inline reply is from-locked, and the compose
// window's identity is chosen in the pane's action card (ComposePane).
// Plain takes the card away for the compose window: the rows stand on the
// page, ruled by hairlines set in like the rows.

using System;
using System.Collections.Generic;
using Malachi.Core.Presentation;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App.Compose;

/// <summary>The header fields of a compose pane.</summary>
public sealed partial class ComposeHeader : UserControl
{
    private bool plain;

    /// <summary>An empty header: Cc and Bcc hidden.</summary>
    public ComposeHeader()
    {
        InitializeComponent();
    }

    /// <summary>The To row.</summary>
    public RecipientTokenBox To => ToBox;

    /// <summary>The Cc row.</summary>
    public RecipientTokenBox Cc => CcBox;

    /// <summary>The Bcc row.</summary>
    public RecipientTokenBox Bcc => BccBox;

    /// <summary>
    /// The window is closing: the recipient rows change nothing and say
    /// nothing from now on (the commit of a focus lost on the way out must
    /// not mark the cleaned-up draft dirty).
    /// </summary>
    public void FreezeRecipients()
    {
        foreach (var field in RecipientFields)
        {
            field.Freeze();
        }
    }

    /// <summary>The Subject row.</summary>
    public TextBox Subject => SubjectBox;

    /// <summary>The recipient rows, in order (compose.go <c>suggest</c>'s rows).</summary>
    public IReadOnlyList<RecipientTokenBox> RecipientFields => [ToBox, CcBox, BccBox];

    /// <summary>
    /// The compose window's look (macOS ComposeHeaderView in the window
    /// layout): no card, the fields as rows of the page with a hairline
    /// between them and under the last, each set in like the rows. Set once,
    /// right after the header is made; the board's inline reply keeps the
    /// card.
    /// </summary>
    public bool Plain
    {
        get => plain;
        set
        {
            plain = value;
            if (!value)
            {
                return;
            }
            Card.Background = null;
            Card.BorderThickness = new Thickness(0);
            Card.CornerRadius = new CornerRadius(0);
            foreach (var line in new[] { CcSeparator, BccSeparator, SubjectSeparator, BottomSeparator })
            {
                line.Margin = new Thickness(12, 0, 12, 0);
            }
            BottomSeparator.Visibility = Visibility.Visible;
            // The subject stands out from the address rows: semibold, the
            // same size (a Windows deviation, windows/README.md).
            SubjectBox.FontWeight = Microsoft.UI.Text.FontWeights.SemiBold;
        }
    }

    /// <summary>
    /// setCcBccVisible: reveals the lines asked for, each with the separator
    /// above it, and keeps the Cc/Bcc button only while one of them is still
    /// hidden. A reply carrying only a Cc therefore opens no empty Bcc line.
    /// </summary>
    public void SetCcBccVisible(bool cc, bool bcc)
    {
        if (cc)
        {
            CcLabel.Visibility = CcBox.Visibility = CcSeparator.Visibility = Visibility.Visible;
        }
        if (bcc)
        {
            BccLabel.Visibility = BccBox.Visibility = BccSeparator.Visibility = Visibility.Visible;
        }
        var shown = ComposeHeaderRules.CcBccButtonVisible(CcBox.Visibility == Visibility.Visible, BccBox.Visibility == Visibility.Visible);
        if (!shown && CcBccButton.FocusState != FocusState.Unfocused)
        {
            // The button goes away under the keyboard: Cc takes it.
            CcBox.FocusInput();
        }
        CcBccButton.Visibility = shown ? Visibility.Visible : Visibility.Collapsed;
    }

    /// <summary>compose.blp's focus-widget: the To row.</summary>
    public void FocusTo() => ToBox.FocusInput();

    // showCcBcc: both lines at once.
    private void OnCcBccClick(object sender, RoutedEventArgs e) => SetCcBccVisible(cc: true, bcc: true);
}
