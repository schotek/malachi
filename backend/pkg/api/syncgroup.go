// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package api

import (
	"encoding/json"
	"time"
)

// Instance sync (docs/api.md §4.25; the design is
// docs/plans/instance-sync.md). The instances of one user — Malachi Mail
// on each of their computers — share a sync group in the folder of a web
// storage account (AccountStorage). Each writes its changes to its own
// journal there, encrypted with the group key; the group key is wrapped
// with a password only the user knows. Phase 1 shares the board: the
// user's decisions on cases (state, done, remind) and the assistant's
// annotations; phase 2 the clients' shared settings and the board's
// preferences.
//
// The name space is syncGroup, not sync: sync.status and
// notify.syncState are the mail accounts' synchronisation.

// Limits. Exceeding an input limit is invalidArgument.
const (
	MaxSyncGroupPasswordBytes = 1024
	MinSyncGroupPasswordRunes = 12
	MaxSyncGroupDeviceName    = 200 // bytes
	MaxSyncGroupChoices       = 1000
	// MaxSyncGroupSettingsKeys caps the keys of one syncGroup.settingsPut.
	MaxSyncGroupSettingsKeys = 200
	// MaxSyncGroupSettingBytes caps one setting's value (JSON).
	MaxSyncGroupSettingBytes = 64 << 10
	// MaxSyncGroupSettingItems caps a list setting's entries.
	MaxSyncGroupSettingItems = 500
)

// SyncGroupScopes is what the instance shares with its group. Off, its
// changes of that scope wait here and the others' are not taken.
type SyncGroupScopes struct {
	Board    bool `json:"board"`
	Settings bool `json:"settings"`
	// Tasks: the local task list (its tasks, their links and the user's
	// action on their reminders). Absent in create and join: on; absent
	// in setScopes: unchanged (a client of before knows only the other
	// two). The status always has it.
	Tasks *bool `json:"tasks,omitempty"`
}

// TasksOn reports whether the local task list is shared (absent: yes).
func (s SyncGroupScopes) TasksOn() bool { return s.Tasks == nil || *s.Tasks }

// SyncGroupPhase is where the instance stands in its group.
type SyncGroupPhase string

const (
	// SyncGroupNone: the instance is in no group.
	SyncGroupNone SyncGroupPhase = "none"
	// SyncGroupLocked: in a group, but the group key is not known (the
	// daemon started without a remembered key, or the key's 30 days ran
	// out): syncGroup.unlock with the password.
	SyncGroupLocked SyncGroupPhase = "locked"
	// SyncGroupRunning: in a group and synchronising.
	SyncGroupRunning SyncGroupPhase = "running"
	// SyncGroupError: the last round failed (LastError says why); the
	// daemon tries again on its own.
	SyncGroupError SyncGroupPhase = "error"
)

// SyncGroupInitial is what joining does with what the instance already
// has (syncGroup.join).
type SyncGroupInitial string

const (
	// SyncGroupTakeGroup: the group's decisions win; what only this
	// instance decided stays here and is not published until changed.
	SyncGroupTakeGroup SyncGroupInitial = "group"
	// SyncGroupMerge: both are kept; a case both decided differently is a
	// conflict for the user.
	SyncGroupMerge SyncGroupInitial = "merge"
	// SyncGroupKeepLocal: this instance's decisions win.
	SyncGroupKeepLocal SyncGroupInitial = "local"
)

// Valid reports a known value.
func (i SyncGroupInitial) Valid() bool {
	return i == SyncGroupTakeGroup || i == SyncGroupMerge || i == SyncGroupKeepLocal
}

// SyncGroupDevice is an instance of the group, as its journal's head
// names it. Name and Platform are the instance's own words: display text.
type SyncGroupDevice struct {
	ID       string    `json:"id"`
	Name     string    `json:"name"`
	Platform string    `json:"platform,omitempty"`
	This     bool      `json:"this,omitempty"`
	LastSeen time.Time `json:"lastSeen,omitzero"` // when it last wrote its head
}

