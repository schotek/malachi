// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Package storagectl is the assistant that adds or edits a web storage
// account (kind storage, docs/api.md §4.24; the design is
// docs/plans/web-storage.md §2.2): one folder of a Nextcloud or another
// WebDAV server that the daemon reads and writes only inside.
//
// Three pages. The server: its address (storage.detect, which says
// whether it is a Nextcloud that signs in in the browser or a WebDAV
// server). The sign-in: for a Nextcloud Sign In with Browser
// (storage.loginStart, the client opens the address in the browser,
// storage.loginWait until the user allowed Malachi Mail; the app password
// stays in the daemon and the assistant names the session,
// api.Credentials.StorageSession) or, behind "Enter an app password
// instead", the user name and an app password; for WebDAV the user name
// and password; and the account's name. The folder: the folders of the
// server one level at a time (storage.browse), the path above them, Up,
// New Folder… (storage.createFolder) and Use This Folder, which tests the
// folder (storage.test: a small file written, read and deleted) and adds
// the account (account.add). In the file root the assistant proposes
// "Malachi Mail": it opens that folder when it exists, and offers to
// create it otherwise, which happens only when the user clicks it.
//
// Editing an account (integrations.EditorStorage) opens on the folder
// page with the account's folder, listed through the stored account;
// Sign In Again leads to the sign-in page (the server stays). Saving is
// account.update; with new credentials the folder is tested first, with
// the stored ones after the update, as storage.test of a stored account
// tests its stored folder.
//
// A refused certificate offers Trust Certificate…: the confirmation
// (OnConfirmTrust) and then the step again with the certificate pinned.
//
// The state is one value (State), read anew on every OnChange: what the
// Omarchy bridge publishes and the GTK dialog would render. Every method
// must be called, and every callback runs, on the main loop (Env.Post).
// A reply is dropped once the assistant closed or anything else started
// since. Nothing typed is logged; the password leaves only in
// api.Credentials.
package storagectl

import (
	"context"
	"errors"
	"fmt"
	"log/slog"
	"net/url"
	"slices"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/certtrust"
)

// RPC budgets (docs/api.md §4.24). storage.loginWait answers at the
// latest after 60 seconds; storage.test writes, reads and deletes a file;
// account.add and account.update test again and store the password, so
// the keyring may prompt.
const (
	detectTimeout = 20 * time.Second
	loginTimeout  = 20 * time.Second
	waitTimeout   = 75 * time.Second
	cancelTimeout = 10 * time.Second
	browseTimeout = 30 * time.Second
	createTimeout = 30 * time.Second
	testTimeout   = 45 * time.Second
	saveTimeout   = 60 * time.Second
)

// Caller is the one thing the controller needs of the daemon: a call.
// *client.Client is one, the Omarchy bridge's Caller another; the tests
// pass a fake.
type Caller interface {
	Call(ctx context.Context, method string, params any, result any) error
}

// Env is what the controller runs with besides the daemon.
type Env struct {
	Tr Translator
	// ErrorText is the client's general sentence for a failed call, with
	// the step's action ("Contacting the server") as what. May be nil:
	// what alone then.
	ErrorText func(what string, err error) string
	// Post runs f on the main loop; replies come back through it.
	Post func(f func())
	// Log may be nil. Nothing typed is ever logged.
	Log *slog.Logger
}

// Page is a page of the assistant.
type Page int

// The pages.
const (
	PageServer Page = iota
	PageSignIn
	PageFolder
)

// Field is a field the assistant flags.
type Field int

// The fields.
const (
	FieldNone Field = iota
	FieldServer
	FieldUsername
	FieldPassword
	FieldNewFolder
)

// TrustRequest is what the certificate confirmation shows (the account
// assistant's "Trust This Certificate?"): the cleaned problem with the
// certificate, the server named in the body, whether a pinned
// certificate changed and the fingerprint trusted before ("" unknown).
// The same shape as calendarctl.TrustRequest.
type TrustRequest struct {
	Problem  certtrust.Problem
	Servers  []string
	Changed  bool
	Previous string
}

