// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/assistant_panel_task_proposal.go
// (taskProposalRow, taskProposalItem, editProposedTask, proposedTaskTarget,
// showProposedTask); the Omarchy client's AssistantItem.qml and
// gobridge/assistant_tasks.go are the reference of the behaviour; no Swift
// counterpart yet. Tasks the assistant proposed (TaskProposalContent,
// docs/plans/tasks.md U17, W6) are a card from Tsk.ProposalCardOf over the
// application's TaskProposalStore, never from the model's words: each task
// with its due date, quote and importance and Edit…; the list it goes to
// among the writable lists of the application's tasks source; Add and
// Dismiss; the status line; Show in Tasks once a task was added. Every
// string is plain text (TextBlock.Text). The event card
// (AssistantPanel.EventProposal.cs) is its model.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using Malachi.App.Reader;
using Malachi.App.Resources;
using Malachi.Core.Api;
using Malachi.Core.Controllers;
using Malachi.Core.I18n;
using Malachi.Core.Tasks;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App.Assistants;

/// <summary>The panel's task proposal cards.</summary>
public sealed partial class AssistantPanel
{
    private readonly List<TaskProposalRow> taskProposalRows = [];
    private TaskProposalStore? taskProposalStore;
    private Func<IReadOnlyList<TaskList>>? proposalTaskLists;
    private Func<Malachi.Core.Calendars.Cal.Env>? proposalTaskEnv;
    private Action<Tsk.Form, Func<Task>>? editProposedTask;
    private Action<Tsk.Scope, TaskId>? showProposedTask;

    /// <summary>
    /// The application's task proposals, for the cards: <paramref name="lists"/>
    /// gives the tasks source's lists, <paramref name="env"/> the dates' zone
    /// and writer, <paramref name="edit"/> opens New Task filled with a task
    /// (its last argument runs after the task was made), <paramref name="show"/>
    /// shows an added task in the Tasks view. Before <see cref="Attach"/>.
    /// </summary>
    internal void AttachTaskProposals(
        TaskProposalStore store,
        Func<IReadOnlyList<TaskList>> lists,
        Func<Malachi.Core.Calendars.Cal.Env> env,
        Action<Tsk.Form, Func<Task>> edit,
        Action<Tsk.Scope, TaskId> show)
    {
        ArgumentNullException.ThrowIfNull(store);
        taskProposalStore = store;
        proposalTaskLists = lists;
        proposalTaskEnv = env;
        editProposedTask = edit;
        showProposedTask = show;
        store.Changed += OnTaskProposalChanged;
    }

    /// <summary>Stops following the task proposals (the panel goes).</summary>
    internal void DetachTaskProposals()
    {
        if (taskProposalStore is { } s)
        {
            s.Changed -= OnTaskProposalChanged;
        }
        taskProposalStore = null;
    }

    /// <summary>The task lists changed (the tasks source loaded): the cards redraw.</summary>
    internal void RefreshTaskProposals()
    {
        foreach (var row in taskProposalRows)
        {
            row.Refresh();
        }
    }

    private void OnTaskProposalChanged(object? sender, string id) => RefreshTaskProposals();

    private TaskProposalRow MakeTaskProposalRow()
    {
        var row = new TaskProposalRow(this);
        taskProposalRows.Add(row);
        return row;
    }

    // proposedTaskTarget: where Show in Tasks goes: the list the tasks went
    // to (the proposal's, else the card's choice) and the first task added;
    // null while no task was added. Its list is the scope: a task due later
    // or with no date is not in Today.
    internal static (Tsk.Scope Scope, TaskId Task)? ProposedTaskTarget(TaskProposal q, TaskListId? chosen)
    {
        ArgumentNullException.ThrowIfNull(q);
        foreach (var it in q.Items)
        {
            if (it.State != EventProposalItemState.Created || it.TaskId is not { Value.Length: > 0 } task)
            {
                continue;
            }
            TaskListId? list = q.ListId.Value is { Length: > 0 } ? q.ListId : chosen;
            return (list is { Value.Length: > 0 } l ? Tsk.ListScope(l) : Tsk.DefaultScope, task);
        }
        return null;
    }

    // Tasks the assistant proposed: see the file's header.
    private sealed class TaskProposalRow : Row
    {
        private readonly AssistantPanel panel;
        private readonly Border card;
        private readonly TextBlock title = PlainLabel("DimCaptionLabelStyle");
        private readonly TextBlock note = PlainLabel("DimCaptionLabelStyle");
        private readonly TextBlock listLabel = PlainLabel("CaptionLabelStyle");
        private readonly ComboBox listBox = new() { MinWidth = 160 };
        private readonly StackPanel listLine = new() { Orientation = Orientation.Horizontal, Spacing = 6 };
        private readonly StackPanel items = new() { Spacing = 10 };
        private readonly TextBlock status = PlainLabel("DimCaptionLabelStyle");
        private readonly WrapBox buttons = new() { ChildSpacing = 6, LineSpacing = 6 };
        private readonly Button add = new();
        private readonly Button dismiss = new();
        private readonly Button show = new();
        private readonly ProgressRing ring = new() { Width = 16, Height = 16, IsActive = false };
        private List<TaskListId> listIds = [];
        private List<string> listTitles = [];
        private Tsk.ProposalCard? shown;
        private bool syncing;
        private string id = "";

