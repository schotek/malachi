// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/Assistant/AssistantEventProposalView.swift;
// GTK: ui/internal/window/assistant_panel_event_proposal.go. Events the
// assistant proposed (EventProposalContent,
// docs/plans/assistant-event-proposals.md §5) are a card from
// Cal.ProposalCardOf over the application's EventProposalStore, never from
// the model's words: a calendar choice, each event with its time, rule,
// left-out days, place, alerts and a disclosure of its dates, Edit… per
// event, Add and Dismiss; after the user acted, each event's line and Show
// in Calendar. Every string is plain text (TextBlock.Text).
//
// Windows differences: the buttons stand in a WrapBox (Adw.WrapBox's
// port), so that they wrap in a narrow panel; a refused Add only gives the
// buttons back (no beep helper exists here).

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using Malachi.App.Reader;
using Malachi.App.Resources;
using Malachi.Core.Api;
using Malachi.Core.Assistants;
using Malachi.Core.Calendars;
using Malachi.Core.Controllers;
using Malachi.Core.I18n;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace Malachi.App.Assistants;

/// <summary>A choice of the event proposal card's calendar box.</summary>
/// <param name="Id">The calendar.</param>
/// <param name="Title">"Account · Calendar".</param>
internal sealed record ProposalCalendar(CalendarId Id, string Title);

/// <summary>The panel's event proposal cards.</summary>
public sealed partial class AssistantPanel
{
    private readonly List<EventProposalRow> eventProposalRows = [];
    private EventProposalStore? eventProposalStore;
    private Func<IReadOnlyList<ProposalCalendar>>? proposalCalendars;
    private Action<EventInput, CalendarId?, Func<Task>>? editProposedEvent;
    private Action<Assistant.CalendarRef>? showProposedEvent;

    /// <summary>
    /// The application's event proposals, for the cards: <paramref name="calendars"/>
    /// lists the writable calendars, <paramref name="edit"/> opens New Event
    /// filled with an event (its last argument runs after the event was
    /// created), <paramref name="show"/> shows an added event in the
    /// Calendar. Before <see cref="Attach"/>.
    /// </summary>
    internal void AttachEventProposals(
        EventProposalStore store,
        Func<IReadOnlyList<ProposalCalendar>> calendars,
        Action<EventInput, CalendarId?, Func<Task>> edit,
        Action<Assistant.CalendarRef> show)
    {
        ArgumentNullException.ThrowIfNull(store);
        eventProposalStore = store;
        proposalCalendars = calendars;
        editProposedEvent = edit;
        showProposedEvent = show;
        store.Changed += OnEventProposalChanged;
    }

    /// <summary>Stops following the event proposals (the panel goes).</summary>
    internal void DetachEventProposals()
    {
        if (eventProposalStore is { } s)
        {
            s.Changed -= OnEventProposalChanged;
        }
        eventProposalStore = null;
    }

    /// <summary>The calendars changed (the window's calendar source loaded): the cards redraw.</summary>
    internal void RefreshEventProposals()
    {
        foreach (var row in eventProposalRows)
        {
            row.Refresh();
        }
    }

    private void OnEventProposalChanged(object? sender, string id) => RefreshEventProposals();

    private EventProposalRow MakeEventProposalRow()
    {
        var row = new EventProposalRow(this);
        eventProposalRows.Add(row);
        return row;
    }

    // Events the assistant proposed: see the file's header.
    private sealed class EventProposalRow : Row
    {
        private readonly AssistantPanel panel;
        private readonly Border card;
        private readonly TextBlock title = PlainLabel("DimCaptionLabelStyle");
        private readonly TextBlock note = PlainLabel("DimCaptionLabelStyle");
        private readonly TextBlock calendarLabel = PlainLabel("CaptionLabelStyle");
        private readonly ComboBox calendarBox = new() { MinWidth = 160 };
        private readonly StackPanel calendarLine = new() { Orientation = Orientation.Horizontal, Spacing = 6 };
        private readonly StackPanel items = new() { Spacing = 10 };
        private readonly TextBlock status = PlainLabel("DimCaptionLabelStyle");
        private readonly WrapBox buttons = new() { ChildSpacing = 6, LineSpacing = 6 };
        private readonly Button add = new();
        private readonly Button dismiss = new();
        private readonly Button show = new();
        private readonly ProgressRing ring = new() { Width = 16, Height = 16, IsActive = false };
        private readonly HashSet<int> unfolded = [];
        private List<CalendarId> calendarIds = [];
        private Cal.ProposalCard? shown;
        private bool syncing;
        private string id = "";

