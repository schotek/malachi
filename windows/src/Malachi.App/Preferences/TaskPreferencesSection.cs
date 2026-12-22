// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/preferences_tasks.go (tasksPrefs:
// newTasksPrefs, render, rebuild, listRow, groupsShape); the Omarchy
// client's gobridge/tasks_prefs.go is the reference of the behaviour; no
// Swift counterpart yet.
//
// The tasks' part of Preferences → Calendar (docs/plans/tasks.md W5), after
// the calendar's sections: a group Tasks with the two display settings
// (Tasks in Week and Month, Hide Done Tasks) and the default list, then a
// group per account with its Synchronize Tasks switch, its state (Allow
// Tasks… when Microsoft's consent is missing) and its lists (the check box
// shows a list, the default list is marked), the local list's group last.
// Over TaskPreferencesController and the application's tasks source
// (AppState.TaskSource, the main window's). The account groups are made
// again only when their shape changed; the check boxes and the default
// mark are updated in place, so the keyboard stays. Names of accounts and
// lists are the server's plain text (TextBlock.Text); every other text is
// Core's Tsk.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text;
using CommunityToolkit.WinUI.Controls;
using Malachi.App.Shell;
using Malachi.Core.Api;
using Malachi.Core.Controllers;
using Malachi.Core.Tasks;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App.Preferences;

/// <summary>The tasks' part of Preferences → Calendar.</summary>
[System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "CA1001", Justification = "The page closes the part's controller (Close).")]
internal sealed partial class TaskPreferencesSection : StackPanel
{
    private readonly AppState state;
    private readonly IToasts toasts;
    private readonly FrameworkElement resources;
    private readonly TaskPreferencesController controller;
    private readonly ToggleSwitch inCalendar = new();
    private readonly ComboBox hideDone = new() { MinWidth = 200 };
    private readonly ComboBox defaultList = new() { MinWidth = 200 };
    private readonly SettingsCard defaultCard = new();
    private readonly StackPanel groupsHost = new();
    private readonly Dictionary<TaskListId, CalendarRowView> lists = [];
    private List<int> hideDays = [];
    private List<TaskListId> defaultIds = [];
    private string shape = "\u0000";
    private bool syncing;
    private bool pending;
    private bool closed;

    /// <summary>The part over <paramref name="state"/>'s tasks; <paramref name="resources"/> holds the page's styles.</summary>
    public TaskPreferencesSection(AppState state, IToasts toasts, FrameworkElement resources)
    {
        ArgumentNullException.ThrowIfNull(state);
        ArgumentNullException.ThrowIfNull(resources);
        this.state = state;
        this.toasts = toasts;
        this.resources = resources;
        Spacing = StyleDouble("SettingsGroupSpacing", 24);
        AutomationProperties.SetAutomationId(this, "PrefsTasks");
        controller = new TaskPreferencesController(state.TaskSource, state.TaskOptions());
        controller.Changed += (_, _) => Schedule();
        controller.ErrorRaised += (_, m) => toasts.Show(m.Text);
        controller.SignInRequested += (_, account) =>
        {
            if (state.MainWindow is { } main)
            {
                state.TasksSignIn(main, account);
            }
        };

        var display = Group(Tsk.ViewTitle, "");
        var inCalendarCard = new SettingsCard { Header = Tsk.TasksInCalendarTitle, Content = inCalendar };
        AutomationProperties.SetName(inCalendar, Tsk.TasksInCalendarTitle);
        AutomationProperties.SetAutomationId(inCalendar, "PrefsTasksInCalendar");
        inCalendar.Toggled += (_, _) =>
        {
            if (!syncing)
            {
                controller.TasksInCalendar = inCalendar.IsOn;
            }
        };
        var hideCard = new SettingsCard { Header = Tsk.HideDoneTitle, Content = hideDone };
        AutomationProperties.SetName(hideDone, Tsk.HideDoneTitle);
        AutomationProperties.SetAutomationId(hideDone, "PrefsTasksHideDone");
        hideDone.SelectionChanged += (_, _) =>
        {
            var i = hideDone.SelectedIndex;
            if (!syncing && i >= 0 && i < hideDays.Count)
            {
                controller.SetHideDoneDays(hideDays[i]);
                Schedule();
            }
        };
        defaultCard.Header = Tsk.ListsHeading;
        defaultCard.Description = Tsk.EmptyBody(Tsk.EmptyKind.Nothing, "");
        defaultCard.Content = defaultList;
        AutomationProperties.SetName(defaultList, Tsk.ListsHeading);
        AutomationProperties.SetAutomationId(defaultList, "PrefsTasksDefaultList");
        defaultList.SelectionChanged += (_, _) =>
        {
            var i = defaultList.SelectedIndex;
            if (!syncing && i >= 0 && i < defaultIds.Count)
            {
                controller.SetDefault(defaultIds[i]);
            }
        };
        display.Children.Add(inCalendarCard);
        display.Children.Add(hideCard);
        display.Children.Add(defaultCard);
        Children.Add(display);
        groupsHost.Spacing = Spacing;
        Children.Add(groupsHost);

        controller.Start();
        Render();
    }

