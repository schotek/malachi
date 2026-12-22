// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/window/tasks_page.go (ensureTasksPage, wire,
// wireController, focusList, selected, selectRow, shownTasks, apply,
// selectPending, applySidebar, rebuildSidebar, applyConsents, applyRows,
// markSelection, toggle, openDetail, popupMenu, menuAction, edit, remove,
// setSearch, runSearch, endSearch, quickAdd, wireKeys, handleKey,
// ownsKeys); the Omarchy client's CalendarTasks.qml and CalendarSidebar.qml
// are the reference of the behaviour; no Swift counterpart yet.
//
// The Tasks view (docs/plans/tasks.md W1, §17, §19) over a TasksController:
// the bar with "Tasks" over "<scope> · N tasks" (Tsk.HeaderSubtitle), New
// Task and the "…" menu; the left column only the tasks' (the smart groups
// with their counts, red when a group has overdue tasks, then the lists
// with their checkbox, colour, capsule and open count); the main column the
// consent banners (Allow Tasks…), the load's failure, the sections and
// their rows (TaskRowView) or the empty state, and the quick-add row. A
// click selects a row, a double click or Return opens its detail, the right
// button, Shift+F10 and the Menu key its context menu (Tsk.RowMenu: Done,
// Edit Task, Show in Mail, Delete Task). The keys are Tsk.KeyFor's through
// the controller (n, Space, Return, e, d, Delete, m, ↑ ↓ k j), never while
// a text field or a button of the bar or the sidebar has the keyboard.
//
// The search is the title bar's box ("Search Tasks", MainWindow.Tasks.cs):
// SetSearch asks task.search (with the done tasks, at most 200) and lists
// the results in sections of their own, with a selection of their own; the
// same keys and menu act on them through the source. Ctrl+F and Ctrl+E in
// the page give the keyboard to the box (SearchFocusRequested). Below 640
// DIP the sidebar folds (its toggle shows it again), as the Calendar's.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Threading.Tasks;
using Malachi.App.Calendars;
using Malachi.App.Commands;
using Malachi.App.Main;
using Malachi.App.Shell;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Calendars;
using Malachi.Core.Controllers;
using Malachi.Core.Presentation;
using Malachi.Core.Tasks;
using Microsoft.UI.Input;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Input;
using Windows.UI.Core;
using WinKey = Windows.System.VirtualKey;

namespace Malachi.App.Tasks;

/// <summary>The Tasks view of the main window.</summary>
public sealed partial class TasksPage : UserControl
{
    /// <summary>task.search's limit (the Omarchy client's).</summary>
    public const int SearchLimit = 200;

    // Below this width the sidebar folds.
    private const double NarrowWidth = 640;

    private readonly Dictionary<TaskId, TaskRowView> rows = [];
    private AppState? state;
    private MainWindow? owner;
    private TasksController? controller;
    private BoardObserverToken? sourceToken;
    private IReadOnlyList<Tsk.Section>? shownSections;
    private string shownBadges = "";
    private string sidebarKey = "";
    private string consentKey = "";
    private bool narrow;

    // The search: its text, its answer, whether it came, its generation and
    // its own selection.
    private string search = "";
    private IReadOnlyList<TaskItem> found = [];
    private bool hasFound;
    private int searchGeneration;
    private TaskId? searchSelected;

    private bool quickBusy;

    // FocusList came before the first rows: they take the keyboard.
    private bool focusPending;

    // Reveal's task, selected once its row exists.
    private TaskId? pendingSelect;

    /// <summary>An empty page; <see cref="Attach"/> gives it its controller.</summary>
    public TasksPage()
    {
        InitializeComponent();
        SidebarToggle.Checked += (_, _) => ShowSidebar(true);
        SidebarToggle.Unchecked += (_, _) => ShowSidebar(false);
        PageRoot.SizeChanged += (_, e) => FitWidth(e.NewSize.Width);
        TitleText.Text = Tsk.ViewTitle;
        AutomationProperties.SetName(SidebarToggle, Tsk.ListsHeading);
        ToolTipService.SetToolTip(SidebarToggle, Tsk.ListsHeading);
        AutomationProperties.SetName(NewTaskButton, Tsk.NewTask);
        ToolTipService.SetToolTip(NewTaskButton, $"{Tsk.NewTask} ({ShortcutMap.NewTaskChord})");
        QuickEntry.PlaceholderText = Tsk.QuickAddPlaceholder;
        AutomationProperties.SetName(QuickEntry, Tsk.QuickAddPlaceholder);
    }

