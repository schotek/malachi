// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Package syncctl is Preferences → Sync and the main window's bars of the
// sync group (docs/api.md §4.25; the design is docs/plans/instance-sync.md
// §7): the instances of the user — Malachi Mail on each of their computers
// — share the board through a folder of a web storage account, encrypted
// with a password only the user knows.
//
// The page by the group's phase. Without a web storage account: the
// sentence and Open Integrations. Without a group: the storage account
// (a choice when there are several) and Set Up Sync…, which asks the
// folder (syncGroup.probe) and opens the sheet that creates a group
// (the password twice) or joins the one there (the password once and
// what this computer's own decisions become); both with the computer's
// name and Remember for 30 days. A group that ended without Leave says
// why (removed, a new password) above Set Up Sync…. Locked: Unlock… (the
// password, Remember). Running or failing: the status line, the computer's
// name, the computers with Remove… (asked first, with Change the password
// offered), Conflicts with Resolve… (the dialog: each conflict with both
// versions, and All as on “computer”), the waiting line, the key's date,
// Sync Now, Change Password…, Lock and Leave the Sync Group… (asked
// first, with deleting this computer's files offered).
//
// The bars of the main window (Bar): the locked group (Enter Password…),
// conflicts (Resolve…) and an ended group (Set Up Sync… on the page).
//
// The state is one value (State), read anew on every OnChange. Every
// method must be called, and every callback runs, on the main loop
// (Env.Post). Passwords leave only in the calls' parameters and are
// dropped from memory with their sheet; nothing typed is logged.
package syncctl

import (
	"context"
	"errors"
	"slices"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/pkg/api"
)

// RPC budgets. Create and join derive the key from the password (Argon2id,
// a second or two) and write to the storage; resolve and the new password
// of removeDevice run a round.
const (
	shortTimeout = 20 * time.Second
	longTimeout  = 90 * time.Second
)

// Caller is the one thing the controller needs of the daemon: a call.
type Caller interface {
	Call(ctx context.Context, method string, params any, result any) error
}

// Env is what the controller runs with besides the daemon.
type Env struct {
	Tr Translator
	// ErrorText is the client's general sentence for a failed call ("" or
	// nil: the error's own words are never shown; Failed instead).
	ErrorText func(what string, err error) string
	// Post runs f on the main loop.
	Post func(f func())
	// Now is the clock (nil: time.Now).
	Now func() time.Time
	// When formats a moment in the user's words (a reminder, the key's
	// expiry).
	When func(time.Time) string
	// DeviceName proposes this computer's name (its host name).
	DeviceName string
}

// Sheet is the sheet open over the page.
type Sheet int

// The sheets.
const (
	SheetNone Sheet = iota
	SheetCreate
	SheetJoin
	SheetUnlock
	SheetChangePassword
	SheetRemove
	SheetLeave
	SheetConflicts
)

// Storage is a web storage account to choose.
type Storage struct {
	ID   api.AccountID
	Name string
}

// Device is a row of the computers.
type Device struct {
	ID, Name, Line string
	This           bool
	// CanRemove: Remove… (not this computer).
	CanRemove bool
}

// Conflict is a row of the conflicts dialog: a case's (Subject its
// subject) or a setting's (Key, Subject the setting's name).
type Conflict struct {
	ID, Subject, Kind string
	Key               string
	Local, Remote     string
	RemoteName        string
	RemoteDevice      string
	// Take is the user's choice so far: "local", "remote" or "" none.
	Take string
}

// Bar is a bar of the main window ("" Text: none).
type Bar struct {
	Text, Action string
	// Kind: "locked" (Action opens Unlock), "conflicts" (the dialog) or
	// "ended" (Action opens Preferences → Sync).
	Kind string
}

