// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"
	"os"
	"reflect"
	"strings"
	"time"
	"unicode"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/settingsync"
	"github.com/schotek/malachi/ui/internal/syncctl"
)

// The sync group (docs/plans/instance-sync.md, docs/api.md §4.25) for the
// Qt window: ui/internal/syncctl's Controller as it is, without widgets.
// It runs from the start, not only while Preferences shows: the main
// window's bar (State.Bar) follows the group's status. Preferences → Sync
// draws the page from the published state and opens the sheets through
// the actions; the sheets draw from it too (its Sheet and Form). The
// state is the event "sync.state" (SyncState): every text already
// translated, names of other computers and subjects cleaned by the
// controller, all of it plain text. A password crosses only from the
// window's field through an action into the controller, which sends it
// in a call's parameters; it is never published nor logged (the state
// says only whether one is typed).
//
// The settings of the group (docs/api.md §4.25, Settings) run here too:
// ui/internal/settingsync over the window's preferences (hostValues),
// from the start and again after each connection; what another computer
// changed comes as notify.syncSettingsChanged and is written to the
// preferences without going back.

// The kinds of the events (syncbridge.h).
const eventSyncState = "sync.state"

// SyncBridge is the sync group of the window.
type SyncBridge struct {
	host     Host
	loop     *Loop
	call     syncctl.Caller
	loc      *time.Location
	now      func() time.Time
	hostName string
	stopped  bool

	ctl *syncctl.Controller
	out channel

	// settings keeps the window's preferences in step with the daemon's
	// settings document; values are those preferences.
	settings *settingsync.Syncer
	values   *hostValues
}

// SyncChoice is a storage account to choose, or a computer of All as on
// “…” (its id and the button's text).
type SyncChoice struct {
	ID   string `json:"id"`
	Name string `json:"name"`
}

// SyncDevice is a computer of the group.
type SyncDevice struct {
	ID        string `json:"id"`
	Name      string `json:"name"`
	Line      string `json:"line"`
	This      bool   `json:"this"`
	CanRemove bool   `json:"canRemove"`
}

// SyncConflictRow is a row of the conflicts dialog: both versions in
// words and the choice so far ("local", "remote" or "").
type SyncConflictRow struct {
	ID      string `json:"id"`
	Subject string `json:"subject"`
	Kind    string `json:"kind"`
	// Key is a setting's key (Subject its name); "" a case's conflict.
	Key          string `json:"key"`
	Local        string `json:"local"`
	Remote       string `json:"remote"`
	RemoteName   string `json:"remoteName"`
	RemoteDevice string `json:"remoteDevice"`
	Take         string `json:"take"`
}

// SyncForm is the open sheet's fields: whether a password is typed (never
// the password), the problem under the new one, the sheet's primary
// button and whether it may be pressed.
type SyncForm struct {
	Title           string `json:"title"`
	HasPassword     bool   `json:"hasPassword"`
	HasAgain        bool   `json:"hasAgain"`
	HasCurrent      bool   `json:"hasCurrent"`
	PasswordProblem string `json:"passwordProblem"`
	// Strength (0 none, 1 weak … 4 strong) and StrengthText: the meter
	// under a new password.
	Strength     int    `json:"strength"`
	StrengthText string `json:"strengthText"`
	DeviceName   string `json:"deviceName"`
	Remember     bool   `json:"remember"`
	Initial      string `json:"initial"`
	NewKey       bool   `json:"newKey"`
	DeleteFiles  bool   `json:"deleteFiles"`
	// ShareBoard, ShareSettings and ShareTasks are the check boxes of the
	// create and join sheets (ShowShare: the sheet has them).
	ShareBoard    bool   `json:"shareBoard"`
	ShareSettings bool   `json:"shareSettings"`
	ShareTasks    bool   `json:"shareTasks"`
	ShowShare     bool   `json:"showShare"`
	Body          string `json:"body"`
	Primary       string `json:"primary"`
	CanSubmit     bool   `json:"canSubmit"`
}

// SyncBar is the main window's bar (Kind "" none): "locked" (its action
// opens the unlock sheet), "conflicts" (the conflicts dialog) or "ended"
// (Preferences → Sync).
type SyncBar struct {
	Kind   string `json:"kind"`
	Text   string `json:"text"`
	Action string `json:"action"`
}

