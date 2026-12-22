// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/tasks_detail.go (update, wireKeys, detailText);
// the Omarchy client's TaskDetail.qml is the reference; no Swift
// counterpart yet.
//
// A task's detail (docs/plans/tasks.md W3), the content of the detail
// flyout (TaskDetailFlyout), made in code on every change of its
// TaskDetailController: the check box and the title, the read-only note,
// the labelled rows (List with its colour, Due in red when overdue, Remind,
// Repeat, Importance), the subtasks, the notes as plain text and their
// links (each through the reader's "Open This Link?"), the message the
// task was made from with Show in Mail, the board case, and Delete Task,
// Show in Mail and Edit Task. Every text of the server goes in as
// TextBlock.Text. The view's keys on the task: Space, e, d, m and Delete
// (Tsk.KeyFor), never while a text field has the keyboard; Escape is the
// flyout's own.

using System;
using System.Linq;
using Malachi.App.Calendars;
using Malachi.Core.Calendars;
using Malachi.Core.Controllers;
using Malachi.Core.Tasks;
using Microsoft.UI.Input;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Windows.UI.Core;
using WinKey = Windows.System.VirtualKey;

namespace Malachi.App.Tasks;

/// <summary>The content of a task's detail flyout.</summary>
internal sealed partial class TaskDetailView : UserControl
{
    private readonly StackPanel box = new() { Spacing = 8, Padding = new Thickness(14, 12, 14, 12), Width = 392 };
    private TaskDetailController? controller;
    private Button? edit;

    /// <summary>An empty view; <see cref="Attach"/> gives it its controller.</summary>
    public TaskDetailView()
    {
        IsTabStop = true;
        Content = box;
        AutomationProperties.SetAutomationId(this, "TaskDetail");
        KeyDown += OnKeyDown;
    }

    /// <summary>A link of the notes: the presenter opens it through "Open This Link?".</summary>
    public event EventHandler<string>? LinkRequested;

    /// <summary>Shows <paramref name="detail"/>'s state from now on.</summary>
    public void Attach(TaskDetailController detail)
    {
        controller = detail;
        Update();
    }

    /// <summary>Gives the keyboard to Edit Task when it is offered, else to the view.</summary>
    public void TakeKeyboard()
    {
        if (edit?.Focus(FocusState.Programmatic) != true)
        {
            Focus(FocusState.Programmatic);
        }
    }