// Form is the open sheet's fields: whether a password is typed (never the
// password), the problem under them, and the sheet's primary button.
type Form struct {
	Title                 string
	HasPassword, HasAgain bool
	HasCurrent            bool
	PasswordProblem       string
	// Strength and StrengthText rate a new password (the meter under
	// it); none on sheets that ask an existing one.
	Strength            Strength
	StrengthText        string
	DeviceName          string
	Remember            bool
	Initial             api.SyncGroupInitial
	NewKey, DeleteFiles bool
	// ShareBoard, ShareSettings and ShareTasks are the scopes of a group
	// created or joined (all on at first); ShowShare: the sheet asks them.
	ShareBoard, ShareSettings, ShareTasks bool
	ShowShare                             bool
	Body                                  string
	Primary                               string
	CanSubmit                             bool
}

// State is everything the page, its sheets and the bars show. Every string
// is plain text (never markup), translated; device names and subjects come
// from other instances and mail.
type State struct {
	Phase api.SyncGroupPhase
	// Loaded: the first status came.
	Loaded bool
	// Storages are the web storage accounts; Storage the chosen one (the
	// group's while in one). NoStorage: there is none (Open Integrations).
	Storages  []Storage
	Storage   api.AccountID
	NoStorage bool
	// CanSetUp: Set Up Sync…; Ended the sentence of a group that ended.
	CanSetUp bool
	Ended    string
	// The group.
	StatusLine string
	DeviceName string
	Devices    []Device
	Conflicts  int
	Waiting    string
	KeyNote    string
	CanSyncNow bool
	// Scopes is what this computer shares; ShowScopes: the switches are
	// shown (a group of a daemon that knows the scopes), ShowTasks: the
	// switch of the tasks too (a daemon that shares them), CanSetScopes:
	// they may be turned.
	Scopes       Scopes
	ShowScopes   bool
	ShowTasks    bool
	CanSetScopes bool
	Progress     string
	Busy         bool
	Error        string
	// The sheet and its fields; ConflictRows for SheetConflicts.
	Sheet        Sheet
	Form         Form
	ConflictRows []Conflict
	// TakeAll are the computers of All as on “…”: their id and the
	// button's text.
	TakeAll    []Storage
	CanResolve bool
	// Bar is the main window's bar.
	Bar Bar

	Texts Strings
}

// Controller is the page with the widgets replaced by a State.
type Controller struct {
	// OnChange: the state changed.
	OnChange func()
	// OnOpenIntegrations: Open Integrations.
	OnOpenIntegrations func()

	caller    Caller
	tr        Translator
	texts     Strings
	errorText func(string, error) string
	post      func(func())
	now       func() time.Time
	when      func(time.Time) string
	hostName  string

	closed bool
	op     int
	busy   string // the progress line; "" idle

	status   *api.SyncGroupStatus
	storages []Storage
	// accounts are the names of every account (a setting conflict names
	// an account by its name).
	accounts map[api.AccountID]string
	chosen   api.AccountID
	errText  string

	sheet                                 Sheet
	password, again, current              string
	deviceName                            string
	remember                              bool
	initial                               api.SyncGroupInitial
	removing                              string
	newKey, deleteFiles                   bool
	shareBoard, shareSettings, shareTasks bool
	sheetErr                              string
	conflicts                             []api.SyncConflict
	takes                                 map[string]string

	// activeAt is the last round Activated asked for; activating, one runs.
	activeAt   time.Time
	activating bool
}

// ActivatedInterval is the least time between two rounds Activated asks
// for: switching between windows does not run a round each time.
const ActivatedInterval = 30 * time.Second

// NewController builds the page.
func NewController(c Caller, env Env) *Controller {
	now := env.Now
	if now == nil {
		now = time.Now
	}
	when := env.When
	if when == nil {
		when = func(t time.Time) string { return t.Local().Format("2006-01-02 15:04") }
	}
	return &Controller{caller: c, tr: env.Tr, texts: Texts(env.Tr), errorText: env.ErrorText, post: env.Post,
		now: now, when: when, hostName: env.DeviceName, remember: true, takes: map[string]string{}}
}

// Start asks the status and the storage accounts.
func (c *Controller) Start() {
	c.refresh()
	c.loadStorages()
	c.changed()
}

// Close: the page went away; late replies are dropped.
func (c *Controller) Close() {
	c.closed = true
	c.op++
	c.clearSheet()
}

