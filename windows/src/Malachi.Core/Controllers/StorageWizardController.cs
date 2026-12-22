// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/storagectl/controller.go (Page, Field, TrustRequest,
// State, Controller, NewController and every method, detectTimeout …
// saveTimeout as StorageTimeouts, product, validPath, openable); macOS:
// macos/Sources/MalachiCore/Controllers/StorageWizardController.swift.
// Its texts and paths are ui/internal/storagectl text.go and folder.go
// (Malachi.Core.WebStorage).
//
// Go's callbacks are events: OnChange is Changed, OnOpenURL
// OpenUrlRequested, OnDone Done; OnConfirmTrust is ConfirmTrust as in
// CalDAVWizardController, a question that answers a TrustPrompt. Every call
// goes through the controller's ControllerScope with Go's op counter
// (Go's run): a reply that arrives after the assistant closed or after
// anything else started is dropped. storage.loginCancel goes out even when
// the window closes (PerformPastClose), as Go's goroutine does.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using Malachi.Core.Api;
using Malachi.Core.Boards;
using Malachi.Core.Compose;
using Malachi.Core.Controllers.Infrastructure;
using Malachi.Core.I18n;
using Malachi.Core.Text;
using Malachi.Core.Transport;
using Malachi.Core.WebStorage;
using Malachi.Core.Wizard;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace Malachi.Core.Controllers;

/// <summary>storagectl.Page: a page of the assistant.</summary>
public enum StorageWizardPage
{
    /// <summary>PageServer: the address (storage.detect).</summary>
    Server,

    /// <summary>PageSignIn: the browser sign-in or the user name and password.</summary>
    SignIn,

    /// <summary>PageFolder: the folder browser (storage.browse, storage.createFolder).</summary>
    Folder,
}

/// <summary>storagectl.State: everything the window shows, read again after each <see cref="StorageWizardController.Changed"/>.</summary>
public sealed record StorageWizardState
{
    /// <summary>The assistant edits an existing account.</summary>
    public bool Editing { get; init; }

    /// <summary>The visible page.</summary>
    public StorageWizardPage Page { get; init; }

    /// <summary>Back is offered.</summary>
    public bool CanGoBack { get; init; }

    /// <summary>The window's title.</summary>
    public string Title { get; init; } = "";

    /// <summary>The visible page's heading.</summary>
    public string PageTitle { get; init; } = "";

    /// <summary>The progress text of a running call; "" when none runs.</summary>
    public string Progress { get; init; } = "";

    /// <summary>A call runs: the buttons are off.</summary>
    public bool Busy { get; init; }

    /// <summary>The banner of the visible page; "" for none.</summary>
    public string Error { get; init; } = "";

    /// <summary>The field the error belongs to.</summary>
    public StorageField ErrorField { get; init; }

    /// <summary>Trust Certificate… is offered with the error.</summary>
    public bool OffersTrust { get; init; }

    /// <summary>A certificate is pinned (StorageStrings.CertificatePinned).</summary>
    public bool Pinned { get; init; }

    /// <summary>The server field as typed.</summary>
    public string Server { get; init; } = "";

    /// <summary>The text under the server field ("" for none).</summary>
    public string ServerProblem { get; init; } = "";

    /// <summary>Next on the server page is on.</summary>
    public bool CanDetect { get; init; }

    /// <summary>The kind of server found; null before storage.detect.</summary>
    public StorageProvider? Provider { get; init; }

    /// <summary>The normalised address the daemon found.</summary>
    public string ServerUrl { get; init; } = "";

    /// <summary>The server's host.</summary>
    public string Host { get; init; } = "";

    /// <summary>"Nextcloud 30.0.2", cleaned; "" when unknown.</summary>
    public string Product { get; init; } = "";

    /// <summary>The server offers the browser sign-in (Nextcloud).</summary>
    public bool LoginFlow { get; init; }

    /// <summary>The sign-in page shows the browser button.</summary>
    public bool BrowserSignIn { get; init; }

    /// <summary>The sign-in page shows the user name and password.</summary>
    public bool Manual { get; init; }

    /// <summary>The browser sign-in runs (Cancel is offered).</summary>
    public bool Waiting { get; init; }

    /// <summary>"Signed in as …" after the browser sign-in; "" otherwise.</summary>
    public string SignedInAs { get; init; } = "";

    /// <summary>The user name field.</summary>
    public string Username { get; init; } = "";

    /// <summary>A password is typed.</summary>
    public bool HasPassword { get; init; }

    /// <summary>The password field's label.</summary>
    public string PasswordLabel { get; init; } = "";

    /// <summary>The password field's placeholder ("" for none).</summary>
    public string PasswordPlaceholder { get; init; } = "";

    /// <summary>The account name field.</summary>
    public string Name { get; init; } = "";

    /// <summary>The account name field's placeholder: the host.</summary>
    public string NamePlaceholder { get; init; } = "";

    /// <summary>Continue on the sign-in page is on.</summary>
    public bool CanContinue { get; init; }

