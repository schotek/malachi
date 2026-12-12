// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of what macos/Sources/MalachiMail/Windows/MessageWindowController.swift
// and EmbeddedWindowController.swift do to their NSWindow (the size, the
// minimum size, the unified title bar); GTK: message_window.blp and
// embedded_window.blp (default-width 820, default-height 620,
// width-request 360, height-request 294, an Adw.HeaderBar), and the message
// window's remembered size (MessageWindowController.openingSize and
// windowDidEndLiveResize; GTK message_window_size.go). The frame of
// the reader's secondary windows, as the main window's (docs/windows-port.md
// §11.1): the WinUI TitleBar on Mica (or the page background where Mica is
// not available), the size in effective pixels at the window's DPI, and
// the smallest size kept through WM_GETMINMAXINFO (the main window's hook,
// whose session end does nothing here: the main window stops the daemon).
//
// The folder is Windows/, the namespace MessageWindows: a namespace
// Malachi.App.Windows would hide the Windows.* namespaces (Windows.UI,
// Windows.ApplicationModel) from every file of the app.

using System;
using System.IO;
using Malachi.App.Shell;
using Malachi.Core.Settings;
using Microsoft.UI.Composition.SystemBackdrops;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Graphics;
using Windows.Win32;
using Windows.Win32.Foundation;
using Windows.Win32.UI.WindowsAndMessaging;

namespace Malachi.App.MessageWindows;

/// <summary>The frame of a message, attached-message or preview window.</summary>
internal static class WindowFrame
{
    /// <summary>embedded_window.blp default-width.</summary>
    public const int DefaultWidth = 820;

    /// <summary>embedded_window.blp default-height.</summary>
    public const int DefaultHeight = 620;

    /// <summary>message_window.blp width-request.</summary>
    public const int MinWidth = SettingsStore.MessageWindowMinWidth;

    /// <summary>message_window.blp height-request.</summary>
    public const int MinHeight = SettingsStore.MessageWindowMinHeight;

    /// <summary>
    /// <see cref="Apply"/> for a message window: it opens at the size the
    /// user last gave one (message-window-width, message-window-height), at
    /// most the work area of the display, and its size is remembered when it
    /// closes: the size it restores to (the placement's normal rectangle), so
    /// neither a maximised nor a snapped size is what the next one gets.
    /// </summary>
    public static IDisposable ApplyRemembered(Window window, TitleBar titleBar, UIElement solidBackground, SettingsStore settings)
    {
        ArgumentNullException.ThrowIfNull(window);
        ArgumentNullException.ThrowIfNull(settings);
        var (width, height) = settings.MessageWindowSize;
        var scale = Scale(window);
        var area = DisplayArea.GetFromWindowId(window.AppWindow.Id, DisplayAreaFallback.Primary).WorkArea;
        width = Math.Max(Math.Min(width, (int)(area.Width / scale)), MinWidth);
        height = Math.Max(Math.Min(height, (int)(area.Height / scale)), MinHeight);
        var hook = Apply(window, titleBar, solidBackground, width, height);
        // Closed rather than AppWindow.Closing: Escape, Ctrl+W and the
        // registry close the window with Close(), which raises no Closing.
        // Registered before the window's own Closed handler, so the window
        // is still there.
        window.Closed += (_, _) =>
        {
            if (RestoredSize(window) is { } size)
            {
                settings.MessageWindowSize = size;
            }
        };
        return hook;
    }

    // The size the window restores to in effective pixels, or null when
    // Windows does not give it.
    private static (int Width, int Height)? RestoredSize(Window window)
    {
        var placement = new WINDOWPLACEMENT { length = (uint)System.Runtime.InteropServices.Marshal.SizeOf<WINDOWPLACEMENT>() };
        if (!PInvoke.GetWindowPlacement((HWND)WindowPresenter.Handle(window), ref placement))
        {
            return null;
        }
        var normal = placement.rcNormalPosition;
        if (normal.right <= normal.left || normal.bottom <= normal.top)
        {
            return null;
        }
        var scale = Scale(window);
        return ((int)Math.Round((normal.right - normal.left) / scale), (int)Math.Round((normal.bottom - normal.top) / scale));
    }

    private static double Scale(Window window)
    {
        var dpi = PInvoke.GetDpiForWindow((HWND)WindowPresenter.Handle(window));
        return dpi == 0 ? 1.0 : dpi / 96.0;
    }

    /// <summary>
    /// Sets up <paramref name="window"/> with <paramref name="titleBar"/> and
    /// its size; <paramref name="solidBackground"/> shows where Mica is not
    /// available. The returned hook keeps the smallest size until disposed.
    /// </summary>
    public static IDisposable Apply(Window window, TitleBar titleBar, UIElement solidBackground, int width = DefaultWidth, int height = DefaultHeight)
    {
        window.ExtendsContentIntoTitleBar = true;
        window.SetTitleBar(titleBar);
        window.AppWindow.TitleBar.PreferredHeightOption = TitleBarHeightOption.Tall;
        var icon = Path.Combine(AppContext.BaseDirectory, "Assets", "Malachi.ico");
        if (File.Exists(icon))
        {
            window.AppWindow.SetIcon(icon);
        }
        if (!MicaController.IsSupported())
        {
            solidBackground.Visibility = Visibility.Visible;
        }
        var hwnd = WindowPresenter.Handle(window);
        var scale = Scale(window);
        window.AppWindow.Resize(new SizeInt32((int)Math.Round(width * scale), (int)Math.Round(height * scale)));
        return new MainWindowHook(hwnd, MinWidth, MinHeight, static () => { });
    }
}
