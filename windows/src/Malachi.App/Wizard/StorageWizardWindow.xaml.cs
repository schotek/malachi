// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of omarchy/src/app/qml/StorageWizardWindow.qml and
// omarchy/gobridge/storage.go; GTK: ui/internal/accountwizard/storage.go
// over ui/data/ui/storage_wizard.blp. The flow, its calls, the texts and
// the certificate's trust are Core's StorageWizardController
// (ui/internal/storagectl); this window draws its State after every
// Changed and feeds the fields back.
//
// Windows (docs/windows-port.md §11.3): an owned modal window over the
// window it was opened from (ModalDialog), 560×560 effective pixels like
// the other assistants; its close button, Escape and Ctrl+W cancel it (the
// tracked window's CloseWindow), as Cancel does, and the controller drops
// every late answer from then on and cancels a browser sign-in it did not
// store. Back is the title bar's back button, Alt+Left and the mouse's
// back button. The Nextcloud sign-in page opens through the launcher, which
// takes https addresses only. Trust Certificate… asks the account wizard's
// "Trust This Certificate?" with the SHA-256 fingerprint on this window.
// Return in a field runs the page's button. Nothing here logs a field: the
// password goes from its box to the controller only.

using System;
using System.Collections.Generic;
using System.Linq;
using Malachi.App.Shell;
using Malachi.Core.Api;
using Malachi.Core.Controllers;
using Malachi.Core.I18n;
using Malachi.Core.Presentation;
using Malachi.Core.WebStorage;
using Microsoft.Extensions.Logging;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using VirtualKey = Windows.System.VirtualKey;

namespace Malachi.App.Wizard;

/// <summary>The Add Web Storage window (and its edit mode).</summary>
[System.Diagnostics.CodeAnalysis.SuppressMessage("Design", "CA1001", Justification = "The controller is closed with the window (Closed).")]
public sealed partial class StorageWizardWindow : Window
{
    /// <summary>The window's width.</summary>
    public const int ContentWidth = 560;

    /// <summary>The window's height.</summary>
    public const int ContentHeight = 560;

    private readonly AppState state;
    private readonly StorageWizardController wizard;
    private readonly Action<AccountId, AccountConfig>? done;
    private readonly ILogger logger;
    private readonly ModalDialog modal;

    // The folders and crumbs as shown now.
    private IReadOnlyList<StorageFolderItem> shownFolders = [];
    private IReadOnlyList<StorageCrumb> shownCrumbs = [];

    // The widgets are being set from the controller: their events are not the user's.
    private bool applying;

    // The page last drawn: a new page takes the keyboard.
    private StorageWizardPage? lastPage;

    private StorageWizardWindow(AppState state, Account? editing, Action<AccountId, AccountConfig>? done)
    {
        this.state = state;
        this.done = done;
        logger = state.Logs.CreateLogger<StorageWizardWindow>();
        InitializeComponent();
        wizard = new StorageWizardController(state.Client, editing, logger: state.Logs.CreateLogger<StorageWizardController>());

        var title = wizard.State().Title;
        Title = title;
        ExtendsContentIntoTitleBar = true;
        SetTitleBar(Header);
        Header.Title = title;
        // The window keeps the assistant's name (Alt+Tab, UIA) after the
        // title bar names it (AccountWizardWindow).
        Header.Loaded += (_, _) => Title = title;
        var icon = System.IO.Path.Combine(AppContext.BaseDirectory, "Assets", "Malachi.ico");
        if (System.IO.File.Exists(icon))
        {
            AppWindow.SetIcon(icon);
        }
        Tracked = state.Windows.Track(this, WindowKind.Wizard, Root, ToastsHost);
        modal = new ModalDialog(this);
        Build(wizard.State().Texts);
        ModalDialog.AddBackKeys(Root, wizard.Back);

        wizard.Changed += (_, _) => Render();
        wizard.OpenUrlRequested += (_, url) => OpenSignInPage(url);
        // The account assistant's "Trust This Certificate?" on this window.
        wizard.ConfirmTrust = p => state.Alerts.ConfirmTrustCertificateAsync(this, p.Heading, p.Body, p.Details, p.ConfirmLabel);
        wizard.Done += (_, saved) =>
        {
            try
            {
                done?.Invoke(saved.Id, saved.Config);
            }
            finally
            {
                Close();
            }
        };
        Closed += (_, _) =>
        {
            wizard.Close();
            if (modal.ReturnToOwner() is { } activated)
            {
                LogReturned(logger, activated);
            }
        };
        Render();
    }

    /// <summary>The window as the shell tracks it.</summary>
    public TrackedWindow Tracked { get; }

