// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/storagectl/text.go (Translator, SuggestedFolder,
// ServerPlaceholder, Strings, Texts, TruncatedText, Step, Failure,
// FailureOf, whatOf, nameTexts); macOS:
// macos/Sources/MalachiCore/WebStorage/.
//
// Every text of the assistant that connects a web storage account (kind
// storage, docs/api.md §4.24): a Nextcloud, signed in through the browser
// or with an app password, or another WebDAV server, and one folder on it
// (docs/plans/web-storage.md §2.2). The keys are the GTK msgids; Go's
// Translator is L10n, as in the other ports.
//
// Windows: Go's package is the namespace Malachi.Core.WebStorage, its types
// are top-level with a Storage prefix (StorageStrings, StorageStep,
// StorageField, StorageFailure); Go's functions are members of the static
// class StorageText.

using System;
using Malachi.Core.Api;
using Malachi.Core.I18n;
using Malachi.Core.Text;
using Malachi.Core.Wizard;

namespace Malachi.Core.WebStorage;

/// <summary>storagectl.Strings: the assistant's fixed texts.</summary>
public sealed record StorageStrings
{
    /// <summary>The window's title when adding.</summary>
    public required string Title { get; init; }

    /// <summary>The window's title when editing.</summary>
    public required string EditTitle { get; init; }

    /// <summary>The server page: its heading.</summary>
    public required string ServerTitle { get; init; }

    /// <summary>The server field's label.</summary>
    public required string ServerLabel { get; init; }

    /// <summary>The sentence under the server field.</summary>
    public required string ServerHint { get; init; }

    /// <summary>The problem of an http address outside this computer.</summary>
    public required string ServerHttps { get; init; }

    /// <summary>The server page's button.</summary>
    public required string Next { get; init; }

    /// <summary>Busy: storage.detect.</summary>
    public required string Contacting { get; init; }

    /// <summary>The sign-in page: its heading.</summary>
    public required string SignInTitle { get; init; }

    /// <summary>The button of the Nextcloud login flow.</summary>
    public required string SignInWithBrowser { get; init; }

    /// <summary>The sentence under it.</summary>
    public required string SignInHint { get; init; }

    /// <summary>The link to the app password instead.</summary>
    public required string UseAppPassword { get; init; }

    /// <summary>The link back to the browser.</summary>
    public required string UseBrowser { get; init; }

    /// <summary>Where a Nextcloud app password is made.</summary>
    public required string AppPasswordHint { get; init; }

    /// <summary>The user name field's label.</summary>
    public required string UsernameLabel { get; init; }

    /// <summary>The password field's label (WebDAV).</summary>
    public required string PasswordLabel { get; init; }

    /// <summary>The password field's label (Nextcloud).</summary>
    public required string AppPasswordLabel { get; init; }

    /// <summary>The placeholder of the password when editing.</summary>
    public required string KeepPassword { get; init; }

    /// <summary>The problem of a missing password.</summary>
    public required string PasswordPrompt { get; init; }

    /// <summary>The account name field's label.</summary>
    public required string NameLabel { get; init; }

    /// <summary>The sign-in page's button.</summary>
    public required string Continue { get; init; }

    /// <summary>Busy: the first browse with the credentials.</summary>
    public required string SigningIn { get; init; }

    /// <summary>Busy: storage.loginWait.</summary>
    public required string WaitingForBrowser { get; init; }

    /// <summary>The button that cancels the browser sign-in.</summary>
    public required string Cancel { get; init; }

    /// <summary>Edit mode: back to the sign-in page.</summary>
    public required string SignInAgain { get; init; }

    /// <summary>"Signed in as %s": a gettext template (L10n.Format).</summary>
    public required string SignedInAs { get; init; }

    /// <summary>The folder page: its heading.</summary>
    public required string FolderTitle { get; init; }

    /// <summary>The first crumb: the file root.</summary>
    public required string Root { get; init; }

    /// <summary>The button one folder up.</summary>
    public required string Up { get; init; }

    /// <summary>The button of a new folder.</summary>
    public required string NewFolder { get; init; }

    /// <summary>The new folder dialog's title.</summary>
    public required string NewFolderTitle { get; init; }

    /// <summary>The new folder name field's label.</summary>
    public required string NewFolderName { get; init; }

    /// <summary>The new folder dialog's button.</summary>
    public required string Create { get; init; }

    /// <summary>The empty list.</summary>
    public required string NoSubfolders { get; init; }

    /// <summary>Busy: storage.browse.</summary>
    public required string Loading { get; init; }

    /// <summary>Busy: storage.createFolder.</summary>
    public required string Creating { get; init; }

    /// <summary>The folder page's button when adding.</summary>
    public required string UseFolder { get; init; }

    /// <summary>The folder page's button when editing.</summary>
    public required string Save { get; init; }

    /// <summary>Busy: storage.test.</summary>
    public required string Testing { get; init; }

