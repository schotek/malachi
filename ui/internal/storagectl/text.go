// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package storagectl

import (
	"context"
	"errors"
	"fmt"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/certtrust"
)

// Translator translates a msgid of the malachi domain. GTK passes i18n.Tr,
// the Omarchy bridge its host's translator; the tests one that returns the
// msgid.
type Translator interface {
	T(msgid string) string
	N(singular, plural string, n int) string
}

// SuggestedFolder is the folder the assistant proposes in the server's
// file root: the application's name, never translated.
const SuggestedFolder = "Malachi Mail"

// ServerPlaceholder is the server field's placeholder: an address, not a
// text to translate.
const ServerPlaceholder = "https://cloud.example.com"

// Strings are the fixed texts of the assistant.
type Strings struct {
	Title, EditTitle string

	// The server page.
	ServerTitle, ServerLabel, ServerHint, ServerHTTPS string
	Next, Contacting                                  string

	// The sign-in page.
	SignInTitle, SignInWithBrowser, SignInHint, UseAppPassword, UseBrowser string
	AppPasswordHint, UsernameLabel, PasswordLabel, AppPasswordLabel        string
	KeepPassword, PasswordPrompt, NameLabel, Continue, SigningIn           string
	WaitingForBrowser, Cancel, SignInAgain                                 string
	// SignedInAs has one %s: the login name the server reported.
	SignedInAs string

	// The folder page.
	FolderTitle, Root, Up, NewFolder, NewFolderTitle, NewFolderName, Create   string
	NoSubfolders, Loading, Creating, UseFolder, Save, Testing, Adding, Saving string
	// Unrestricted is the sentence under the folder: the server itself
	// does not keep Malachi Mail inside the folder (Nextcloud, WebDAV).
	Unrestricted string
	// CreateSuggested is the row that creates SuggestedFolder in the root
	// (one %s: the folder's name).
	CreateSuggested string

	// The certificate.
	TrustCertificate, CertificatePinned string
}