    /// <summary>Ctrl+F or Ctrl+E in the page: the title bar's box (the tasks' search) takes the keyboard.</summary>
    public event EventHandler? SearchFocusRequested;

    /// <summary>The title or the subtitle changed (the window's caption follows).</summary>
    public event EventHandler? TitleChanged;

    /// <summary>The view's controller; null before <see cref="Attach"/>.</summary>
    public TasksController? Controller => controller;

    /// <summary>Where the window's toasts lie while the view shows.</summary>
    public Panel ToastLayer => ToastLayerGrid;

    /// <summary>The search's text ("" none).</summary>
    public string SearchText => search;

    /// <summary>The selection of what the view lists (the search's own while it shows).</summary>
    public TaskId? Selected => search.Length > 0 ? searchSelected : controller?.Selected;

    /// <summary>The bar's title ("Tasks").</summary>
    public string Title => TitleText.Text;

    /// <summary>
    /// Makes the view's controller over the application's tasks source and
    /// connects the menu to the window's commands (once).
    /// </summary>
    internal void Attach(AppState appState, MainWindow window, WindowCommands commands)
    {
        ArgumentNullException.ThrowIfNull(appState);
        ArgumentNullException.ThrowIfNull(window);
        ArgumentNullException.ThrowIfNull(commands);
        if (controller is not null)
        {
            return;
        }
        state = appState;
        owner = window;
        CommandBinding.Bind(MenuNewMessage, commands.NewMessage);
        CommandBinding.Bind(MenuContacts, commands.Contacts);
        CommandBinding.Bind(MenuPreferences, commands.Preferences);
        CommandBinding.Bind(MenuAbout, commands.About);
        CommandBinding.Bind(MenuQuit, commands.Quit);
        var source = appState.TaskSource;
        var c = new TasksController(source, appState.TaskOptions(), Tsk.DefaultScope);
        controller = c;
        c.Changed += (_, _) => Apply();
        c.QuestionAsked += (_, q) => _ = AskAsync(q);
        c.ErrorRaised += (_, m) => Toast(m.Text);
        c.OpenDetailRequested += (_, id) => OpenDetail(id);
        c.OpenEditorRequested += (_, r) => window.OpenTaskEditor(r);
        c.ShowMessageRequested += (_, m) => window.ShowTaskMessage(m);
        c.SignInRequested += (_, id) => appState.TasksSignIn(window, id);
        NewTaskButton.Click += (_, _) => c.NewTask();
        sourceToken = source.Observe(ch =>
        {
            if (ch.Kind == TaskChangeKind.Tasks && search.Length > 0)
            {
                RunSearch();
            }
        });
        window.Closed += (_, _) =>
        {
            sourceToken?.Cancel();
            c.Close();
        };
        c.Start();
        Apply();
    }

    /// <summary>The page's "…" menu (F10 while the view shows).</summary>
    public void ShowMenu()
    {
        if (!PageMenu.IsOpen)
        {
            PageMenu.ShowAt(MoreButton);
        }
    }

    /// <summary>Gives the keyboard to the selected row, else the first row, else New Task.</summary>
    public bool FocusList()
    {
        focusPending = false;
        if (Selected is { } id && rows.TryGetValue(id, out var r) && r.Focus(FocusState.Programmatic))
        {
            return true;
        }
        if (rows.Values.FirstOrDefault() is { } first && first.Focus(FocusState.Programmatic))
        {
            return true;
        }
        // The rows are on their way (the first load): they take it when they come.
        focusPending = controller?.Empty is { Kind: Tsk.EmptyKind.Loading };
        return NewTaskButton.Focus(FocusState.Programmatic);
    }

    /// <summary>The row of <paramref name="id"/>; null when the view does not list it.</summary>
    internal FrameworkElement? RowFor(TaskId id) => rows.TryGetValue(id, out var r) ? r : null;

    /// <summary>Shows <paramref name="scope"/> with <paramref name="task"/> selected (null none): the search ends.</summary>
    public void Reveal(Tsk.Scope scope, TaskId? task)
    {
        EndSearch();
        controller?.SetScope(scope);
        if (task is not null)
        {
            pendingSelect = task;
            SelectPending();
        }
    }