    /// <summary>The folder shown.</summary>
    public string Path { get; init; } = "";

    /// <summary>The parts of <see cref="Path"/>, the root first.</summary>
    public IReadOnlyList<StorageCrumb> Crumbs { get; init; } = [];

    /// <summary>The folders in it, cleaned.</summary>
    public IReadOnlyList<StorageFolderItem> Folders { get; init; } = [];

    /// <summary>The folder is listed.</summary>
    public bool Listed { get; init; }

    /// <summary>The text of an empty list ("" otherwise).</summary>
    public string Empty { get; init; } = "";

    /// <summary>The note of a cut list ("" otherwise).</summary>
    public string Truncated { get; init; } = "";

    /// <summary>Up One Level is on.</summary>
    public bool CanUp { get; init; }

    /// <summary>The button that creates the suggested folder ("" when not offered).</summary>
    public string Suggest { get; init; } = "";

    /// <summary>The new folder name as typed.</summary>
    public string NewFolderName { get; init; } = "";

    /// <summary>The problem of the typed name ("" for none).</summary>
    public string NewFolderProblem { get; init; } = "";

    /// <summary>Create is on.</summary>
    public bool CanCreateFolder { get; init; }

    /// <summary>The note under the list ("" for none).</summary>
    public string FolderNote { get; init; } = "";

    /// <summary>Use This Folder (Save) is on.</summary>
    public bool CanUseFolder { get; init; }

    /// <summary>Use This Folder, or Save when editing.</summary>
    public string UseLabel { get; init; } = "";

    /// <summary>Sign In Again is offered (edit mode, folder page).</summary>
    public bool CanSignInAgain { get; init; }

    /// <summary>The fixed texts.</summary>
    public required StorageStrings Texts { get; init; }
}

/// <summary>
/// The assistant that connects a web storage account (kind <c>storage</c>,
/// docs/api.md §4.24, docs/plans/web-storage.md §2.2): the server's address
/// (<c>storage.detect</c>), the sign-in — a Nextcloud through the browser
/// (<c>storage.loginStart</c>, <c>storage.loginWait</c>) or with an app
/// password, a WebDAV server with a user name and password — and one folder
/// chosen in a folder browser that can create folders
/// (<c>storage.browse</c>, <c>storage.createFolder</c>), checked with
/// <c>storage.test</c> before <c>account.add</c>. Editing an account opens
/// on the folder page with the stored credentials (Sign In Again goes back
/// to the sign-in page) and saves with <c>account.update</c>.
/// </summary>
/// <remarks>
/// Create it, and call it, on the UI thread; every event is raised there.
/// Subscribe, then call <see cref="Start"/>. Nothing typed is logged; the
/// password and the sign-in session leave only in the calls.
/// </remarks>
public sealed partial class StorageWizardController : IDisposable
{
    private const string NoLoginAddressCode = "no login address";
    private const string UnknownStorageCode = "unknown storage";
    private const string NoAccountIdCode = "no account id";

    private readonly ControllerScope scope;
    private readonly ILogger logger;
    private readonly TimeProvider time;
    private readonly StorageStrings texts = StorageText.Texts();

    private Account? editing;
    private readonly List<StorageWizardPage> pages = [];
    private bool stored;
    private int op;
    private string progress = "";
    private bool waiting;

    private string server = "";
    private StorageDetectResult? detected;
    private string pin = "";
    private CertTrust.Problem? trust;

    private bool manual;
    private string user = "";
    private string password = "";
    private string name = "";
    private string session = "";
    private string sessionUser = "";
    private string pending = "";

    private string path = "";
    private StorageBrowseResult? listing;
    private bool listingTruncated;
    private List<StorageFolderItem> folders = [];
    private string newName = "";
    private bool suggestLooked;

    private string errText = "";
    private StorageField errField = StorageField.None;
    private StorageWizardPage errPage;

    /// <summary>An assistant over <paramref name="client"/>, on the calling (UI) thread (Go NewController).</summary>
    /// <param name="client">The daemon.</param>
    /// <param name="editing">The account being edited, null when adding one.</param>
    /// <param name="time">The clock of the trust prompt's dates; the system's when null.</param>
    /// <param name="logger">Receives steps and error codes, never an address, a name or a password.</param>
    /// <param name="pending">Counts the assistant's background work; one of its own when null.</param>
    public StorageWizardController(
        RpcClient client,
        Account? editing = null,
        TimeProvider? time = null,
        ILogger<StorageWizardController>? logger = null,
        PendingWork? pending = null)
    {
        ArgumentNullException.ThrowIfNull(client);
        Client = client;
        this.time = time ?? TimeProvider.System;
        this.logger = (ILogger?)logger ?? NullLogger.Instance;
        scope = new ControllerScope(pending);
        if (editing is null)
        {
            pages.Add(StorageWizardPage.Server);
            return;
        }
        this.editing = editing;
        pages.Add(StorageWizardPage.Folder);
        name = editing.Config.Name;
        if (editing.Config.Storage is { } sc)
        {
            detected = new StorageDetectResult
            {
                Provider = sc.Provider,
                ServerUrl = sc.ServerUrl,
                LoginFlow = sc.Provider == StorageProvider.Nextcloud,
            };
            server = sc.ServerUrl;
            pin = sc.CertificateSha256 ?? "";
            user = sc.Username;
            path = sc.Folder;
        }
        manual = detected is not { LoginFlow: true };
    }