// SyncState is the page, its sheet and the bar.
type SyncState struct {
	Loaded    bool         `json:"loaded"`
	Phase     string       `json:"phase"`
	NoStorage bool         `json:"noStorage"`
	Storages  []SyncChoice `json:"storages"`
	Storage   string       `json:"storage"`
	CanSetUp  bool         `json:"canSetUp"`
	Ended     string       `json:"ended"`

	StatusLine string       `json:"statusLine"`
	DeviceName string       `json:"deviceName"`
	Devices    []SyncDevice `json:"devices"`
	Conflicts  int          `json:"conflicts"`
	Waiting    string       `json:"waiting"`
	KeyNote    string       `json:"keyNote"`
	CanSyncNow bool         `json:"canSyncNow"`
	// Unlocked: the group runs (or failed its last round): Remove…,
	// Change Password…, Lock and Resolve… are offered.
	Unlocked bool `json:"unlocked"`
	// Scopes is what this computer shares: the page's switches Board,
	// Settings and Tasks (ShowScopes: shown; ShowTasks: Tasks too, a
	// daemon that shares them; CanSetScopes: may be turned).
	Scopes       SyncScopes `json:"scopes"`
	ShowScopes   bool       `json:"showScopes"`
	ShowTasks    bool       `json:"showTasks"`
	CanSetScopes bool       `json:"canSetScopes"`
	Progress     string     `json:"progress"`
	Busy         bool       `json:"busy"`
	Error        string     `json:"error"`

	// Sheet is "" none, "create", "join", "unlock", "changePassword",
	// "remove", "leave" or "conflicts".
	Sheet        string            `json:"sheet"`
	Form         SyncForm          `json:"form"`
	ConflictRows []SyncConflictRow `json:"conflictRows"`
	TakeAll      []SyncChoice      `json:"takeAll"`
	CanResolve   bool              `json:"canResolve"`

	Bar SyncBar `json:"bar"`
	// Texts are the fixed texts (syncctl.Strings) by their field's name
	// with a small first letter: "pageTitle", "setUp", "remove", ….
	Texts map[string]string `json:"texts"`
}

// SyncScopes is what this computer shares with its group.
type SyncScopes struct {
	Board    bool `json:"board"`
	Settings bool `json:"settings"`
	Tasks    bool `json:"tasks"`
}

// syncArgs are the actions' arguments.
type syncArgs struct {
	// chooseStorage, remove, chooseAll, choose: an account's or a
	// computer's or a conflict's id.
	ID string `json:"id"`
	// password, again, current, deviceName: the field as typed.
	Text string `json:"text"`
	// remember, newKey, deleteFiles, shareBoard, shareSettings,
	// shareTasks, scopeBoard, scopeSettings, scopeTasks.
	On bool `json:"on"`
	// initial: "group", "merge" or "local"; choose: "local" or "remote".
	Value string `json:"value"`
}

// NewSyncBridge is the sync group over host, its calls through call; it
// asks the daemon's status at once.
func NewSyncBridge(host Host, loop *Loop, call syncctl.Caller) *SyncBridge {
	name, _ := os.Hostname()
	s := &SyncBridge{host: host, loop: loop, call: call, loc: time.Local, now: time.Now, hostName: deviceName(name)}
	s.start()
	s.startSettings()
	return s
}

// deviceName proposes this computer's name from its host name: the first
// label of a dotted name.
func deviceName(host string) string {
	host = strings.TrimSpace(host)
	if i := strings.IndexByte(host, '.'); i > 0 {
		host = host[:i]
	}
	return host
}

// start makes the controller (again: its texts are translated as it is
// made) and asks the status and the storage accounts.
func (s *SyncBridge) start() {
	if s.ctl != nil {
		s.ctl.Close()
	}
	ctl := syncctl.NewController(s.call, syncctl.Env{
		Tr:         translator{s.host},
		ErrorText:  func(what string, err error) string { return s.host.RPCText(what, FailureJSON(err)) },
		Post:       s.loop.Post,
		Now:        func() time.Time { return s.now() },
		When:       func(t time.Time) string { return boardDates{host: s.host, loc: s.loc}.DateTime(t) },
		DeviceName: s.hostName,
	})
	s.ctl = ctl
	ctl.OnChange = func() {
		if s.ctl == ctl && !s.stopped {
			s.changed()
		}
	}
	ctl.Start()
}

// startSettings makes the settings' syncer and reads the document.
func (s *SyncBridge) startSettings() {
	s.values = &hostValues{host: s.host, watchers: map[int]func(string){}}
	s.settings = settingsync.New(s.call, s.values, settingsync.Env{Post: s.loop.Post})
	s.settings.Start()
}