    /// <summary>The window closed: the part stops following the source.</summary>
    public void Close()
    {
        if (closed)
        {
            return;
        }
        closed = true;
        controller.Dispose();
    }

    // schedule: render on the next turn (a change may come inside a control's own event).
    private void Schedule()
    {
        if (pending || closed)
        {
            return;
        }
        pending = true;
        DispatcherQueue.TryEnqueue(() =>
        {
            pending = false;
            if (!closed)
            {
                Render();
            }
        });
    }

    private void Render()
    {
        syncing = true;
        try
        {
            inCalendar.IsOn = controller.TasksInCalendar;
            var choices = controller.HideDoneChoices;
            var days = choices.Select(c => c.Days).ToList();
            if (!days.SequenceEqual(hideDays))
            {
                hideDays = days;
                hideDone.Items.Clear();
                foreach (var c in choices)
                {
                    hideDone.Items.Add(c.Text);
                }
            }
            hideDone.SelectedIndex = hideDays.IndexOf(controller.HideDoneDays);

            var groups = controller.Groups;
            var titles = new List<string>();
            var ids = new List<TaskListId>();
            var def = -1;
            foreach (var l in groups.SelectMany(g => g.Lists).Where(l => !l.ReadOnly))
            {
                if (l.IsDefault)
                {
                    def = ids.Count;
                }
                titles.Add(l.Title);
                ids.Add(l.Id);
            }
            if (!ids.SequenceEqual(defaultIds) || defaultList.Items.Count != titles.Count
                || !defaultList.Items.Cast<object>().Select(o => o as string).SequenceEqual(titles))
            {
                defaultIds = ids;
                defaultList.Items.Clear();
                foreach (var t in titles)
                {
                    defaultList.Items.Add(t);
                }
            }
            defaultList.SelectedIndex = def;
            defaultCard.Visibility = titles.Count > 0 ? Visibility.Visible : Visibility.Collapsed;

            var next = ShapeOf(groups);
            if (next != shape)
            {
                shape = next;
                Rebuild(groups);
            }
            foreach (var l in groups.SelectMany(g => g.Lists))
            {
                if (lists.TryGetValue(l.Id, out var row))
                {
                    row.Update(l.Title, l.Color, l.IsDefault ? Tsk.DefaultBadge : "");
                    if (row.Box.IsChecked != l.Visible)
                    {
                        row.Box.IsChecked = l.Visible;
                    }
                }
            }
        }
        finally
        {
            syncing = false;
        }
    }