    /// <summary>The state changed: read <see cref="State"/> again (Go <c>OnChange</c>).</summary>
    public event EventHandler? Changed;

    /// <summary>Open this address in the browser: the Nextcloud login flow (Go <c>OnOpenURL</c>).</summary>
    public event EventHandler<string>? OpenUrlRequested;

    /// <summary>The account was stored; the window closes the assistant (Go <c>OnDone</c>).</summary>
    public event EventHandler<(AccountId Id, AccountConfig Config)>? Done;

    /// <summary>
    /// Asks the user to trust the offered certificate (Go
    /// <c>OnConfirmTrust</c>). Without it Trust Certificate… is never offered.
    /// </summary>
    public Func<TrustPrompt, Task<bool>>? ConfirmTrust { get; set; }

    /// <summary>The daemon.</summary>
    public RpcClient Client { get; }

    /// <summary>The assistant was closed.</summary>
    public bool IsClosed => scope.IsClosed;

    private StorageWizardPage Top => pages[^1];

    private bool Busy => progress.Length > 0;

    /// <summary>
    /// Start: when editing, lists the stored folder with the stored
    /// credentials (a folder gone from the server lists the root with a
    /// banner).
    /// </summary>
    public void Start()
    {
        scope.VerifyAccess();
        if (editing is not null && listing is null && !Busy)
        {
            Browse(path, first: true, then: null);
        }
        RaiseChanged();
    }

    /// <summary>
    /// Close: drops every late reply and cancels a browser sign-in that
    /// runs, or whose session was never stored.
    /// </summary>
    public void Close()
    {
        if (IsClosed)
        {
            return;
        }
        op++;
        var (p, s) = (pending, stored ? "" : session);
        pending = session = "";
        CancelLogin(p);
        CancelLogin(s);
        scope.Close();
    }

    /// <inheritdoc/>
    public void Dispose() => Close();

    /// <summary>storagectl.Controller.State.</summary>
    public StorageWizardState State()
    {
        var isEditing = editing is not null;
        var page = Top;
        var busy = Busy;
        var (serverOk, serverProblem) = StorageFolders.CheckServer(server);
        var host = detected is { } d0 ? StorageFolders.HostOf(d0.ServerUrl) : "";
        var provider = detected?.Provider;
        var loginFlow = detected?.LoginFlow ?? false;
        var showsError = (errText.Length > 0 || errField != StorageField.None) && errPage == page;
        var listed = listing is not null;
        var (_, nameOk, nameProblem) = StorageFolders.CheckFolderName(path, newName);
        return new StorageWizardState
        {
            Editing = isEditing,
            Page = page,
            CanGoBack = pages.Count > 1,
            Title = isEditing ? texts.EditTitle : texts.Title,
            PageTitle = page switch
            {
                StorageWizardPage.Server => texts.ServerTitle,
                StorageWizardPage.SignIn => texts.SignInTitle,
                _ => texts.FolderTitle,
            },
            Progress = progress,
            Busy = busy,
            Error = showsError ? errText : "",
            ErrorField = showsError ? errField : StorageField.None,
            OffersTrust = showsError && trust is not null && ConfirmTrust is not null,
            Pinned = pin.Length > 0,
            Server = server,
            ServerProblem = serverProblem,
            CanDetect = serverOk && !busy && !isEditing,
            Provider = provider,
            ServerUrl = detected?.ServerUrl ?? "",
            Host = host,
            Product = detected is { } d1 ? Product(d1) : "",
            LoginFlow = loginFlow,
            Manual = manual,
            BrowserSignIn = loginFlow && !manual,
            Waiting = waiting,
            SignedInAs = session.Length > 0 && !manual
                ? L10n.Format(texts.SignedInAs, Board.CleanLine(sessionUser, API.Limits.MaxStorageNameBytes))
                : "",
            Username = user,
            HasPassword = password.Length > 0,
            PasswordLabel = provider == StorageProvider.Nextcloud ? texts.AppPasswordLabel : texts.PasswordLabel,
            PasswordPlaceholder = isEditing && !UserChanged() ? texts.KeepPassword : "",
            Name = name,
            NamePlaceholder = host,
            CanContinue = !busy && detected is not null
                && ((manual && user.Trim().Length > 0) || (!manual && session.Length > 0)),
            Path = path,
            Crumbs = StorageFolders.Crumbs(path, texts.Root),
            CanUp = path.Length > 0 && !busy,
            Listed = listed,
            Folders = [.. folders],
            Empty = listed && folders.Count == 0 ? texts.NoSubfolders : "",
            Truncated = listed && listingTruncated ? StorageText.TruncatedText(API.Limits.MaxStorageFolders) : "",
            Suggest = OffersSuggested() ? L10n.Format(texts.CreateSuggested, StorageText.SuggestedFolder) : "",
            NewFolderName = newName,
            NewFolderProblem = nameProblem,
            CanCreateFolder = nameOk && listed && !busy,
            FolderNote = provider == StorageProvider.Nextcloud || provider == StorageProvider.WebDav ? texts.Unrestricted : "",
            CanUseFolder = listed && !busy,
            UseLabel = isEditing ? texts.Save : texts.UseFolder,
            CanSignInAgain = isEditing && page == StorageWizardPage.Folder && !busy,
            Texts = texts,
        };
    }