    /// <summary>
    /// Opens the assistant over <paramref name="owner"/> (the main window
    /// when null or hidden, shown first). <paramref name="editing"/> changes
    /// an existing web storage account. <paramref name="done"/> runs after
    /// account.add or account.update succeeded, before the window closes.
    /// Null when there is no window to open it over.
    /// </summary>
    public static StorageWizardWindow? Show(
        AppState state,
        Window? owner,
        Account? editing = null,
        Action<AccountId, AccountConfig>? done = null)
    {
        ArgumentNullException.ThrowIfNull(state);
        if (owner is null || !owner.AppWindow.IsVisible)
        {
            state.ShowMainWindow();
            owner = state.MainWindow;
        }
        if (owner is null || state.IsStopping)
        {
            return null;
        }
        var w = new StorageWizardWindow(state, editing, done);
        w.wizard.Start();
        w.modal.Present(owner, ContentWidth, ContentHeight);
        LogPresented(w.logger, editing is not null);
        return w;
    }

    // The texts that never change.
    private void Build(StorageStrings t)
    {
        Label(ServerRow, ServerBox, t.ServerLabel);
        ServerRow.Description = t.ServerHint;
        ServerBox.PlaceholderText = StorageText.ServerPlaceholder;
        BrowserButton.Content = t.SignInWithBrowser;
        CancelSignInButton.Content = t.Cancel;
        BrowserHintText.Text = t.SignInHint;
        UseAppPasswordLink.Content = t.UseAppPassword;
        AppPasswordHintText.Text = t.AppPasswordHint;
        Label(UsernameRow, UsernameBox, t.UsernameLabel);
        UseBrowserLink.Content = t.UseBrowser;
        Label(NameRow, NameBox, t.NameLabel);
        TrustButton.Content = t.TrustCertificate;
        AutomationProperties.SetName(Crumbs, t.Root);
        ToolTipService.SetToolTip(UpButton, t.Up);
        AutomationProperties.SetName(UpButton, t.Up);
        NewFolderButton.Content = t.NewFolder;
        NewFolderTitleText.Text = t.NewFolderTitle;
        NewFolderBox.Header = t.NewFolderName;
        CreateButton.Content = t.Create;
        AutomationProperties.SetName(FolderList, t.FolderTitle);
        SignInAgainLink.Content = t.SignInAgain;
        PinnedText.Text = t.CertificatePinned;
    }

    private static void Label(CommunityToolkit.WinUI.Controls.SettingsCard row, Control field, string label)
    {
        row.Header = label;
        AutomationProperties.SetName(field, label);
    }

    // Everything the window shows, from the controller's State.
    private void Render()
    {
        if (wizard.IsClosed)
        {
            return;
        }
        var s = wizard.State();
        applying = true;
        try
        {
            Header.IsBackButtonVisible = s.CanGoBack;
            PageTitleText.Text = s.PageTitle;
            SubtitleText.Text = s.Page == StorageWizardPage.Server ? "" : s.Product.Length > 0 ? s.Product + " · " + s.Host : s.Host;
            SubtitleText.Visibility = SubtitleText.Text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;

            ErrorBar.Message = s.Error;
            ErrorBar.IsOpen = s.Error.Length > 0 || s.OffersTrust;
            TrustButton.Visibility = s.OffersTrust ? Visibility.Visible : Visibility.Collapsed;
            PinnedText.Visibility = s.Pinned ? Visibility.Visible : Visibility.Collapsed;

            ServerPanel.Visibility = Vis(s.Page == StorageWizardPage.Server);
            SignInPanel.Visibility = Vis(s.Page == StorageWizardPage.SignIn);
            FolderPanel.Visibility = Vis(s.Page == StorageWizardPage.Folder);

            RenderServer(s);
            RenderSignIn(s);
            RenderFolder(s);

            var busy = s.Busy;
            ProgressText.Text = s.Progress;
            ProgressSpinner.IsActive = busy;
            ProgressSpinner.Visibility = Vis(busy);
            (PrimaryButton.Content, PrimaryButton.IsEnabled) = s.Page switch
            {
                StorageWizardPage.Server => ((object)s.Texts.Next, s.CanDetect),
                StorageWizardPage.SignIn => (s.Texts.Continue, s.CanContinue),
                _ => (s.UseLabel, s.CanUseFolder),
            };
            // The browser sign-in moves on by itself once it is done.
            PrimaryButton.Visibility = Vis(!(s.Page == StorageWizardPage.SignIn && s.BrowserSignIn));
        }
        finally
        {
            applying = false;
        }
        if (s.Page != lastPage)
        {
            lastPage = s.Page;
            DispatcherQueue.TryEnqueue(() => FocusPage(s.Page));
        }
    }

    private static Visibility Vis(bool on) => on ? Visibility.Visible : Visibility.Collapsed;