        public EventProposalRow(AssistantPanel panel)
        {
            this.panel = panel;
            AutomationProperties.SetAutomationId(add, "AssistantEventProposalAdd");
            AutomationProperties.SetAutomationId(dismiss, "AssistantEventProposalDismiss");
            AutomationProperties.SetAutomationId(show, "AssistantEventProposalShow");
            AutomationProperties.SetAutomationId(calendarBox, "AssistantEventProposalCalendar");
            add.Style = (Style)Application.Current.Resources["AccentButtonStyle"];
            add.Click += (_, _) => _ = AddAsync();
            dismiss.Click += (_, _) => _ = DismissAsync();
            show.Click += (_, _) => ShowInCalendar();
            calendarBox.SelectionChanged += OnCalendarChosen;
            ring.VerticalAlignment = VerticalAlignment.Center;
            buttons.Children.Add(add);
            buttons.Children.Add(dismiss);
            buttons.Children.Add(ring);
            buttons.Children.Add(show);
            calendarLabel.VerticalAlignment = VerticalAlignment.Center;
            calendarLine.Children.Add(calendarLabel);
            calendarLine.Children.Add(calendarBox);
            var head = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
            head.Children.Add(new FontIcon { Glyph = Icons.Glyph("x-office-calendar-symbolic"), FontSize = 16, VerticalAlignment = VerticalAlignment.Center });
            head.Children.Add(title);
            var column = new StackPanel { Spacing = 8 };
            foreach (var v in new UIElement[] { head, note, calendarLine, items, status, buttons })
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
            AutomationProperties.SetAutomationId(card, "AssistantEventProposal");
        }

        public override UIElement Root => card;

        public override void Update(AssistantPanelContent content)
        {
            if (content is not EventProposalContent c || c.Proposal == id)
            {
                return;
            }
            id = c.Proposal;
            unfolded.Clear();
            shown = null;
            Refresh();
        }

