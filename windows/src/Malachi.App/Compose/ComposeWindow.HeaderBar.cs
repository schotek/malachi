// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of what Adw.HeaderBar does for compose.blp's header bar (GTK:
// ui/data/ui/compose.blp, window_title; macOS: the window's own title bar):
// the title is shortened and the end of the bar stays clear of the window's
// own buttons.
//
// Windows specifics (docs/windows-port.md §11.3): the subject is a
// TextBlock in the TitleBar's middle column (ComposeWindow.xaml), which
// shrinks, so no subject pushes the Draft Menu under the caption buttons.
// When the title would get less than a few characters, the bar turns narrow
// (Core's HeaderBarFit, from the wide layout's measures): the draft's
// status line goes (the pane's toasts still say what matters) and so does
// the app icon. The Draft Menu stands right at the caption buttons (no drag
// strip, ComposeWindow.xaml); the title is the place to drag the window by.
// The TitleBar recomputes the parts that take the pointer only when its own
// size changes, so a change of the end of the bar asks it to again. The
// room it keeps for the caption buttons is in view pixels only through
// TitleBarInsets.

using Malachi.App.Controls;
using Malachi.Core.Presentation;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App.Compose;

/// <summary>The header bar of a compose window.</summary>
public sealed partial class ComposeWindow
{
    // Where the title starts and how wide the end of the bar is in the wide
    // layout, measured while the bar is wide.
    private double wideTitleStart;
    private double wideEndButtons;
    private bool narrowHeader;
    private IconSource? appIcon;

    private void WireHeaderBar()
    {
        appIcon = ComposeTitleBar.IconSource;
        ComposeTitleBar.SizeChanged += (_, _) => FitHeaderBar();
        // The status line changes with every save, and with it the room the
        // title has and the place of the Draft Menu: the bar is fitted again
        // and learns where its button is.
        EndButtons.SizeChanged += (_, _) =>
        {
            FitHeaderBar();
            RecomputeDragRegionsLater();
        };
        TitleBarInsets.Keep(ComposeTitleBar, AppWindow);
    }

    // Measures the wide layout while it shows, and turns the bar narrow or
    // wide when the window's width asks for it.
    private void FitHeaderBar()
    {
        if (closing || TitleText.XamlRoot is not { } root)
        {
            return;
        }
        if (!narrowHeader)
        {
            wideTitleStart = TitleText.TransformToVisual(ComposeTitleBar).TransformPoint(default).X;
            wideEndButtons = EndButtons.ActualWidth + EndButtons.Margin.Left + EndButtons.Margin.Right;
        }
        var captions = AppWindow.TitleBar.RightInset / root.RasterizationScale;
        var narrow = HeaderBarFit.Narrow(ComposeTitleBar.ActualWidth, wideTitleStart, wideEndButtons + captions);
        if (narrow == narrowHeader)
        {
            return;
        }
        narrowHeader = narrow;
        StatusSlot.Visibility = narrow ? Visibility.Collapsed : Visibility.Visible;
        ComposeTitleBar.IconSource = narrow ? null : appIcon;
        RecomputeDragRegionsLater();
    }

    // After this layout pass: the end of the bar moved, the bar did not.
    private void RecomputeDragRegionsLater() =>
        _ = DispatcherQueue.TryEnqueue(() =>
        {
            if (!closing)
            {
                ComposeTitleBar.RecomputeDragRegions();
            }
        });
}
