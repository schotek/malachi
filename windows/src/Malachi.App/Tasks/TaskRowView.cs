// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/tasks_page.go (taskRow, taskDot) and of the
// Omarchy client's task row (CalendarTasks.qml); no Swift counterpart yet.
//
// A task's row in the Tasks view (docs/plans/tasks.md W1): the check box,
// the importance mark, the title struck through when done, the chips, the
// subtasks, the list's badge where the view mixes lists (Tsk.ListBadge,
// AutomationId "TaskListBadge:" + the task's id), the list's dot and the
// due text, red when overdue. Every text
// of the server goes in as TextBlock.Text. A keyboard stop: the focus by
// the keyboard selects the task; a click selects it, a double click opens
// its detail, the right button, Shift+F10 and the Menu key its context
// menu (ContextRequested, the page's). The check box is no stop of its own
// (Space is the view's Toggle). UI Automation sees a list item named by
// the title (and the due text), selectable, whose Invoke opens the detail,
// with the AutomationId "TaskRow:" + the task's id, as the calendar's
// "CalendarBlock:" + key.

using System;
using Malachi.App.Calendars;
using Malachi.Core.Api;
using Malachi.Core.Calendars;
using Malachi.Core.Tasks;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Automation.Peers;
using Microsoft.UI.Xaml.Automation.Provider;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;

namespace Malachi.App.Tasks;

/// <summary>A task's row in the Tasks view.</summary>
internal sealed partial class TaskRowView : ContentControl
{
    /// <summary>The prefix of a row's AutomationId.</summary>
    public const string AutomationPrefix = "TaskRow:";

    private readonly Border frame;
    private bool selected;

    /// <summary>The row of <paramref name="row"/>, with the list's <paramref name="badge"/> ("" none, <see cref="Tsk.ListBadge"/>).</summary>
    public TaskRowView(Tsk.Row row, string badge = "")
    {
        ArgumentNullException.ThrowIfNull(row);
        ArgumentNullException.ThrowIfNull(badge);
        Row = row;
        IsTabStop = true;
        UseSystemFocusVisuals = true;
        HorizontalAlignment = HorizontalAlignment.Stretch;
        HorizontalContentAlignment = HorizontalAlignment.Stretch;
        var title = CalendarDisplay.Clean(row.Title);
        AutomationProperties.SetName(this, row.Due.Length > 0 ? Cal.Text.Dot(title, CalendarDisplay.Clean(row.Due)) : title);
        AutomationProperties.SetAutomationId(this, AutomationPrefix + row.Id.Value);

        var grid = new Grid { ColumnSpacing = 10, MinHeight = 28 };
        var column = 0;
        void Add(FrameworkElement e, bool star = false)
        {
            grid.ColumnDefinitions.Add(new ColumnDefinition { Width = star ? new GridLength(1, GridUnitType.Star) : GridLength.Auto });
            Grid.SetColumn(e, column++);
            grid.Children.Add(e);
        }

        Check = new CheckBox
        {
            MinWidth = 0,
            Padding = new Thickness(0),
            IsTabStop = false,
            IsChecked = row.Cancelled ? null : row.Checked,
            IsThreeState = row.Cancelled,
            IsEnabled = row.CanToggle,
            VerticalAlignment = VerticalAlignment.Center,
        };
        AutomationProperties.SetName(Check, Tsk.MarkDone);
        AutomationProperties.SetAutomationId(Check, "TaskCheck:" + row.Id.Value);
        if (row.ToggleNote.Length > 0)
        {
            ToolTipService.SetToolTip(Check, row.ToggleNote);
        }
        Check.Click += (_, _) =>
        {
            // The row is made again from the source's answer; until then
            // the box shows the task as it is.
            Check.IsChecked = row.Cancelled ? null : row.Checked;
            ToggleRequested?.Invoke(this, EventArgs.Empty);
        };
        Add(Check);

        if (row.Important)
        {
            var mark = new TextBlock { Text = "!", Style = StyleOf("TaskHighMarkStyle") };
            ToolTipService.SetToolTip(mark, Tsk.ImportanceTitle(TaskImportance.High));
            Add(mark);
        }
        Add(new TextBlock { Text = title, Style = StyleOf(row.Checked || row.Cancelled ? "TaskTitleDoneStyle" : "TaskTitleStyle") }, star: true);
        foreach (var chip in row.Chips)
        {
            Add(new Border
            {
                Style = (Style)Application.Current.Resources["KindBadgeBorderStyle"],
                VerticalAlignment = VerticalAlignment.Center,
                Child = new TextBlock { Style = (Style)Application.Current.Resources["KindBadgeTextStyle"], Text = CalendarDisplay.Clean(chip.Text) },
            });
        }
        if (row.Subtasks.Length > 0)
        {
            Add(new TextBlock { Text = row.Subtasks, Style = StyleOf("TaskDimTextStyle") });
        }
        if (badge.Length > 0)
        {
            var text = new TextBlock
            {
                Style = (Style)Application.Current.Resources["KindBadgeTextStyle"],
                Text = CalendarDisplay.Clean(badge),
                TextTrimming = TextTrimming.CharacterEllipsis,
                MaxWidth = 160,
            };
            AutomationProperties.SetAutomationId(text, "TaskListBadge:" + row.Id.Value);
            Add(new Border
            {
                Style = (Style)Application.Current.Resources["KindBadgeBorderStyle"],
                VerticalAlignment = VerticalAlignment.Center,
                Child = text,
            });
        }
        if (row.Color.Length > 0)
        {
            var dot = Dot(row.Color, 8);
            ToolTipService.SetToolTip(dot, CalendarDisplay.Clean(row.ListName));
            Add(dot);
        }
        if (row.Due.Length > 0)
        {
            Add(new TextBlock { Text = CalendarDisplay.Clean(row.Due), Style = StyleOf(row.Overdue ? "TaskOverdueTextStyle" : "TaskDimTextStyle") });
        }
        frame = new Border { Style = StyleOf("TaskRowStyle"), Child = grid };
        Content = frame;

        Tapped += (_, e) =>
        {
            e.Handled = true;
            SelectionRequested?.Invoke(this, EventArgs.Empty);
        };
        DoubleTapped += (_, e) =>
        {
            e.Handled = true;
            Activate();
        };
        GotFocus += (_, _) =>
        {
            if (FocusState == FocusState.Keyboard)
            {
                SelectionRequested?.Invoke(this, EventArgs.Empty);
            }
        };
    }

