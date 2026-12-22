// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"
	"net/url"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendarctl"
	"github.com/schotek/malachi/ui/internal/storagectl"
)

// The web storage assistant (docs/plans/web-storage.md §2.2) for the Qt
// window: ui/internal/storagectl's Controller as it is, without widgets.
// One assistant at a time, opened by Add… of Web Storage on Preferences →
// Integrations (action open {}) or a storage row's Edit (open {accountId,
// config}: the account being edited), raised when asked for again (the
// event "storage.raise"), closed by close or once the account was stored.
// Its state is the event "storage.state" (StorageState): every text
// already translated, the folder list, the error banner, the certificate
// confirmation. The address of the browser sign-in goes to the window as
// "storage.openUrl" (http or https only). The password is never
// published nor logged: the state says only whether one is typed.

// The kinds of the events (storagebridge.h).
const (
	eventStorageState   = "storage.state"
	eventStorageRaise   = "storage.raise"
	eventStorageOpenURL = "storage.openUrl"
)

// StorageBridge is the web storage assistant of the window.
type StorageBridge struct {
	host    Host
	loop    *Loop
	call    storagectl.Caller
	loc     *time.Location
	now     func() time.Time
	stopped bool

	session *storageSession
	out     channel
}

// storageSession is the assistant open.
type storageSession struct {
	ctl *storagectl.Controller
	// trust is the certificate confirmation up (nil none).
	trust *storageTrust
}

// storageTrust is a certificate confirmation waiting for its answer.
type storageTrust struct {
	req    storagectl.TrustRequest
	answer func(bool)
}

// StorageState is the assistant. Open false: none (nothing else is set).
type StorageState struct {
	Open    bool `json:"open"`
	Editing bool `json:"editing"`
	// Page is "server", "signIn" or "folder".
	Page      string `json:"page"`
	CanGoBack bool   `json:"canGoBack"`
	Title     string `json:"title"`
	PageTitle string `json:"pageTitle"`
	// Progress is the line beside the spinner ("" none); Busy: a call
	// runs, the fields and buttons are off (Cancel while Waiting).
	Progress string `json:"progress"`
	Busy     bool   `json:"busy"`
	// Error is the banner ("" none); ErrorField "server", "username",
	// "password", "newFolder" or "".
	Error       string `json:"error"`
	ErrorField  string `json:"errorField"`
	OffersTrust bool   `json:"offersTrust"`
	Pinned      bool   `json:"pinned"`

	// The server page.
	Server        string `json:"server"`
	ServerProblem string `json:"serverProblem"`
	CanDetect     bool   `json:"canDetect"`

	// What storage.detect found: "nextcloud", "webdav" or "".
	Provider  string `json:"provider"`
	ServerURL string `json:"serverUrl"`
	Host      string `json:"host"`
	Product   string `json:"product"`

	// The sign-in page.
	LoginFlow           bool   `json:"loginFlow"`
	BrowserSignIn       bool   `json:"browserSignIn"`
	Manual              bool   `json:"manual"`
	Waiting             bool   `json:"waiting"`
	SignedInAs          string `json:"signedInAs"`
	Username            string `json:"username"`
	HasPassword         bool   `json:"hasPassword"`
	PasswordLabel       string `json:"passwordLabel"`
	PasswordPlaceholder string `json:"passwordPlaceholder"`
	Name                string `json:"name"`
	NamePlaceholder     string `json:"namePlaceholder"`
	CanContinue         bool   `json:"canContinue"`

	// The folder page: Path "" the file root; Crumbs root first, each
	// opens its folder; Folders once Listed.
	Path             string              `json:"path"`
	Crumbs           []StorageFolderItem `json:"crumbs"`
	Folders          []StorageFolderItem `json:"folders"`
	Listed           bool                `json:"listed"`
	Empty            string              `json:"empty"`
	Truncated        string              `json:"truncated"`
	CanUp            bool                `json:"canUp"`
	Suggest          string              `json:"suggest"`
	NewFolderName    string              `json:"newFolderName"`
	NewFolderProblem string              `json:"newFolderProblem"`
	CanCreateFolder  bool                `json:"canCreateFolder"`
	FolderNote       string              `json:"folderNote"`
	CanUseFolder     bool                `json:"canUseFolder"`
	UseLabel         string              `json:"useLabel"`
	CanSignInAgain   bool                `json:"canSignInAgain"`

	// Texts are the fixed labels the window needs besides.
	Texts map[string]string `json:"texts"`
	// Trust is the certificate confirmation up; nil none.
	Trust *TrustState `json:"trust"`
}

// StorageFolderItem is a folder of the list or a part of the path: its
// name as shown (cleaned) and the path that opens it.
type StorageFolderItem struct {
	Name string `json:"name"`
	Path string `json:"path"`
}

// storageArgs are the actions' arguments.
type storageArgs struct {
	// open: the account being edited (none: a new one).
	AccountID string          `json:"accountId"`
	Config    json.RawMessage `json:"config"`
	// server, name, newFolderName: the field as typed.
	Text string `json:"text"`
	// credentials: the user name and password as typed.
	Username string `json:"username"`
	Password string `json:"password"`
	// manual: the app password fields (true) or the browser sign-in.
	On bool `json:"on"`
	// openFolder: a listed folder or a part of the path.
	Path string `json:"path"`
}