    /// <summary>Busy: account.add.</summary>
    public required string Adding { get; init; }

    /// <summary>Busy: account.update.</summary>
    public required string Saving { get; init; }

    /// <summary>The note that the server does not restrict the access to the folder.</summary>
    public required string Unrestricted { get; init; }

    /// <summary>"Create the Folder “%s”": a gettext template (L10n.Format).</summary>
    public required string CreateSuggested { get; init; }

    /// <summary>The button that trusts a certificate.</summary>
    public required string TrustCertificate { get; init; }

    /// <summary>The note of a pinned certificate.</summary>
    public required string CertificatePinned { get; init; }
}

/// <summary>storagectl.Step: the call that failed.</summary>
public enum StorageStep
{
    /// <summary>StepDetect: storage.detect.</summary>
    Detect,

    /// <summary>StepSignIn: the browser sign-in (storage.loginStart, storage.loginWait).</summary>
    SignIn,

    /// <summary>StepBrowse: storage.browse, also the check of a typed password.</summary>
    Browse,

    /// <summary>StepCreate: storage.createFolder.</summary>
    Create,

    /// <summary>StepTest: storage.test.</summary>
    Test,

    /// <summary>StepSave: account.add, account.update.</summary>
    Save,
}

/// <summary>storagectl.Field: the field an error belongs to.</summary>
public enum StorageField
{
    /// <summary>FieldNone.</summary>
    None,

    /// <summary>FieldServer.</summary>
    Server,

    /// <summary>FieldUsername.</summary>
    Username,

    /// <summary>FieldPassword.</summary>
    Password,

    /// <summary>FieldNewFolder: the new folder's name.</summary>
    NewFolder,
}

/// <summary>
/// storagectl.Failure: what a failed call shows: the banner ("" for the
/// general sentence of <see cref="RpcErrorText.Text(string, Exception?)"/>
/// over <see cref="What"/>), the field it marks and what was being done.
/// </summary>
public sealed record StorageFailure(string Banner, StorageField Field, string What);

/// <summary>ui/internal/storagectl (text.go): the texts of the web storage assistant.</summary>
public static class StorageText
{
    /// <summary>storagectl.SuggestedFolder: the folder the assistant offers to create in the root (a name, never translated).</summary>
    public const string SuggestedFolder = "Malachi Mail";

    /// <summary>storagectl.ServerPlaceholder: the server field's placeholder (an example address, never translated).</summary>
    public const string ServerPlaceholder = "https://cloud.example.com";

    /// <summary>storagectl.Texts.</summary>
    public static StorageStrings Texts() => new()
    {
        // TRANSLATORS: the title of the assistant that connects a Nextcloud or WebDAV server.
        Title = L10n.T("Add Web Storage"),
        // TRANSLATORS: the title of the same assistant for an existing web storage account.
        EditTitle = L10n.T("Edit Web Storage"),
        ServerTitle = L10n.T("Server"),
        ServerLabel = L10n.T("Server Address"),
        ServerHint = L10n.T("The address of your Nextcloud, or of a folder on a WebDAV server"),
        ServerHttps = L10n.T("Use an address that starts with https://"),
        Next = L10n.T("Next"),
        Contacting = L10n.T("Contacting the server…"),
        SignInTitle = L10n.T("Sign In"),
        SignInWithBrowser = L10n.T("Sign In with Browser"),
        SignInHint = L10n.T("Nextcloud opens in your web browser and asks you to allow Malachi Mail."),
        UseAppPassword = L10n.T("Enter an app password instead"),
        UseBrowser = L10n.T("Sign in with the browser instead"),
        AppPasswordHint = L10n.T("Create an app password in Nextcloud under Settings → Security."),
        UsernameLabel = L10n.T("User Name"),
        PasswordLabel = L10n.T("Password"),
        AppPasswordLabel = L10n.T("App Password"),
        KeepPassword = L10n.T("Leave empty to keep the stored password"),
        PasswordPrompt = L10n.T("Enter the password for this user name."),
        NameLabel = L10n.T("Account Name"),
        Continue = L10n.T("Continue"),
        SigningIn = L10n.T("Signing in…"),
        WaitingForBrowser = L10n.T("Waiting for the sign-in in the browser…"),
        Cancel = L10n.T("Cancel"),
        SignInAgain = L10n.T("Sign In Again"),
        // TRANSLATORS: %s is the user name on the web storage server.
        SignedInAs = L10n.T("Signed in as %s"),
        FolderTitle = L10n.T("Choose a Folder"),
        Root = L10n.T("Files"),
        Up = L10n.T("Up One Level"),
        NewFolder = L10n.T("New Folder…"),
        NewFolderTitle = L10n.T("New Folder"),
        NewFolderName = L10n.T("Name"),
        Create = L10n.T("Create"),
        NoSubfolders = L10n.T("No folders here"),
        Loading = L10n.T("Loading folders…"),
        Creating = L10n.T("Creating the folder…"),
        UseFolder = L10n.T("Use This Folder"),
        Save = L10n.T("Save"),
        Testing = L10n.T("Testing the folder…"),
        Adding = L10n.T("Adding the account…"),
        Saving = L10n.T("Saving…"),
        Unrestricted = L10n.T("Malachi Mail writes only into this folder. The server itself does not restrict the access."),
        // TRANSLATORS: %s is the name of the folder the assistant offers to create.
        CreateSuggested = L10n.T("Create the Folder “%s”"),
        TrustCertificate = L10n.T("Trust Certificate…"),
        CertificatePinned = L10n.T("The server's certificate is trusted by its fingerprint."),
    };