// State is everything the assistant shows. Every string is plain text
// (never markup), translated and, when it comes from the server, cleaned.
type State struct {
	// Editing: an existing account (EditTitle, Save, Sign In Again).
	Editing bool
	// Page is the visible page; CanGoBack the header's Back.
	Page      Page
	CanGoBack bool
	Title     string // the dialog's
	PageTitle string // the visible page's
	// Progress is the line beside the spinner ("" none); Busy: a call
	// runs, the fields and buttons are off (but Cancel while Waiting).
	Progress string
	Busy     bool
	// Error is the visible page's banner ("" none); ErrorField the field
	// to flag (FieldNone none).
	Error      string
	ErrorField Field
	// OffersTrust: Trust Certificate… beside the banner (Trust).
	OffersTrust bool
	// Pinned: the server's certificate is pinned (CertificatePinned).
	Pinned bool

	// The server page: the field as typed, the problem under it ("" none:
	// then ServerHint), Next.
	Server        string
	ServerProblem string
	CanDetect     bool

	// What storage.detect found (the account's server when editing):
	// Provider "" before; ServerURL normalised; Host for the name's
	// placeholder; Product the server's product and version ("" none).
	Provider  api.StorageProvider
	ServerURL string
	Host      string
	Product   string

	// The sign-in page. LoginFlow: the server signs in in the browser
	// (the link between the two ways is offered). BrowserSignIn: Sign In
	// with Browser and its hint are shown; Manual: the user name and
	// password fields instead (always for WebDAV). Waiting: the browser
	// sign-in runs (Progress WaitingForBrowser and Cancel → CancelSignIn).
	// SignedInAs: the browser sign-in is complete ("" not).
	LoginFlow     bool
	BrowserSignIn bool
	Manual        bool
	Waiting       bool
	SignedInAs    string
	// The fields: the user name as typed, whether a password is typed
	// (never the password), the password's label (App Password for a
	// Nextcloud) and placeholder (KeepPassword while the stored one may
	// stay), the account's name and its placeholder (the host).
	Username            string
	HasPassword         bool
	PasswordLabel       string
	PasswordPlaceholder string
	Name                string
	NamePlaceholder     string
	// CanContinue: the sign-in page's Continue (Next).
	CanContinue bool

	// The folder page. Path is the folder shown ("" the file root),
	// Crumbs the parts above the list (each opens its folder), Folders
	// the folders in it once Listed; Empty (NoSubfolders) when it has
	// none, Truncated the line of a cut list ("" none).
	Path      string
	Crumbs    []Crumb
	Folders   []Folder
	Listed    bool
	Empty     string
	Truncated string
	CanUp     bool
	// Suggest is the row that creates SuggestedFolder in the root
	// (CreateSuggested; "" none).
	Suggest string
	// New Folder…: the name as typed, the problem under it, Create.
	NewFolderName    string
	NewFolderProblem string
	CanCreateFolder  bool
	// FolderNote is the sentence under the folder (Unrestricted).
	FolderNote string
	// CanUseFolder and UseLabel are Use This Folder (Save when editing).
	CanUseFolder bool
	UseLabel     string
	// CanSignInAgain: editing, on the folder page.
	CanSignInAgain bool

	// Texts are the fixed texts (the labels the view needs besides).
	Texts Strings
}

// Controller is the assistant with the widgets replaced by a State and
// callbacks. Set the callbacks, then call Start.
type Controller struct {
	// OnChange: the state changed; the view reads State anew.
	OnChange func()
	// OnOpenURL opens the address of the browser sign-in in the web
	// browser (an http or https address on the server's origin).
	OnOpenURL func(url string)
	// OnConfirmTrust asks the certificate confirmation; answer(true) pins
	// the certificate, answer(false) or never answering pins nothing.
	OnConfirmTrust func(req TrustRequest, answer func(bool))
	// OnDone: the account was stored; the view closes the assistant.
	OnDone func(id api.AccountID, cfg api.AccountConfig)

	caller    Caller
	tr        Translator
	texts     Strings
	errorText func(string, error) string
	post      func(func())
	log       *slog.Logger

	// editing is the account being edited; nil when adding one.
	editing *api.Account

	pages    []Page
	closed   bool
	stored   bool
	op       int
	progress string
	waiting  bool

	server   string
	detected *api.StorageDetectResult
	pin      string
	trust    *certtrust.Problem

	manual         bool
	user, password string
	name           string
	// session is a complete login session (its user sessionUser);
	// pending one started and not complete.
	session, sessionUser, pending string

	path          string
	listing       *api.StorageBrowseResult
	folders       []Folder
	newName       string
	suggestLooked bool

	errText  string
	errField Field
	errPage  Page
}

// NewController builds the assistant: adding an account when editing is
// nil, else editing that account.
func NewController(c Caller, editing *api.Account, env Env) *Controller {
	log := env.Log
	if log == nil {
		log = slog.New(slog.DiscardHandler)
	}
	ctl := &Controller{
		caller:    c,
		tr:        env.Tr,
		texts:     Texts(env.Tr),
		errorText: env.ErrorText,
		post:      env.Post,
		log:       log,
		pages:     []Page{PageServer},
	}
	if editing == nil {
		return ctl
	}
	a := *editing
	ctl.editing = &a
	ctl.pages = []Page{PageFolder}
	ctl.name = a.Config.Name
	if sc := a.Config.Storage; sc != nil {
		ctl.detected = &api.StorageDetectResult{Provider: sc.Provider, ServerURL: sc.ServerURL,
			LoginFlow: sc.Provider == api.StorageNextcloud}
		ctl.server = sc.ServerURL
		ctl.pin = sc.CertificateSHA256
		ctl.user = sc.Username
		ctl.path = sc.Folder
	}
	ctl.manual = ctl.detected == nil || !ctl.detected.LoginFlow
	return ctl
}