    /// <summary>The title bar's box's text: the search runs (Board.CleanLine'd), "" ends it.</summary>
    public void SetSearch(string text)
    {
        text = Board.CleanLine(text, 256);
        if (text == search)
        {
            return;
        }
        if (text.Length == 0)
        {
            EndSearch();
            return;
        }
        search = text;
        RunSearch();
    }

    /// <summary>Ends the search (Escape, the view left, a scope chosen).</summary>
    public void EndSearch()
    {
        var active = search.Length > 0 || hasFound;
        searchGeneration++;
        search = "";
        found = [];
        hasFound = false;
        searchSelected = null;
        if (active)
        {
            Apply();
        }
    }

    // A controller's question (Delete): Cancel the default.
    private async Task AskAsync(TaskQuestion q)
    {
        var answer = Cal.Answer.Cancel;
        if (state is { } s && owner is { } w)
        {
            try
            {
                answer = await s.Alerts.CalendarQuestionAsync(w, q.Question, confirmDefault: false);
            }
            catch (Exception e) when (e is InvalidOperationException or System.Runtime.InteropServices.COMException or TaskCanceledException)
            {
                // The question could not be shown: nothing is deleted.
            }
        }
        q.Answer(answer);
    }

    private void Toast(string text)
    {
        if (text.Length > 0)
        {
            owner?.Toasts.Show(text);
        }
    }

    // The sections the view lists: the search's results or the controller's.
    private IReadOnlyList<Tsk.Section> ShownSections()
    {
        if (controller is not { } c || state is not { } s)
        {
            return [];
        }
        if (search.Length == 0)
        {
            return c.Sections;
        }
        var o = s.TaskOptions();
        return Tsk.Sections(found, Tsk.ListScope(new TaskListId("search")), new Tsk.SectionOptions
        {
            Now = o.Clock(),
            Env = o.Env,
            WeekStart = o.WeekStart,
            HideDoneDays = Tsk.HideDoneNever,
            Lists = s.TaskSource.Snapshot.Lists,
        });
    }

    private Tsk.Row? FindRow(TaskId? id) => Tsk.FindRow(ShownSections(), id);

    // apply: the bar, the sidebar, the banners, the rows, the empty state
    // and the quick-add row follow the controller (and the search).
    private void Apply()
    {
        if (controller is not { } c)
        {
            return;
        }
        var sections = ShownSections();
        var open = search.Length > 0 ? Tsk.OpenTasks(found) : Tsk.OpenRows(c.Sections);
        SubtitleText.Text = Tsk.HeaderSubtitle(c.Title, open);
        ApplySidebar(c.Sidebar);
        ApplyConsents(c.Consents);
        var failed = c.Failed;
        FailedBar.Title = failed;
        FailedBar.IsOpen = failed.Length > 0 && search.Length == 0;

        string? emptyTitle = null;
        var emptyBody = "";
        if (search.Length > 0)
        {
            if (hasFound && sections.Count == 0)
            {
                emptyTitle = Tsk.NoSearchResults;
            }
        }
        else if (c.Empty is { } e)
        {
            emptyTitle = e.Title;
            emptyBody = e.Body;
        }
        EmptyTitle.Text = emptyTitle ?? "";
        EmptyBody.Text = emptyBody;
        EmptyBody.Visibility = emptyBody.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
        EmptyState.Visibility = emptyTitle is null ? Visibility.Collapsed : Visibility.Visible;
        ListScroller.Visibility = emptyTitle is null ? Visibility.Visible : Visibility.Collapsed;
        ApplyRows(sections);
        SelectPending();

        QuickEntry.IsEnabled = c.NewForm().ListId is not null && search.Length == 0 && !quickBusy;
        QuickRing.IsActive = quickBusy;
        QuickRing.Visibility = quickBusy ? Visibility.Visible : Visibility.Collapsed;
        TitleChanged?.Invoke(this, EventArgs.Empty);
    }

    // selectPending: Reveal's task once the view lists it.
    private void SelectPending()
    {
        if (pendingSelect is not { } id || controller is not { } c || Tsk.FindRow(c.Sections, id) is null)
        {
            return;
        }
        pendingSelect = null;
        c.Select(id);
        DispatcherQueue.TryEnqueue(() =>
        {
            if (rows.TryGetValue(id, out var r))
            {
                r.Focus(FocusState.Programmatic);
                r.StartBringIntoView();
            }
        });
    }