        public TaskProposalRow(AssistantPanel panel)
        {
            this.panel = panel;
            AutomationProperties.SetAutomationId(add, "AssistantTaskProposalAdd");
            AutomationProperties.SetAutomationId(dismiss, "AssistantTaskProposalDismiss");
            AutomationProperties.SetAutomationId(show, "AssistantTaskProposalShow");
            AutomationProperties.SetAutomationId(listBox, "AssistantTaskProposalList");
            add.Style = (Style)Application.Current.Resources["AccentButtonStyle"];
            add.Click += (_, _) => _ = AddAsync();
            dismiss.Click += (_, _) => _ = DismissAsync();
            show.Click += (_, _) => ShowInTasks();
            listBox.SelectionChanged += OnListChosen;
            ring.VerticalAlignment = VerticalAlignment.Center;
            buttons.Children.Add(add);
            buttons.Children.Add(dismiss);
            buttons.Children.Add(ring);
            buttons.Children.Add(show);
            listLabel.VerticalAlignment = VerticalAlignment.Center;
            listLine.Children.Add(listLabel);
            listLine.Children.Add(listBox);
            var head = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
            head.Children.Add(new FontIcon { Glyph = Icons.Glyph("checkbox-checked-symbolic"), FontSize = 16, VerticalAlignment = VerticalAlignment.Center });
            head.Children.Add(title);
            var column = new StackPanel { Spacing = 8 };
            // Omarchy's order: the tasks, then the list they go to.
            foreach (var v in new UIElement[] { head, note, items, listLine, status, buttons })
            {
                column.Children.Add(v);
            }
            card = new Border
            {
                Child = column,
                Padding = new Thickness(12, 8, 12, 8),
                CornerRadius = new CornerRadius(8),
                BorderThickness = new Thickness(1),
                Style = (Style)Application.Current.Resources["CardBorderStyle"],
            };
            AutomationProperties.SetAutomationId(card, "AssistantTaskProposal");
        }

        public override UIElement Root => card;

        public override void Update(AssistantPanelContent content)
        {
            if (content is not TaskProposalContent c || c.Proposal == id)
            {
                return;
            }
            id = c.Proposal;
            shown = null;
            Refresh();
        }

        public void Refresh()
        {
            if (panel.taskProposalStore is not { } store || id.Length == 0)
            {
                return;
            }
            var (proposal, phase) = store.Proposal(id);
            if (phase != EventProposalPhase.Ready || proposal is null)
            {
                title.Text = phase == EventProposalPhase.Missing ? Tsk.ProposalExpired : L10n.T("Loading…");
                foreach (var v in new UIElement[] { note, listLine, items, status, buttons })
                {
                    v.Visibility = Visibility.Collapsed;
                }
                return;
            }
            var env = panel.proposalTaskEnv?.Invoke() ?? Malachi.App.Shell.AppState.CalendarEnv();
            var c = Tsk.ProposalCardOf(proposal, DateTimeOffset.Now, env);
            title.Text = c.Title;
            note.Text = c.Note;
            note.Visibility = Show(c.Note.Length > 0);
            listLabel.Text = c.ListLabel;
            RenderLists(store, locked: !c.CanAdd);
            if (!c.SameAs(shown))
            {
                RenderItems(c);
            }
            shown = c;
            items.Visibility = Visibility.Visible;
            status.Text = c.Status;
            status.Visibility = Show(c.Status.Length > 0);
            add.Content = c.Add;
            add.Visibility = Show(c.CanAdd || c.Busy);
            add.IsEnabled = c.CanAdd;
            dismiss.Content = c.Dismiss;
            dismiss.Visibility = Show(c.CanDismiss || c.Busy);
            dismiss.IsEnabled = c.CanDismiss;
            show.Content = c.ShowInTasks;
            show.Visibility = Show(c.ShowInTasks.Length > 0 && !c.Busy);
            ring.IsActive = c.Busy;
            ring.Visibility = Show(c.Busy);
            buttons.Visibility = Show(c.CanAdd || c.CanDismiss || c.Busy || c.ShowInTasks.Length > 0);
        }

        private static Visibility Show(bool on) => on ? Visibility.Visible : Visibility.Collapsed;