// Start lists the edited account's folder; when adding there is nothing
// to do but to publish the state.
func (c *Controller) Start() {
	if c.editing != nil && c.listing == nil && !c.busy() {
		c.browse(c.path, true, nil)
	}
	c.changed()
}

// Close: the assistant went away; every late reply is dropped, and a
// login session that was not used ends.
func (c *Controller) Close() {
	if c.closed {
		return
	}
	c.closed = true
	c.op++
	c.cancelLogin(c.pending)
	if !c.stored {
		c.cancelLogin(c.session)
	}
	c.pending, c.session = "", ""
}

// State is what the assistant shows now.
func (c *Controller) State() State {
	s := State{
		Editing:   c.editing != nil,
		Page:      c.top(),
		CanGoBack: len(c.pages) > 1,
		Title:     c.texts.Title,
		Progress:  c.progress,
		Busy:      c.busy(),
		Pinned:    c.pin != "",
		Server:    c.server,
		Texts:     c.texts,
	}
	if s.Editing {
		s.Title = c.texts.EditTitle
	}
	switch s.Page {
	case PageServer:
		s.PageTitle = c.texts.ServerTitle
	case PageSignIn:
		s.PageTitle = c.texts.SignInTitle
	case PageFolder:
		s.PageTitle = c.texts.FolderTitle
	}
	if (c.errText != "" || c.errField != FieldNone) && c.errPage == s.Page {
		s.Error, s.ErrorField = c.errText, c.errField
		s.OffersTrust = c.trust != nil && c.OnConfirmTrust != nil
	}
	ok, problem := CheckServer(c.server, c.tr)
	s.ServerProblem = problem
	s.CanDetect = ok && !s.Busy && !s.Editing

	if d := c.detected; d != nil {
		s.Provider, s.ServerURL = d.Provider, d.ServerURL
		s.Host = hostOf(d.ServerURL)
		s.Product = product(d)
		s.LoginFlow = d.LoginFlow
	}
	s.Manual = c.manual
	s.BrowserSignIn = s.LoginFlow && !c.manual
	s.Waiting = c.waiting
	if c.session != "" && !c.manual {
		s.SignedInAs = fmt.Sprintf(c.texts.SignedInAs, board.CleanLine(c.sessionUser, api.MaxStorageNameBytes))
	}
	s.Username = c.user
	s.HasPassword = c.password != ""
	s.PasswordLabel = c.texts.PasswordLabel
	if s.Provider == api.StorageNextcloud {
		s.PasswordLabel = c.texts.AppPasswordLabel
	}
	if c.editing != nil && !c.userChanged() {
		s.PasswordPlaceholder = c.texts.KeepPassword
	}
	s.Name = c.name
	s.NamePlaceholder = s.Host
	s.CanContinue = !s.Busy && c.detected != nil &&
		((c.manual && strings.TrimSpace(c.user) != "") || (!c.manual && c.session != ""))

	s.Path = c.path
	s.Crumbs = Crumbs(c.path, c.texts.Root)
	s.CanUp = c.path != "" && !s.Busy
	if c.listing != nil {
		s.Listed = true
		s.Folders = slices.Clone(c.folders)
		if len(s.Folders) == 0 {
			s.Empty = c.texts.NoSubfolders
		}
		if c.listing.Truncated {
			s.Truncated = TruncatedText(c.tr, api.MaxStorageFolders)
		}
		if c.offersSuggested() {
			s.Suggest = fmt.Sprintf(c.texts.CreateSuggested, SuggestedFolder)
		}
	}
	s.NewFolderName = c.newName
	_, nameOK, nameProblem := CheckFolderName(c.path, c.newName, c.tr)
	s.NewFolderProblem = nameProblem
	s.CanCreateFolder = nameOK && s.Listed && !s.Busy
	if s.Provider == api.StorageNextcloud || s.Provider == api.StorageWebDAV {
		s.FolderNote = c.texts.Unrestricted
	}
	s.CanUseFolder = s.Listed && !s.Busy
	s.UseLabel = c.texts.UseFolder
	if s.Editing {
		s.UseLabel = c.texts.Save
		s.CanSignInAgain = s.Page == PageFolder && !s.Busy
	}
	return s
}

// product is "Nextcloud 30.0.2" of what storage.detect found, cleaned;
// "" when the server named nothing.
func product(d *api.StorageDetectResult) string {
	p := board.CleanLine(d.ProductName, 64)
	v := board.CleanLine(d.Version, 32)
	switch {
	case p == "":
		return ""
	case v == "":
		return p
	}
	return p + " " + v
}

// Inputs from the view.