        public void Refresh()
        {
            if (panel.eventProposalStore is not { } store || id.Length == 0)
            {
                return;
            }
            var (proposal, phase) = store.Proposal(id);
            if (phase != EventProposalPhase.Ready || proposal is null)
            {
                title.Text = phase == EventProposalPhase.Missing ? Cal.ProposalExpired : L10n.T("Loading…");
                foreach (var v in new UIElement[] { note, calendarLine, items, status, buttons })
                {
                    v.Visibility = Visibility.Collapsed;
                }
                return;
            }
            var c = Cal.ProposalCardOf(proposal, Malachi.App.Shell.AppState.CalendarEnv());
            title.Text = c.Title;
            note.Text = c.Note;
            note.Visibility = Show(c.Note.Length > 0);
            calendarLabel.Text = c.CalendarLabel;
            RenderCalendars(store, locked: !c.CanAdd);
            if (!c.SameAs(shown))
            {
                RenderItems(c, proposal);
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
            show.Content = c.ShowInCalendar;
            show.Visibility = Show(c.ShowInCalendar.Length > 0 && !c.Busy);
            ring.IsActive = c.Busy;
            ring.Visibility = Show(c.Busy);
            buttons.Visibility = Show(c.CanAdd || c.CanDismiss || c.Busy || c.ShowInCalendar.Length > 0);
        }

        private static Visibility Show(bool on) => on ? Visibility.Visible : Visibility.Collapsed;

        // The writable calendars; the chosen one stays a choice (by its id)
        // when the source has not listed it (yet).
        private void RenderCalendars(EventProposalStore store, bool locked)
        {
            var chosen = store.Calendar(id);
            var choices = (panel.proposalCalendars?.Invoke() ?? []).ToList();
            if (chosen is { } c && choices.All(x => x.Id != c))
            {
                choices.Insert(0, new ProposalCalendar(c, c.Value));
            }
            var ids = choices.Select(x => x.Id).ToList();
            syncing = true;
            try
            {
                if (!ids.SequenceEqual(calendarIds))
                {
                    calendarIds = ids;
                    calendarBox.Items.Clear();
                    foreach (var x in choices)
                    {
                        calendarBox.Items.Add(x.Title);
                    }
                }
                var at = chosen is { } k ? ids.IndexOf(k) : -1;
                if (at >= 0 && calendarBox.SelectedIndex != at)
                {
                    calendarBox.SelectedIndex = at;
                }
            }
            finally
            {
                syncing = false;
            }
            calendarBox.IsEnabled = !locked && ids.Count > 1;
            calendarLine.Visibility = Show(ids.Count > 0);
        }

        private void OnCalendarChosen(object sender, SelectionChangedEventArgs e)
        {
            var i = calendarBox.SelectedIndex;
            if (syncing || i < 0 || i >= calendarIds.Count)
            {
                return;
            }
            panel.eventProposalStore?.SetCalendar(id, calendarIds[i]);
        }

        private void RenderItems(Cal.ProposalCard c, EventProposal proposal)
        {
            items.Children.Clear();
            foreach (var v in c.Items)
            {
                items.Children.Add(ItemBlock(v, proposal));
            }
        }

        // One event: its title with Edit…, the lines that are not empty, the
        // dates' disclosure and its line after the user acted.
        private StackPanel ItemBlock(Cal.ProposalItemView v, EventProposal proposal)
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
                var edit = new Button { Content = Cal.ProposalEdit, VerticalAlignment = VerticalAlignment.Top };
                AutomationProperties.SetAutomationId(edit, "AssistantEventProposalEdit");
                var index = v.Index;
                edit.Click += (_, _) => Edit(proposal, index);
                Grid.SetColumn(edit, 1);
                head.Children.Add(edit);
            }
            block.Children.Add(head);
            foreach (var line in new[] { v.When, v.Repeat, v.Except, v.Location, v.Alerts })
            {
                if (line.Length > 0)
                {
                    var l = PlainLabel("CaptionLabelStyle");
                    l.Text = line;
                    block.Children.Add(l);
                }
            }
            if (v.Dates.Length > 0)
            {
                var open = unfolded.Contains(v.Index);
                var content = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4 };
                content.Children.Add(new FontIcon { Glyph = Icons.Glyph(open ? "pan-down-symbolic" : "pan-end-symbolic"), FontSize = 10 });
                content.Children.Add(new TextBlock { Text = v.Dates });
                var toggle = new HyperlinkButton { Content = content, Padding = new Thickness(0) };
                AutomationProperties.SetAutomationId(toggle, "AssistantEventProposalDates");
                var index = v.Index;
                toggle.Click += (_, _) =>
                {
                    if (!unfolded.Remove(index))
                    {
                        unfolded.Add(index);
                    }
                    shown = null;
                    Refresh();
                };
                block.Children.Add(toggle);
                if (open)
                {
                    var list = PlainLabel("DimCaptionLabelStyle");
                    var rows = new List<string>(v.DateList);
                    if (v.More.Length > 0)
                    {
                        rows.Add(v.More);
                    }
                    list.Text = string.Join("\n", rows);
                    block.Children.Add(list);
                }
            }
            if (v.State.Length > 0)
            {
                var l = PlainLabel(v.Failed ? "CriticalCaptionLabelStyle" : "DimCaptionLabelStyle");
                l.Text = v.State;
                block.Children.Add(l);
            }
            if (v.Warning.Length > 0)
            {
                var l = PlainLabel("CautionCaptionLabelStyle");
                l.Text = v.Warning;
                block.Children.Add(l);
            }
            return block;
        }

        private async Task AddAsync()
        {
            if (panel.eventProposalStore is { } store)
            {
                await store.AddAsync(id);
            }
        }

        private async Task DismissAsync()
        {
            if (panel.eventProposalStore is { } store)
            {
                await store.DismissAsync(id);
            }
        }

        private void Edit(EventProposal proposal, int index)
        {
            if (panel.eventProposalStore is not { } store || panel.editProposedEvent is not { } edit || index >= proposal.Items.Count)
            {
                return;
            }
            var proposalId = id;
            edit(proposal.Items[index].Event, store.Calendar(id), async () => await store.EditedAsync(proposalId, index));
        }

        // Show in Calendar: the first added event at its first date.
        private void ShowInCalendar()
        {
            if (panel.eventProposalStore?.Proposal(id).Proposal is not { } p)
            {
                return;
            }
            var it = p.Items.FirstOrDefault(x => x.State == EventProposalItemState.Created && x.EventId is not null);
            if (it?.EventId is not { } eventId)
            {
                return;
            }
            var first = it.Occurrences.Count > 0 ? it.Occurrences[0] : null;
            panel.showProposedEvent?.Invoke(new Assistant.CalendarRef { EventId = eventId.Value, Start = first?.Start, Date = first?.StartDate });
        }
    }
}