    /// <summary>storagectl.TruncatedText: the note of a list cut at api.MaxStorageFolders.</summary>
    public static string TruncatedText(int n) =>
        L10n.N("Only the first %d folder is shown.", "Only the first %d folders are shown.", n, n);

    /// <summary>storagectl.FailureOf: what a failed <paramref name="step"/> shows.</summary>
    public static StorageFailure FailureOf(StorageStep step, Exception? error)
    {
        var (kind, e) = RpcErrorText.Classify(error);
        var f = new StorageFailure("", StorageField.None, WhatOf(step));
        if (kind == RpcErrorText.FailureKind.TimedOut)
        {
            return f with { Banner = L10n.T("The server did not answer in time. Try again.") };
        }
        return e is null ? f : FailureOf(step, e, f);
    }

    /// <summary><see cref="FailureOf(StorageStep, Exception?)"/> of the daemon's error object.</summary>
    public static StorageFailure FailureOf(StorageStep step, RpcError? e) =>
        e is null ? new StorageFailure("", StorageField.None, WhatOf(step)) : FailureOf(step, e, new StorageFailure("", StorageField.None, WhatOf(step)));

    private static StorageFailure FailureOf(StorageStep step, RpcError e, StorageFailure f)
    {
        switch (e.Code.Value)
        {
            case ErrorCode.AuthFailed:
            case ErrorCode.AuthRequired:
                return step == StorageStep.SignIn
                    ? f with { Banner = L10n.T("The server refused the sign-in.") }
                    : f with { Banner = L10n.T("The server refused the user name or password."), Field = StorageField.Password };
            case ErrorCode.RemoteFolderNotFound:
                return f with { Banner = L10n.T("The folder does not exist on the server. Choose another one.") };
            case ErrorCode.RemoteAccessDenied:
                return f with { Banner = L10n.T("The server does not allow this account to use the folder.") };
            case ErrorCode.RemoteQuotaExceeded:
                return f with { Banner = L10n.T("The storage on the server is full.") };
            case ErrorCode.TlsError:
                return CertTrust.Details(e) is { Category: CertTrust.Category.Connection }
                    ? f with { Banner = L10n.T("A secure connection to the server failed."), Field = StorageField.Server }
                    : f with { Banner = L10n.T("The server's certificate is not trusted."), Field = StorageField.Server };
            case ErrorCode.NetworkError:
            case ErrorCode.Offline:
                return f with { Banner = L10n.T("The server cannot be reached. Check the address and your connection."), Field = StorageField.Server };
            case ErrorCode.ServerTimeout:
            case ErrorCode.Cancelled:
                return step == StorageStep.SignIn
                    ? f with { Banner = L10n.T("The sign-in in the browser expired. Start it again.") }
                    : f with { Banner = L10n.T("The server did not answer in time. Try again.") };
            case ErrorCode.ServerError:
                return f with { Banner = L10n.T("The server answered with an error. Try again later.") };
            case ErrorCode.Conflict:
                return step == StorageStep.Save ? f with { Banner = L10n.T("This folder is already connected to Malachi Mail.") } : f;
            case ErrorCode.InvalidArgument:
                return step == StorageStep.Detect
                    ? f with { Banner = L10n.T("No Nextcloud or WebDAV server was found at this address."), Field = StorageField.Server }
                    : f;
            default:
                return f;
        }
    }

    // storagectl.whatOf: what was being done, for the general sentence.
    private static string WhatOf(StorageStep step) => step switch
    {
        StorageStep.Detect => L10n.T("Contacting the server"),
        StorageStep.SignIn or StorageStep.Browse => L10n.T("Signing in to the server"),
        StorageStep.Create => L10n.T("Creating the folder"),
        StorageStep.Test => L10n.T("Testing the folder"),
        _ => L10n.T("Saving the account"),
    };

    /// <summary>storagectl.nameTexts: the problems of a new folder's name (invalid, a slash, too long).</summary>
    public static (string Invalid, string Slash, string Long) NameTexts() => (
        L10n.T("This name cannot be used for a folder."),
        L10n.T("A folder name cannot contain / or \\."),
        L10n.T("This name is too long."));
}