    // storagectl.product: the product and its version, cleaned.
    private static string Product(StorageDetectResult d)
    {
        var p = Board.CleanLine(d.ProductName, 64);
        var v = Board.CleanLine(d.Version, 32);
        return p.Length == 0 ? "" : v.Length == 0 ? p : p + " " + v;
    }

    // Inputs

    /// <summary>The server field changed: forgets what was found for the previous address.</summary>
    public void SetServer(string raw)
    {
        scope.VerifyAccess();
        raw ??= "";
        if (IsClosed || editing is not null || Busy || raw == server)
        {
            return;
        }
        server = raw;
        detected = null;
        pin = "";
        trust = null;
        DropSession();
        ClearError();
        RaiseChanged();
    }

    /// <summary>The account name field changed.</summary>
    public void SetName(string value)
    {
        scope.VerifyAccess();
        value ??= "";
        if (IsClosed || value == name)
        {
            return;
        }
        name = value;
        RaiseChanged();
    }

    /// <summary>The user name or password field changed.</summary>
    public void SetCredentials(string userName, string pass)
    {
        scope.VerifyAccess();
        userName ??= "";
        pass ??= "";
        if (IsClosed || Busy || (userName == user && pass == password))
        {
            return;
        }
        user = userName;
        password = pass;
        if (errPage == StorageWizardPage.SignIn && errField is StorageField.Username or StorageField.Password)
        {
            ClearError();
        }
        RaiseChanged();
    }

    /// <summary>Enter an app password instead (true) / Sign in with the browser instead (false); only with the login flow.</summary>
    public void SetManual(bool on)
    {
        scope.VerifyAccess();
        if (IsClosed || detected is not { LoginFlow: true } || on == manual)
        {
            return;
        }
        if (waiting)
        {
            op++;
            progress = "";
        }
        manual = on;
        DropSession();
        if (errPage == StorageWizardPage.SignIn)
        {
            ClearError();
        }
        RaiseChanged();
    }

    /// <summary>The new folder's name field changed.</summary>
    public void SetNewFolderName(string value)
    {
        scope.VerifyAccess();
        value ??= "";
        if (IsClosed || value == newName)
        {
            return;
        }
        newName = value;
        if (errField == StorageField.NewFolder)
        {
            ClearError();
        }
        RaiseChanged();
    }

    // Actions

    /// <summary>The visible page's button: Next, Continue, or Use This Folder.</summary>
    public void Next()
    {
        scope.VerifyAccess();
        if (IsClosed || Busy)
        {
            return;
        }
        switch (Top)
        {
            case StorageWizardPage.Server:
                Detect();
                break;
            case StorageWizardPage.SignIn:
                ContinueSignIn();
                break;
            case StorageWizardPage.Folder:
                UseFolder();
                break;
        }
    }

    /// <summary>Back: the previous page; a call that runs is dropped, a browser sign-in cancelled.</summary>
    public void Back()
    {
        scope.VerifyAccess();
        if (IsClosed || pages.Count < 2)
        {
            return;
        }
        op++;
        progress = "";
        if (waiting)
        {
            waiting = false;
            CancelLogin(pending);
            pending = "";
        }
        pages.RemoveAt(pages.Count - 1);
        ClearError();
        RaiseChanged();
    }

    /// <summary>Sign In with Browser: storage.loginStart, the address to the browser, then storage.loginWait.</summary>
    public void SignInWithBrowser()
    {
        scope.VerifyAccess();
        if (IsClosed || Busy || Top != StorageWizardPage.SignIn || detected is not { LoginFlow: true } d || manual)
        {
            return;
        }
        DropSession();
        ClearError();
        var parameters = new StorageLoginStartParams { ServerUrl = d.ServerUrl, CertificateSha256 = pin };
        progress = texts.Contacting;
        Run(API.StorageLoginStart, parameters, outcome =>
        {
            progress = "";
            var error = outcome.Error;
            if (error is null && (outcome.Value is not { } res || res.SessionId.Length == 0 || !Openable(res.LoginUrl)))
            {
                error = ServerError(NoLoginAddressCode);
            }
            if (error is not null)
            {
                Fail(StorageStep.SignIn, error);
                return;
            }
            var started = outcome.Value!;
            LogSignInStarted(logger);
            pending = started.SessionId;
            waiting = true;
            progress = texts.WaitingForBrowser;
            scope.Raise(OpenUrlRequested, this, started.LoginUrl);
            Wait(started.SessionId);
        });
        RaiseChanged();
    }