        // The writable lists, the chosen one kept first while the source has
        // not listed it (Tsk.ProposalListsOf).
        private void RenderLists(TaskProposalStore store, bool locked)
        {
            var chosen = store.List(id);
            var lists = Tsk.ProposalListsOf(panel.proposalTaskLists?.Invoke(), chosen);
            var titles = lists.Select(Tsk.ListWithCapsule).ToList();
            var ids = lists.Select(l => l.Id).ToList();
            syncing = true;
            try
            {
                if (!ids.SequenceEqual(listIds) || !titles.SequenceEqual(listTitles))
                {
                    listIds = ids;
                    listTitles = titles;
                    listBox.Items.Clear();
                    foreach (var t in titles)
                    {
                        listBox.Items.Add(t);
                    }
                }
                var at = chosen is { } k ? ids.IndexOf(k) : -1;
                if (at >= 0 && listBox.SelectedIndex != at)
                {
                    listBox.SelectedIndex = at;
                }
            }
            finally
            {
                syncing = false;
            }
            listBox.IsEnabled = !locked && ids.Count > 1;
            listLine.Visibility = Show(ids.Count > 0);
        }

        private void OnListChosen(object sender, SelectionChangedEventArgs e)
        {
            var i = listBox.SelectedIndex;
            if (syncing || i < 0 || i >= listIds.Count)
            {
                return;
            }
            panel.taskProposalStore?.SetList(id, listIds[i]);
        }

        private void RenderItems(Tsk.ProposalCard c)
        {
            items.Children.Clear();
            foreach (var v in c.Items)
            {
                items.Children.Add(ItemBlock(v));
            }
        }

        // taskProposalItem: its title with Edit…, the due date, the quote
        // and the importance that are not empty, and its line after the
        // user acted.
        private StackPanel ItemBlock(Tsk.ProposalItemView v)
        {
            var block = new StackPanel { Spacing = 2 };
            var head = new Grid { ColumnSpacing = 6 };
            head.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            head.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            var name = PlainLabel("HeadingLabelStyle");
            name.Text = v.Title;
            head.Children.Add(name);
            if (v.CanEdit)
            {
                var edit = new Button { Content = Tsk.ProposalEdit, VerticalAlignment = VerticalAlignment.Top };
                AutomationProperties.SetAutomationId(edit, "AssistantTaskProposalEdit");
                var index = v.Index;
                edit.Click += (_, _) => Edit(index);
                Grid.SetColumn(edit, 1);
                head.Children.Add(edit);
            }
            block.Children.Add(head);
            foreach (var line in new[] { v.Due, v.Quote, v.Importance })
            {
                if (line.Length > 0)
                {
                    var l = PlainLabel("CaptionLabelStyle");
                    l.Text = line;
                    block.Children.Add(l);
                }
            }
            if (v.State.Length > 0)
            {
                var l = PlainLabel(v.Failed ? "CriticalCaptionLabelStyle" : "DimCaptionLabelStyle");
                l.Text = v.State;
                block.Children.Add(l);
            }
            return block;
        }

        private async Task AddAsync()
        {
            if (panel.taskProposalStore is { } store)
            {
                await store.AddAsync(id);
            }
        }

        private async Task DismissAsync()
        {
            if (panel.taskProposalStore is { } store)
            {
                await store.DismissAsync(id);
            }
        }

        // editProposedTask: New Task filled with the item in the card's list;
        // once saved the proposal hears the task was made in the editor.
        private void Edit(int index)
        {
            if (panel.taskProposalStore is not { } store || panel.editProposedTask is not { } edit)
            {
                return;
            }
            var (q, phase) = store.Proposal(id);
            if (phase != EventProposalPhase.Ready || q is null || index < 0 || index >= q.Items.Count)
            {
                return;
            }
            var state = q.Items[index].State;
            if (state != EventProposalItemState.Pending && state != EventProposalItemState.Failed)
            {
                return;
            }
            var list = store.List(id) ?? q.ListId;
            var env = panel.proposalTaskEnv?.Invoke() ?? Malachi.App.Shell.AppState.CalendarEnv();
            if (Tsk.FromProposalItem(q, index, list, DateTimeOffset.Now, env) is not { } f)
            {
                return;
            }
            var proposalId = id;
            edit(f, async () => await store.EditedAsync(proposalId, index));
        }

        // Show in Tasks: the list the tasks went to, the first task added selected.
        private void ShowInTasks()
        {
            if (panel.taskProposalStore is not { } store || store.Proposal(id).Proposal is not { } q)
            {
                return;
            }
            if (ProposedTaskTarget(q, store.List(id)) is { } target)
            {
                panel.showProposedTask?.Invoke(target.Scope, target.Task);
            }
        }
    }
}