// Texts are the assistant's fixed texts.
func Texts(tr Translator) Strings {
	return Strings{
		// TRANSLATORS: title of the assistant that adds a web storage account (Nextcloud, WebDAV) in Preferences → Integrations.
		Title: tr.T("Add Web Storage"),
		// TRANSLATORS: title of that assistant when it edits an existing web storage account.
		EditTitle: tr.T("Edit Web Storage"),

		// TRANSLATORS: the web storage assistant: title of its first page, where the server's address is typed.
		ServerTitle: tr.T("Server"),
		ServerLabel: tr.T("Server Address"),
		// TRANSLATORS: the web storage assistant: the hint under the server address.
		ServerHint: tr.T("The address of your Nextcloud, or of a folder on a WebDAV server"),
		// TRANSLATORS: the web storage assistant: under the server address when it starts with http:// (not on this computer).
		ServerHTTPS: tr.T("Use an address that starts with https://"),
		Next:        tr.T("Next"),
		// TRANSLATORS: the web storage assistant: progress while it asks the server what it is.
		Contacting: tr.T("Contacting the server…"),

		// TRANSLATORS: the web storage assistant: title of the sign-in page.
		SignInTitle: tr.T("Sign In"),
		// TRANSLATORS: the web storage assistant: the button that signs in to Nextcloud in the web browser.
		SignInWithBrowser: tr.T("Sign In with Browser"),
		// TRANSLATORS: the web storage assistant: under Sign In with Browser.
		SignInHint: tr.T("Nextcloud opens in your web browser and asks you to allow Malachi Mail."),
		// TRANSLATORS: the web storage assistant: the link that shows the user name and app password fields instead of the browser sign-in.
		UseAppPassword: tr.T("Enter an app password instead"),
		// TRANSLATORS: the web storage assistant: the link back from the app password fields to the browser sign-in.
		UseBrowser: tr.T("Sign in with the browser instead"),
		// TRANSLATORS: the web storage assistant: hint above the app password fields of a Nextcloud.
		AppPasswordHint: tr.T("Create an app password in Nextcloud under Settings → Security."),
		UsernameLabel:   tr.T("User Name"),
		PasswordLabel:   tr.T("Password"),
		// TRANSLATORS: the web storage assistant: the password field of a Nextcloud (a password made for one app).
		AppPasswordLabel: tr.T("App Password"),
		// TRANSLATORS: the web storage assistant, editing an account: the placeholder of the empty password field.
		KeepPassword: tr.T("Leave empty to keep the stored password"),
		// TRANSLATORS: the web storage assistant: the banner when the user name changed and no password was typed.
		PasswordPrompt: tr.T("Enter the password for this user name."),
		NameLabel:      tr.T("Account Name"),
		// TRANSLATORS: the web storage assistant: the button of the sign-in page with a user name and password.
		Continue: tr.T("Continue"),
		// TRANSLATORS: the web storage assistant: progress while it signs in with the typed password.
		SigningIn: tr.T("Signing in…"),
		// TRANSLATORS: the web storage assistant: progress while the sign-in in the web browser is not finished; a Cancel button is beside it.
		WaitingForBrowser: tr.T("Waiting for the sign-in in the browser…"),
		Cancel:            tr.T("Cancel"),
		// TRANSLATORS: the web storage assistant, editing an account: the button that signs in to the server anew.
		SignInAgain: tr.T("Sign In Again"),
		// TRANSLATORS: the web storage assistant: after the browser sign-in; %s is the login name the server reported.
		SignedInAs: tr.T("Signed in as %s"),

		// TRANSLATORS: the web storage assistant: title of the page where the folder for Malachi Mail is chosen.
		FolderTitle: tr.T("Choose a Folder"),
		// TRANSLATORS: the web storage assistant: the first part of the folder path, the user's file root on the server.
		Root: tr.T("Files"),
		// TRANSLATORS: the web storage assistant: the button that goes to the parent folder.
		Up: tr.T("Up One Level"),
		// TRANSLATORS: the web storage assistant: the button that creates a folder in the folder shown.
		NewFolder: tr.T("New Folder…"),
		// TRANSLATORS: heading of the question for a new folder's name in the web storage assistant.
		NewFolderTitle: tr.T("New Folder"),
		NewFolderName:  tr.T("Name"),
		// TRANSLATORS: the button that creates the new folder in the web storage assistant.
		Create: tr.T("Create"),
		// TRANSLATORS: the web storage assistant: the folder shown has no folders in it.
		NoSubfolders: tr.T("No folders here"),
		// TRANSLATORS: the web storage assistant: progress while the folders are listed.
		Loading: tr.T("Loading folders…"),
		// TRANSLATORS: the web storage assistant: progress while a new folder is created on the server.
		Creating: tr.T("Creating the folder…"),
		// TRANSLATORS: the web storage assistant: the button that chooses the folder shown and adds the account.
		UseFolder: tr.T("Use This Folder"),
		Save:      tr.T("Save"),
		// TRANSLATORS: the web storage assistant: progress while a small test file is written, read and deleted in the folder.
		Testing: tr.T("Testing the folder…"),
		Adding:  tr.T("Adding the account…"),
		// TRANSLATORS: the web storage assistant: progress while an edited account is saved.
		Saving: tr.T("Saving…"),
		// TRANSLATORS: the web storage assistant: under the chosen folder of a Nextcloud or WebDAV server; the password would allow access to every file of the user, only Malachi Mail itself keeps to the folder.
		Unrestricted: tr.T("Malachi Mail writes only into this folder. The server itself does not restrict the access."),
		// TRANSLATORS: the web storage assistant: a row in the file root that creates the suggested folder; %s is its name (Malachi Mail).
		CreateSuggested: tr.T("Create the Folder “%s”"),

		TrustCertificate: tr.T("Trust Certificate…"),
		// TRANSLATORS: the web storage assistant: a line once the server's certificate was trusted.
		CertificatePinned: tr.T("The server's certificate is trusted by its fingerprint."),
	}
}

// TruncatedText is the line under a folder list the daemon cut at n
// folders.
func TruncatedText(tr Translator, n int) string {
	// TRANSLATORS: the web storage assistant: under a list of folders the server had more of; %d is how many are shown.
	return fmt.Sprintf(tr.N("Only the first %d folder is shown.", "Only the first %d folders are shown.", n), n)
}

// Step is what failed: the user's sentence depends on it.
type Step int

// The steps.
const (
	StepDetect Step = iota
	StepSignIn      // the browser sign-in (storage.loginStart, storage.loginWait)
	StepBrowse      // storage.browse, also the check of a typed password
	StepCreate      // storage.createFolder
	StepTest        // storage.test
	StepSave        // account.add, account.update
)

// Failure is what the assistant shows after a failed call: the banner,
// and the field to flag (FieldNone none). An empty Banner means the
// client's general sentence (Env.ErrorText) with What.
type Failure struct {
	Banner string
	Field  Field
	What   string
}