// NewStorageBridge is the web storage assistant over host, its calls
// through call. Nothing runs before it opens.
func NewStorageBridge(host Host, loop *Loop, call storagectl.Caller) *StorageBridge {
	return &StorageBridge{host: host, loop: loop, call: call, loc: time.Local, now: time.Now}
}

// Action runs an action of the assistant with its arguments' JSON; false
// when it was not taken (unknown, nothing open, refused by its state).
func (s *StorageBridge) Action(name string, raw []byte) bool {
	if s.stopped {
		return false
	}
	var a storageArgs
	if len(raw) > 0 && json.Unmarshal(raw, &a) != nil {
		return false
	}
	if name == "open" {
		return s.open(a)
	}
	if name == "retranslate" {
		s.changed()
		return true
	}
	ss := s.session
	if ss == nil {
		return false
	}
	c := ss.ctl
	st := c.State()
	switch name {
	case "server":
		c.SetServer(a.Text)
	case "name":
		c.SetName(a.Text)
	case "credentials":
		c.SetCredentials(a.Username, a.Password)
	case "manual":
		c.SetManual(a.On)
	case "newFolderName":
		c.SetNewFolderName(a.Text)
	case "next":
		if st.Busy {
			return false
		}
		c.Next()
	case "back":
		if !st.CanGoBack {
			return false
		}
		c.Back()
	case "signInWithBrowser":
		if !st.BrowserSignIn || st.Busy {
			return false
		}
		c.SignInWithBrowser()
	case "cancelSignIn":
		if !st.Waiting {
			return false
		}
		c.CancelSignIn()
	case "signInAgain":
		if !st.CanSignInAgain {
			return false
		}
		c.SignInAgain()
	case "openFolder":
		if st.Page != storagectl.PageFolder || st.Busy {
			return false
		}
		c.Open(a.Path)
	case "up":
		if !st.CanUp {
			return false
		}
		c.Up()
	case "createFolder":
		if !st.CanCreateFolder {
			return false
		}
		c.CreateFolder()
	case "createSuggested":
		if st.Suggest == "" || st.Busy {
			return false
		}
		c.CreateSuggested()
	case "useFolder":
		if !st.CanUseFolder {
			return false
		}
		c.UseFolder()
	case "trust":
		if !st.OffersTrust || ss.trust != nil {
			return false
		}
		c.Trust()
	case "trustConfirm", "trustCancel":
		t := ss.trust
		if t == nil {
			return false
		}
		ss.trust = nil
		t.answer(name == "trustConfirm")
	case "close":
		s.close()
		return true
	default:
		return false
	}
	// A field typed that changed nothing the controller holds still
	// publishes (the controller calls OnChange only on a change).
	s.changed()
	return true
}

// open opens the assistant (editing the account of a when it names one),
// or raises the one open.
func (s *StorageBridge) open(a storageArgs) bool {
	if s.session != nil {
		s.emit(eventStorageRaise, struct{}{})
		return true
	}
	var editing *api.Account
	if a.AccountID != "" {
		var cfg api.AccountConfig
		if len(a.Config) == 0 || json.Unmarshal(a.Config, &cfg) != nil || cfg.Protocol() != api.AccountStorage {
			return false
		}
		editing = &api.Account{ID: api.AccountID(a.AccountID), Enabled: true, Config: cfg}
	}
	tr := translator{s.host}
	ctl := storagectl.NewController(s.call, editing, storagectl.Env{
		Tr:        tr,
		ErrorText: func(what string, err error) string { return s.host.RPCText(what, FailureJSON(err)) },
		Post:      s.loop.Post,
	})
	ss := &storageSession{ctl: ctl}
	s.session = ss
	mine := func() bool { return s.session == ss && !s.stopped }
	ctl.OnChange = func() {
		if mine() {
			s.changed()
		}
	}
	ctl.OnOpenURL = func(u string) {
		if mine() && webAddress(u) {
			s.emit(eventStorageOpenURL, urlEvent{URL: u})
		}
	}
	ctl.OnConfirmTrust = func(req storagectl.TrustRequest, answer func(bool)) {
		if !mine() || req.Problem.Cert == nil {
			return
		}
		ss.trust = &storageTrust{req: req, answer: answer}
		s.changed()
	}
	ctl.OnDone = func(api.AccountID, api.AccountConfig) {
		// The assistant closes; the accounts follow notify.accountsChanged.
		if mine() {
			s.close()
		}
	}
	ctl.Start()
	s.changed()
	return true
}

// close closes the assistant; a confirmation up goes with it, pinning
// nothing, and a login session not used ends (Controller.Close).
func (s *StorageBridge) close() {
	ss := s.session
	if ss == nil {
		return
	}
	s.session = nil
	if t := ss.trust; t != nil {
		ss.trust = nil
		t.answer(false)
	}
	ss.ctl.Close()
	s.changed()
}