// SettingChanged: a key of the window's preferences changed (by the
// user, or written by the settings' syncer).
func (s *SyncBridge) SettingChanged(key string) {
	if !s.stopped && s.values != nil {
		s.values.changed(key)
	}
}

// Action runs an action of the page or its sheet with its arguments'
// JSON; false when it was not taken (unknown, or refused by the state).
func (s *SyncBridge) Action(name string, raw []byte) bool {
	if s.stopped {
		return false
	}
	var a syncArgs
	if len(raw) > 0 && json.Unmarshal(raw, &a) != nil {
		return false
	}
	c := s.ctl
	st := c.State()
	unlocked := st.Phase == api.SyncGroupRunning || st.Phase == api.SyncGroupError
	switch name {
	case "retranslate":
		// The open sheet goes with the controller: what was typed is
		// not kept anywhere to be put back.
		s.start()
	case "chooseStorage":
		if !st.CanSetUp && st.Phase != api.SyncGroupNone {
			return false
		}
		c.ChooseStorage(api.AccountID(a.ID))
	case "setUp":
		if !st.CanSetUp {
			return false
		}
		c.SetUp()
	case "unlock":
		if st.Phase != api.SyncGroupLocked {
			return false
		}
		c.Unlock()
	case "changePassword":
		if !unlocked {
			return false
		}
		c.ChangePassword()
	case "remove":
		if !unlocked {
			return false
		}
		c.Remove(a.ID)
	case "leave":
		if st.Phase == api.SyncGroupNone {
			return false
		}
		c.Leave()
	case "lock":
		if !unlocked || st.Busy {
			return false
		}
		c.Lock()
	case "syncNow":
		if !st.CanSyncNow {
			return false
		}
		c.SyncNow()
	case "activated":
		// A window of the app became active: the controller asks for a
		// quiet round when its rules allow one.
		c.Activated()
	case "resolve":
		if !unlocked || st.Conflicts == 0 {
			return false
		}
		c.Resolve()
	case "password":
		c.SetPassword(a.Text)
	case "again":
		c.SetAgain(a.Text)
	case "current":
		c.SetCurrent(a.Text)
	case "deviceName":
		c.SetDeviceName(a.Text)
	case "remember":
		c.SetRemember(a.On)
	case "initial":
		c.SetInitial(api.SyncGroupInitial(a.Value))
	case "newKey":
		c.SetNewKey(a.On)
	case "deleteFiles":
		c.SetDeleteFiles(a.On)
	case "shareBoard":
		c.SetShareBoard(a.On)
	case "shareSettings":
		c.SetShareSettings(a.On)
	case "shareTasks":
		c.SetShareTasks(a.On)
	case "scopeBoard", "scopeSettings", "scopeTasks":
		if !st.CanSetScopes || name == "scopeTasks" && !st.ShowTasks {
			return false
		}
		want := st.Scopes
		switch name {
		case "scopeBoard":
			want.Board = a.On
		case "scopeSettings":
			want.Settings = a.On
		default:
			want.Tasks = a.On
		}
		c.SetScopes(want)
	case "choose":
		c.Choose(a.ID, a.Value)
	case "chooseAll":
		c.ChooseAll(a.ID)
	case "cancel":
		if st.Sheet == syncctl.SheetNone {
			return false
		}
		c.Cancel()
	case "submit":
		if st.Sheet == syncctl.SheetNone || !st.Form.CanSubmit || st.Busy {
			return false
		}
		c.Submit()
	default:
		return false
	}
	s.changed()
	return true
}

// Notify takes notify.syncGroupState and notify.syncSettingsChanged.
func (s *SyncBridge) Notify(method string, params json.RawMessage) {
	if s.stopped {
		return
	}
	if s.settings != nil && s.settings.Notify(method, params) {
		return
	}
	if method != api.NotifySyncGroupState {
		return
	}
	var n api.SyncGroupStateNotification
	if json.Unmarshal(params, &n) != nil {
		return
	}
	s.ctl.HandleStatus(n.Status)
}

// AccountsChanged is notify.accountsChanged: a web storage account may
// have come or gone.
func (s *SyncBridge) AccountsChanged() {
	if !s.stopped {
		s.ctl.HandleAccountsChanged()
	}
}

// ConnectionChanged: the status and the accounts are asked again after
// connecting (a new daemon may be in another phase).
func (s *SyncBridge) ConnectionChanged(connected bool) {
	if !s.stopped && connected {
		s.ctl.Start()
		if s.settings != nil {
			s.settings.Start()
		}
	}
}