    // ------------------------------------------------------------------
    // The sidebar
    // ------------------------------------------------------------------

    // The sidebar's rows are made again only when what they show changed;
    // the row that had the keyboard gets it back.
    private void ApplySidebar(Tsk.Sidebar s)
    {
        var selectedShown = search.Length == 0;
        var key = string.Join(
            "\u0001",
            new[] { s.Heading, s.ListsHeading, selectedShown ? "s" : "" }
                .Concat(s.Groups.Select(g => string.Join("\0", g.Scope.Key, g.Title, g.Count, g.CountShown, g.Overdue, g.Selected)))
                .Concat(s.Lists.Select(l => string.Join("\0", l.Scope.Key, l.Title, l.Capsule, l.Color, l.Visible, l.OpenCount, l.Selected))));
        if (key == sidebarKey)
        {
            return;
        }
        sidebarKey = key;
        var focusedId = XamlRoot is { } root && FocusManager.GetFocusedElement(root) is FrameworkElement f && IsWithin(f, SidebarRows)
            ? AutomationProperties.GetAutomationId(f)
            : null;
        SidebarRows.Children.Clear();
        if (s.Heading.Length > 0)
        {
            SidebarRows.Children.Add(Heading(s.Heading, 0));
        }
        foreach (var g in s.Groups)
        {
            SidebarRows.Children.Add(GroupRow(g, selectedShown && g.Selected));
        }
        if (s.Lists.Count > 0)
        {
            SidebarRows.Children.Add(Heading(s.ListsHeading, 12));
        }
        foreach (var l in s.Lists)
        {
            SidebarRows.Children.Add(ListRow(l, selectedShown && l.Selected));
        }
        if (focusedId is { Length: > 0 } && FindById(SidebarRows, focusedId) is Control again)
        {
            again.Focus(FocusState.Programmatic);
        }
    }

    private static TextBlock Heading(string text, double top)
    {
        var label = new TextBlock
        {
            Style = CalendarStyles.Get("CalendarSidebarHeadingStyle"),
            Text = CalendarDisplay.Clean(text),
            Margin = new Thickness(2, top, 0, 3),
        };
        AutomationProperties.SetHeadingLevel(label, Microsoft.UI.Xaml.Automation.Peers.AutomationHeadingLevel.Level2);
        return label;
    }

    // A smart group: its title and its count, red with overdue tasks.
    private Button GroupRow(Tsk.GroupRow g, bool selected)
    {
        var grid = new Grid { ColumnSpacing = 8, Padding = new Thickness(6, 0, 6, 0), Height = 28 };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.Children.Add(new TextBlock
        {
            Style = (Style)Application.Current.Resources["BodyTextBlockStyle"],
            VerticalAlignment = VerticalAlignment.Center,
            MaxLines = 1,
            TextTrimming = TextTrimming.CharacterEllipsis,
            Text = CalendarDisplay.Clean(g.Title),
        });
        var count = g.CountShown ? g.Count.ToString(CultureInfo.CurrentCulture) : "";
        if (count.Length > 0)
        {
            var c = new TextBlock { Text = count, Style = StyleOf(g.Overdue > 0 ? "TaskOverdueTextStyle" : "TaskDimTextStyle") };
            Grid.SetColumn(c, 1);
            grid.Children.Add(c);
        }
        var button = SidebarButton(grid, selected, "TaskScope:" + g.Scope.Key, count.Length > 0 ? Cal.Text.Dot(g.Title, count) : g.Title);
        var scope = g.Scope;
        button.Click += (_, _) => ChooseScope(scope);
        return button;
    }