    // groupsShape: what decides the account groups' rows.
    private static string ShapeOf(IReadOnlyList<TaskAccountGroup> groups)
    {
        var b = new StringBuilder();
        foreach (var g in groups)
        {
            b.Append(CultureInfo.InvariantCulture, $"{g.AccountId?.Value}\u001f{g.Title}\u001f{g.Capsule}\u001f{g.Local}\u001f{g.Sync}\u001f{g.Status}\u001f{g.Consent}\u001f{g.Note}\u001e");
            foreach (var l in g.Lists)
            {
                b.Append(CultureInfo.InvariantCulture, $"{l.Id.Value}\u001f{l.ReadOnly}\u001e");
            }
        }
        return b.ToString();
    }

    // rebuild: the account groups anew.
    private void Rebuild(IReadOnlyList<TaskAccountGroup> groups)
    {
        groupsHost.Children.Clear();
        lists.Clear();
        foreach (var g in groups)
        {
            var title = g.Local ? Tsk.LocalGroupTitle : g.Title;
            var group = Group(title, g.Capsule);
            if (!g.Local && g.AccountId is { } account)
            {
                var sync = new ToggleSwitch { IsOn = g.Sync };
                AutomationProperties.SetName(sync, g.SyncTitle);
                AutomationProperties.SetAutomationId(sync, "PrefsTasksSync:" + account.Value);
                sync.Toggled += (_, _) =>
                {
                    if (!syncing)
                    {
                        controller.SetSync(account, sync.IsOn);
                    }
                };
                group.Children.Add(new SettingsCard { Header = g.SyncTitle, Content = sync });
            }
            if (g.Status.Length > 0 || g.Consent)
            {
                var card = new SettingsCard
                {
                    Header = new TextBlock { Text = g.Status.Length > 0 ? g.Status : Tsk.ConsentBanner(g.Title), TextWrapping = TextWrapping.Wrap },
                };
                if (g.Consent && g.AccountId is { } consentAccount)
                {
                    var allow = new Button { Content = Tsk.AllowTasks, Style = (Style)Application.Current.Resources["AccentButtonStyle"] };
                    AutomationProperties.SetAutomationId(allow, "PrefsTasksAllow:" + consentAccount.Value);
                    allow.Click += (_, _) => controller.SignIn(consentAccount);
                    card.Content = allow;
                }
                group.Children.Add(card);
            }
            if (g.Note.Length > 0)
            {
                group.Children.Add(new SettingsCard
                {
                    Header = new TextBlock { Text = g.Note, Style = (Style)Application.Current.Resources["TaskWrapDimTextStyle"] },
                });
            }
            foreach (var l in g.Lists)
            {
                var row = new CalendarRowView(resources, "PrefsTaskList:" + l.Id.Value);
                row.Update(l.Title, l.Color, l.IsDefault ? Tsk.DefaultBadge : "");
                row.Box.IsChecked = l.Visible;
                var id = l.Id;
                var box = row.Box;
                box.Click += (_, _) =>
                {
                    if (!syncing)
                    {
                        controller.SetVisible(id, box.IsChecked == true);
                    }
                };
                lists[id] = row;
                group.Children.Add(row.Card);
            }
            if (group.Children.Count > 1)
            {
                groupsHost.Children.Add(group);
            }
        }
    }

    // A group: its heading (and the kind capsule), then its cards.
    private StackPanel Group(string title, string capsule)
    {
        var group = new StackPanel { Spacing = StyleDouble("SettingsCardSpacing", 4) };
        var head = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        var heading = new TextBlock { Text = title, Style = (Style)resources.Resources["SettingsGroupHeaderStyle"] };
        AutomationProperties.SetHeadingLevel(heading, Microsoft.UI.Xaml.Automation.Peers.AutomationHeadingLevel.Level2);
        head.Children.Add(heading);
        if (capsule.Length > 0)
        {
            head.Children.Add(new Border
            {
                Style = (Style)Application.Current.Resources["KindBadgeBorderStyle"],
                Child = new TextBlock { Text = capsule, Style = (Style)Application.Current.Resources["KindBadgeTextStyle"] },
            });
        }
        group.Children.Add(head);
        return group;
    }

    private double StyleDouble(string key, double fallback) =>
        resources.Resources.TryGetValue(key, out var v) && v is double d ? d : fallback;
}