// SyncGroupStatus is syncGroup.status, and every method that changes the
// state answers it; notify.syncGroupState carries it too.
type SyncGroupStatus struct {
	Phase            SyncGroupPhase    `json:"phase"`
	StorageAccountID AccountID         `json:"storageAccountId,omitempty"`
	GroupID          string            `json:"groupId,omitempty"`
	DeviceID         string            `json:"deviceId,omitempty"`
	DeviceName       string            `json:"deviceName,omitempty"`
	Devices          []SyncGroupDevice `json:"devices,omitempty"`
	// KeyRemembered: the group key is in the keyring until KeyExpires.
	KeyRemembered bool      `json:"keyRemembered,omitempty"`
	KeyExpires    time.Time `json:"keyExpires,omitzero"`
	LastSync      time.Time `json:"lastSync,omitzero"`
	// LastError is the last round's failure (an error code name and a
	// technical message), empty after a good round.
	LastError string `json:"lastError,omitempty"`
	Conflicts int    `json:"conflicts,omitempty"`
	// Waiting counts changes of other instances that wait for mail this
	// instance does not have yet.
	Waiting int `json:"waiting,omitempty"`
	// Ended says why the instance is no longer in its group (phase none):
	// SyncGroupRemoved or SyncGroupReplaced; StorageAccountID names the
	// storage to join again. Cleared by create, join and leave.
	Ended SyncGroupEnded `json:"ended,omitempty"`
	// Scopes is what this instance shares (in a group only).
	Scopes *SyncGroupScopes `json:"scopes,omitempty"`
}

// SyncGroupEnded is why the instance left its group without leave.
type SyncGroupEnded string

const (
	// SyncGroupRemoved: another instance removed this one
	// (syncGroup.removeDevice), or the group's folder is gone.
	SyncGroupRemoved SyncGroupEnded = "removed"
	// SyncGroupReplaced: another instance made a new group with a new
	// password in the folder (syncGroup.removeDevice with newPassword).
	SyncGroupReplaced SyncGroupEnded = "replaced"
)

// SyncGroupRemoveDeviceParams removes another instance from the group.
// With NewPassword the group is made anew with a new key (Password, the
// current one, confirms it): every other instance has to join again.
type SyncGroupRemoveDeviceParams struct {
	DeviceID    string `json:"deviceId"`
	Password    string `json:"password,omitempty"`
	NewPassword string `json:"newPassword,omitempty"`
}

type SyncGroupStatusParams struct{}

// SyncGroupProbeParams asks what the folder of a storage account holds.
type SyncGroupProbeParams struct {
	StorageAccountID AccountID `json:"storageAccountId"`
}

type SyncGroupProbeResult struct {
	// HasGroup: the folder holds a group (join it); false: create one.
	HasGroup bool `json:"hasGroup"`
	// Supported: this daemon reads the group's format (false: a newer
	// Malachi Mail made it).
	Supported bool `json:"supported"`
	// Devices is how many instances the group has.
	Devices int `json:"devices,omitempty"`
}

type SyncGroupCreateParams struct {
	StorageAccountID AccountID `json:"storageAccountId"`
	Password         string    `json:"password"`
	DeviceName       string    `json:"deviceName"`
	// Remember keeps the group key in the keyring for 30 days.
	Remember bool `json:"remember,omitempty"`
	// Scopes is what to share; absent: everything.
	Scopes *SyncGroupScopes `json:"scopes,omitempty"`
}

type SyncGroupJoinParams struct {
	StorageAccountID AccountID        `json:"storageAccountId"`
	Password         string           `json:"password"`
	DeviceName       string           `json:"deviceName"`
	Initial          SyncGroupInitial `json:"initial"`
	Remember         bool             `json:"remember,omitempty"`
	Scopes           *SyncGroupScopes `json:"scopes,omitempty"`
}

type SyncGroupUnlockParams struct {
	Password string `json:"password"`
	Remember bool   `json:"remember,omitempty"`
}

type SyncGroupLockParams struct{}

type SyncGroupLeaveParams struct {
	// DeleteMyFiles removes this instance's journal from the storage (the
	// group, without its changes, goes on for the others).
	DeleteMyFiles bool `json:"deleteMyFiles,omitempty"`
}

type SyncGroupLeaveResult struct{}

type SyncGroupChangePasswordParams struct {
	OldPassword string `json:"oldPassword"`
	NewPassword string `json:"newPassword"`
}

type SyncGroupNowParams struct{}

