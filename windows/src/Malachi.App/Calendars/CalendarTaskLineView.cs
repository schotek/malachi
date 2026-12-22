// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/calendar_tasks.go (newCalendarTaskLine); the
// Omarchy client's CalendarTaskLine.qml is the reference of the look.
//
// A day's line of tasks in the Week, the Day and the Month (Tsk.CellLine):
// a dashed outline over a faint fill of the list's colour (the accent for
// an unknown list), the check box of the task it shows (none on the
// Month's count line), the title or the count (struck through when done,
// red when overdue) and "+N tasks". A click on the line opens the task's
// detail at the line, the count line and "+N tasks" the Tasks view. The
// tooltip and the name for UI Automation say the task, its due text and
// its list. Every text is plain (TextBlock.Text).

using System;
using Malachi.Core.Calendars;
using Malachi.Core.Tasks;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;
using Windows.UI;

namespace Malachi.App.Calendars;

/// <summary>A day's line of tasks in the calendar.</summary>
internal sealed partial class CalendarTaskLineView : Grid
{
    /// <summary>The line of <paramref name="line"/> over <paramref name="lines"/>' actions.</summary>
    public CalendarTaskLineView(Tsk.CellLine line, CalendarTaskLines lines)
    {
        ArgumentNullException.ThrowIfNull(line);
        ArgumentNullException.ThrowIfNull(lines);
        Line = line;
        var r = line.Row;
        var tint = CalendarPalette.Parse(r?.Color);
        Height = CalendarMetrics.PillLine;
        CornerRadius = new CornerRadius(3);
        Background = new SolidColorBrush(Color.FromArgb(0x1F, tint.R, tint.G, tint.B));
        Children.Add(new Rectangle
        {
            Stroke = new SolidColorBrush(Color.FromArgb(0x80, tint.R, tint.G, tint.B)),
            StrokeThickness = 1,
            StrokeDashArray = [3, 2],
            RadiusX = 3,
            RadiusY = 3,
            IsHitTestVisible = false,
        });
        var row = new Grid { ColumnSpacing = 2, Padding = new Thickness(2, 0, 2, 0) };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Children.Add(row);

        var done = r?.Checked ?? line.AllChecked;
        if (r is not null)
        {
            var check = new CheckBox
            {
                MinWidth = 0,
                MinHeight = 0,
                Width = 20,
                Height = CalendarMetrics.PillLine,
                Padding = new Thickness(0),
                IsChecked = r.Checked,
                IsEnabled = r.CanToggle,
                VerticalAlignment = VerticalAlignment.Center,
                RenderTransform = new ScaleTransform { ScaleX = 0.7, ScaleY = 0.7, CenterX = 10, CenterY = CalendarMetrics.PillLine / 2 },
            };
            AutomationProperties.SetName(check, Tsk.MarkDone);
            AutomationProperties.SetAutomationId(check, "CalendarTaskCheck:" + r.Id.Value);
            if (!r.CanToggle && r.ToggleNote.Length > 0)
            {
                ToolTipService.SetToolTip(check, r.ToggleNote);
            }
            var task = r.Task;
            check.Click += (_, _) =>
            {
                // The line is made again from the source's answer.
                check.IsChecked = r.Checked;
                lines.Toggle(task);
            };
            row.Children.Add(check);
        }

        var title = new TextBlock
        {
            Text = line.Text,
            Style = (Style)Application.Current.Resources[done ? "TaskLineTitleDoneStyle" : r?.Overdue == true ? "TaskLineTitleOverdueStyle" : "TaskLineTitleStyle"],
        };
        var open = new Button
        {
            Content = title,
            Padding = new Thickness(2, 0, 2, 0),
            MinHeight = 0,
            Height = CalendarMetrics.PillLine,
            HorizontalAlignment = HorizontalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Left,
            Background = new SolidColorBrush(Microsoft.UI.Colors.Transparent),
            BorderThickness = new Thickness(0),
        };
        var tip = line.Text;
        if (r is not null)
        {
            tip = r.Title;
            if (r.Due.Length > 0)
            {
                tip = Cal.Text.Dot(tip, r.Due);
            }
            if (r.ListName.Length > 0)
            {
                tip = Cal.Text.Dot(tip, r.ListName);
            }
            var id = r.Id;
            open.Click += (_, _) => lines.Open(id, this);
            AutomationProperties.SetAutomationId(open, "CalendarTaskLine:" + id.Value);
        }
        else
        {
            open.Click += (_, _) => lines.ShowTasksView();
            AutomationProperties.SetAutomationId(open, "CalendarTaskCount");
        }
        ToolTipService.SetToolTip(open, tip);
        AutomationProperties.SetName(open, tip);
        Grid.SetColumn(open, 1);
        row.Children.Add(open);

        if (line.More.Length > 0)
        {
            var more = new HyperlinkButton
            {
                Content = new TextBlock { Text = line.More, FontSize = 10 },
                Padding = new Thickness(2, 0, 2, 0),
                MinHeight = 0,
                VerticalAlignment = VerticalAlignment.Center,
            };
            AutomationProperties.SetName(more, line.More);
            AutomationProperties.SetAutomationId(more, "CalendarTaskMore");
            more.Click += (_, _) => lines.ShowTasksView();
            Grid.SetColumn(more, 2);
            row.Children.Add(more);
        }
    }

    /// <summary>The line shown.</summary>
    public Tsk.CellLine Line { get; }

    /// <summary>What decides the line's look (the views make a line again only when it changed).</summary>
    public static string KeyOf(Tsk.CellLine? line) => line is null
        ? ""
        : string.Join("\u001f", line.Text, line.More, line.Count, line.AllChecked, line.Row?.Id.Value ?? "", line.Row?.Checked ?? false,
            line.Row?.Overdue ?? false, line.Row?.CanToggle ?? false, line.Row?.Color ?? "", line.Row?.Due ?? "", line.Row?.ListName ?? "");
}