    /// <summary>The controller's state, made again.</summary>
    public void Update()
    {
        if (controller is not { } c)
        {
            return;
        }
        var hadEdit = edit?.FocusState is FocusState.Keyboard or FocusState.Programmatic or FocusState.Pointer;
        edit = null;
        box.Children.Clear();
        if (c.Detail is not { } det)
        {
            if (c.Failed.Length > 0)
            {
                box.Children.Add(Text(c.Failed, "TaskDetailWarnStyle"));
            }
            else
            {
                box.Children.Add(new ProgressRing { IsActive = true, Width = 24, Height = 24 });
            }
            return;
        }

        var head = new Grid { ColumnSpacing = 8 };
        head.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        head.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        var check = new CheckBox
        {
            MinWidth = 0,
            Padding = new Thickness(0),
            IsChecked = det.Cancelled ? null : det.Checked,
            IsThreeState = det.Cancelled,
            IsEnabled = det.CanToggle,
            VerticalAlignment = VerticalAlignment.Top,
        };
        AutomationProperties.SetName(check, Tsk.MarkDone);
        AutomationProperties.SetAutomationId(check, "TaskDetailCheck");
        check.Click += (_, _) =>
        {
            check.IsChecked = det.Cancelled ? null : det.Checked;
            c.Toggle();
        };
        head.Children.Add(check);
        var title = Text(det.Title, det.Checked || det.Cancelled ? "TaskDetailTitleDoneStyle" : "TaskDetailTitleStyle");
        AutomationProperties.SetAutomationId(title, "TaskDetailTitle");
        Grid.SetColumn(title, 1);
        head.Children.Add(title);
        box.Children.Add(head);
        if (det.ReadOnly.Length > 0)
        {
            box.Children.Add(Text(det.ReadOnly, "TaskDimTextStyle", wrap: true));
        }

        var grid = new Grid { ColumnSpacing = 10, RowSpacing = 4 };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        for (var i = 0; i < det.Rows.Count; i++)
        {
            var r = det.Rows[i];
            grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            var label = Text(r.Label, "TaskDetailLabelStyle");
            Grid.SetRow(label, i);
            grid.Children.Add(label);
            var line = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
            if (r.Color.Length > 0)
            {
                line.Children.Add(TaskRowView.Dot(r.Color, 8));
            }
            var value = Text(r.Value, r.Warn ? "TaskDetailWarnStyle" : "BodyTextBlockStyle", wrap: true);
            AutomationProperties.SetName(value, Cal.Text.Dot(CalendarDisplay.Clean(r.Label), CalendarDisplay.Clean(r.Value)));
            line.Children.Add(value);
            Grid.SetRow(line, i);
            Grid.SetColumn(line, 1);
            grid.Children.Add(line);
        }
        box.Children.Add(grid);
        if (det.Subtasks.Length > 0)
        {
            box.Children.Add(Text(det.Subtasks, "TaskDimTextStyle", wrap: true));
        }
        if (det.Notes.Length > 0)
        {
            box.Children.Add(Text(det.NotesLabel, "BodyStrongTextBlockStyle"));
            // Line by line: the notes keep their lines (Clean makes one line of a text).
            var notes = Text("", "BodyTextBlockStyle", wrap: true);
            notes.Text = string.Join("\n", det.Notes.Split('\n').Select(CalendarDisplay.Clean));
            notes.IsTextSelectionEnabled = true;
            box.Children.Add(notes);
            foreach (var url in det.Links)
            {
                var link = new Button
                {
                    Style = (Style)Application.Current.Resources["SubtleButtonStyle"],
                    HorizontalAlignment = HorizontalAlignment.Left,
                    Content = new TextBlock { Text = url, MaxLines = 1, TextTrimming = TextTrimming.CharacterEllipsis, MaxWidth = 300 },
                };
                AutomationProperties.SetName(link, url);
                ToolTipService.SetToolTip(link, url);
                link.Click += (_, _) => LinkRequested?.Invoke(this, url);
                box.Children.Add(link);
            }
        }
        if (det.Message is { } m)
        {
            box.Children.Add(Text(m.Label, "BodyStrongTextBlockStyle"));
            if (m.Subject.Length > 0)
            {
                box.Children.Add(Text(m.Subject, "BodyTextBlockStyle", wrap: true));
            }
            if (m.Line.Length > 0)
            {
                box.Children.Add(Text(m.Line, "TaskDimTextStyle", wrap: true));
            }
            if (m.Note.Length > 0)
            {
                box.Children.Add(Text(m.Note, "TaskDimTextStyle", wrap: true));
            }
        }
        if (det.Case is { } cs)
        {
            box.Children.Add(Text(cs.Label, "BodyStrongTextBlockStyle"));
            var line = cs.Subject.Length == 0 ? cs.State : cs.State.Length == 0 ? cs.Subject : Cal.Text.Dot(cs.Subject, cs.State);
            if (line.Length > 0)
            {
                box.Children.Add(Text(line, "BodyTextBlockStyle", wrap: true));
            }
        }

        var foot = new Grid { ColumnSpacing = 6, Margin = new Thickness(0, 6, 0, 0) };
        foot.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        foot.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        foot.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        foot.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        if (det.CanDelete)
        {
            var delete = new Button { Content = Tsk.KeyTitle(Tsk.KeyAction.Delete) };
            AutomationProperties.SetAutomationId(delete, "TaskDetailDelete");
            delete.Click += (_, _) => c.Delete();
            foot.Children.Add(delete);
        }
        if (det.CanShowInMail)
        {
            var show = new Button { Content = Tsk.ShowInMail };
            AutomationProperties.SetAutomationId(show, "TaskDetailShowInMail");
            show.Click += (_, _) => c.ShowInMail();
            Grid.SetColumn(show, 2);
            foot.Children.Add(show);
        }
        if (det.CanEdit)
        {
            var e = new Button { Content = Tsk.EditTask, Style = (Style)Application.Current.Resources["AccentButtonStyle"] };
            AutomationProperties.SetAutomationId(e, "TaskDetailEdit");
            e.Click += (_, _) => c.Edit();
            Grid.SetColumn(e, 3);
            foot.Children.Add(e);
            edit = e;
        }
        box.Children.Add(foot);
        if (hadEdit)
        {
            TakeKeyboard();
        }
    }

    // detailText: plain text with a style of TaskStyles.xaml or the app's.
    private static TextBlock Text(string text, string style, bool wrap = false)
    {
        var t = new TextBlock { Text = CalendarDisplay.Clean(text), Style = (Style)Application.Current.Resources[style] };
        if (wrap)
        {
            t.TextWrapping = TextWrapping.WrapWholeWords;
            t.MaxLines = 0;
        }
        return t;
    }

    // wireKeys: Space, e, d, m and Delete on the task.
    private void OnKeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Handled || controller is not { } c || XamlRoot is not { } root)
        {
            return;
        }
        if (FocusManager.GetFocusedElement(root) is TextBox or RichEditBox)
        {
            return;
        }
        var press = Tsk.PressFromVirtualKey((int)e.Key, IsDown(WinKey.Control), IsDown(WinKey.Shift), IsDown(WinKey.Menu));
        var det = c.Detail;
        if (Tsk.KeyFor(press, new Tsk.KeyContext(InTasks: true, InCalendar: true, Selected: det is not null)) is not { } a || det is null)
        {
            return;
        }
        // Space and Return on a button are the button's.
        if (a is Tsk.KeyAction.Toggle or Tsk.KeyAction.Detail && FocusManager.GetFocusedElement(root) is Microsoft.UI.Xaml.Controls.Primitives.ButtonBase)
        {
            return;
        }
        switch (a)
        {
            case Tsk.KeyAction.Toggle when det.CanToggle:
                c.Toggle();
                break;
            case Tsk.KeyAction.Edit or Tsk.KeyAction.Due when det.CanEdit:
                c.Edit();
                break;
            case Tsk.KeyAction.ShowInMail when det.CanShowInMail:
                c.ShowInMail();
                break;
            case Tsk.KeyAction.Delete when det.CanDelete && !e.KeyStatus.WasKeyDown:
                c.Delete();
                break;
            default:
                return;
        }
        e.Handled = true;
    }

    private static bool IsDown(WinKey key) =>
        InputKeyboardSource.GetKeyStateForCurrentThread(key).HasFlag(CoreVirtualKeyStates.Down);
}
