// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the row Except of
// macos/Sources/MalachiMail/EventEditor/EventEditorViewController.swift
// (renderExcept, removeExcluded); GTK: ui/internal/window/event_editor_except.go.
// The days a series the assistant proposed leaves out
// (EventEditorController.ExcludedDates, docs/plans/assistant-event-proposals.md
// N11): under Repeat, a button with × per day; clicking one puts the day
// back into the series. Collapsed without any.

using System.Collections.Generic;
using System.Linq;
using Malachi.App.Resources;
using Malachi.Core.Api;
using Malachi.Core.Controllers;
using Malachi.Core.I18n;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App.Calendars;

/// <summary>The New Event form's row of left-out days.</summary>
public sealed partial class EventEditorPane
{
    private IReadOnlyList<CalendarDate> exceptShown = [];

    private void RenderExcept(EventEditorController c)
    {
        var days = c.ExcludedDates;
        ExceptLabel.Visibility = Show(days.Count > 0);
        ExceptBox.Visibility = Show(days.Count > 0);
        if (days.SequenceEqual(exceptShown))
        {
            return;
        }
        exceptShown = days;
        ExceptBox.Children.Clear();
        foreach (var d in days)
        {
            var title = c.ExcludedTitle(d);
            var content = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4 };
            content.Children.Add(new TextBlock { Text = title });
            content.Children.Add(new FontIcon { Glyph = Icons.Glyph("window-close-symbolic"), FontSize = 10 });
            var b = new Button { Content = content, Padding = new Thickness(8, 2, 8, 2) };
            AutomationProperties.SetName(b, L10n.T("Except %s", title));
            var day = d;
            b.Click += (_, _) => controller?.RemoveExcludedDate(day);
            ExceptBox.Children.Add(b);
        }
    }
}