// HandleStatus takes notify.syncGroupState.
func (c *Controller) HandleStatus(st api.SyncGroupStatus) {
	c.setStatus(&st)
	c.changed()
}

// HandleAccountsChanged takes notify.accountsChanged: a storage account
// may have come or gone.
func (c *Controller) HandleAccountsChanged() { c.loadStorages() }

func (c *Controller) setStatus(st *api.SyncGroupStatus) {
	old := c.status
	c.status = st
	if st.StorageAccountID != "" {
		c.chosen = st.StorageAccountID
	}
	if c.sheet == SheetConflicts && st.Conflicts == 0 {
		c.clearSheet()
	}
	if c.sheet == SheetConflicts && (old == nil || old.Conflicts != st.Conflicts) {
		c.loadConflicts()
	}
	if c.sheet == SheetUnlock && st.Phase != api.SyncGroupLocked {
		c.clearSheet()
	}
}

func (c *Controller) refresh() {
	var st api.SyncGroupStatus
	c.call(api.MethodSyncGroupStatus, api.SyncGroupStatusParams{}, &st, shortTimeout, false, func(err error) {
		if err == nil {
			c.setStatus(&st)
		}
	})
}

func (c *Controller) loadStorages() {
	var res api.AccountListResult
	c.call(api.MethodAccountList, struct{}{}, &res, shortTimeout, false, func(err error) {
		if err != nil {
			return
		}
		c.storages = c.storages[:0]
		c.accounts = map[api.AccountID]string{}
		for _, a := range res.Accounts {
			c.accounts[a.ID] = strings.TrimSpace(a.Config.Name)
			if a.Config.Kind != api.AccountStorage {
				continue
			}
			name := strings.TrimSpace(a.Config.Name)
			if name == "" && a.Config.Storage != nil {
				name = a.Config.Storage.ServerURL
			}
			c.storages = append(c.storages, Storage{ID: a.ID, Name: name})
		}
		if !slices.ContainsFunc(c.storages, func(s Storage) bool { return s.ID == c.chosen }) {
			c.chosen = ""
			if len(c.storages) > 0 {
				c.chosen = c.storages[0].ID
			}
		}
	})
}

// --- the page --------------------------------------------------------

// ChooseStorage picks the storage account of Set Up Sync….
func (c *Controller) ChooseStorage(id api.AccountID) {
	if c.inGroup() {
		return
	}
	c.chosen = id
	c.changed()
}

// OpenIntegrations is the page's Open Integrations.
func (c *Controller) OpenIntegrations() {
	if c.OnOpenIntegrations != nil {
		c.OnOpenIntegrations()
	}
}

// SetUp asks the folder of the chosen storage and opens the sheet that
// creates or joins its group.
func (c *Controller) SetUp() {
	if c.busy != "" || c.inGroup() || c.chosen == "" {
		return
	}
	c.errText = ""
	var res api.SyncGroupProbeResult
	c.busy = c.texts.Checking
	c.call(api.MethodSyncGroupProbe, api.SyncGroupProbeParams{StorageAccountID: c.chosen}, &res, shortTimeout, true, func(err error) {
		switch {
		case err != nil:
			c.errText = c.failure(c.texts.Checking, err)
		case res.HasGroup && !res.Supported:
			c.errText = c.texts.Unsupported
		case res.HasGroup:
			c.openSheet(SheetJoin)
		default:
			c.openSheet(SheetCreate)
		}
	})
	c.changed()
}

// Unlock opens the sheet that unlocks the group.
func (c *Controller) Unlock() {
	if c.phase() == api.SyncGroupLocked {
		c.openSheet(SheetUnlock)
		c.changed()
	}
}

// ChangePassword opens its sheet.
func (c *Controller) ChangePassword() {
	if c.unlocked() {
		c.openSheet(SheetChangePassword)
		c.changed()
	}
}

// Remove asks before removing the computer.
func (c *Controller) Remove(deviceID string) {
	if !c.unlocked() || c.status == nil || deviceID == c.status.DeviceID {
		return
	}
	if !slices.ContainsFunc(c.status.Devices, func(d api.SyncGroupDevice) bool { return d.ID == deviceID }) {
		return
	}
	c.openSheet(SheetRemove)
	c.removing = deviceID
	c.changed()
}