    private void RenderServer(StorageWizardState s)
    {
        if (ServerBox.Text != s.Server && ServerBox.FocusState == FocusState.Unfocused)
        {
            ServerBox.Text = s.Server;
        }
        ServerBox.IsEnabled = !s.Busy && !s.Editing;
        ServerProblemText.Text = s.ServerProblem;
        ServerProblemText.Visibility = Vis(s.ServerProblem.Length > 0);
        WizardRows.SetError(Root, ServerRow, s.ErrorField == StorageField.Server);
    }

    private void RenderSignIn(StorageWizardState s)
    {
        BrowserPanel.Visibility = Vis(s.BrowserSignIn);
        ManualPanel.Visibility = Vis(s.Manual);
        BrowserButton.IsEnabled = !s.Busy;
        CancelSignInButton.Visibility = Vis(s.Waiting);
        SignedInAsText.Text = s.SignedInAs;
        SignedInAsText.Visibility = Vis(s.SignedInAs.Length > 0);
        UseAppPasswordLink.IsEnabled = s.LoginFlow;
        UseBrowserLink.Visibility = Vis(s.LoginFlow);
        AppPasswordHintText.Visibility = Vis(s.Provider == StorageProvider.Nextcloud);
        Label(PasswordRow, PasswordField, s.PasswordLabel);
        PasswordField.PlaceholderText = s.PasswordPlaceholder;
        if (UsernameBox.Text != s.Username && UsernameBox.FocusState == FocusState.Unfocused)
        {
            UsernameBox.Text = s.Username;
        }
        if (!s.HasPassword && PasswordField.Password.Length > 0)
        {
            PasswordField.Password = "";
        }
        if (NameBox.Text != s.Name && NameBox.FocusState == FocusState.Unfocused)
        {
            NameBox.Text = s.Name;
        }
        NameBox.PlaceholderText = s.NamePlaceholder;
        UsernameBox.IsEnabled = PasswordField.IsEnabled = !s.Busy;
        WizardRows.SetError(Root, UsernameRow, s.ErrorField == StorageField.Username);
        WizardRows.SetError(Root, PasswordRow, s.ErrorField == StorageField.Password);
    }

    private void RenderFolder(StorageWizardState s)
    {
        if (!s.Crumbs.SequenceEqual(shownCrumbs))
        {
            shownCrumbs = s.Crumbs;
            // A string item is shown by a TextBlock's Text, never parsed.
            Crumbs.ItemsSource = s.Crumbs.Select(c => c.Name).ToList();
        }
        Crumbs.IsEnabled = !s.Busy;
        UpButton.IsEnabled = s.CanUp;
        NewFolderButton.IsEnabled = s.Listed && !s.Busy;
        if (!s.Folders.SequenceEqual(shownFolders))
        {
            shownFolders = s.Folders;
            FolderList.Items.Clear();
            foreach (var f in s.Folders)
            {
                FolderList.Items.Add(new ListViewItem
                {
                    Content = new TextBlock { Text = f.Name, TextTrimming = TextTrimming.CharacterEllipsis },
                    Tag = f.Path,
                });
            }
        }
        FolderList.IsEnabled = !s.Busy;
        FolderList.Visibility = Vis(s.Folders.Count > 0);
        EmptyText.Text = s.Empty;
        EmptyText.Visibility = Vis(s.Empty.Length > 0);
        TruncatedText.Text = s.Truncated;
        TruncatedText.Visibility = Vis(s.Truncated.Length > 0);
        SuggestButton.Content = s.Suggest;
        SuggestButton.Visibility = Vis(s.Suggest.Length > 0);
        SuggestButton.IsEnabled = !s.Busy;
        FolderNoteText.Text = s.FolderNote;
        FolderNoteText.Visibility = Vis(s.FolderNote.Length > 0);
        SignInAgainLink.Visibility = Vis(s.Editing);
        SignInAgainLink.IsEnabled = s.CanSignInAgain;
        if (NewFolderBox.Text != s.NewFolderName && NewFolderBox.FocusState == FocusState.Unfocused)
        {
            NewFolderBox.Text = s.NewFolderName;
        }
        var problem = s.NewFolderProblem.Length > 0 ? s.NewFolderProblem
            : s.ErrorField == StorageField.NewFolder ? s.Error : "";
        NewFolderProblemText.Text = problem;
        NewFolderProblemText.Visibility = Vis(problem.Length > 0);
        CreateButton.IsEnabled = s.CanCreateFolder;
    }

    // A new page: the keyboard to its first field.
    private void FocusPage(StorageWizardPage page)
    {
        if (wizard.IsClosed)
        {
            return;
        }
        var s = wizard.State();
        Control target = page switch
        {
            StorageWizardPage.Server => ServerBox,
            StorageWizardPage.SignIn => s.BrowserSignIn ? BrowserButton : (Control)UsernameBox,
            _ => s.Folders.Count > 0 ? FolderList : (Control)NewFolderButton,
        };
        target.Focus(FocusState.Programmatic);
    }