    /// <summary>Cancel: ends the browser sign-in that runs.</summary>
    public void CancelSignIn()
    {
        scope.VerifyAccess();
        if (IsClosed || !waiting)
        {
            return;
        }
        op++;
        waiting = false;
        CancelLogin(pending);
        pending = "";
        progress = "";
        RaiseChanged();
    }

    /// <summary>Sign In Again (edit mode): the sign-in page over the folder page.</summary>
    public void SignInAgain()
    {
        scope.VerifyAccess();
        if (IsClosed || Busy || editing is null || Top != StorageWizardPage.Folder)
        {
            return;
        }
        ClearError();
        Push(StorageWizardPage.SignIn);
        RaiseChanged();
    }

    /// <summary>Opens a folder of the list, a crumb, or the parent.</summary>
    public void Open(string folder)
    {
        scope.VerifyAccess();
        if (IsClosed || Busy || Top != StorageWizardPage.Folder || folder is null || !Reachable(folder))
        {
            return;
        }
        ClearError();
        Browse(folder, first: false, then: null);
        RaiseChanged();
    }

    /// <summary>Up One Level.</summary>
    public void Up()
    {
        if (path.Length > 0)
        {
            Open(StorageFolders.Parent(path));
        }
    }

    /// <summary>Create: the typed folder in the one shown, then lists it.</summary>
    public void CreateFolder()
    {
        scope.VerifyAccess();
        if (IsClosed || Busy || Top != StorageWizardPage.Folder || listing is null)
        {
            return;
        }
        var (target, ok, problem) = StorageFolders.CheckFolderName(path, newName);
        if (!ok)
        {
            if (problem.Length > 0)
            {
                ShowError(problem, StorageField.NewFolder);
                RaiseChanged();
            }
            return;
        }
        Create(target);
    }

    /// <summary>Create the Folder “Malachi Mail” in the root.</summary>
    public void CreateSuggested()
    {
        scope.VerifyAccess();
        if (IsClosed || Busy || Top != StorageWizardPage.Folder || !OffersSuggested())
        {
            return;
        }
        Create(StorageText.SuggestedFolder);
    }

    /// <summary>Use This Folder / Save: storage.test, then account.add or account.update.</summary>
    public void UseFolder()
    {
        scope.VerifyAccess();
        if (IsClosed || Busy || Top != StorageWizardPage.Folder || listing is null)
        {
            return;
        }
        ClearError();
        var cfg = AccountConfigOf(path);
        if (editing is { } e && !Fresh())
        {
            Test(new StorageTestParams { AccountId = e.Id, Config = cfg.Storage }, () => Save(cfg));
            RaiseChanged();
            return;
        }
        var t = TargetOf(path);
        Test(new StorageTestParams { AccountId = t.AccountId, Config = t.Config, Credentials = t.Credentials }, () => Save(cfg));
        RaiseChanged();
    }

    /// <summary>
    /// Trust Certificate…: the confirmation with the offered certificate
    /// (<see cref="ConfirmTrust"/>), then the failed step again with the
    /// pin. An answer that arrives after anything else started is dropped.
    /// </summary>
    public void Trust()
    {
        scope.VerifyAccess();
        if (IsClosed || trust is not { Cert: { } cert } p || ConfirmTrust is not { } confirm)
        {
            return;
        }
        var host = Host();
        IReadOnlyList<string> servers = host.Length > 0 ? [host] : [];
        var prompt = TrustPrompt.Create(
            cert, servers, time.GetUtcNow(), p.Category == CertTrust.Category.Changed, p.Expected,
            timeZone: time.LocalTimeZone);
        var current = op;
        scope.Perform(_ => confirm(prompt), outcome =>
        {
            if (!outcome.TryGetValue(out var yes, out _) || !yes || IsClosed || current != op || !ReferenceEquals(trust, p))
            {
                return;
            }
            pin = cert.Sha256;
            trust = null;
            ClearError();
            Retry();
            RaiseChanged();
        });
    }

    // storagectl.retry: the step that failed on the visible page, with the new pin.
    private void Retry()
    {
        switch (Top)
        {
            case StorageWizardPage.Server:
                Detect();
                break;
            case StorageWizardPage.SignIn:
                if (manual)
                {
                    ContinueSignIn();
                }
                break;
            case StorageWizardPage.Folder:
                if (editing is not null && !Fresh())
                {
                    Push(StorageWizardPage.SignIn);
                    return;
                }
                Browse(path, first: false, then: null);
                break;
        }
    }

    // Steps