    // A list: its checkbox, then a button with its colour, name, capsule and open count.
    private Grid ListRow(Tsk.ListRow l, bool selected)
    {
        var row = new Grid { ColumnSpacing = 4 };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        var title = CalendarDisplay.Clean(l.Title);
        var check = new CheckBox { MinWidth = 0, Padding = new Thickness(0), IsChecked = l.Visible, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(4, 0, 0, 0) };
        AutomationProperties.SetName(check, title);
        AutomationProperties.SetAutomationId(check, "TaskListVisible:" + l.Id.Value);
        var id = l.Id;
        check.Checked += (_, _) => controller?.SetVisible(id, true);
        check.Unchecked += (_, _) => controller?.SetVisible(id, false);
        row.Children.Add(check);

        var grid = new Grid { ColumnSpacing = 8, Padding = new Thickness(6, 0, 6, 0), Height = 28 };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.Children.Add(TaskRowView.Dot(l.Color, 10));
        var name = new TextBlock
        {
            Style = (Style)Application.Current.Resources["BodyTextBlockStyle"],
            VerticalAlignment = VerticalAlignment.Center,
            MaxLines = 1,
            TextWrapping = TextWrapping.NoWrap,
            TextTrimming = TextTrimming.CharacterEllipsis,
            Text = title,
        };
        Grid.SetColumn(name, 1);
        grid.Children.Add(name);
        if (l.Capsule.Length > 0)
        {
            var capsule = new Border
            {
                Style = (Style)Application.Current.Resources["KindBadgeBorderStyle"],
                VerticalAlignment = VerticalAlignment.Center,
                Child = new TextBlock { Style = (Style)Application.Current.Resources["KindBadgeTextStyle"], Text = CalendarDisplay.Clean(l.Capsule) },
            };
            AutomationProperties.SetAccessibilityView(capsule, Microsoft.UI.Xaml.Automation.Peers.AccessibilityView.Raw);
            Grid.SetColumn(capsule, 2);
            grid.Children.Add(capsule);
        }
        var count = l.OpenCount > 0 ? l.OpenCount.ToString(CultureInfo.CurrentCulture) : "";
        if (count.Length > 0)
        {
            var c = new TextBlock { Text = count, Style = StyleOf("TaskDimTextStyle") };
            Grid.SetColumn(c, 3);
            grid.Children.Add(c);
        }
        var spoken = Tsk.ListWithCapsule(l.List);
        var button = SidebarButton(grid, selected, "TaskScope:" + l.Scope.Key, count.Length > 0 ? Cal.Text.Dot(spoken, count) : spoken);
        ToolTipService.SetToolTip(button, CalendarDisplay.Clean(spoken));
        var scope = l.Scope;
        button.Click += (_, _) => ChooseScope(scope);
        Grid.SetColumn(button, 1);
        row.Children.Add(button);
        return row;
    }

    private static Button SidebarButton(UIElement content, bool selected, string automationId, string name)
    {
        var button = new Button
        {
            Style = (Style)Application.Current.Resources["SubtleButtonStyle"],
            Padding = new Thickness(0),
            HorizontalAlignment = HorizontalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
            Content = new Border { Style = CalendarStyles.Get(selected ? "CalendarSelectedRowStyle" : "CalendarRowStyle"), Child = content },
        };
        AutomationProperties.SetAutomationId(button, automationId);
        AutomationProperties.SetName(button, CalendarDisplay.Clean(name));
        return button;
    }

    // A group or a list chosen: the search ends; a folded sidebar folds again.
    private void ChooseScope(Tsk.Scope scope)
    {
        EndSearch();
        owner?.ClearTasksSearchBox();
        controller?.SetScope(scope);
        if (narrow)
        {
            SidebarToggle.IsChecked = false;
        }
    }

    private void ShowSidebar(bool shown)
    {
        Sidebar.Visibility = shown ? Visibility.Visible : Visibility.Collapsed;
        SidebarColumn.Width = shown ? new GridLength(240) : new GridLength(0);
    }

    // The sidebar folds below NarrowWidth and comes back above it.
    private void FitWidth(double width)
    {
        var now = width < NarrowWidth;
        if (now == narrow)
        {
            return;
        }
        narrow = now;
        SidebarToggle.IsChecked = !now;
    }

    // ------------------------------------------------------------------
    // The consent banners
    // ------------------------------------------------------------------