// Leave asks before this computer leaves the group.
func (c *Controller) Leave() {
	if c.inGroup() {
		c.openSheet(SheetLeave)
		c.changed()
	}
}

// Lock forgets the key until the password is typed again.
func (c *Controller) Lock() {
	if !c.unlocked() || c.busy != "" {
		return
	}
	var st api.SyncGroupStatus
	c.busy = c.texts.Lock
	c.call(api.MethodSyncGroupLock, api.SyncGroupLockParams{}, &st, shortTimeout, true, func(err error) {
		if err != nil {
			c.errText = c.failure(c.texts.Lock, err)
			return
		}
		c.setStatus(&st)
	})
	c.changed()
}

// SyncNow runs a round.
func (c *Controller) SyncNow() {
	if !c.unlocked() || c.busy != "" {
		return
	}
	var st api.SyncGroupStatus
	c.busy = c.texts.Syncing
	c.call(api.MethodSyncGroupNow, api.SyncGroupNowParams{}, &st, longTimeout, true, func(err error) {
		if err != nil {
			c.errText = c.failure(c.texts.SyncNow, err)
			return
		}
		c.setStatus(&st)
	})
	c.changed()
}

// Activated: a window of the app became active. In a group whose key is
// known it asks the daemon for a round (syncGroup.now), at most once in
// ActivatedInterval and never while another runs, so that what changed
// elsewhere while the app was in the background comes at once. Nothing
// shows: no progress line, and a failure only waits for the next round
// (the status says what went wrong).
func (c *Controller) Activated() {
	if c.closed || c.activating || c.busy != "" || !c.unlocked() {
		return
	}
	t := c.now()
	if !c.activeAt.IsZero() && t.Sub(c.activeAt) < ActivatedInterval && t.Sub(c.activeAt) >= 0 {
		return
	}
	c.activeAt = t
	c.activating = true
	var st api.SyncGroupStatus
	c.call(api.MethodSyncGroupNow, api.SyncGroupNowParams{}, &st, longTimeout, false, func(err error) {
		c.activating = false
		if err == nil {
			c.setStatus(&st)
		}
	})
}

// Resolve opens the conflicts dialog.
func (c *Controller) Resolve() {
	if !c.unlocked() || c.status == nil || c.status.Conflicts == 0 {
		return
	}
	c.openSheet(SheetConflicts)
	c.loadConflicts()
	c.changed()
}

func (c *Controller) loadConflicts() {
	var res api.SyncGroupConflictsResult
	c.call(api.MethodSyncGroupConflicts, api.SyncGroupConflictsParams{}, &res, shortTimeout, false, func(err error) {
		if err != nil {
			c.sheetErr = c.failure(c.texts.ConflictsTitle, err)
			return
		}
		c.conflicts = res.Conflicts
		for id := range c.takes {
			if !slices.ContainsFunc(c.conflicts, func(k api.SyncConflict) bool { return k.ID == id }) {
				delete(c.takes, id)
			}
		}
	})
}

// --- the sheets ------------------------------------------------------

func (c *Controller) openSheet(s Sheet) {
	c.clearSheet()
	c.sheet = s
	c.deviceName = c.hostName
	if c.status != nil && c.status.DeviceName != "" {
		c.deviceName = c.status.DeviceName
	}
	c.initial = api.SyncGroupTakeGroup
	c.remember = true
	c.shareBoard, c.shareSettings, c.shareTasks = true, true, true
}

func (c *Controller) clearSheet() {
	c.sheet = SheetNone
	c.password, c.again, c.current = "", "", ""
	c.removing, c.newKey, c.deleteFiles, c.sheetErr = "", false, false, ""
	clear(c.takes)
	c.conflicts = nil
}

// SetPassword is the sheet's (new) password field.
func (c *Controller) SetPassword(s string) { c.password = s; c.sheetErr = ""; c.changed() }

// SetAgain is the repeat of the new password.
func (c *Controller) SetAgain(s string) { c.again = s; c.sheetErr = ""; c.changed() }