    private void Detect()
    {
        var (ok, problem) = StorageFolders.CheckServer(server);
        if (!ok)
        {
            ShowError(problem, StorageField.Server);
            RaiseChanged();
            return;
        }
        ClearError();
        var parameters = new StorageDetectParams { ServerUrl = server.Trim(), CertificateSha256 = pin };
        progress = texts.Contacting;
        Run(API.StorageDetect, parameters, outcome =>
        {
            progress = "";
            var error = outcome.Error;
            if (error is null && (outcome.Value is not { } r || r.ServerUrl.Length == 0
                || (r.Provider != StorageProvider.Nextcloud && r.Provider != StorageProvider.WebDav)))
            {
                error = ServerError(UnknownStorageCode);
            }
            if (error is not null)
            {
                Fail(StorageStep.Detect, error);
                return;
            }
            var res = outcome.Value!;
            LogFound(logger, res.Provider.Value, res.LoginFlow);
            detected = res;
            manual = !res.LoginFlow;
            DropSession();
            Push(StorageWizardPage.SignIn);
        });
        RaiseChanged();
    }

    // storage.loginWait again while it times out or is not done.
    private void Wait(string id)
    {
        Run(API.StorageLoginWait, new StorageLoginWaitParams { SessionId = id }, outcome =>
        {
            if ((outcome.Error is { } e && RpcErrorText.Classify(e).Kind == RpcErrorText.FailureKind.TimedOut)
                || (outcome.Error is null && outcome.Value is { Done: false }))
            {
                Wait(id);
                return;
            }
            waiting = false;
            pending = "";
            progress = "";
            if (outcome.Error is { } error)
            {
                Fail(StorageStep.SignIn, error);
                return;
            }
            LogSignInComplete(logger);
            session = id;
            sessionUser = outcome.Value?.Username ?? "";
            AfterSignIn();
        });
    }

    private void ContinueSignIn()
    {
        if (detected is null)
        {
            PopTo(StorageWizardPage.Server);
            RaiseChanged();
            return;
        }
        if (!manual)
        {
            if (session.Length > 0)
            {
                AfterSignIn();
                RaiseChanged();
            }
            return;
        }
        if (user.Trim().Length == 0)
        {
            ShowError("", StorageField.Username);
            RaiseChanged();
            return;
        }
        if (password.Length == 0 && !(editing is not null && !UserChanged() && pin == StoredPin()))
        {
            ShowError(texts.PasswordPrompt, StorageField.Password);
            RaiseChanged();
            return;
        }
        ClearError();
        AfterSignIn();
        RaiseChanged();
    }

    private void AfterSignIn() =>
        Browse(editing is null ? "" : path, first: editing is not null, then: () => Push(StorageWizardPage.Folder));

    private void Browse(string folder, bool first, Action? then)
    {
        var t = TargetOf(path);
        var parameters = new StorageBrowseParams { AccountId = t.AccountId, Config = t.Config, Credentials = t.Credentials, Path = folder };
        progress = Top == StorageWizardPage.SignIn ? texts.SigningIn : texts.Loading;
        Run(API.StorageBrowse, parameters, outcome =>
        {
            progress = "";
            if (!outcome.TryGetValue(out var res, out var error))
            {
                if (first && folder.Length > 0 && RpcErrorText.DaemonError(error) is { } e && e.Code == ErrorCode.RemoteFolderNotFound)
                {
                    var gone = StorageText.FailureOf(StorageStep.Browse, e).Banner;
                    Browse("", first: false, then: () =>
                    {
                        then?.Invoke();
                        ShowError(gone, StorageField.None);
                    });
                    return;
                }
                Fail(StorageStep.Browse, error!);
                return;
            }
            Listed(folder, res);
            then?.Invoke();
            if (editing is null && folder.Length == 0 && !suggestLooked)
            {
                suggestLooked = true;
                if (folders.Any(f => f.Path == StorageText.SuggestedFolder))
                {
                    Browse(StorageText.SuggestedFolder, first: false, then: null);
                }
            }
        });
    }

    // storagectl.listed: the folders of res that are children of folder,
    // valid paths and cleaned names, at most api.MaxStorageFolders.
    private void Listed(string folder, StorageBrowseResult res)
    {
        path = folder;
        listing = res;
        listingTruncated = res.IsTruncated;
        folders = [];
        foreach (var f in res.Folders)
        {
            if (folders.Count == API.Limits.MaxStorageFolders)
            {
                listingTruncated = true;
                break;
            }
            if (f.Path.Length == 0 || StorageFolders.Parent(f.Path) != folder || f.Path == folder || !ValidPath(f.Path))
            {
                continue;
            }
            folders.Add(new StorageFolderItem(StorageFolders.CleanName(f.Name), f.Path));
        }
    }

    // storagectl.validPath: a path of the daemon's rules.
    private static bool ValidPath(string p)
    {
        if (Encoding.UTF8.GetByteCount(p) > API.Limits.MaxStoragePathBytes)
        {
            return false;
        }
        foreach (var s in p.Split('/'))
        {
            if (s.Length == 0 || s is "." or ".." || Encoding.UTF8.GetByteCount(s) > API.Limits.MaxStorageSegmentBytes || s.Contains('\\', StringComparison.Ordinal))
            {
                return false;
            }
            foreach (var ch in s)
            {
                if (ch < 0x20 || ch == 0x7f)
                {
                    return false;
                }
            }
        }
        return true;
    }

