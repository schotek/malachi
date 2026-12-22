// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiMail/Preferences/AccountsPaneViewController.swift
// and IntegrationsPaneViewController.swift (the view side they share: the
// cells' callbacks, the table's drag and drop, moveSelected),
// AccountRowCell.swift (toggled, the buttons) and AccountsTableView.swift
// (mouseDownOnHandle, the ⌥⌘ keys); GTK: ui/internal/window/accounts_page.go
// (accountList, the row's handlers, editAccount, signInAccount,
// presentEdit, removeAccount) and accounts_reorder.go (addRowReorder: the
// handle's drag, the drop, the Ctrl+Up / Ctrl+Down shortcuts). The list of
// accounts of one page of the preferences, Accounts or Integrations: the
// page's logic is Core's AccountsPageController (its Page decides which
// accounts); this renders its rows with KeyedListSync's view overload,
// re-selects by key after every apply, and hands the clicks, the switch,
// the drags and the keys back (docs/windows-port.md §7.5). The page
// around it keeps its header and its add buttons.
//
// Windows: a click selects the row and Enabled is the switch alone (M21),
// because Ctrl+Up and Ctrl+Down move the selected row; the keys act only
// while the list has the focus, as GTK's row shortcuts and the macOS
// table's keys do: the list's PreviewKeyDown asks first (a ListView moves
// its focus with them before any accelerator sees them, measured), the
// window's MoveUp and MoveDown commands take them elsewhere in the list. A
// row is dragged by its handle only (DragItemsStarting refuses any other
// press), with the ListView's own insertion gap; foreign data dropped on
// the list is not a reorder and does nothing, and neither is a row of the
// other page's list (each page has its own ListView, which reorders only
// its own items). While a row is dragged the list takes it out of its
// collection and puts it back: the deselection that makes is the list's,
// not the user's, and never reaches the controller (docs/windows-port.md
// §7.5). The list follows the daemon's notify.accountsChanged and
// notify.syncState while the window is open (AccountsPageController),
// because the main window stays usable beside it.
//
// Edit opens what the row's kind has (Integrations.Row.Editor): the mail
// account wizard, a Jira account's settings (where its token is replaced
// too, jira_editors.go editJiraAccount), or for a CalDAV account the
// Calendar page of the Preferences, which has its server, password,
// certificate and calendars (integrations_page.go showCalendarPage), or for
// an AI provider account its dialog (AiAccountWindow; ai_editors.go
// editAIAccount), which its Sign In opens on Replace Key… while the provider
// refuses the key. The page around the list gives an AI provider account's
// row its usage line (SetUsage) and says whether rows of its own stand
// beside the list (OtherRowsShown: the Integrations page's local rows), so
// that the empty row shows only while there is no row at all.

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Linq;
using Malachi.App.Shell;
using Malachi.App.Wizard;
using Malachi.Core.Api;
using Malachi.Core.Controllers.Infrastructure;
using Malachi.Core.Presentation;
using Microsoft.Extensions.Logging;
using Microsoft.UI.Input;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Windows.ApplicationModel.DataTransfer;
using Integrations = Malachi.Core.Model.Integrations;
using VirtualKey = Windows.System.VirtualKey;

namespace Malachi.App.Preferences;

/// <summary>The account rows of one page of the preferences (Accounts or Integrations).</summary>
public sealed partial class AccountListSection : UserControl
{
    private readonly AppState state;
    private readonly Window window;
    private readonly ILogger logger;

    // The list is being made to show the controller's rows: its selection
    // changes are not the user's.
    private bool syncing;

    // A switch is being put back to the row's state.
    private bool reverting;

    // The last press in the list was on a row's drag handle.
    private bool pressedOnHandle;

    // The row being dragged (from DragItemsStarting to DragItemsCompleted).
    private AccountRowView? dragged;

    // The daemon's notifications the list follows.
    private readonly List<IDisposable> subscriptions = [];

    // The usage line of each AI provider account's row, as the page gave it.
    private readonly Dictionary<AccountId, string> usage = [];

    // The page shows rows of its own beside the list.
    private bool otherRows;