    // A banner for each account whose tasks need a permission, Allow
    // Tasks… on it (only advice for an account of an online sign-in).
    private void ApplyConsents(IReadOnlyList<TaskConsent> consents)
    {
        var key = string.Join("\u0001", consents.Select(c => string.Join("\0", c.AccountId.Value, c.Text, c.Button, c.Advice, c.SignIn)));
        if (key == consentKey)
        {
            return;
        }
        consentKey = key;
        Banners.Children.Clear();
        foreach (var c in consents)
        {
            var bar = new InfoBar
            {
                IsOpen = true,
                IsClosable = false,
                Severity = InfoBarSeverity.Warning,
                Title = CalendarDisplay.Clean(c.Text),
                Message = CalendarDisplay.Clean(c.Advice),
            };
            AutomationProperties.SetAutomationId(bar, "TasksConsent:" + c.AccountId.Value);
            if (c.SignIn && c.Button.Length > 0)
            {
                var allow = new Button { Content = c.Button };
                AutomationProperties.SetAutomationId(allow, "TasksAllow:" + c.AccountId.Value);
                var id = c.AccountId;
                allow.Click += (_, _) => controller?.SignIn(id);
                bar.ActionButton = allow;
            }
            Banners.Children.Add(bar);
        }
    }

    // ------------------------------------------------------------------
    // The rows
    // ------------------------------------------------------------------

    // applyRows: the rows made again when the sections changed, then the
    // selection marked; the keyboard stays in the list.
    private void ApplyRows(IReadOnlyList<Tsk.Section> sections)
    {
        // The list's badge where the view mixes lists: a smart group or the
        // search's results, none in a single list.
        var scope = controller?.Scope ?? Tsk.DefaultScope;
        var searching = search.Length > 0;
        string Badge(Tsk.Row r) => Tsk.ListBadge(r, scope, searching);
        var badges = string.Join("\0", sections.SelectMany(sec => sec.Rows).Select(Badge));
        if (shownSections is not null && SameSections(sections, shownSections) && badges == shownBadges)
        {
            MarkSelection();
            return;
        }
        var hadFocus = XamlRoot is { } root && FocusManager.GetFocusedElement(root) is DependencyObject f && IsWithin(f, Sections);
        shownSections = sections;
        shownBadges = badges;
        Sections.Children.Clear();
        rows.Clear();
        foreach (var s in sections)
        {
            if (s.Title.Length > 0)
            {
                var heading = new TextBlock { Text = CalendarDisplay.Clean(s.Title), Style = StyleOf("TaskSectionTitleStyle") };
                AutomationProperties.SetHeadingLevel(heading, Microsoft.UI.Xaml.Automation.Peers.AutomationHeadingLevel.Level2);
                Sections.Children.Add(heading);
            }
            foreach (var r in s.Rows)
            {
                var view = new TaskRowView(r, Badge(r));
                var id = r.Id;
                view.SelectionRequested += (_, _) => SelectRow(id);
                view.Activated += (_, _) =>
                {
                    SelectRow(id);
                    OpenDetail(id);
                };
                view.ToggleRequested += (_, _) => Toggle(view.Row.Task);
                view.ContextRequested += (_, e) =>
                {
                    e.Handled = true;
                    SelectRow(id);
                    ShowRowMenu(view, e);
                };
                rows[id] = view;
                Sections.Children.Add(view);
            }
        }
        MarkSelection();
        if (hadFocus || (focusPending && rows.Count > 0))
        {
            FocusList();
        }
    }

    private static bool SameSections(IReadOnlyList<Tsk.Section> a, IReadOnlyList<Tsk.Section> b) =>
        a.Count == b.Count && a.Zip(b).All(p => p.First.Kind == p.Second.Kind && p.First.Title == p.Second.Title
            && p.First.Rows.SequenceEqual(p.Second.Rows));

    private void MarkSelection()
    {
        var sel = Selected;
        foreach (var (id, view) in rows)
        {
            view.Selected = id == sel;
        }
    }

    // selectRow: a click, a menu.
    private void SelectRow(TaskId id)
    {
        if (search.Length > 0)
        {
            searchSelected = id;
            MarkSelection();
            return;
        }
        controller?.Select(id);
    }

    // toggle: the controller's rows through it, the search's through the source.
    private void Toggle(TaskItem t)
    {
        if (search.Length == 0)
        {
            controller?.Toggle(t.Id);
            return;
        }
        owner?.ToggleTask(t);
    }

    private void OpenDetail(TaskId id)
    {
        if (rows.TryGetValue(id, out var r))
        {
            owner?.OpenTaskDetailAt(id, r);
        }
    }

    // edit: the controller's rows through it, the search's directly.
    private void Edit(Tsk.Row r, Tsk.FieldLabel field)
    {
        if (search.Length == 0)
        {
            controller?.Edit(r.Id, field);
            return;
        }
        if (Tsk.CanEdit(r.Task))
        {
            owner?.OpenTaskEditor(new TaskEditorRequest(r.Id, null, field));
        }
    }

