// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/Board/BoardPageViewController.swift
// (panelWidth, panelMargin, updatePanel, cancelOperation) and
// window/board_panel.go (wirePanel's Escape, boardPanelShown). The page
// says when it shows (Board.ViewModel.ShowsPanel on a board with cases)
// and how wide the page is. Escape is the page's (BoardPage.OnPageKeyDown,
// Board.EscapeFor): it closes the panel only once no popup and no text of
// the reply editor holds the keyboard.

using System;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Animation;

namespace Malachi.App.Boards;

/// <summary>The sliding panel of the board's detail.</summary>
public sealed partial class BoardDetailPanel : UserControl
{
    /// <summary>The panel's preferred width.</summary>
    public const double PanelWidth = 640;

    /// <summary>What it leaves of the page beside it at least.</summary>
    public const double PanelMargin = 40;

    private static readonly TimeSpan SlideDuration = TimeSpan.FromMilliseconds(200);
    private Storyboard? slide;

    /// <summary>A hidden, empty panel.</summary>
    public BoardDetailPanel()
    {
        InitializeComponent();
    }

    /// <summary>Where the page puts the detail while the panel shows.</summary>
    public ContentControl DetailHost => Host;

    /// <summary>
    /// Whether the panel is in, or sliding in: one sliding out is already
    /// out for the page (its focus and Escape).
    /// </summary>
    public bool IsShown { get; private set; }

    /// <summary>
    /// Slides the panel in from the trailing edge or out to it (macOS
    /// updatePanel: 0.2 s, ease in and out), or just shows and hides it
    /// while Windows plays no animations. A panel sliding out that is shown
    /// again turns back from where it is.
    /// </summary>
    public void SetShown(bool shown)
    {
        if (shown == IsShown)
        {
            return;
        }
        IsShown = shown;
        slide?.Stop();
        slide = null;
        var animate = IsLoaded && Animations();
        if (shown)
        {
            var from = Visibility == Visibility.Visible ? Slide.X : (double.IsNaN(Width) ? PanelWidth : Width) + PanelMargin;
            Visibility = Visibility.Visible;
            if (!animate)
            {
                Slide.X = 0;
                return;
            }
            Run(from, 0, null);
            return;
        }
        if (!animate || Visibility != Visibility.Visible)
        {
            Slide.X = 0;
            Visibility = Visibility.Collapsed;
            return;
        }
        Run(Slide.X, ActualWidth + PanelMargin, () =>
        {
            Slide.X = 0;
            Visibility = Visibility.Collapsed;
        });
    }

    private void Run(double from, double to, Action? done)
    {
        var animation = new DoubleAnimation
        {
            From = double.IsNaN(from) ? 0 : from,
            To = to,
            Duration = new Duration(SlideDuration),
            EasingFunction = new CubicEase { EasingMode = EasingMode.EaseInOut },
            EnableDependentAnimation = false,
        };
        Storyboard.SetTarget(animation, Slide);
        Storyboard.SetTargetProperty(animation, "X");
        var board = new Storyboard();
        board.Children.Add(animation);
        board.Completed += (_, _) =>
        {
            if (!ReferenceEquals(slide, board))
            {
                return;
            }
            slide = null;
            // The animation's value would hold the transform: set it and let go.
            board.Stop();
            Slide.X = to;
            done?.Invoke();
        };
        slide = board;
        // Out of sight before the first frame, so the panel never shows in place.
        Slide.X = animation.From.Value;
        board.Begin();
    }

    // Windows' "Animation effects" (Settings → Accessibility → Visual effects).
    private static bool Animations()
    {
        try
        {
            return new global::Windows.UI.ViewManagement.UISettings().AnimationsEnabled;
        }
        catch (System.Runtime.InteropServices.COMException)
        {
            return true;
        }
    }

    /// <summary>The page is <paramref name="pageWidth"/> wide: the panel takes up to 640 of it, leaving 40.</summary>
    public void Fit(double pageWidth) => Width = Math.Max(0, Math.Min(PanelWidth, pageWidth - PanelMargin));
}