// SetServer is the server field as typed (not when editing: the server
// stays). A changed address forgets what was found for the previous one,
// its pinned certificate and a sign-in.
func (c *Controller) SetServer(raw string) {
	if c.closed || c.editing != nil || c.busy() || raw == c.server {
		return
	}
	c.server = raw
	c.detected, c.pin, c.trust = nil, "", nil
	c.dropSession()
	c.clearError()
	c.changed()
}

// SetName is the account's name as typed.
func (c *Controller) SetName(s string) {
	if c.closed || s == c.name {
		return
	}
	c.name = s
	c.changed()
}

// SetCredentials is the user name and password as typed.
func (c *Controller) SetCredentials(user, password string) {
	if c.closed || c.busy() || (user == c.user && password == c.password) {
		return
	}
	c.user, c.password = user, password
	if c.errPage == PageSignIn && (c.errField == FieldUsername || c.errField == FieldPassword) {
		c.clearError()
	}
	c.changed()
}

// SetManual switches the sign-in page of a server that signs in in the
// browser between Sign In with Browser (false) and the user name and app
// password (true). A browser sign-in under way or complete ends.
func (c *Controller) SetManual(on bool) {
	if c.closed || c.detected == nil || !c.detected.LoginFlow || on == c.manual {
		return
	}
	if c.waiting {
		c.op++
		c.setBusy("")
	}
	c.manual = on
	c.dropSession()
	if c.errPage == PageSignIn {
		c.clearError()
	}
	c.changed()
}

// SetNewFolderName is New Folder…'s name as typed.
func (c *Controller) SetNewFolderName(s string) {
	if c.closed || s == c.newName {
		return
	}
	c.newName = s
	if c.errField == FieldNewFolder {
		c.clearError()
	}
	c.changed()
}

// Actions.

// Next is the visible page's button: Next (storage.detect), Continue
// (the typed credentials checked by listing the folders), Use This
// Folder (UseFolder).
func (c *Controller) Next() {
	if c.closed || c.busy() {
		return
	}
	switch c.top() {
	case PageServer:
		c.detect()
	case PageSignIn:
		c.continueSignIn()
	case PageFolder:
		c.UseFolder()
	}
}

// Back is the header's Back: it pops the visible page; a call under way
// is dropped and a browser sign-in under way ends.
func (c *Controller) Back() {
	if c.closed || len(c.pages) < 2 {
		return
	}
	c.op++
	c.setBusy("")
	if c.waiting {
		c.waiting = false
		c.cancelLogin(c.pending)
		c.pending = ""
	}
	c.pages = c.pages[:len(c.pages)-1]
	c.clearError()
	c.changed()
}

// SignInWithBrowser starts the browser sign-in (storage.loginStart), opens
// its address (OnOpenURL) and waits for it (storage.loginWait).
func (c *Controller) SignInWithBrowser() {
	if c.closed || c.busy() || c.top() != PageSignIn || c.detected == nil || !c.detected.LoginFlow || c.manual {
		return
	}
	c.dropSession()
	c.clearError()
	params := api.StorageLoginStartParams{ServerURL: c.detected.ServerURL, CertificateSHA256: c.pin}
	c.setBusy(c.texts.Contacting)
	var res api.StorageLoginStartResult
	c.run(loginTimeout, api.MethodStorageLoginStart, params, &res, func(err error) {
		c.setBusy("")
		if err == nil && (res.SessionID == "" || !openable(res.LoginURL)) {
			err = api.NewError(api.CodeServerError, "no login address")
		}
		if err != nil {
			c.fail(StepSignIn, err)
			return
		}
		c.log.Info("storage browser sign-in started")
		c.pending = res.SessionID
		c.waiting = true
		c.setBusy(c.texts.WaitingForBrowser)
		if c.OnOpenURL != nil {
			c.OnOpenURL(res.LoginURL)
		}
		c.wait(res.SessionID)
	})
	c.changed()
}

// CancelSignIn is the Cancel beside "Waiting for the sign-in in the
// browser…": the session ends (storage.loginCancel).
func (c *Controller) CancelSignIn() {
	if c.closed || !c.waiting {
		return
	}
	c.op++
	c.waiting = false
	c.cancelLogin(c.pending)
	c.pending = ""
	c.setBusy("")
	c.changed()
}

// SignInAgain is the folder page's Sign In Again (editing): the sign-in
// page with the account's server and user name.
func (c *Controller) SignInAgain() {
	if c.closed || c.busy() || c.editing == nil || c.top() != PageFolder {
		return
	}
	c.clearError()
	c.push(PageSignIn)
	c.changed()
}

// Open shows a folder: one of the list, a part of the path, or the
// parent. Any other path is ignored.
func (c *Controller) Open(path string) {
	if c.closed || c.busy() || c.top() != PageFolder || !c.reachable(path) {
		return
	}
	c.clearError()
	c.browse(path, false, nil)
	c.changed()
}

