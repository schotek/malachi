// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/board_tasks.go (todayTasksLine: bindTodayTasks,
// update, show); the Omarchy client's BoardPage.qml (the block of today's
// tasks, boardTodayTasks, and gobridge todayTasksOf) is the reference of the
// behaviour; no Swift counterpart yet.
//
// The Board → Today page's block of today's tasks (docs/plans/tasks.md W4),
// under the calendar's strip "Today in Calendar" and made as it is
// (BoardTodayCalendarStrip): the heading "TASKS TODAY" with "+N" for the
// tasks it does not show and "Tasks ›" at its end, then a row for each open
// task that is overdue or due today, the overdue ones first (Tsk.BlockOf,
// at most Tsk.BlockShown): the list's colour dot, the title, the list's
// badge (as TaskRowView's) and the due text, red when overdue. A row is a
// button that opens the Tasks view's Today group with its task selected
// (MainWindow.RevealTasks), "Tasks ›" the group. It follows the
// application's tasks source (state.TaskSource) while it is loaded, asks
// for task.list today when the source has it not cached, and looks at the
// clock each minute (a new day). Collapsed while there is nothing to show.
// Every text is plain (TextBlock.Text). A UserControl has no automation
// peer of its own: the block is a group with its AutomationId.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using Malachi.App.Calendars;
using Malachi.App.Resources;
using Malachi.App.Shell;
using Malachi.App.Tasks;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Tasks;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Automation.Peers;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App.Boards;

/// <summary>The Board → Today block of today's tasks.</summary>
public sealed partial class BoardTodayTasksLine : UserControl
{
    private const double RowHeight = 28;
    private static readonly TimeSpan TickInterval = TimeSpan.FromMinutes(1);

    private readonly TextBlock heading;
    private readonly TextBlock more;
    private readonly StackPanel rows = new();
    private AppState? state;
    private MainWindow? window;
    private ITaskDataSource? source;
    private BoardObserverToken? token;
    private DispatcherQueueTimer? timer;
    private bool loading;
    private int generation;

