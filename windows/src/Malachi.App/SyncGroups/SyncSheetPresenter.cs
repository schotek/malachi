// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the sheets' part of ui/internal/window/syncgroup.go
// (renderSheet, sheetParent, sheetClosed, prefsOpened, prefsClosed) and of
// the dialog of syncgroup_sheet.go (newSyncSheet, close); Swift: none yet.
//
// The sheets of the sync group for the whole application: one
// ContentDialog per open sheet of the application's SyncGroupController
// (State.Sheet), over Preferences while it is open, else over the main
// window (Enter Password… and Resolve… of its bar). The dialog's title is
// the sheet's, its primary button the sheet's action (Submit; the dialog
// stays open while the call runs and closes when the state closes the
// sheet), its close button Cancel (not while a call runs: the dialog
// cannot close then). The primary button is the default one (Enter in a
// field) unless it removes or leaves. The conflicts' dialog is wider. The
// password boxes are emptied when the dialog goes; nothing typed is
// logged. A window that already shows a dialog cannot show a second one
// (WinUI): the sheet is then cancelled rather than left open unseen.

using System;
using Malachi.App.Preferences;
using Malachi.Core.Controllers;
using Malachi.Core.SyncGroups;
using Microsoft.Extensions.Logging;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App.SyncGroups;

/// <summary>The sheets of the sync group.</summary>
internal sealed partial class SyncSheetPresenter
{
    // The conflicts' dialog: two versions side by side need room.
    private const double ConflictsMaxWidth = 800;

    private readonly SyncGroupController ctl;
    private readonly Func<Window?> mainWindow;
    private readonly DispatcherQueue dispatcher;
    private readonly ILogger logger;

    private ContentDialog? dialog;
    private SyncSheetContent? content;
    private Window? preferences;

    // The dialog goes because the state closed the sheet.
    private bool closing;
    private bool pending;
    private bool stopped;

    /// <summary>The sheets of <paramref name="ctl"/>; created on the UI thread.</summary>
    public SyncSheetPresenter(SyncGroupController ctl, Func<Window?> mainWindow, ILogger logger)
    {
        this.ctl = ctl;
        this.mainWindow = mainWindow;
        this.logger = logger;
        dispatcher = DispatcherQueue.GetForCurrentThread();
        ctl.Changed += OnChanged;
    }

    /// <summary>Preferences opened: the sheets open over it.</summary>
    public void PreferencesOpened(PreferencesWindow window) => preferences = window;

    /// <summary>
    /// Preferences closed: a sheet open over it is cancelled (one under way
    /// stays until its call answers).
    /// </summary>
    public void PreferencesClosed(PreferencesWindow window)
    {
        if (!ReferenceEquals(preferences, window))
        {
            return;
        }
        preferences = null;
        if (dialog is not null && !ctl.State().Busy)
        {
            ctl.Cancel();
        }
    }

    /// <summary>Ends it (the application quits).</summary>
    public void Stop()
    {
        stopped = true;
        ctl.Changed -= OnChanged;
        CloseDialog();
    }

    // A change comes inside a control's own handler (a field typed in):
    // the sheet is shown on the next turn of the dispatcher, once.
    private void OnChanged(object? sender, EventArgs e)
    {
        if (pending || stopped)
        {
            return;
        }
        pending = true;
        if (!dispatcher.TryEnqueue(() =>
        {
            pending = false;
            if (!stopped)
            {
                Render();
            }
        }))
        {
            pending = false;
        }
    }

    // Opens, keeps or closes the dialog by the state's sheet.
    private void Render()
    {
        var st = ctl.State();
        if (content is not null && (st.Sheet == SyncSheet.None || content.Kind != st.Sheet))
        {
            CloseDialog();
        }
        if (st.Sheet == SyncSheet.None)
        {
            return;
        }
        if (content is null || dialog is null)
        {
            Open(st);
            return;
        }
        Show(dialog, content, st);
    }

    private void Open(SyncGroupState st)
    {
        var parent = preferences is { } p && p.AppWindow?.IsVisible == true ? p : mainWindow();
        if (parent?.Content?.XamlRoot is not { } root)
        {
            // Nowhere to ask (no window): the sheet is not left open unseen.
            ctl.Cancel();
            return;
        }
        var c = new SyncSheetContent(ctl, st);
        var fields = SyncView.FieldsOf(st);
        var d = new ContentDialog
        {
            Content = new ScrollViewer
            {
                Content = c,
                HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
                VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            },
            CloseButtonText = st.Texts.Cancel,
            DefaultButton = fields.Destructive || fields.Conflicts ? ContentDialogButton.Close : ContentDialogButton.Primary,
            XamlRoot = root,
        };
        if (Application.Current.Resources.TryGetValue("DefaultContentDialogStyle", out var style) && style is Style s)
        {
            d.Style = s;
        }
        if (parent.Content is FrameworkElement fe)
        {
            d.RequestedTheme = fe.ActualTheme;
        }
        if (fields.Conflicts)
        {
            d.Resources["ContentDialogMaxWidth"] = ConflictsMaxWidth;
        }
        // Submit keeps the dialog: the state closes it once the call
        // answered, or shows the error on it.
        d.PrimaryButtonClick += (_, args) =>
        {
            args.Cancel = true;
            if (!c.Gone && SyncView.CanSubmit(ctl.State()))
            {
                ctl.Submit();
            }
        };
        // Cancel, Escape: not while a call runs.
        d.Closing += (_, args) =>
        {
            if (!closing && ctl.State().Busy)
            {
                args.Cancel = true;
            }
        };
        d.Closed += (_, _) =>
        {
            c.Gone = true;
            c.ClearPasswords();
            if (ReferenceEquals(dialog, d))
            {
                dialog = null;
                content = null;
                if (!closing)
                {
                    ctl.Cancel();
                }
            }
        };
        d.Opened += (_, _) => c.FocusFirst(ctl.State());
        dialog = d;
        content = c;
        Show(d, c, st);
        _ = ShowAsync(d);
    }

    private async System.Threading.Tasks.Task ShowAsync(ContentDialog d)
    {
        try
        {
            await d.ShowAsync();
        }
        catch (Exception e) when (e is InvalidOperationException or System.Runtime.InteropServices.COMException)
        {
            // Another dialog is open on that window.
            LogShowFailed(logger, e);
            if (ReferenceEquals(dialog, d))
            {
                content?.ClearPasswords();
                dialog = null;
                content = null;
                ctl.Cancel();
            }
        }
    }

    // The dialog's title and buttons, then its content.
    private static void Show(ContentDialog d, SyncSheetContent c, SyncGroupState st)
    {
        d.Title = new TextBlock { Text = st.Form.Title, TextWrapping = TextWrapping.WrapWholeWords, MaxLines = 4 };
        d.PrimaryButtonText = st.Form.Primary;
        d.IsPrimaryButtonEnabled = SyncView.CanSubmit(st);
        d.IsSecondaryButtonEnabled = false;
        c.Update(st);
    }

    // Closes the dialog because the sheet closed.
    private void CloseDialog()
    {
        if (dialog is not { } d)
        {
            return;
        }
        content?.ClearPasswords();
        if (content is not null)
        {
            content.Gone = true;
        }
        dialog = null;
        content = null;
        closing = true;
        try
        {
            d.Hide();
        }
        finally
        {
            closing = false;
        }
    }

    [LoggerMessage(Level = LogLevel.Warning, Message = "a sheet of the sync group could not be shown")]
    private static partial void LogShowFailed(ILogger logger, Exception error);
}