    /// <summary>
    /// The list of <paramref name="page"/>'s accounts in the preferences
    /// window <paramref name="window"/>: <paramref name="listId"/> and
    /// <paramref name="listName"/> are the list's AutomationId and name, the
    /// empty row says <paramref name="emptyTitle"/> over
    /// <paramref name="emptySubtitle"/> and is found as <paramref name="emptyId"/>.
    /// </summary>
    internal AccountListSection(
        AppState state,
        Window window,
        IToasts toasts,
        Integrations.Page page,
        string listId,
        string listName,
        string emptyTitle,
        string emptySubtitle,
        string emptyId)
    {
        this.state = state;
        this.window = window;
        logger = state.Logs.CreateLogger<AccountListSection>();
        Controller = new AccountsPageController(state.Client, state.Logs.CreateLogger<AccountsPageController>(), page: page);
        InitializeComponent();
        AutomationProperties.SetAutomationId(AccountList, listId);
        AutomationProperties.SetName(AccountList, listName);
        EmptyRow.Header = emptyTitle;
        EmptyRow.Description = emptySubtitle;
        AutomationProperties.SetAutomationId(EmptyRow, emptyId);
        Controller.RowsChanged += (_, rows) => Apply(rows);
        Controller.ToastRequested += (_, text) => toasts.Show(text);
        Controller.FocusRequested += (_, id) => FocusRow(id);
        Controller.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName == nameof(AccountsPageController.IsEnabled))
            {
                Apply(Controller.Rows);
            }
            else if (e.PropertyName == nameof(AccountsPageController.IsEmpty))
            {
                UpdateEmptyRow();
            }
        };
        AccountList.AddHandler(PointerPressedEvent, new PointerEventHandler(OnListPointerPressed), handledEventsToo: true);
        // A ListView takes Ctrl+Up and Ctrl+Down for moving its focus before
        // the window's accelerators see them (measured): the list asks first.
        AccountList.PreviewKeyDown += OnListPreviewKeyDown;
        subscriptions.Add(state.Notifications.AddAccountsChanged(Controller.HandleAccountsChanged));
        subscriptions.Add(state.Notifications.AddSyncState(Controller.HandleSyncState));
        Controller.Load();
        UpdateEmptyRow();
    }

    /// <summary>The list's logic.</summary>
    public AccountsPageController Controller { get; }

    /// <summary>The rows the list shows.</summary>
    public ObservableCollection<AccountRowView> Rows { get; } = [];

    /// <summary>
    /// Whether Ctrl+Up and Ctrl+Down move a row now: a row is selected and
    /// the list has the keyboard focus (GTK's shortcuts are the row's).
    /// </summary>
    public bool CanMove => Controller.SelectedId is not null && Controller.IsEnabled && ListHasFocus();

    /// <summary>Moves the selected row by <paramref name="delta"/> (Ctrl+Up, Ctrl+Down).</summary>
    public void MoveSelected(int delta) => Controller.MoveSelected(delta);

    /// <summary>
    /// The page shows rows of its own beside the list (the Integrations
    /// page's local rows): the empty row shows only while neither has one.
    /// </summary>
    internal bool OtherRowsShown
    {
        get => otherRows;
        set
        {
            otherRows = value;
            UpdateEmptyRow();
        }
    }

    /// <summary>The line after the subtitle of account <paramref name="id"/>'s row ("" for none).</summary>
    internal void SetUsage(AccountId id, string line)
    {
        if (usage.TryGetValue(id, out var shown) && shown == line)
        {
            return;
        }
        usage[id] = line;
        if (Rows.FirstOrDefault(v => v.Id == id) is { } view && Controller.Rows.FirstOrDefault(r => r.Id == id) is { } row)
        {
            view.Update(row, Controller.IsEnabled, line);
        }
    }

    /// <summary>The window closed: the list's calls and notifications are dropped.</summary>
    public void Close()
    {
        foreach (var s in subscriptions)
        {
            s.Dispose();
        }
        subscriptions.Clear();
        Controller.Close();
    }

    private void Apply(IReadOnlyList<AccountRow> rows)
    {
        syncing = true;
        try
        {
            var group = Controller.IsEnabled;
            KeyedListSync.Apply(
                Rows, rows, r => r.Id, v => v.Id,
                r => new AccountRowView(r, group, UsageOf(r.Id)),
                (v, r) => v.Update(r, group, UsageOf(r.Id)));
            // The key is the truth: a moved row may have lost its selection.
            var selected = Controller.SelectedId is { } id ? Rows.FirstOrDefault(v => v.Id == id) : null;
            if (!ReferenceEquals(AccountList.SelectedItem, selected))
            {
                AccountList.SelectedItem = selected;
            }
        }
        finally
        {
            syncing = false;
        }
    }

    private string UsageOf(AccountId id) => usage.TryGetValue(id, out var line) ? line : "";

    private void UpdateEmptyRow() =>
        EmptyRow.Visibility = Controller.IsEmpty && !otherRows ? Visibility.Visible : Visibility.Collapsed;

    // The moved row takes the focus again (accounts_reorder.go: holding
    // Ctrl+Down keeps walking it down), once the list has laid it out.
    private void FocusRow(AccountId id) => DispatcherQueue.TryEnqueue(() =>
    {
        if (Rows.FirstOrDefault(v => v.Id == id) is { } row && AccountList.ContainerFromItem(row) is ListViewItem item)
        {
            item.Focus(FocusState.Keyboard);
        }
    });

    private bool ListHasFocus()
    {
        if (XamlRoot is null)
        {
            return false;
        }
        for (var e = FocusManager.GetFocusedElement(XamlRoot) as DependencyObject; e is not null; e = VisualTreeHelper.GetParent(e))
        {
            if (ReferenceEquals(e, AccountList))
            {
                return true;
            }
        }
        return false;
    }

    private void OnSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        // A drag moves its row out of the collection and back in.
        if (syncing || (dragged is not null && e.AddedItems.Count == 0))
        {
            return;
        }
        Controller.Select((AccountList.SelectedItem as AccountRowView)?.Id);
    }

    // The switch pauses or resumes the row's account.
    //
    // Toggled also comes when the list gives a recycled container another
    // row (a move, a drag, an account added or removed): x:Bind sets the
    // switch's IsOn before the template's DataContext follows, so the flip
    // names the container's former account (measured: Ctrl+Down on one
    // account turned a paused one on, as it did on the Rules page). The flip
    // is judged once the container has settled, and only one that disagrees
    // with its row's account is the user's.
    private void OnRowToggled(object sender, RoutedEventArgs e)
    {
        if (reverting || Controller.IsClosed || sender is not ToggleSwitch toggle)
        {
            return;
        }
        DispatcherQueue.TryEnqueue(() => Toggled(toggle));
    }

    private void Toggled(ToggleSwitch toggle)
    {
        if (reverting || Controller.IsClosed || toggle.DataContext is not AccountRowView row || row.Applying || toggle.IsOn == row.IsOn)
        {
            return;
        }
        Controller.SetEnabled(row.Id, toggle.IsOn);
        // The page shows the switch as asked while the call runs; a flip it
        // refused goes back.
        if (toggle.IsOn != row.IsOn)
        {
            reverting = true;
            toggle.IsOn = row.IsOn;
            reverting = false;
        }
    }

    // accounts_page.go signInAccount: the wizard's browser sign-in; an AI
    // provider account's dialog on Replace Key… (its key was refused).
    private void OnSignInClick(object sender, RoutedEventArgs e)
    {
        if (RowAccount(sender) is not { } account)
        {
            return;
        }
        if (account.Config.ProtocolKind == AccountKind.Ai)
        {
            EditAiAccount(account, replaceKey: true);
            return;
        }
        AccountWizardWindow.Show(state, window, account, signIn: true, done: (_, config) => Controller.AccountSaved(config));
    }

    /// <summary>
    /// ai_editors.go editAIAccount: the dialog of AI provider account
    /// <paramref name="account"/> over this window, on Replace Key… for
    /// <paramref name="replaceKey"/>; the page reloads once it saved and names it.
    /// </summary>
    internal void EditAiAccount(Account account, bool replaceKey) =>
        AiAccountWindow.Show(state, window, account.Config.Ai?.Provider ?? AiProvider.OpenAiCompatible, account, replaceKey,
            done: (_, config) => Controller.AccountSaved(AiNamed(config)));

    /// <summary>
    /// An AI provider account's configuration as the toasts name it: it has
    /// no address, so its name, else its provider's (macOS addAIAccount).
    /// </summary>
    internal static AccountConfig AiNamed(AccountConfig config) =>
        config with
        {
            Email = config.Name.Length > 0
                ? config.Name
                : Malachi.Core.Assistants.Assistant.ProviderName(config.Ai?.Provider ?? AiProvider.OpenAiCompatible),
        };

    // accounts_page.go editAccount / presentEdit: what edits the row's kind,
    // over this window; once it saved, the page reloads and says so.
    private void OnEditClick(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is not AccountRowView row || Controller.Account(row.Id) is not { } account)
        {
            return;
        }
        switch (row.Editor)
        {
            case Integrations.Editor.Jira:
                JiraAccountWindow.Show(state, window, account, done: (_, config) => Controller.AccountSaved(config));
                break;
            case Integrations.Editor.CalendarPage:
                (window as PreferencesWindow)?.ShowCalendar();
                break;
            case Integrations.Editor.MailWizard:
                AccountWizardWindow.Show(state, window, account, done: (_, config) => Controller.AccountSaved(config));
                break;
            case Integrations.Editor.Ai:
                EditAiAccount(account, replaceKey: false);
                break;
            case Integrations.Editor.Eway:
                // macOS editAccount .eway: an account without an address
                // (docs/eway.md D2) is named by its name in the toast.
                EwayWizardWindow.Show(state, window, account, done: (_, config) =>
                    Controller.AccountSaved(config.Email.Length > 0 ? config : config with { Email = config.Name }));
                break;
            case Integrations.Editor.Storage:
                // The web storage assistant in its edit mode; the account
                // has no address, the toast names it by its name.
                StorageWizardWindow.Show(state, window, account, done: (_, config) =>
                    Controller.AccountSaved(config.Email.Length > 0 ? config : config with { Email = config.Name }));
                break;
            case Integrations.Editor.None:
            default:
                break;
        }
    }

    private Account? RowAccount(object sender) =>
        (sender as FrameworkElement)?.DataContext is AccountRowView row ? Controller.Account(row.Id) : null;

    private void OnRemoveClick(object sender, RoutedEventArgs e)
    {
        if ((sender as FrameworkElement)?.DataContext is not AccountRowView row)
        {
            return;
        }
        Controller.Remove(row.Id, async p =>
            await state.Alerts.ConfirmDestructiveExtraAsync(window, p.Heading, p.Body, p.ConfirmLabel, p.ExtraLabel, p.ExtraDefault));
    }

    // Ctrl+Up and Ctrl+Down on the list (accounts_reorder.go's row
    // shortcuts): the selected row moves; at an end of the list the key
    // goes on to the list, as GTK's shortcut does not swallow it there.
    private void OnListPreviewKeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Key is not (VirtualKey.Up or VirtualKey.Down) || !IsOnlyControlDown())
        {
            return;
        }
        if (Controller.IsEnabled && Controller.MoveSelected(e.Key == VirtualKey.Up ? -1 : 1))
        {
            e.Handled = true;
        }
    }

    private static bool IsOnlyControlDown()
    {
        static bool Down(VirtualKey key) =>
            InputKeyboardSource.GetKeyStateForCurrentThread(key).HasFlag(Windows.UI.Core.CoreVirtualKeyStates.Down);
        return Down(VirtualKey.Control) && !Down(VirtualKey.Shift) && !Down(VirtualKey.Menu) && !Down(VirtualKey.LeftWindows) && !Down(VirtualKey.RightWindows);
    }

    // Where a press in the list landed: a drag may start only from a
    // row's handle (the GTK drag source's onHandle).
    private void OnListPointerPressed(object sender, PointerRoutedEventArgs e)
    {
        pressedOnHandle = false;
        for (var d = e.OriginalSource as DependencyObject; d is not null && d is not ListViewItem; d = VisualTreeHelper.GetParent(d))
        {
            if (d is FrameworkElement { Tag: "DragHandle" })
            {
                pressedOnHandle = true;
                return;
            }
        }
    }

    private void OnDragItemsStarting(object sender, DragItemsStartingEventArgs e)
    {
        var row = e.Items.Count == 1 ? e.Items[0] as AccountRowView : null;
        if (!pressedOnHandle || row is null || !row.IsInteractive)
        {
            e.Cancel = true;
            return;
        }
        dragged = row;
        e.Data.RequestedOperation = DataPackageOperation.Move;
    }

    // The list moved the row in its collection; the controller saves the
    // order (or puts the rows back when it cannot).
    private void OnDragItemsCompleted(ListViewBase sender, DragItemsCompletedEventArgs args)
    {
        var row = dragged;
        dragged = null;
        pressedOnHandle = false;
        if (row is null || args.DropResult != DataPackageOperation.Move)
        {
            return;
        }
        var to = Rows.IndexOf(row);
        if (to >= 0 && !Controller.MoveTo(row.Id, to))
        {
            LogReorderRefused(logger);
        }
    }

    [LoggerMessage(Level = LogLevel.Debug, Message = "a dragged account row was not moved")]
    private static partial void LogReorderRefused(ILogger logger);
}