// FailureOf words a failed step by the error's code (docs/api.md §2,
// §4.24). Anything it does not know gets the general sentence.
func FailureOf(step Step, err error, tr Translator) Failure {
	f := Failure{What: whatOf(step, tr)}
	if errors.Is(err, context.DeadlineExceeded) {
		f.Banner = tr.T("The server did not answer in time. Try again.")
		return f
	}
	var e *api.Error
	if !errors.As(err, &e) || e == nil {
		return f
	}
	switch e.Code {
	case api.CodeAuthFailed, api.CodeAuthRequired:
		if step == StepSignIn {
			// TRANSLATORS: the web storage assistant: the server refused the sign-in in the browser.
			f.Banner = tr.T("The server refused the sign-in.")
		} else {
			// TRANSLATORS: the web storage assistant: the server refused the user name or password.
			f.Banner = tr.T("The server refused the user name or password.")
			f.Field = FieldPassword
		}
	case api.CodeRemoteFolderNotFound:
		// TRANSLATORS: the web storage assistant: the folder is not on the server (any more).
		f.Banner = tr.T("The folder does not exist on the server. Choose another one.")
	case api.CodeRemoteAccessDenied:
		// TRANSLATORS: the web storage assistant: the server does not let this user read or write the folder.
		f.Banner = tr.T("The server does not allow this account to use the folder.")
	case api.CodeRemoteQuotaExceeded:
		// TRANSLATORS: the web storage assistant: the user's storage on the server is full.
		f.Banner = tr.T("The storage on the server is full.")
	case api.CodeTLSError:
		f.Field = FieldServer
		if p, ok := certtrust.Details(e); ok && p.Category() == certtrust.Connection {
			// TRANSLATORS: the web storage assistant: no secure connection could be made (no certificate to judge).
			f.Banner = tr.T("A secure connection to the server failed.")
		} else {
			// TRANSLATORS: the web storage assistant: the server's certificate was refused; Trust Certificate… may be offered beside it.
			f.Banner = tr.T("The server's certificate is not trusted.")
		}
	case api.CodeNetworkError, api.CodeOffline:
		// TRANSLATORS: the web storage assistant: the server could not be reached.
		f.Banner = tr.T("The server cannot be reached. Check the address and your connection.")
		f.Field = FieldServer
	case api.CodeServerTimeout, api.CodeCancelled:
		if step == StepSignIn {
			// TRANSLATORS: the web storage assistant: the sign-in in the browser took too long (20 minutes) and ended.
			f.Banner = tr.T("The sign-in in the browser expired. Start it again.")
		} else {
			f.Banner = tr.T("The server did not answer in time. Try again.")
		}
	case api.CodeServerError:
		// TRANSLATORS: the web storage assistant: the server answered with an error.
		f.Banner = tr.T("The server answered with an error. Try again later.")
	case api.CodeConflict:
		if step == StepSave {
			// TRANSLATORS: the web storage assistant: an account for the same server, user and folder exists.
			f.Banner = tr.T("This folder is already connected to Malachi Mail.")
		}
	case api.CodeInvalidArgument:
		if step == StepDetect {
			// TRANSLATORS: the web storage assistant: the address is no Nextcloud and no WebDAV server.
			f.Banner = tr.T("No Nextcloud or WebDAV server was found at this address.")
			f.Field = FieldServer
		}
	}
	return f
}

// whatOf is the step's action for the general sentence.
func whatOf(step Step, tr Translator) string {
	switch step {
	case StepDetect:
		// TRANSLATORS: the action in the general error sentence of the web storage assistant ("… failed").
		return tr.T("Contacting the server")
	case StepSignIn, StepBrowse:
		// TRANSLATORS: the action in the general error sentence of the web storage assistant ("… failed").
		return tr.T("Signing in to the server")
	case StepCreate:
		// TRANSLATORS: the action in the general error sentence of the web storage assistant ("… failed").
		return tr.T("Creating the folder")
	case StepTest:
		// TRANSLATORS: the action in the general error sentence of the web storage assistant ("… failed").
		return tr.T("Testing the folder")
	}
	// TRANSLATORS: the action in the general error sentence of the web storage assistant ("… failed").
	return tr.T("Saving the account")
}

// The problems of a new folder's name (CheckFolderName).
func nameTexts(tr Translator) (invalid, slash, long string) {
	// TRANSLATORS: the web storage assistant: a new folder's name that is "." or "..", or has control characters.
	invalid = tr.T("This name cannot be used for a folder.")
	// TRANSLATORS: the web storage assistant: a new folder's name with a slash or backslash.
	slash = tr.T("A folder name cannot contain / or \\.")
	// TRANSLATORS: the web storage assistant: a new folder's name (or the path with it) is longer than the server's paths may be.
	long = tr.T("This name is too long.")
	return
}