// SetCurrent is the current password (Change Password…, Remove with a new
// password).
func (c *Controller) SetCurrent(s string) { c.current = s; c.sheetErr = ""; c.changed() }

// SetDeviceName is this computer's name.
func (c *Controller) SetDeviceName(s string) { c.deviceName = s; c.changed() }

// SetRemember is Remember for 30 days.
func (c *Controller) SetRemember(on bool) { c.remember = on; c.changed() }

// SetInitial is what joining does with this computer's decisions.
func (c *Controller) SetInitial(i api.SyncGroupInitial) {
	if i.Valid() {
		c.initial = i
		c.changed()
	}
}

// SetShareBoard is the create and join sheets' Share the board.
func (c *Controller) SetShareBoard(on bool) { c.shareBoard = on; c.changed() }

// SetShareSettings is the create and join sheets' Share settings.
func (c *Controller) SetShareSettings(on bool) { c.shareSettings = on; c.changed() }

// SetShareTasks is the create and join sheets' Share tasks.
func (c *Controller) SetShareTasks(on bool) { c.shareTasks = on; c.changed() }

// Scopes are what a computer shares with its group.
type Scopes struct{ Board, Settings, Tasks bool }

func scopesOf(s api.SyncGroupScopes) Scopes {
	return Scopes{Board: s.Board, Settings: s.Settings, Tasks: s.TasksOn()}
}

// SetScopes turns what this computer shares with its group
// (syncGroup.setScopes). The switches show the change at once; a refusal
// takes it back with its sentence. Tasks go only to a daemon that shares
// them.
func (c *Controller) SetScopes(want Scopes) {
	if !c.inGroup() || c.busy != "" || c.status == nil || c.status.Scopes == nil {
		return
	}
	old := *c.status.Scopes
	if want == scopesOf(old) {
		return
	}
	next := api.SyncGroupScopes{Board: want.Board, Settings: want.Settings}
	p := api.SyncGroupSetScopesParams{Board: want.Board, Settings: want.Settings}
	if old.Tasks != nil {
		tasks := want.Tasks
		next.Tasks, p.Tasks = &tasks, &tasks
	}
	c.status.Scopes = &next
	c.errText = ""
	var st api.SyncGroupStatus
	c.call(api.MethodSyncGroupSetScopes, p, &st,
		longTimeout, false, func(err error) {
			if err != nil {
				if c.status != nil && c.status.Scopes != nil && scopesOf(*c.status.Scopes) == want {
					c.status.Scopes = &old
				}
				c.errText = c.failure(c.texts.WhatIsShared, err)
				return
			}
			c.setStatus(&st)
		})
	c.changed()
}

// SetNewKey is Remove…'s Change the password.
func (c *Controller) SetNewKey(on bool) { c.newKey = on; c.changed() }

// SetDeleteFiles is Leave's Delete this computer's files.
func (c *Controller) SetDeleteFiles(on bool) { c.deleteFiles = on; c.changed() }

// Choose picks a conflict's side ("local" or "remote").
func (c *Controller) Choose(id, take string) {
	if c.sheet != SheetConflicts || (take != "local" && take != "remote") {
		return
	}
	c.takes[id] = take
	c.changed()
}

// ChooseAll picks every conflict as on the computer (this one's id:
// local).
func (c *Controller) ChooseAll(deviceID string) {
	if c.sheet != SheetConflicts || c.status == nil {
		return
	}
	for _, k := range c.conflicts {
		switch deviceID {
		case c.status.DeviceID:
			c.takes[k.ID] = "local"
		case k.RemoteDevice:
			c.takes[k.ID] = "remote"
		}
	}
	c.changed()
}

// Cancel closes the sheet.
func (c *Controller) Cancel() {
	if c.sheet != SheetNone && c.busy == "" {
		c.clearSheet()
		c.changed()
	}
}