    /// <summary>A collapsed block; it attaches itself when loaded.</summary>
    public BoardTodayTasksLine()
    {
        IsTabStop = false;
        Visibility = Visibility.Collapsed;
        heading = new TextBlock
        {
            Style = (Style)Application.Current.Resources["TaskStripHeadingStyle"],
            VerticalAlignment = VerticalAlignment.Center,
            Text = Tsk.StripTitle.ToUpper(CultureInfo.CurrentCulture),
        };
        AutomationProperties.SetName(heading, Tsk.StripTitle);
        AutomationProperties.SetHeadingLevel(heading, AutomationHeadingLevel.Level2);
        more = new TextBlock
        {
            Style = (Style)Application.Current.Resources["TaskDimTextStyle"],
            Visibility = Visibility.Collapsed,
        };
        AutomationProperties.SetAutomationId(more, "BoardTodayTasksMore");
        Grid.SetColumn(more, 1);
        var label = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 2 };
        label.Children.Add(new TextBlock { Text = Tsk.ViewTitle, VerticalAlignment = VerticalAlignment.Center });
        label.Children.Add(new FontIcon { Glyph = Icons.Glyph("go-next"), FontSize = 10, VerticalAlignment = VerticalAlignment.Center });
        var open = new HyperlinkButton
        {
            Content = label,
            Padding = new Thickness(4, 2, 4, 2),
            VerticalAlignment = VerticalAlignment.Center,
            FontSize = 12,
        };
        AutomationProperties.SetName(open, Tsk.ViewTitle);
        AutomationProperties.SetAutomationId(open, "BoardTodayTasksOpen");
        open.Click += (_, _) => window?.RevealTasks(Tsk.GroupScope(new TaskGroup(TaskGroup.Today)), null);
        Grid.SetColumn(open, 2);
        var top = new Grid { ColumnSpacing = 8 };
        top.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        top.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        top.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        top.Children.Add(heading);
        top.Children.Add(more);
        top.Children.Add(open);
        var column = new StackPanel { Spacing = 2, Padding = new Thickness(0, 4, 0, 10) };
        column.Children.Add(top);
        column.Children.Add(rows);
        Content = column;
        AutomationProperties.SetAutomationId(this, "BoardTodayTasksLine");
        Loaded += OnLoaded;
        Unloaded += OnUnloaded;
    }

    /// <summary>The block shows (a task overdue or due today).</summary>
    public bool IsShown => Visibility == Visibility.Visible;

    /// <inheritdoc/>
    protected override AutomationPeer OnCreateAutomationPeer() => new GroupPeer(this);

    // bindTodayTasks: the application's tasks source, and the minute's tick.
    private void OnLoaded(object sender, RoutedEventArgs e)
    {
        if ((Application.Current as global::Malachi.App.App)?.State is not { } s || s.MainWindow is not { } main)
        {
            return;
        }
        state = s;
        window = main;
        if (source is null)
        {
            source = s.TaskSource;
            token = source.Observe(change =>
            {
                if (change.Kind is TaskChangeKind.Snapshot or TaskChangeKind.Tasks or TaskChangeKind.Task)
                {
                    Update();
                }
            });
        }
        if (timer is null)
        {
            timer = DispatcherQueue.CreateTimer();
            timer.Interval = TickInterval;
            timer.Tick += (_, _) => Update();
        }
        timer.Start();
        Update();
    }

    private void OnUnloaded(object sender, RoutedEventArgs e)
    {
        token?.Cancel();
        token = null;
        source = null;
        timer?.Stop();
        generation++;
        loading = false;
    }

    // task.list's Today group (overdue tasks included).
    private static TaskListParams Query() => new() { Group = new TaskGroup(TaskGroup.Today) };

    // update: the block from the cached Today group, asking for it when it is not cached.
    private void Update()
    {
        if (source is not { } src)
        {
            return;
        }
        var q = Query();
        if (src.CachedTasks(q) is { } hit)
        {
            Show(hit);
            return;
        }
        if (loading)
        {
            return;
        }
        loading = true;
        var asked = generation;
        src.Tasks(q, (tasks, error) =>
        {
            if (asked != generation)
            {
                return;
            }
            loading = false;
            if (error is null && tasks is not null)
            {
                Show(tasks);
            }
        });
    }

    // show: the block of the Today group's tasks.
    private void Show(IReadOnlyList<TaskItem> tasks)
    {
        if (source is not { } src || state is null)
        {
            return;
        }
        var block = Tsk.BlockOf(tasks, src.Snapshot.Lists, DateTimeOffset.Now, state.TaskOptions().Env);
        Visibility = block is null ? Visibility.Collapsed : Visibility.Visible;
        rows.Children.Clear();
        if (block is null)
        {
            return;
        }
        heading.Text = block.Title.ToUpper(CultureInfo.CurrentCulture);
        more.Text = block.More;
        more.Visibility = block.More.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        var today = Tsk.GroupScope(new TaskGroup(TaskGroup.Today));
        foreach (var r in block.Rows)
        {
            rows.Children.Add(MakeRow(r, today));
        }
    }

    // A task's row: the list's dot, the title, the list's badge and the due
    // text in a button that opens the task in the Tasks view's Today group.
    private Button MakeRow(Tsk.Row r, Tsk.Scope today)
    {
        var line = new Grid { ColumnSpacing = 8 };
        line.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        line.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        line.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        line.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

        line.Children.Add(TaskRowView.Dot(r.Color, 8));

        var titleText = CalendarDisplay.Clean(r.Title);
        var title = new TextBlock
        {
            Text = titleText,
            VerticalAlignment = VerticalAlignment.Center,
            MaxLines = 1,
            TextWrapping = TextWrapping.NoWrap,
            TextTrimming = TextTrimming.CharacterEllipsis,
            Style = (Style)Application.Current.Resources["BodyLabelStyle"],
        };
        Grid.SetColumn(title, 1);
        line.Children.Add(title);

        var listName = CalendarDisplay.Clean(r.ListName);
        if (listName.Length > 0)
        {
            var badge = new Border
            {
                Style = (Style)Application.Current.Resources["KindBadgeBorderStyle"],
                VerticalAlignment = VerticalAlignment.Center,
                Child = new TextBlock
                {
                    Style = (Style)Application.Current.Resources["KindBadgeTextStyle"],
                    Text = listName,
                    TextTrimming = TextTrimming.CharacterEllipsis,
                    MaxWidth = 160,
                },
            };
            AutomationProperties.SetAccessibilityView(badge, AccessibilityView.Raw);
            Grid.SetColumn(badge, 2);
            line.Children.Add(badge);
        }

        var dueText = CalendarDisplay.Clean(r.Due);
        if (dueText.Length > 0)
        {
            var due = new TextBlock
            {
                Text = dueText,
                Style = (Style)Application.Current.Resources[r.Overdue ? "TaskOverdueTextStyle" : "TaskDimTextStyle"],
            };
            Grid.SetColumn(due, 3);
            line.Children.Add(due);
        }

        var button = new Button
        {
            Content = line,
            Padding = new Thickness(4, 2, 4, 2),
            MinHeight = RowHeight,
            HorizontalAlignment = HorizontalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
            Style = (Style)Application.Current.Resources["SubtleButtonStyle"],
        };
        var id = r.Id;
        AutomationProperties.SetName(button, string.Join(", ", new[] { titleText, listName, dueText }.Where(t => t.Length > 0)));
        AutomationProperties.SetAutomationId(button, "BoardTodayTask:" + id.Value);
        button.Click += (_, _) => window?.RevealTasks(today, id);
        return button;
    }

    // The block as one group of the automation tree, named by its heading.
    private sealed partial class GroupPeer(BoardTodayTasksLine owner) : FrameworkElementAutomationPeer(owner)
    {
        protected override AutomationControlType GetAutomationControlTypeCore() => AutomationControlType.Group;

        protected override string GetClassNameCore() => nameof(BoardTodayTasksLine);

        protected override string GetNameCore() => Tsk.StripTitle;

        protected override bool IsControlElementCore() => true;
    }
}