// Up shows the parent folder.
func (c *Controller) Up() {
	if c.path != "" {
		c.Open(Parent(c.path))
	}
}

// CreateFolder is New Folder…'s Create: the typed name in the folder
// shown (storage.createFolder), which is then opened.
func (c *Controller) CreateFolder() {
	if c.closed || c.busy() || c.top() != PageFolder || c.listing == nil {
		return
	}
	path, ok, problem := CheckFolderName(c.path, c.newName, c.tr)
	if !ok {
		if problem != "" {
			c.showError(problem, FieldNewFolder)
			c.changed()
		}
		return
	}
	c.create(path)
}

// CreateSuggested is the row that creates SuggestedFolder in the root and
// opens it.
func (c *Controller) CreateSuggested() {
	if c.closed || c.busy() || c.top() != PageFolder || !c.offersSuggested() {
		return
	}
	c.create(SuggestedFolder)
}

// UseFolder is Use This Folder (Save when editing): the folder shown is
// tested (storage.test) and the account stored (account.add or
// account.update; when editing with the stored credentials, the update
// first and the test of the stored account after it).
func (c *Controller) UseFolder() {
	if c.closed || c.busy() || c.top() != PageFolder || c.listing == nil {
		return
	}
	c.clearError()
	cfg := c.accountConfig(c.path)
	if c.editing != nil && !c.fresh() {
		// The edited configuration with the stored password (the daemon
		// uses it while server, user name and pin are the account's),
		// tested before anything is saved.
		edited := cfg.Storage
		c.test(api.StorageTarget{AccountID: string(c.editing.ID), Config: edited}, func() {
			c.save(cfg, nil)
		})
		c.changed()
		return
	}
	c.test(c.target(c.path), func() {
		c.save(cfg, nil)
	})
	c.changed()
}

// Trust is Trust Certificate…: the confirmation, then the step again with
// the certificate pinned. Editing with the stored credentials, the new
// certificate needs a new sign-in: the sign-in page opens.
func (c *Controller) Trust() {
	p := c.trust
	if c.closed || p == nil || p.Cert == nil || c.OnConfirmTrust == nil {
		return
	}
	host := c.host()
	req := TrustRequest{Problem: *p, Changed: p.Category() == certtrust.Changed, Previous: p.Expected}
	if host != "" {
		req.Servers = []string{host}
	}
	op := c.op
	asked := false
	c.OnConfirmTrust(req, func(yes bool) {
		if asked {
			return
		}
		asked = true
		if !yes || c.closed || op != c.op || c.trust != p {
			return
		}
		c.pin = p.Cert.SHA256
		c.trust = nil
		c.clearError()
		c.retry()
		c.changed()
	})
}

// retry runs the visible page's step again after a certificate was
// pinned.
func (c *Controller) retry() {
	switch c.top() {
	case PageServer:
		c.detect()
	case PageSignIn:
		if c.manual {
			c.continueSignIn()
		}
	case PageFolder:
		if c.editing != nil && !c.fresh() {
			c.push(PageSignIn)
			return
		}
		c.browse(c.path, false, nil)
	}
}

// Steps.

func (c *Controller) detect() {
	ok, problem := CheckServer(c.server, c.tr)
	if !ok {
		c.showError(problem, FieldServer)
		c.changed()
		return
	}
	c.clearError()
	params := api.StorageDetectParams{ServerURL: strings.TrimSpace(c.server), CertificateSHA256: c.pin}
	c.setBusy(c.texts.Contacting)
	var res api.StorageDetectResult
	c.run(detectTimeout, api.MethodStorageDetect, params, &res, func(err error) {
		c.setBusy("")
		if err == nil && (res.ServerURL == "" ||
			(res.Provider != api.StorageNextcloud && res.Provider != api.StorageWebDAV)) {
			err = api.NewError(api.CodeServerError, "unknown storage")
		}
		if err != nil {
			c.fail(StepDetect, err)
			return
		}
		c.log.Info("storage server found", "provider", string(res.Provider), "loginFlow", res.LoginFlow)
		c.detected = &res
		c.manual = !res.LoginFlow
		c.dropSession()
		c.push(PageSignIn)
	})
	c.changed()
}

// wait is one storage.loginWait of session id; again while it is not
// done.
func (c *Controller) wait(id string) {
	var res api.StorageLoginWaitResult
	c.run(waitTimeout, api.MethodStorageLoginWait, api.StorageLoginWaitParams{SessionID: id}, &res, func(err error) {
		if errors.Is(err, context.DeadlineExceeded) || (err == nil && !res.Done) {
			c.wait(id)
			return
		}
		c.waiting = false
		c.pending = ""
		c.setBusy("")
		if err != nil {
			c.fail(StepSignIn, err)
			return
		}
		c.log.Info("storage browser sign-in complete")
		c.session, c.sessionUser = id, res.Username
		c.afterSignIn()
	})
}

