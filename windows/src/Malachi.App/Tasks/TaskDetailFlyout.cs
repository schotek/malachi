// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/tasks_detail.go (ensureTaskDetail, open,
// focusFirst, down, up, close, stop) and of the window's openTaskDetailAt,
// closeTaskDetail and taskDetailShown (tasks.go); no Swift counterpart yet.
//
// A task's detail flyout (docs/plans/tasks.md W3), one for the application
// as the event detail's (Calendars/EventDetailFlyout): showing another
// closes the open one. Its TaskDetailController follows the task while it
// is open and closes the flyout when the task is gone. The Delete question
// is a ContentDialog on the main window (Cancel the default), with the
// flyout kept open while it is up and the keyboard back on the detail
// after it. The hand-offs close the flyout first: Edit Task opens the
// editor (MainWindow.OpenTaskEditor), Show in Mail the message in Mail
// (MainWindow.ShowTaskMessage), a link of the notes the reader's "Open
// This Link?". The flyout lies right of its anchor (the task's row, or a
// task line of a later wave) when there is room, else left, else over it.

using System;
using System.Threading.Tasks;
using Malachi.App.Shell;
using Malachi.Core.Api;
using Malachi.Core.Calendars;
using Malachi.Core.Controllers;
using Malachi.Core.Model;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Windows.Foundation;

namespace Malachi.App.Tasks;

/// <summary>The application's task detail flyout.</summary>
internal static class TaskDetailFlyout
{
    private static Presenter? current;

    /// <summary>Whether a detail flyout is open (a question it asked included).</summary>
    public static bool IsOpen => current?.IsOpen == true;

    /// <summary>The task the open flyout shows; null none.</summary>
    public static TaskId? Shown => current is { IsOpen: true } p ? p.Id : (TaskId?)null;

    /// <summary>The detail of task <paramref name="id"/> beside <paramref name="anchor"/> in <paramref name="owner"/>.</summary>
    public static void Show(AppState state, MainWindow owner, TaskId id, FrameworkElement anchor)
    {
        ArgumentNullException.ThrowIfNull(state);
        ArgumentNullException.ThrowIfNull(owner);
        ArgumentNullException.ThrowIfNull(anchor);
        if (current is { IsOpen: true } open && open.Id == id)
        {
            return;
        }
        current?.Close();
        var p = new Presenter(state, owner, new TaskDetailController(state.TaskSource, state.TaskOptions(), id));
        current = p;
        p.Show(anchor);
    }

    /// <summary>Closes the open flyout, if one is.</summary>
    public static void Close() => current?.Close();

    // One open flyout and its controller.
    private sealed class Presenter
    {
        // The content's width and the presenter's border and margin.
        private const double FlyoutWidth = 392 + 24;

        private readonly AppState state;
        private readonly MainWindow owner;
        private readonly TaskDetailController controller;
        private readonly TaskDetailView view = new();
        private readonly Flyout flyout;
        private int asking;
        private bool closed;

        public Presenter(AppState state, MainWindow owner, TaskDetailController controller)
        {
            this.state = state;
            this.owner = owner;
            this.controller = controller;
            var presenterStyle = new Style(typeof(FlyoutPresenter));
            presenterStyle.Setters.Add(new Setter(Control.PaddingProperty, new Thickness(0)));
            presenterStyle.Setters.Add(new Setter(FrameworkElement.MaxWidthProperty, 440d));
            flyout = new Flyout { Content = view, ShouldConstrainToRootBounds = true, FlyoutPresenterStyle = presenterStyle };
            flyout.Opened += (_, _) => view.TakeKeyboard();
            flyout.Closing += (_, e) =>
            {
                if (asking > 0)
                {
                    // The Delete question is up: the detail stays.
                    e.Cancel = true;
                }
            };
            flyout.Closed += (_, _) => End();
            owner.Closed += OnOwnerClosed;
            Wire();
            view.Attach(controller);
        }

        public TaskId Id => controller.Id;

        public bool IsOpen => !closed && (flyout.IsOpen || asking > 0);

        public void Show(FrameworkElement anchor)
        {
            controller.Start();
            view.Update();
            owner.TaskDetailShown(true);
            flyout.ShowAt(anchor, Options(anchor));
        }

        public void Close()
        {
            if (closed)
            {
                return;
            }
            asking = 0;
            flyout.Hide();
            if (!flyout.IsOpen)
            {
                End();
            }
        }

        private void Wire()
        {
            var c = controller;
            c.Changed += (_, _) => view.Update();
            c.CloseRequested += (_, _) => Close();
            c.QuestionAsked += (_, q) => _ = AskAsync(q);
            c.ErrorRaised += (_, m) => owner.Toasts.Show(m.Text);
            c.OpenEditorRequested += (_, r) =>
            {
                Close();
                owner.OpenTaskEditor(r);
            };
            c.ShowMessageRequested += (_, m) =>
            {
                Close();
                owner.ShowTaskMessage(m);
            };
            view.LinkRequested += (_, url) =>
            {
                Close();
                if (state.Integration?.Reader is { } reader && !state.IsStopping)
                {
                    _ = reader.Services.Links.OpenAsync(new ActivatedLink(url, url), [], owner);
                }
            };
        }

        // The Delete question: Cancel the default, the flyout kept open.
        private async Task AskAsync(TaskQuestion q)
        {
            asking++;
            var answer = Cal.Answer.Cancel;
            try
            {
                answer = await state.Alerts.CalendarQuestionAsync(owner, q.Question, confirmDefault: false);
            }
            catch (Exception e) when (e is InvalidOperationException or System.Runtime.InteropServices.COMException or TaskCanceledException)
            {
                // The question could not be shown: nothing is deleted.
            }
            finally
            {
                asking = Math.Max(0, asking - 1);
            }
            q.Answer(answer);
            if (!closed && flyout.IsOpen)
            {
                view.TakeKeyboard();
            }
        }

        // Right of the anchor when there is room, else left, else over its middle.
        private static FlyoutShowOptions Options(FrameworkElement anchor)
        {
            var options = new FlyoutShowOptions { Placement = FlyoutPlacementMode.Right, ShowMode = FlyoutShowMode.Standard };
            if (anchor.XamlRoot is not { } root)
            {
                return options;
            }
            Rect bounds;
            try
            {
                bounds = anchor.TransformToVisual(null).TransformBounds(new Rect(0, 0, anchor.ActualWidth, anchor.ActualHeight));
            }
            catch (ArgumentException)
            {
                return options;
            }
            if (bounds.Right + FlyoutWidth <= root.Size.Width)
            {
                return options;
            }
            if (bounds.Left - FlyoutWidth >= 0)
            {
                options.Placement = FlyoutPlacementMode.Left;
                return options;
            }
            // A wide row: under it, at its start.
            options.Placement = FlyoutPlacementMode.Bottom;
            options.Position = new Point(Math.Min(anchor.ActualWidth / 2, 200), anchor.ActualHeight);
            return options;
        }

        private void OnOwnerClosed(object sender, WindowEventArgs args) => End();

        // The controller stops, the window and the application forget the flyout.
        private void End()
        {
            if (closed)
            {
                return;
            }
            closed = true;
            controller.Close();
            owner.Closed -= OnOwnerClosed;
            if (ReferenceEquals(current, this))
            {
                current = null;
                owner.TaskDetailShown(false);
            }
        }
    }
}