    // remove: asks and deletes a row's task.
    private void Remove(Tsk.Row r)
    {
        if (search.Length == 0)
        {
            controller?.Delete(r.Id);
            return;
        }
        owner?.DeleteTaskAsked(r.Task);
    }

    private void ShowInMail(Tsk.Row r)
    {
        if (r.Task.Link is { MessageId: { Value.Length: > 0 } message } link)
        {
            owner?.ShowTaskMessage(new MessageRef { AccountId = link.AccountId ?? new AccountId(""), MessageId = message });
        }
    }

    // ------------------------------------------------------------------
    // The context menu
    // ------------------------------------------------------------------

    // popupMenu: Tsk.RowMenu at the pointer, or under the row from the keyboard.
    private void ShowRowMenu(TaskRowView view, ContextRequestedEventArgs e)
    {
        if (FindRow(view.Row.Id) is not { } r)
        {
            return;
        }
        var menu = new MenuFlyout();
        foreach (var it in Tsk.RowMenu(r))
        {
            if (it.Section && menu.Items.Count > 0)
            {
                menu.Items.Add(new MenuFlyoutSeparator());
            }
            MenuFlyoutItem item = it.Action == Tsk.MenuAction.Toggle
                ? new ToggleMenuFlyoutItem { IsChecked = it.Checked }
                : new MenuFlyoutItem();
            item.Text = it.Label;
            item.IsEnabled = it.Enabled;
            AutomationProperties.SetAutomationId(item, "TaskMenu:" + it.Action);
            var action = it.Action;
            item.Click += (_, _) => MenuAction(view.Row.Id, action);
            menu.Items.Add(item);
        }
        if (e.TryGetPosition(view, out var p))
        {
            menu.ShowAt(view, new FlyoutShowOptions { Position = p });
        }
        else
        {
            menu.ShowAt(view, new FlyoutShowOptions { Position = new Windows.Foundation.Point(24, view.ActualHeight) });
        }
    }

    private void MenuAction(TaskId id, Tsk.MenuAction a)
    {
        if (FindRow(id) is not { } r)
        {
            return;
        }
        switch (a)
        {
            case Tsk.MenuAction.Toggle:
                Toggle(r.Task);
                break;
            case Tsk.MenuAction.Edit:
                Edit(r, Tsk.FieldLabel.Title);
                break;
            case Tsk.MenuAction.ShowInMail:
                ShowInMail(r);
                break;
            case Tsk.MenuAction.Delete:
                Remove(r);
                break;
        }
    }

    // ------------------------------------------------------------------
    // The search and the quick-add row
    // ------------------------------------------------------------------

    // runSearch: task.search for the text; an answer of an older search is dropped.
    private void RunSearch()
    {
        if (state is not { } s)
        {
            return;
        }
        searchGeneration++;
        var generation = searchGeneration;
        hasFound = false;
        TaskDetailFlyout.Close();
        Apply();
        s.TaskSource.Search(new TaskSearchParams { Query = search, IncludeDone = true, Limit = SearchLimit }, (r, e) =>
        {
            if (generation != searchGeneration)
            {
                return;
            }
            found = r?.Tasks ?? [];
            hasFound = true;
            if (e is not null)
            {
                Toast(s.TaskOptions().ErrorMessage(e));
            }
            Apply();
        });
    }