// Submit is the sheet's primary button.
func (c *Controller) Submit() {
	f := c.form()
	if !f.CanSubmit || c.busy != "" {
		return
	}
	var st api.SyncGroupStatus
	done := func(err error) {
		if err != nil {
			c.sheetErr = c.failure(f.Primary, err)
			return
		}
		c.clearSheet()
		c.setStatus(&st)
	}
	name := strings.TrimSpace(c.deviceName)
	switch c.sheet {
	case SheetCreate:
		c.busy = c.texts.Create
		c.call(api.MethodSyncGroupCreate, api.SyncGroupCreateParams{StorageAccountID: c.chosen, Password: c.password,
			DeviceName: name, Remember: c.remember, Scopes: c.scopes()}, &st, longTimeout, true, done)
	case SheetJoin:
		c.busy = c.texts.Join
		c.call(api.MethodSyncGroupJoin, api.SyncGroupJoinParams{StorageAccountID: c.chosen, Password: c.password,
			DeviceName: name, Initial: c.initial, Remember: c.remember, Scopes: c.scopes()}, &st, longTimeout, true, done)
	case SheetUnlock:
		c.busy = c.texts.Unlock
		c.call(api.MethodSyncGroupUnlock, api.SyncGroupUnlockParams{Password: c.password, Remember: c.remember},
			&st, longTimeout, true, done)
	case SheetChangePassword:
		c.busy = c.texts.Save
		c.call(api.MethodSyncGroupChangePassword, api.SyncGroupChangePasswordParams{OldPassword: c.current,
			NewPassword: c.password}, &st, longTimeout, true, func(err error) {
			if err == nil {
				c.refresh() // changePassword answers the status too; ask anew for the key's date
			}
			done(err)
		})
	case SheetRemove:
		p := api.SyncGroupRemoveDeviceParams{DeviceID: c.removing}
		if c.newKey {
			p.Password, p.NewPassword = c.current, c.password
		}
		c.busy = c.texts.Remove
		c.call(api.MethodSyncGroupRemoveDevice, p, &st, longTimeout, true, done)
	case SheetLeave:
		var res api.SyncGroupLeaveResult
		c.busy = c.texts.LeaveAction
		c.call(api.MethodSyncGroupLeave, api.SyncGroupLeaveParams{DeleteMyFiles: c.deleteFiles}, &res, longTimeout, true,
			func(err error) {
				if err != nil {
					c.sheetErr = c.failure(f.Primary, err)
					return
				}
				c.clearSheet()
				c.refresh()
			})
	case SheetConflicts:
		var choices []api.SyncConflictChoice
		for _, k := range c.conflicts {
			if t := c.takes[k.ID]; t != "" {
				choices = append(choices, api.SyncConflictChoice{ID: k.ID, Take: t})
			}
		}
		c.busy = c.texts.Resolve
		c.call(api.MethodSyncGroupResolve, api.SyncGroupResolveParams{Choices: choices}, &st, longTimeout, true,
			func(err error) {
				if err != nil {
					c.sheetErr = c.failure(c.texts.ConflictsTitle, err)
					return
				}
				c.setStatus(&st)
				if st.Conflicts > 0 {
					c.loadConflicts()
					return
				}
				c.clearSheet()
			})
	}
	c.changed()
}

// scopes are the sheet's Share switches as create and join send them.
func (c *Controller) scopes() *api.SyncGroupScopes {
	tasks := c.shareTasks
	return &api.SyncGroupScopes{Board: c.shareBoard, Settings: c.shareSettings, Tasks: &tasks}
}

// --- the state -------------------------------------------------------

func (c *Controller) phase() api.SyncGroupPhase {
	if c.status == nil {
		return api.SyncGroupNone
	}
	return c.status.Phase
}

func (c *Controller) inGroup() bool { return c.phase() != api.SyncGroupNone }

func (c *Controller) unlocked() bool {
	p := c.phase()
	return p == api.SyncGroupRunning || p == api.SyncGroupError
}