// SyncConflict is a decision two instances made differently about the
// same case, or a setting both changed, without seeing each other's: the
// user picks one.
type SyncConflict struct {
	ID string `json:"id"`
	// Kind: "state", "done", "remind" (the field group of a case), or
	// SyncConflictSetting (Key names the setting).
	Kind      string      `json:"kind"`
	CaseID    BoardCaseID `json:"caseId,omitempty"`
	AccountID AccountID   `json:"accountId,omitempty"`
	// Key is the setting's key (Kind SyncConflictSetting): a key of
	// syncGroup.settingsGet's shared, or "board.prefs" (the board's
	// preferences, values as BoardPreferences).
	Key     string `json:"key,omitempty"`
	Subject string `json:"subject,omitempty"`
	// Local is this instance's version, Remote the other's, as JSON of
	// the field group (BoardState, done, remind until).
	Local        SyncConflictVersion `json:"local"`
	Remote       SyncConflictVersion `json:"remote"`
	RemoteDevice string              `json:"remoteDevice"`
	RemoteName   string              `json:"remoteName,omitempty"`
}

// SyncConflictSetting is the Kind of a conflict of a setting.
const SyncConflictSetting = "setting"

// SyncConflictVersion is one side of a conflict: at most one field is set
// for the conflict's Kind (none: no decision, automatic).
type SyncConflictVersion struct {
	// Value is a setting's value as this instance's clients hold it (Kind
	// SyncConflictSetting); absent when it names only what this instance
	// does not have.
	Value json.RawMessage `json:"value,omitempty"`
	State BoardState      `json:"state,omitempty"`
	Done  bool            `json:"done,omitempty"`
	// Remind is when the case comes back; zero with Kind remind: none.
	Remind time.Time `json:"remind,omitzero"`
	At     time.Time `json:"at,omitzero"` // when it was decided
}

type SyncGroupConflictsParams struct{}

type SyncGroupConflictsResult struct {
	Conflicts []SyncConflict `json:"conflicts"`
}

// SyncConflictChoice settles one conflict.
type SyncConflictChoice struct {
	ID string `json:"id"`
	// Take: "local" or "remote".
	Take string `json:"take"`
}

// SyncGroupResolveParams settles conflicts: each of Choices, then every
// other one with PreferDevice ("" none; this instance's id = local).
type SyncGroupResolveParams struct {
	Choices      []SyncConflictChoice `json:"choices,omitempty"`
	PreferDevice string               `json:"preferDevice,omitempty"`
}

// SyncGroupStateNotification (notify.syncGroupState) is sent when the
// phase, the devices, the conflicts or the waiting count change, and
// after every round that changed something.
type SyncGroupStateNotification struct {
	Status SyncGroupStatus `json:"status"`
}

// SyncGroupSetScopesParams sets what the instance shares. A scope turned
// on publishes everything this instance has of it and reads the others'
// journals again from their start, so values that differ meet as
// conflicts.
type SyncGroupSetScopesParams struct {
	Board    bool `json:"board"`
	Settings bool `json:"settings"`
	// Tasks absent keeps what is set.
	Tasks *bool `json:"tasks,omitempty"`
}

type SyncGroupSettingsGetParams struct{}

// SyncGroupSettingsGetResult is the settings document: the values of the
// shared keys the daemon holds (the client's own words, its account and
// folder ids), and the keys it shares. A key without a value is one no
// client has put and no other instance has shared.
type SyncGroupSettingsGetResult struct {
	Values map[string]json.RawMessage `json:"values"`
	Shared []string                   `json:"shared"`
}

// SyncGroupSettingsPutParams gives the daemon the client's values of
// shared keys (any subset; the same value again changes nothing).
type SyncGroupSettingsPutParams struct {
	Values map[string]json.RawMessage `json:"values"`
}

// SyncGroupSettingsPutResult names the keys not taken: not shared, or a
// value the key does not allow.
type SyncGroupSettingsPutResult struct {
	Ignored []string `json:"ignored"`
}

// SyncSettingsChangedNotification (notify.syncSettingsChanged) names the
// shared keys whose value another instance changed here: a client reads
// them with syncGroup.settingsGet and stores them as its own.
type SyncSettingsChangedNotification struct {
	Keys []string `json:"keys"`
}