    // quickAdd: Return in the field makes a task of its text in the scope's list.
    private void OnQuickEntryKeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Key == WinKey.Escape)
        {
            e.Handled = true;
            FocusList();
            return;
        }
        if (e.Key != WinKey.Enter || controller is not { } c || quickBusy || search.Length > 0)
        {
            return;
        }
        e.Handled = true;
        var title = Board.CleanLine(QuickEntry.Text, API.Limits.MaxTaskTitleBytes);
        if (title.Length == 0 || c.NewForm().ListId is null)
        {
            return;
        }
        quickBusy = true;
        Apply();
        c.QuickAdd(title, error =>
        {
            quickBusy = false;
            if (error is null)
            {
                QuickEntry.Text = "";
            }
            Apply();
            QuickEntry.Focus(FocusState.Programmatic);
        });
    }

    // ------------------------------------------------------------------
    // The keys
    // ------------------------------------------------------------------

    // wireKeys: Ctrl+F and Ctrl+E the search box; the view's keys through
    // the controller (the search's rows here), never while the keyboard is
    // on a button of the bar or the sidebar (its Space and Return are its own).
    private void OnPagePreviewKeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Handled || controller is not { } c || XamlRoot is not { } root)
        {
            return;
        }
        var ctrl = IsDown(WinKey.Control);
        var shift = IsDown(WinKey.Shift);
        var alt = IsDown(WinKey.Menu) || IsDown(WinKey.LeftWindows) || IsDown(WinKey.RightWindows);
        if (ctrl && !shift && !alt && e.Key is WinKey.F or WinKey.E)
        {
            e.Handled = true;
            SearchFocusRequested?.Invoke(this, EventArgs.Empty);
            return;
        }
        var focused = FocusManager.GetFocusedElement(root);
        if (focused is ButtonBase || (focused is DependencyObject d && IsWithin(d, SidebarRows)))
        {
            return;
        }
        var inText = focused is TextBox or PasswordBox or RichEditBox or AutoSuggestBox;
        var press = Tsk.PressFromVirtualKey((int)e.Key, ctrl, shift, alt);
        if (e.KeyStatus.WasKeyDown && press.Special == Cal.Special.Delete)
        {
            return;
        }
        if (search.Length == 0)
        {
            var before = c.Selected;
            if (c.HandleKey(press, inText))
            {
                e.Handled = true;
                if (c.Selected != before)
                {
                    FocusList();
                }
            }
            return;
        }
        if (HandleSearchKey(press, inText))
        {
            e.Handled = true;
        }
    }

    // handleKey on the search's results: the same keys, through the source.
    private bool HandleSearchKey(Cal.Press press, bool inText)
    {
        var sel = searchSelected;
        if (Tsk.KeyFor(press, new Tsk.KeyContext(InTasks: true, InCalendar: true, InText: inText, Selected: sel is not null)) is not { } a)
        {
            return false;
        }
        switch (a)
        {
            case Tsk.KeyAction.SelectPrevious:
            case Tsk.KeyAction.SelectNext:
                searchSelected = Tsk.MoveSelection(Tsk.RowOrder(ShownSections()), sel, a == Tsk.KeyAction.SelectPrevious ? -1 : 1);
                MarkSelection();
                FocusList();
                return true;
            case Tsk.KeyAction.New:
                controller?.NewTask();
                return true;
            case Tsk.KeyAction.TasksView:
            case Tsk.KeyAction.Escape:
                return false;
        }
        if (FindRow(sel) is not { } r)
        {
            return false;
        }
        switch (a)
        {
            case Tsk.KeyAction.Toggle:
                Toggle(r.Task);
                break;
            case Tsk.KeyAction.Detail:
                OpenDetail(r.Id);
                break;
            case Tsk.KeyAction.Edit:
                Edit(r, Tsk.FieldLabel.Title);
                break;
            case Tsk.KeyAction.Due:
                Edit(r, Tsk.FieldLabel.Due);
                break;
            case Tsk.KeyAction.Delete:
                Remove(r);
                break;
            case Tsk.KeyAction.ShowInMail:
                ShowInMail(r);
                break;
        }
        return true;
    }

    private static bool IsWithin(DependencyObject element, DependencyObject ancestor)
    {
        for (var d = element; d is not null; d = Microsoft.UI.Xaml.Media.VisualTreeHelper.GetParent(d))
        {
            if (ReferenceEquals(d, ancestor))
            {
                return true;
            }
        }
        return false;
    }

    private static DependencyObject? FindById(DependencyObject root, string id)
    {
        if (root is UIElement u && AutomationProperties.GetAutomationId(u) == id)
        {
            return root;
        }
        var n = Microsoft.UI.Xaml.Media.VisualTreeHelper.GetChildrenCount(root);
        for (var i = 0; i < n; i++)
        {
            if (FindById(Microsoft.UI.Xaml.Media.VisualTreeHelper.GetChild(root, i), id) is { } found)
            {
                return found;
            }
        }
        return null;
    }

    private static Style StyleOf(string key) => (Style)Application.Current.Resources[key];

    private static bool IsDown(WinKey key) =>
        InputKeyboardSource.GetKeyStateForCurrentThread(key).HasFlag(CoreVirtualKeyStates.Down);
}