// continueSignIn is the sign-in page's Continue.
func (c *Controller) continueSignIn() {
	if c.detected == nil {
		c.popTo(PageServer)
		c.changed()
		return
	}
	if !c.manual {
		if c.session != "" {
			c.afterSignIn()
			c.changed()
		}
		return
	}
	switch {
	case strings.TrimSpace(c.user) == "":
		c.showError("", FieldUsername)
		c.changed()
		return
	case c.password == "" && c.editing != nil && !c.userChanged() && c.pin == c.storedPin():
		// Nothing new: back to the folder with the stored credentials.
		c.clearError()
		c.afterSignIn()
		c.changed()
		return
	case c.password == "":
		c.showError(c.texts.PasswordPrompt, FieldPassword)
		c.changed()
		return
	}
	c.clearError()
	c.afterSignIn()
	c.changed()
}

// afterSignIn lists the folder the assistant starts with (the root, or
// the folder shown when editing) with the credentials just given, and
// then shows the folder page.
func (c *Controller) afterSignIn() {
	path := c.path
	if c.editing == nil {
		path = ""
	}
	c.browse(path, c.editing != nil, func() { c.push(PageFolder) })
}

// browse lists path (storage.browse) and shows it; then runs after the
// listing. first: a folder that is gone falls back to the root, with the
// banner (the edited account's folder, removed on the server).
func (c *Controller) browse(path string, first bool, then func()) {
	params := api.StorageBrowseParams{StorageTarget: c.target(c.path), Path: path}
	if c.top() == PageSignIn {
		c.setBusy(c.texts.SigningIn)
	} else {
		c.setBusy(c.texts.Loading)
	}
	var res api.StorageBrowseResult
	c.run(browseTimeout, api.MethodStorageBrowse, params, &res, func(err error) {
		c.setBusy("")
		if err != nil {
			var e *api.Error
			if first && path != "" && errors.As(err, &e) && e.Code == api.CodeRemoteFolderNotFound {
				gone := FailureOf(StepBrowse, err, c.tr).Banner
				c.browse("", false, func() {
					if then != nil {
						then()
					}
					c.showError(gone, FieldNone)
				})
				return
			}
			c.fail(StepBrowse, err)
			return
		}
		c.listed(path, &res)
		if then != nil {
			then()
		}
		if c.editing == nil && path == "" && !c.suggestLooked {
			c.suggestLooked = true
			if slices.ContainsFunc(c.folders, func(f Folder) bool { return f.Path == SuggestedFolder }) {
				c.browse(SuggestedFolder, false, nil)
			}
		}
	})
}

// listed takes the folders of path: only those directly in it, at most
// api.MaxStorageFolders, their names cleaned.
func (c *Controller) listed(path string, res *api.StorageBrowseResult) {
	c.path = path
	c.listing = res
	c.folders = c.folders[:0:0]
	for _, f := range res.Folders {
		if len(c.folders) == api.MaxStorageFolders {
			res.Truncated = true
			break
		}
		if f.Path == "" || Parent(f.Path) != path || f.Path == path || !validPath(f.Path) {
			continue
		}
		c.folders = append(c.folders, Folder{Name: CleanName(f.Name), Path: f.Path})
	}
}

// validPath reports a path by the daemon's rules: segments that are not
// empty, ".", "..", with no backslash, NUL or control character.
func validPath(p string) bool {
	if len(p) > api.MaxStoragePathBytes {
		return false
	}
	for _, s := range strings.Split(p, "/") {
		if s == "" || s == "." || s == ".." || len(s) > api.MaxStorageSegmentBytes || strings.ContainsRune(s, '\\') {
			return false
		}
		for _, r := range s {
			if r < 0x20 || r == 0x7f {
				return false
			}
		}
	}
	return true
}

// create makes path (storage.createFolder) and opens it.
func (c *Controller) create(path string) {
	c.clearError()
	params := api.StorageCreateFolderParams{StorageTarget: c.target(c.path), Path: path}
	c.setBusy(c.texts.Creating)
	var res api.StorageCreateFolderResult
	c.run(createTimeout, api.MethodStorageCreateFolder, params, &res, func(err error) {
		c.setBusy("")
		if err != nil {
			f := FailureOf(StepCreate, err, c.tr)
			if f.Field == FieldNone {
				f.Field = FieldNewFolder
			}
			c.failWith(f, err)
			return
		}
		c.log.Info("storage folder created")
		c.newName = ""
		c.browse(path, false, nil)
	})
	c.changed()
}

// test is storage.test of target; then runs after it passed.
func (c *Controller) test(target api.StorageTarget, then func()) {
	c.setBusy(c.texts.Testing)
	c.run(testTimeout, api.MethodStorageTest, api.StorageTestParams{StorageTarget: target}, &api.StorageTestResult{}, func(err error) {
		c.setBusy("")
		if err != nil {
			c.fail(StepTest, err)
			return
		}
		then()
	})
}