func (c *Controller) form() Form {
	t := c.texts
	f := Form{DeviceName: c.deviceName, Remember: c.remember, Initial: c.initial, NewKey: c.newKey,
		DeleteFiles: c.deleteFiles, HasPassword: c.password != "", HasAgain: c.again != "", HasCurrent: c.current != "",
		ShareBoard: c.shareBoard, ShareSettings: c.shareSettings, ShareTasks: c.shareTasks,
		ShowShare: c.sheet == SheetCreate || c.sheet == SheetJoin}
	named := strings.TrimSpace(c.deviceName) != "" && len(strings.TrimSpace(c.deviceName)) <= api.MaxSyncGroupDeviceName
	newOK := func() bool {
		f.PasswordProblem = PasswordProblem(c.password, c.again, c.tr)
		f.Strength = PasswordStrength(c.password)
		f.StrengthText = StrengthText(f.Strength, c.tr)
		return c.password != "" && c.again == c.password && f.PasswordProblem == ""
	}
	typed := c.password != "" && len(c.password) <= api.MaxSyncGroupPasswordBytes
	switch c.sheet {
	case SheetCreate:
		f.Title, f.Primary, f.Body = t.CreateTitle, t.Create, t.PasswordWarning
		f.CanSubmit = newOK() && named
	case SheetJoin:
		f.Title, f.Primary = t.JoinTitle, t.Join
		f.CanSubmit = typed && named
	case SheetUnlock:
		f.Title, f.Primary = t.UnlockTitle, t.Unlock
		f.CanSubmit = typed
	case SheetChangePassword:
		f.Title, f.Primary, f.Body = t.ChangePasswordTitle, t.Save, t.PasswordWarning
		f.CanSubmit = c.current != "" && newOK() && c.password != c.current
	case SheetRemove:
		f.Title = fmtName(t.RemoveTitle, c.deviceNameOf(c.removing))
		f.Primary, f.Body = t.Remove, t.RemoveBody
		f.CanSubmit = !c.newKey || (c.current != "" && newOK())
	case SheetLeave:
		f.Title, f.Primary, f.Body = t.LeaveTitle, t.LeaveAction, t.LeaveBody
		f.CanSubmit = true
	case SheetConflicts:
		f.Title, f.Primary, f.Body = t.ConflictsTitle, t.Resolve, t.ConflictsIntro
		f.CanSubmit = len(c.takes) > 0
	}
	f.Primary = strings.TrimSuffix(f.Primary, "…")
	return f
}

func fmtName(format, name string) string { return strings.Replace(format, "%s", name, 1) }

func (c *Controller) deviceNameOf(id string) string {
	if c.status != nil {
		for _, d := range c.status.Devices {
			if d.ID == id {
				return cleanName(d.Name)
			}
		}
	}
	return ""
}

// cleanName is a name another instance wrote, as one line.
func cleanName(s string) string {
	s = strings.Map(func(r rune) rune {
		if r < 0x20 || r == 0x7f || (r >= 0x202a && r <= 0x202e) || (r >= 0x2066 && r <= 0x2069) {
			return ' '
		}
		return r
	}, s)
	s = strings.Join(strings.Fields(s), " ")
	if utf8.RuneCountInString(s) > 60 {
		s = string([]rune(s)[:59]) + "…"
	}
	return s
}