    private void Create(string folder)
    {
        ClearError();
        var t = TargetOf(path);
        var parameters = new StorageCreateFolderParams { AccountId = t.AccountId, Config = t.Config, Credentials = t.Credentials, Path = folder };
        progress = texts.Creating;
        Run(API.StorageCreateFolder, parameters, outcome =>
        {
            progress = "";
            if (outcome.Error is { } error)
            {
                var f = StorageText.FailureOf(StorageStep.Create, error);
                if (f.Field == StorageField.None)
                {
                    f = f with { Field = StorageField.NewFolder };
                }
                FailWith(f, error);
                return;
            }
            LogCreated(logger);
            newName = "";
            Browse(folder, first: false, then: null);
        });
        RaiseChanged();
    }

    private void Test(StorageTestParams parameters, Action then)
    {
        progress = texts.Testing;
        Run(API.StorageTest, parameters, outcome =>
        {
            progress = "";
            if (outcome.Error is { } error)
            {
                Fail(StorageStep.Test, error);
                return;
            }
            then();
        });
    }

    private void Save(AccountConfig cfg)
    {
        var creds = Fresh() ? CredentialsOf() : new Credentials();
        progress = editing is null ? texts.Adding : texts.Saving;
        if (editing is { } e)
        {
            var id = e.Id;
            Run(API.AccountUpdate, new AccountUpdateParams { AccountId = id, Config = cfg, Credentials = creds },
                outcome => Saved(id, cfg, outcome.Error), StorageTimeouts.Save);
            return;
        }
        Run(API.AccountAdd, new AccountAddParams { Config = cfg, Credentials = creds }, outcome =>
        {
            var error = outcome.Error;
            var id = outcome.Value?.AccountId ?? default;
            if (error is null && string.IsNullOrEmpty(id.Value))
            {
                error = ServerError(NoAccountIdCode);
            }
            Saved(id, cfg, error);
        }, StorageTimeouts.Save);
    }

    private void Saved(AccountId id, AccountConfig cfg, Exception? error)
    {
        progress = "";
        if (error is not null)
        {
            Fail(StorageStep.Save, error);
            return;
        }
        LogSaved(logger, id.Value, editing is not null);
        session = sessionUser = "";
        password = "";
        if (editing is { } e)
        {
            editing = e with { Config = cfg };
            pin = StoredPin();
        }
        stored = true;
        scope.Raise(Done, this, (id, cfg));
    }

    // Helpers

    // storagectl.fresh: new credentials to send (a session, or a typed password).
    private bool Fresh() => (!manual && session.Length > 0) || (manual && password.Length > 0);

    private Credentials CredentialsOf() =>
        !manual && session.Length > 0 ? new Credentials { StorageSession = session } : new Credentials { Password = password };

    private string UserName() => !manual && session.Length > 0 ? sessionUser : user.Trim();

    private string StoredPin() => editing?.Config.Storage?.CertificateSha256 ?? "";

    private bool UserChanged() =>
        editing?.Config.Storage is not { } sc || UserName() != sc.Username;

    // storagectl.storageConfig: the edited account's configuration with the
    // server, the user, the folder and the pin of the assistant.
    private StorageConfig StorageConfigOf(string folder)
    {
        var sc = editing?.Config.Storage
            ?? new StorageConfig { Provider = detected?.Provider ?? StorageProvider.WebDav, ServerUrl = detected?.ServerUrl ?? "" };
        if (detected is { } d)
        {
            sc = sc with { Provider = d.Provider, ServerUrl = d.ServerUrl };
        }
        var u = UserName();
        if (u != sc.Username)
        {
            sc = sc with { Username = u, UserId = null };
        }
        return sc with { Folder = folder, CertificateSha256 = pin };
    }

    // storagectl.accountConfig: the account to store; an empty name is the host.
    private AccountConfig AccountConfigOf(string folder)
    {
        var sc = StorageConfigOf(folder);
        var n = name.Trim();
        if (n.Length == 0)
        {
            n = Host();
        }
        return editing is { } e
            ? e.Config with { Name = n, Storage = sc }
            : new AccountConfig { Kind = AccountKind.Storage, Name = n, Email = "", Storage = sc };
    }

    // storagectl.target: the stored account while its credentials and pin
    // hold, otherwise the configuration and the new credentials.
    private StorageTarget TargetOf(string folder)
    {
        if (editing is { } e && !Fresh() && pin == StoredPin())
        {
            return new StorageTarget { AccountId = e.Id };
        }
        return new StorageTarget { Config = StorageConfigOf(folder), Credentials = CredentialsOf() };
    }

    private string Host() => StorageFolders.HostOf(detected is { } d ? d.ServerUrl : server);

