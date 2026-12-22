// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/tasks.go (openTaskEditor, openTaskEditorWith)
// and of task_editor.go's registry; no Swift counterpart yet.
//
// The New Task / Edit Task window of the application, one at a time
// (docs/plans/tasks.md W3, as GTK): Edit Task of the task already being
// edited raises its window; any other request brings the open window
// forward and goes through its close question first (Save / Discard /
// Cancel), the new editor opening once it closed. The windows work over the
// application's tasks source (AppState.TaskSource). New windows are centred
// on the display of the window that was active. Quit asks a window with
// changes its close question (ForQuit, QuitSteps.SaveDrafts beside the
// compose windows' and the event editors').

using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using Malachi.App.Shell;
using Malachi.Core.Api;
using Malachi.Core.Controllers;
using Malachi.Core.Tasks;
using Microsoft.Extensions.Logging;
using Microsoft.UI.Windowing;
using Windows.Graphics;

namespace Malachi.App.Tasks;

/// <summary>Makes, finds and places the task editor window.</summary>
internal sealed partial class TaskEditorManager
{
    private readonly AppState state;
    private readonly ILogger logger;

    /// <summary>The registry of <paramref name="appState"/>'s task editor.</summary>
    public TaskEditorManager(AppState appState)
    {
        ArgumentNullException.ThrowIfNull(appState);
        state = appState;
        logger = appState.Logs.CreateLogger<TaskEditorManager>();
    }

    /// <summary>The open window; null none.</summary>
    public TaskEditorWindow? Window { get; private set; }

    /// <summary>
    /// Opens New Task (<see cref="TaskEditorRequest.TaskId"/> null, with its
    /// form) or Edit Task; <paramref name="saved"/> runs after the task was
    /// saved (Go <c>openTaskEditorWith</c>).
    /// </summary>
    public void Open(TaskEditorRequest request, Action<TaskItem>? saved = null)
    {
        ArgumentNullException.ThrowIfNull(request);
        if (state.IsStopping)
        {
            return;
        }
        if (Window is { } open)
        {
            open.Present();
            if (request.TaskId is { } id && open.TaskId == id)
            {
                return;
            }
            _ = ReplaceAsync(open, request, saved);
            return;
        }
        Make(request, saved);
    }

    /// <summary>Quit: the window with changes, which Quit asks its close question.</summary>
    public IReadOnlyList<IComposeWindowHandle> ForQuit() => Window is { HasChanges: true } w ? [w] : [];

    /// <summary>A window closed (its Closed).</summary>
    public void Remove(TaskEditorWindow window)
    {
        if (ReferenceEquals(Window, window))
        {
            Window = null;
        }
    }

    // The open window asks its question first; the new one opens once it went.
    private async Task ReplaceAsync(TaskEditorWindow open, TaskEditorRequest request, Action<TaskItem>? saved)
    {
        if (!await open.CloseAsync())
        {
            return;
        }
        Remove(open);
        if (Window is null)
        {
            Make(request, saved);
        }
    }

    private void Make(TaskEditorRequest request, Action<TaskItem>? saved)
    {
        var source = state.TaskSource;
        var options = state.TaskOptions();
        var controller = request.TaskId is { } id
            ? TaskEditorController.ForTask(source, options, id)
            : TaskEditorController.ForNew(source, options, request.Form ?? Tsk.NewForm(Tsk.DefaultList(source.Snapshot.Lists)));
        TaskEditorWindow window;
        try
        {
            window = new TaskEditorWindow(state, this, controller, request.TaskId, request.Focus, saved);
        }
        catch (Exception e) when (e is System.Runtime.InteropServices.COMException or InvalidOperationException or ArgumentException)
        {
            LogOpenFailed(logger, e);
            return;
        }
        Window = window;
        try
        {
            Place(window);
        }
        catch (Exception e) when (e is System.Runtime.InteropServices.COMException or ArgumentException or InvalidOperationException)
        {
            LogPlaceFailed(logger, e);
        }
        window.Open();
    }

    // Centred on the display of the window that was active.
    private void Place(TaskEditorWindow window)
    {
        var app = window.AppWindow;
        var anchor = state.Windows.Active?.Window.AppWindow ?? state.MainWindow?.AppWindow ?? app;
        var area = DisplayArea.GetFromWindowId(anchor.Id, DisplayAreaFallback.Primary).WorkArea;
        var size = app.Size;
        app.Move(new PointInt32(
            area.X + Math.Max((area.Width - size.Width) / 2, 0),
            area.Y + Math.Max((area.Height - size.Height) / 2, 0)));
    }

    [LoggerMessage(Level = LogLevel.Warning, Message = "a task editor window could not be placed")]
    private static partial void LogPlaceFailed(ILogger logger, Exception error);

    [LoggerMessage(Level = LogLevel.Error, Message = "a task editor window could not be made")]
    private static partial void LogOpenFailed(ILogger logger, Exception error);
}