// State is the page now.
func (c *Controller) State() State {
	t := c.texts
	now := c.now()
	s := State{Phase: c.phase(), Loaded: c.status != nil, Storages: slices.Clone(c.storages), Storage: c.chosen,
		Busy: c.busy != "", Progress: c.busy, Error: c.errText, Sheet: c.sheet, Texts: t}
	s.NoStorage = len(c.storages) == 0 && !c.inGroup()
	st := c.status
	if st == nil {
		return s
	}
	if !c.inGroup() {
		s.CanSetUp = c.chosen != "" && c.busy == ""
		s.Ended = EndedText(st.Ended, c.tr)
	} else {
		s.StatusLine = StatusLine(*st, now, c.tr)
		s.DeviceName = cleanName(st.DeviceName)
		s.Conflicts = st.Conflicts
		s.Waiting = WaitingLine(st.Waiting, c.tr)
		if st.KeyRemembered && !st.KeyExpires.IsZero() {
			s.KeyNote = fmtName(t.KeyRememberedNote, c.when(st.KeyExpires))
		}
		s.CanSyncNow = c.unlocked() && c.busy == ""
		if st.Scopes != nil {
			s.Scopes, s.ShowScopes, s.ShowTasks = scopesOf(*st.Scopes), true, st.Scopes.Tasks != nil
			s.CanSetScopes = c.busy == ""
		}
		for _, d := range st.Devices {
			s.Devices = append(s.Devices, Device{ID: d.ID, Name: cleanName(d.Name), Line: DeviceLine(d, now, c.tr),
				This: d.This, CanRemove: !d.This && c.unlocked()})
		}
	}
	if c.sheet != SheetNone {
		s.Form = c.form()
		if c.sheetErr != "" {
			s.Error = c.sheetErr
		}
	}
	if c.sheet == SheetConflicts {
		seen := map[string]bool{}
		s.TakeAll = append(s.TakeAll, Storage{ID: api.AccountID(st.DeviceID), Name: fmtName(t.TakeAll, cleanName(st.DeviceName))})
		for _, k := range c.conflicts {
			name := cleanName(k.RemoteName)
			row := Conflict{ID: k.ID, Subject: cleanName(k.Subject), Kind: KindText(k.Kind, c.tr),
				Local: VersionText(k.Kind, k.Local, c.when, c.tr), Remote: VersionText(k.Kind, k.Remote, c.when, c.tr),
				RemoteName: name, RemoteDevice: k.RemoteDevice, Take: c.takes[k.ID]}
			if k.Kind == api.SyncConflictSetting {
				row.Key = k.Key
				row.Subject = SettingName(k.Key, c.tr)
				row.Local, row.Remote = SettingValues(k.Key, k.Local.Value, k.Remote.Value, c.accounts, c.tr)
			}
			s.ConflictRows = append(s.ConflictRows, row)
			if !seen[k.RemoteDevice] {
				seen[k.RemoteDevice] = true
				s.TakeAll = append(s.TakeAll, Storage{ID: api.AccountID(k.RemoteDevice), Name: fmtName(t.TakeAll, name)})
			}
		}
		s.CanResolve = s.Form.CanSubmit && c.busy == ""
	}
	switch {
	case st.Phase == api.SyncGroupLocked:
		s.Bar = Bar{Kind: "locked", Text: t.LockedBar, Action: t.EnterPassword}
	case st.Conflicts > 0:
		s.Bar = Bar{Kind: "conflicts", Text: ConflictsBar(st.Conflicts, c.tr), Action: t.ConflictsAction}
	case st.Ended != "":
		s.Bar = Bar{Kind: "ended", Text: EndedText(st.Ended, c.tr), Action: t.SetUp}
	}
	return s
}

// --- calls -----------------------------------------------------------

// call runs method off the main loop and then done on it, unless the page
// closed or (owned) another owned call started since. owned calls hold
// the busy line.
func (c *Controller) call(method string, params, result any, timeout time.Duration, owned bool, done func(error)) {
	if c.closed {
		return
	}
	op := c.op
	if owned {
		c.op++
		op = c.op
	}
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), timeout)
		defer cancel()
		err := c.caller.Call(ctx, method, params, result)
		c.post(func() {
			if c.closed || (owned && op != c.op) {
				return
			}
			if owned {
				c.busy = ""
			}
			done(err)
			c.changed()
		})
	}()
}

// failure is the sentence for a failed call: the password and the
// group's own errors in the page's words, others by the client.
func (c *Controller) failure(what string, err error) string {
	var e *api.Error
	if errors.As(err, &e) {
		switch e.Code {
		case api.CodeSyncGroupWrongPassword:
			return c.tr.T("The password is not right.")
		case api.CodeSyncGroupExists:
			return c.tr.T("The folder already holds a sync group: join it instead.")
		case api.CodeSyncGroupFormatUnsupported:
			return c.texts.Unsupported
		case api.CodeSyncGroupCorrupt, api.CodeSyncGroupNotFound:
			return ErrorText(e.Error(), c.tr)
		}
	}
	if c.errorText != nil {
		if s := c.errorText(strings.TrimSuffix(what, "…"), err); s != "" {
			return s
		}
	}
	return c.tr.T("Sync failed.")
}

func (c *Controller) changed() {
	if !c.closed && c.OnChange != nil {
		c.OnChange()
	}
}