// Stop closes the assistant and ends the bridge.
func (s *StorageBridge) Stop() {
	if s.stopped {
		return
	}
	s.close()
	s.stopped = true
}

// changed publishes the state in the next drain (nothing before the
// assistant first opened).
func (s *StorageBridge) changed() {
	if s.session == nil && s.out.last == nil {
		return
	}
	if s.out.queued || s.stopped {
		return
	}
	s.out.queued = true
	s.loop.Post(func() {
		s.out.queued = false
		if s.stopped {
			return
		}
		raw, err := json.Marshal(s.State())
		if err == nil && string(raw) != string(s.out.last) {
			s.out.last = raw
			s.host.Emit(eventStorageState, raw)
		}
	})
}

func (s *StorageBridge) emit(kind string, payload any) {
	if s.stopped {
		return
	}
	if raw, err := json.Marshal(payload); err == nil {
		s.host.Emit(kind, raw)
	}
}

// webAddress reports an address the window may hand the browser: http or
// https with a host.
func webAddress(s string) bool {
	u, err := url.Parse(s)
	if err != nil || u.Host == "" {
		return false
	}
	switch strings.ToLower(u.Scheme) {
	case "http", "https":
		return true
	}
	return false
}

func storagePageName(p storagectl.Page) string {
	switch p {
	case storagectl.PageSignIn:
		return "signIn"
	case storagectl.PageFolder:
		return "folder"
	}
	return "server"
}

func storageFieldName(f storagectl.Field) string {
	switch f {
	case storagectl.FieldServer:
		return "server"
	case storagectl.FieldUsername:
		return "username"
	case storagectl.FieldPassword:
		return "password"
	case storagectl.FieldNewFolder:
		return "newFolder"
	}
	return ""
}

// State is the assistant as the window shows it.
func (s *StorageBridge) State() any {
	ss := s.session
	if ss == nil {
		return struct {
			Open bool `json:"open"`
		}{}
	}
	st := ss.ctl.State()
	t := st.Texts
	out := StorageState{Open: true, Editing: st.Editing, Page: storagePageName(st.Page), CanGoBack: st.CanGoBack,
		Title: st.Title, PageTitle: st.PageTitle, Progress: st.Progress, Busy: st.Busy,
		Error: st.Error, ErrorField: storageFieldName(st.ErrorField), OffersTrust: st.OffersTrust, Pinned: st.Pinned,
		Server: st.Server, ServerProblem: st.ServerProblem, CanDetect: st.CanDetect,
		Provider: string(st.Provider), ServerURL: st.ServerURL, Host: st.Host, Product: st.Product,
		LoginFlow: st.LoginFlow, BrowserSignIn: st.BrowserSignIn, Manual: st.Manual, Waiting: st.Waiting,
		SignedInAs: st.SignedInAs, Username: st.Username, HasPassword: st.HasPassword,
		PasswordLabel: st.PasswordLabel, PasswordPlaceholder: st.PasswordPlaceholder,
		Name: st.Name, NamePlaceholder: st.NamePlaceholder, CanContinue: st.CanContinue,
		Path: st.Path, Crumbs: []StorageFolderItem{}, Folders: []StorageFolderItem{}, Listed: st.Listed,
		Empty: st.Empty, Truncated: st.Truncated, CanUp: st.CanUp, Suggest: st.Suggest,
		NewFolderName: st.NewFolderName, NewFolderProblem: st.NewFolderProblem, CanCreateFolder: st.CanCreateFolder,
		FolderNote: st.FolderNote, CanUseFolder: st.CanUseFolder, UseLabel: st.UseLabel,
		CanSignInAgain: st.CanSignInAgain,
		Texts: map[string]string{
			"serverLabel":       t.ServerLabel,
			"serverHint":        t.ServerHint,
			"serverPlaceholder": storagectl.ServerPlaceholder,
			"next":              t.Next,
			"signInWithBrowser": t.SignInWithBrowser,
			"signInHint":        t.SignInHint,
			"useAppPassword":    t.UseAppPassword,
			"useBrowser":        t.UseBrowser,
			"appPasswordHint":   t.AppPasswordHint,
			"usernameLabel":     t.UsernameLabel,
			"nameLabel":         t.NameLabel,
			"continue":          t.Continue,
			"cancel":            t.Cancel,
			"signInAgain":       t.SignInAgain,
			"up":                t.Up,
			"newFolder":         t.NewFolder,
			"newFolderTitle":    t.NewFolderTitle,
			"newFolderName":     t.NewFolderName,
			"create":            t.Create,
			"trust":             t.TrustCertificate,
			"pinned":            t.CertificatePinned,
		},
	}
	for _, c := range st.Crumbs {
		out.Crumbs = append(out.Crumbs, StorageFolderItem(c))
	}
	for _, f := range st.Folders {
		out.Folders = append(out.Folders, StorageFolderItem(f))
	}
	if ss.trust != nil {
		r := ss.trust.req
		out.Trust = trustStateOf(s.host, calendarctl.TrustRequest{Problem: r.Problem, Servers: r.Servers,
			Changed: r.Changed, Previous: r.Previous}, s.now(), s.loc)
	}
	return out
}