// save is account.add, or account.update when editing, of cfg; then runs
// after it (nil: done).
func (c *Controller) save(cfg api.AccountConfig, then func()) {
	creds := api.Credentials{}
	if c.fresh() {
		creds = c.credentials()
	}
	progress := c.texts.Adding
	if c.editing != nil {
		progress = c.texts.Saving
	}
	c.setBusy(progress)
	if c.editing != nil {
		id := c.editing.ID
		params := api.AccountUpdateParams{AccountID: id, Config: cfg, Credentials: creds}
		c.run(saveTimeout, api.MethodAccountUpdate, params, &api.AccountUpdateResult{}, func(err error) {
			c.saved(id, cfg, err, then)
		})
		return
	}
	var res api.AccountAddResult
	c.run(saveTimeout, api.MethodAccountAdd, api.AccountAddParams{Config: cfg, Credentials: creds}, &res, func(err error) {
		if err == nil && res.AccountID == "" {
			err = api.NewError(api.CodeServerError, "no account id")
		}
		c.saved(res.AccountID, cfg, err, then)
	})
}

func (c *Controller) saved(id api.AccountID, cfg api.AccountConfig, err error, then func()) {
	c.setBusy("")
	if err != nil {
		c.fail(StepSave, err)
		return
	}
	c.log.Info("storage account saved", "id", id, "edit", c.editing != nil)
	// A login session is consumed by the account; the edited account now
	// is what was saved.
	c.session, c.sessionUser = "", ""
	c.password = ""
	if c.editing != nil {
		c.editing.Config = cfg
		c.pin = c.storedPin()
	}
	if then != nil {
		then()
		return
	}
	c.done(id, cfg)
}

func (c *Controller) done(id api.AccountID, cfg api.AccountConfig) {
	c.stored = true
	if c.OnDone != nil {
		c.OnDone(id, cfg)
	}
}

// Configuration.

// fresh reports credentials given in this assistant: a complete browser
// sign-in or a typed password.
func (c *Controller) fresh() bool {
	return (!c.manual && c.session != "") || (c.manual && c.password != "")
}

func (c *Controller) credentials() api.Credentials {
	if !c.manual && c.session != "" {
		return api.Credentials{StorageSession: c.session}
	}
	return api.Credentials{Password: c.password}
}

// username is the login name the credentials belong to.
func (c *Controller) username() string {
	if !c.manual && c.session != "" {
		return c.sessionUser
	}
	return strings.TrimSpace(c.user)
}

// storedPin is the edited account's pin.
func (c *Controller) storedPin() string {
	if c.editing == nil || c.editing.Config.Storage == nil {
		return ""
	}
	return c.editing.Config.Storage.CertificateSHA256
}

// userChanged reports a user name other than the edited account's (always
// when adding): the stored password never goes to another user.
func (c *Controller) userChanged() bool {
	if c.editing == nil || c.editing.Config.Storage == nil {
		return true
	}
	return c.username() != c.editing.Config.Storage.Username
}

// storageConfig is the account's storage block with folder.
func (c *Controller) storageConfig(folder string) api.StorageConfig {
	var sc api.StorageConfig
	if c.editing != nil && c.editing.Config.Storage != nil {
		sc = *c.editing.Config.Storage
	}
	if d := c.detected; d != nil {
		sc.Provider, sc.ServerURL = d.Provider, d.ServerURL
	}
	if user := c.username(); user != sc.Username {
		// The user id is the daemon's, of the user name it was read for.
		sc.Username, sc.UserID = user, ""
	}
	sc.Folder = folder
	sc.CertificateSHA256 = c.pin
	return sc
}

// accountConfig is the account's configuration with folder.
func (c *Controller) accountConfig(folder string) api.AccountConfig {
	sc := c.storageConfig(folder)
	// The daemon requires a name; an empty field means its placeholder.
	name := strings.TrimSpace(c.name)
	if name == "" {
		name = c.host()
	}
	if c.editing != nil {
		cfg := c.editing.Config
		cfg.Name, cfg.Storage = name, &sc
		return cfg
	}
	return api.AccountConfig{Kind: api.AccountStorage, Name: name, Storage: &sc}
}

// target names the server of storage.browse, createFolder and test: the
// stored account while editing with its credentials and pin, else the
// configuration with the credentials given here.
func (c *Controller) target(folder string) api.StorageTarget {
	if c.editing != nil && !c.fresh() && c.pin == c.storedPin() {
		return api.StorageTarget{AccountID: string(c.editing.ID)}
	}
	sc := c.storageConfig(folder)
	creds := c.credentials()
	return api.StorageTarget{Config: &sc, Credentials: &creds}
}

// Helpers.