    private bool OffersSuggested() =>
        listing is not null && path.Length == 0 && !listingTruncated && !folders.Any(f => f.Path == StorageText.SuggestedFolder);

    private bool Reachable(string folder) =>
        folder == path || folder.Length == 0 || folders.Any(f => f.Path == folder) || path.StartsWith(folder + "/", StringComparison.Ordinal);

    private void Push(StorageWizardPage page)
    {
        var i = pages.IndexOf(page);
        if (i >= 0)
        {
            pages.RemoveRange(i + 1, pages.Count - i - 1);
        }
        else
        {
            pages.Add(page);
        }
    }

    private void PopTo(StorageWizardPage page)
    {
        var i = pages.IndexOf(page);
        if (i >= 0)
        {
            pages.RemoveRange(i + 1, pages.Count - i - 1);
        }
    }

    private void ShowError(string text, StorageField field)
    {
        (errText, errField, errPage) = (text, field, Top);
        trust = null;
    }

    private void ClearError()
    {
        (errText, errField) = ("", StorageField.None);
        trust = null;
    }

    private void Fail(StorageStep step, Exception error) => FailWith(StorageText.FailureOf(step, error), error);

    private void FailWith(StorageFailure f, Exception error)
    {
        var e = RpcErrorText.DaemonError(error);
        LogStepFailed(logger, e?.Code.Value ?? 0);
        var banner = f.Banner.Length > 0 ? f.Banner : RpcErrorText.Text(f.What, error);
        ShowError(banner, f.Field);
        trust = Trustable(e);
    }

    // storagectl.trustable: the certificate problem Trust Certificate… may
    // pin: a certificate (not the connection) of an https server, not the
    // one pinned already.
    private CertTrust.Problem? Trustable(RpcError? e)
    {
        if (e is null || e.Code != ErrorCode.TlsError)
        {
            return null;
        }
        var s = detected is { } d ? d.ServerUrl : server.Trim();
        if (s.Contains("://", StringComparison.Ordinal) && !s.StartsWith("https://", StringComparison.OrdinalIgnoreCase))
        {
            return null;
        }
        return CertTrust.Details(e) is { Cert: { } cert } p && p.Category != CertTrust.Category.Connection && cert.Sha256 != pin ? p : null;
    }

    private void DropSession()
    {
        CancelLogin(pending);
        CancelLogin(session);
        pending = session = sessionUser = "";
        waiting = false;
    }

    // storagectl.cancelLogin: storage.loginCancel, fire and forget, even past Close.
    private void CancelLogin(string id)
    {
        if (id.Length > 0)
        {
            scope.PerformPastClose(Client, API.StorageLoginCancel, new StorageLoginCancelParams { SessionId = id }, timeout: StorageTimeouts.LoginCancel);
        }
    }

    // storagectl.run: one call with the op counter; the reply is dropped
    // after Close or once anything else started.
    private void Run<TParams, TResult>(RpcMethod<TParams, TResult> method, TParams parameters, Action<Outcome<TResult>> done, TimeSpan? timeout = null)
    {
        var current = ++op;
        scope.Perform(Client, method, parameters, outcome =>
        {
            if (IsClosed || current != op)
            {
                return;
            }
            done(outcome);
            RaiseChanged();
        }, timeout);
    }

    private void RaiseChanged()
    {
        if (IsClosed || Changed is not { } handlers)
        {
            return;
        }
        foreach (var handler in handlers.GetInvocationList())
        {
            scope.Guard(() => ((EventHandler)handler).Invoke(this, EventArgs.Empty));
        }
    }

    private static RpcException ServerError(string message) => new(new RpcError { Code = ErrorCode.ServerError, Message = message });

    // storagectl.openable: an http or https address with a host.
    private static bool Openable(string s) =>
        UrlSyntax.Parse(s) is { } u && u.Rest.Host.Length > 0
        && (u.Scheme.Equals("https", StringComparison.OrdinalIgnoreCase) || u.Scheme.Equals("http", StringComparison.OrdinalIgnoreCase));

    [LoggerMessage(Level = LogLevel.Information, Message = "storage assistant step failed: code {Code}")]
    private static partial void LogStepFailed(ILogger logger, int code);

    [LoggerMessage(Level = LogLevel.Information, Message = "storage server found: {Provider}, login flow {LoginFlow}")]
    private static partial void LogFound(ILogger logger, string provider, bool loginFlow);

    [LoggerMessage(Level = LogLevel.Information, Message = "storage browser sign-in started")]
    private static partial void LogSignInStarted(ILogger logger);

    [LoggerMessage(Level = LogLevel.Information, Message = "storage browser sign-in complete")]
    private static partial void LogSignInComplete(ILogger logger);

    [LoggerMessage(Level = LogLevel.Information, Message = "storage folder created")]
    private static partial void LogCreated(ILogger logger);

    [LoggerMessage(Level = LogLevel.Information, Message = "storage account saved: {AccountId}, edit {Editing}")]
    private static partial void LogSaved(ILogger logger, string accountId, bool editing);
}