// Stop ends it: no answer is taken any more, and an open sheet goes with
// what was typed in it.
func (s *SyncBridge) Stop() {
	if s.stopped {
		return
	}
	s.stopped = true
	s.ctl.Close()
	if s.settings != nil {
		s.settings.Stop()
	}
}

// changed publishes the state in the next drain.
func (s *SyncBridge) changed() {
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
			s.host.Emit(eventSyncState, raw)
		}
	})
}

func syncSheetName(sh syncctl.Sheet) string {
	switch sh {
	case syncctl.SheetCreate:
		return "create"
	case syncctl.SheetJoin:
		return "join"
	case syncctl.SheetUnlock:
		return "unlock"
	case syncctl.SheetChangePassword:
		return "changePassword"
	case syncctl.SheetRemove:
		return "remove"
	case syncctl.SheetLeave:
		return "leave"
	case syncctl.SheetConflicts:
		return "conflicts"
	}
	return ""
}

// syncTexts are the fixed texts by their field's name, its first letter
// small.
func syncTexts(t syncctl.Strings) map[string]string {
	out := map[string]string{}
	v := reflect.ValueOf(t)
	ty := v.Type()
	for i := 0; i < ty.NumField(); i++ {
		if ty.Field(i).Type.Kind() != reflect.String {
			continue
		}
		r := []rune(ty.Field(i).Name)
		r[0] = unicode.ToLower(r[0])
		out[string(r)] = v.Field(i).String()
	}
	return out
}

// State is the page, its sheet and the bar as the window shows them.
func (s *SyncBridge) State() SyncState {
	st := s.ctl.State()
	f := st.Form
	out := SyncState{Loaded: st.Loaded, Phase: string(st.Phase), NoStorage: st.NoStorage, Storages: []SyncChoice{},
		Storage: string(st.Storage), CanSetUp: st.CanSetUp, Ended: st.Ended, StatusLine: st.StatusLine,
		DeviceName: st.DeviceName, Devices: []SyncDevice{}, Conflicts: st.Conflicts, Waiting: st.Waiting,
		KeyNote: st.KeyNote, CanSyncNow: st.CanSyncNow,
		Scopes:     SyncScopes{Board: st.Scopes.Board, Settings: st.Scopes.Settings, Tasks: st.Scopes.Tasks},
		ShowScopes: st.ShowScopes, ShowTasks: st.ShowTasks, CanSetScopes: st.CanSetScopes,
		Unlocked: st.Phase == api.SyncGroupRunning || st.Phase == api.SyncGroupError,
		Progress: st.Progress, Busy: st.Busy, Error: st.Error, Sheet: syncSheetName(st.Sheet),
		Form: SyncForm{Title: f.Title, HasPassword: f.HasPassword, HasAgain: f.HasAgain, HasCurrent: f.HasCurrent,
			PasswordProblem: f.PasswordProblem, Strength: int(f.Strength), StrengthText: f.StrengthText, DeviceName: f.DeviceName, Remember: f.Remember,
			Initial: string(f.Initial), NewKey: f.NewKey, DeleteFiles: f.DeleteFiles, ShareBoard: f.ShareBoard,
			ShareSettings: f.ShareSettings, ShareTasks: f.ShareTasks, ShowShare: f.ShowShare, Body: f.Body,
			Primary: f.Primary, CanSubmit: f.CanSubmit},
		ConflictRows: []SyncConflictRow{}, TakeAll: []SyncChoice{}, CanResolve: st.CanResolve,
		Bar:   SyncBar{Kind: st.Bar.Kind, Text: st.Bar.Text, Action: st.Bar.Action},
		Texts: syncTexts(st.Texts)}
	if st.Sheet == syncctl.SheetNone {
		out.Form = SyncForm{}
	}
	for _, a := range st.Storages {
		out.Storages = append(out.Storages, SyncChoice{ID: string(a.ID), Name: a.Name})
	}
	for _, d := range st.Devices {
		out.Devices = append(out.Devices, SyncDevice{ID: d.ID, Name: d.Name, Line: d.Line, This: d.This, CanRemove: d.CanRemove})
	}
	for _, k := range st.ConflictRows {
		out.ConflictRows = append(out.ConflictRows, SyncConflictRow(k))
	}
	for _, a := range st.TakeAll {
		out.TakeAll = append(out.TakeAll, SyncChoice{ID: string(a.ID), Name: a.Name})
	}
	return out
}