func (c *Controller) top() Page  { return c.pages[len(c.pages)-1] }
func (c *Controller) busy() bool { return c.progress != "" }
func (c *Controller) host() string {
	if c.detected != nil {
		return hostOf(c.detected.ServerURL)
	}
	return hostOf(c.server)
}

// offersSuggested reports the row that creates SuggestedFolder: the root
// listed whole without it.
func (c *Controller) offersSuggested() bool {
	return c.listing != nil && c.path == "" && !c.listing.Truncated &&
		!slices.ContainsFunc(c.folders, func(f Folder) bool { return f.Path == SuggestedFolder })
}

// reachable reports a path Open may show: a listed folder, a part of the
// path shown (the root included), or the folder shown.
func (c *Controller) reachable(path string) bool {
	if path == c.path || path == "" {
		return true
	}
	if slices.ContainsFunc(c.folders, func(f Folder) bool { return f.Path == path }) {
		return true
	}
	return strings.HasPrefix(c.path, path+"/")
}

func (c *Controller) push(p Page) {
	if i := slices.Index(c.pages, p); i >= 0 {
		c.pages = c.pages[:i+1]
	} else {
		c.pages = append(c.pages, p)
	}
}

func (c *Controller) popTo(p Page) {
	if i := slices.Index(c.pages, p); i >= 0 {
		c.pages = c.pages[:i+1]
	}
}

func (c *Controller) setBusy(text string) { c.progress = text }

func (c *Controller) showError(text string, field Field) {
	c.errText, c.errField, c.errPage = text, field, c.top()
	c.trust = nil
}

func (c *Controller) clearError() {
	c.errText, c.errField = "", FieldNone
	c.trust = nil
}

// fail is a failed step: its banner (the client's general sentence when
// the step has none), the field flagged, Trust Certificate… for a
// certificate that may be trusted.
func (c *Controller) fail(step Step, err error) {
	c.failWith(FailureOf(step, err, c.tr), err)
}

func (c *Controller) failWith(f Failure, err error) {
	code := 0
	var e *api.Error
	if errors.As(err, &e) && e != nil {
		code = int(e.Code)
	}
	c.log.Info("storage assistant step failed", "code", code)
	banner := f.Banner
	if banner == "" {
		banner = f.What
		if c.errorText != nil {
			banner = c.errorText(f.What, err)
		}
	}
	c.showError(banner, f.Field)
	if p, ok := c.trustable(e); ok {
		c.trust = &p
	}
}

// trustable is the TLS problem the assistant may offer to trust: an https
// server, a certificate the system refused or one other than the pinned
// (never a connection failure), and not the pinned one.
func (c *Controller) trustable(e *api.Error) (certtrust.Problem, bool) {
	if e == nil || e.Code != api.CodeTLSError {
		return certtrust.Problem{}, false
	}
	server := strings.TrimSpace(c.server)
	if c.detected != nil {
		server = c.detected.ServerURL
	}
	if strings.Contains(server, "://") && !strings.HasPrefix(strings.ToLower(server), "https://") {
		return certtrust.Problem{}, false
	}
	p, ok := certtrust.Details(e)
	if !ok || p.Cert == nil || p.Category() == certtrust.Connection || p.Cert.SHA256 == c.pin {
		return certtrust.Problem{}, false
	}
	return p, true
}

// dropSession ends a browser sign-in under way or complete.
func (c *Controller) dropSession() {
	c.cancelLogin(c.pending)
	c.cancelLogin(c.session)
	c.pending, c.session, c.sessionUser = "", "", ""
	c.waiting = false
}

// cancelLogin ends a login session in the daemon; nothing waits for it.
func (c *Controller) cancelLogin(id string) {
	if id == "" {
		return
	}
	caller := c.caller
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), cancelTimeout)
		defer cancel()
		_ = caller.Call(ctx, api.MethodStorageLoginCancel, api.StorageLoginCancelParams{SessionID: id},
			&api.StorageLoginCancelResult{})
	}()
}

// run calls method off the main loop and runs done with its error on the
// main loop, unless the assistant closed or another call started since.
// result is written before done runs.
func (c *Controller) run(timeout time.Duration, method string, params, result any, done func(error)) {
	c.op++
	op := c.op
	caller, post := c.caller, c.post
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), timeout)
		defer cancel()
		err := caller.Call(ctx, method, params, result)
		post(func() {
			if c.closed || op != c.op {
				return
			}
			done(err)
			c.changed()
		})
	}()
}

func (c *Controller) changed() {
	if !c.closed && c.OnChange != nil {
		c.OnChange()
	}
}

// openable reports an address the browser may be sent to: http or https
// with a host.
func openable(s string) bool {
	u, err := url.Parse(s)
	if err != nil || u.Host == "" {
		return false
	}
	switch strings.ToLower(u.Scheme) {
	case "https", "http":
		return true
	}
	return false
}