    /// <summary>A click or the keyboard's focus: the page selects the task.</summary>
    public event EventHandler? SelectionRequested;

    /// <summary>A double click or Invoke: the page opens the task's detail here.</summary>
    public event EventHandler? Activated;

    /// <summary>The check box was clicked: the page checks or unchecks the task.</summary>
    public event EventHandler? ToggleRequested;

    /// <summary>The row shown.</summary>
    public Tsk.Row Row { get; }

    /// <summary>The task's check box.</summary>
    public CheckBox Check { get; }

    /// <summary>Whether the row is the view's selection.</summary>
    public bool Selected
    {
        get => selected;
        set
        {
            if (selected == value)
            {
                return;
            }
            selected = value;
            frame.Style = StyleOf(value ? "TaskSelectedRowStyle" : "TaskRowStyle");
            if (FrameworkElementAutomationPeer.FromElement(this) is { } peer)
            {
                peer.RaisePropertyChangedEvent(SelectionItemPatternIdentifiers.IsSelectedProperty, !value, value);
            }
        }
    }

    /// <summary>Runs <see cref="Activated"/>.</summary>
    internal void Activate() => Activated?.Invoke(this, EventArgs.Empty);

    /// <summary>Runs <see cref="SelectionRequested"/>.</summary>
    internal void RequestSelection() => SelectionRequested?.Invoke(this, EventArgs.Empty);

    /// <summary>A list's colour as a round dot of <paramref name="size"/> (taskDot): "#rrggbb", else the palette's first.</summary>
    internal static Ellipse Dot(string color, double size)
    {
        var dot = new Ellipse
        {
            Width = size,
            Height = size,
            VerticalAlignment = VerticalAlignment.Center,
            Fill = new SolidColorBrush(CalendarPalette.Parse(color)),
        };
        AutomationProperties.SetAccessibilityView(dot, AccessibilityView.Raw);
        return dot;
    }

    /// <inheritdoc/>
    protected override AutomationPeer OnCreateAutomationPeer() => new TaskRowPeer(this);

    private static Style StyleOf(string key) => (Style)Application.Current.Resources[key];

    // The row as UI Automation sees it: a list item, selectable, invokable.
    private sealed partial class TaskRowPeer(TaskRowView owner)
        : FrameworkElementAutomationPeer(owner), IInvokeProvider, ISelectionItemProvider
    {
        public bool IsSelected => owner.Selected;

        public IRawElementProviderSimple? SelectionContainer => null;

        public void Invoke() => owner.Activate();

        public void Select() => owner.RequestSelection();

        public void AddToSelection() => owner.RequestSelection();

        public void RemoveFromSelection()
        {
            // One task is selected at a time; another selection replaces it.
        }

        protected override AutomationControlType GetAutomationControlTypeCore() => AutomationControlType.ListItem;

        protected override string GetClassNameCore() => nameof(TaskRowView);

        protected override bool IsControlElementCore() => true;

        protected override object? GetPatternCore(PatternInterface patternInterface) =>
            patternInterface is PatternInterface.Invoke or PatternInterface.SelectionItem ? this : base.GetPatternCore(patternInterface);
    }
}