    // The Nextcloud sign-in page in the browser; the launcher refuses an
    // address that is not https (a loopback http server signs in with an
    // app password).
    private async void OpenSignInPage(string url)
    {
        try
        {
            await state.Launcher.OpenUrlAsync(url, WindowPresenter.Handle(this));
        }
        catch (Exception e) when (e is ArgumentException or InvalidOperationException or System.ComponentModel.Win32Exception)
        {
            var detail = e is ArgumentException ? "not an https address" : e.Message; // Windows-only string (the technical detail, as in GTK)
            // TRANSLATORS: %s is a technical error message.
            ToastsHost.Show(L10n.T("The link could not be opened: %s", detail));
            wizard.CancelSignIn();
        }
    }

    private void OnServerChanged(object sender, TextChangedEventArgs e)
    {
        if (!applying)
        {
            wizard.SetServer(ServerBox.Text);
        }
    }

    private void OnCredentialsChanged(object sender, TextChangedEventArgs e)
    {
        if (!applying)
        {
            wizard.SetCredentials(UsernameBox.Text, PasswordField.Password);
        }
    }

    private void OnPasswordChanged(object sender, RoutedEventArgs e)
    {
        if (!applying)
        {
            wizard.SetCredentials(UsernameBox.Text, PasswordField.Password);
        }
    }

    private void OnNameChanged(object sender, TextChangedEventArgs e)
    {
        if (!applying)
        {
            wizard.SetName(NameBox.Text);
        }
    }

    private void OnNewFolderChanged(object sender, TextChangedEventArgs e)
    {
        if (!applying)
        {
            wizard.SetNewFolderName(NewFolderBox.Text);
        }
    }

    // Return in a field: the page's button.
    private void OnFieldKeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Key != VirtualKey.Enter)
        {
            return;
        }
        e.Handled = true;
        wizard.Next();
    }

    private void OnNewFolderKeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Key != VirtualKey.Enter)
        {
            return;
        }
        e.Handled = true;
        CreateFolder();
    }

    private void OnNewFolderOpened(object sender, object e)
    {
        NewFolderBox.Focus(FocusState.Programmatic);
        NewFolderBox.SelectAll();
    }

    private void OnCreateClick(object sender, RoutedEventArgs e) => CreateFolder();

    // Create: the flyout closes once the name was accepted; a refused name
    // keeps it open with the problem under the field.
    private void CreateFolder()
    {
        wizard.SetNewFolderName(NewFolderBox.Text);
        var accepted = wizard.State().CanCreateFolder;
        wizard.CreateFolder();
        if (accepted)
        {
            NewFolderFlyout.Hide();
        }
    }

    private void OnBackRequested(TitleBar sender, object args) => wizard.Back();

    private void OnTrustClick(object sender, RoutedEventArgs e) => wizard.Trust();

    private void OnBrowserClick(object sender, RoutedEventArgs e) => wizard.SignInWithBrowser();

    private void OnCancelSignInClick(object sender, RoutedEventArgs e) => wizard.CancelSignIn();

    private void OnUseAppPasswordClick(object sender, RoutedEventArgs e) => wizard.SetManual(true);

    private void OnUseBrowserClick(object sender, RoutedEventArgs e) => wizard.SetManual(false);

    private void OnUpClick(object sender, RoutedEventArgs e) => wizard.Up();

    private void OnSuggestClick(object sender, RoutedEventArgs e) => wizard.CreateSuggested();

    private void OnSignInAgainClick(object sender, RoutedEventArgs e) => wizard.SignInAgain();

    private void OnPrimaryClick(object sender, RoutedEventArgs e) => wizard.Next();

    private void OnCancelClick(object sender, RoutedEventArgs e) => Close();

    private void OnCrumbClicked(BreadcrumbBar sender, BreadcrumbBarItemClickedEventArgs args)
    {
        if (args.Index >= 0 && args.Index < shownCrumbs.Count)
        {
            wizard.Open(shownCrumbs[args.Index].Path);
        }
    }

    private void OnFolderClick(object sender, ItemClickEventArgs e)
    {
        if (e.ClickedItem is ListViewItem { Tag: string path })
        {
            wizard.Open(path);
        }
        else if (e.ClickedItem is TextBlock tb && FolderList.Items.OfType<ListViewItem>().FirstOrDefault(i => ReferenceEquals(i.Content, tb)) is { Tag: string p })
        {
            wizard.Open(p);
        }
    }

    [LoggerMessage(Level = LogLevel.Information, Message = "Add Web Storage opened, edit {Editing}")]
    private static partial void LogPresented(ILogger logger, bool editing);

    [LoggerMessage(Level = LogLevel.Debug, Message = "Add Web Storage closed, its owner enabled, activated {Activated}")]
    private static partial void LogReturned(ILogger logger, bool activated);
}
