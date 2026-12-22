// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"os"
	"strings"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/syncctl"
)

// The pure part of the sync group's widgets (syncgroup.go,
// syncgroup_page.go, syncgroup_sheet.go): what a state of
// syncctl.Controller shows, without GTK. Every rule stays the
// controller's; this only says which of the page's and the sheet's parts
// stand.

// syncPagePart is what Preferences → Sync shows.
type syncPagePart int

const (
	// syncPageLoading: the first status has not come (the intro only).
	syncPageLoading syncPagePart = iota
	// syncPageNoStorage: no web storage account (Open Integrations).
	syncPageNoStorage
	// syncPageSetUp: no group (the storage and Set Up Sync…).
	syncPageSetUp
	// syncPageGroup: in a group (locked, running or failing).
	syncPageGroup
)

// syncPagePartOf is the page's part for st.
func syncPagePartOf(st syncctl.State) syncPagePart {
	switch {
	case !st.Loaded:
		return syncPageLoading
	case st.NoStorage:
		return syncPageNoStorage
	case st.Phase == api.SyncGroupNone:
		return syncPageSetUp
	}
	return syncPageGroup
}

// syncUnlocked: the group runs or failed its last round (Sync Now, Change
// Password…, Lock, Remove…, Resolve… are offered).
func syncUnlocked(st syncctl.State) bool {
	return st.Phase == api.SyncGroupRunning || st.Phase == api.SyncGroupError
}

// syncSheetFields are the parts of the sheet's dialog a sheet shows, and
// the labels of its password fields.
type syncSheetFields struct {
	Current, Password, Again, Strength bool
	Device, Remember, DeleteFiles      bool
	Initial, Share, NewKey, Conflicts  bool
	// The labels of the password fields.
	CurrentLabel, PasswordLabel, AgainLabel string
	// Destructive: the primary button removes or leaves; Enter in a field
	// never presses it.
	Destructive bool
}

// syncSheetFieldsOf is what the open sheet of st shows.
func syncSheetFieldsOf(st syncctl.State) syncSheetFields {
	t, f := st.Texts, st.Form
	var s syncSheetFields
	newPassword := func(label, again string) {
		s.Password, s.Again, s.Strength = true, true, true
		s.PasswordLabel, s.AgainLabel = label, again
	}
	switch st.Sheet {
	case syncctl.SheetCreate:
		newPassword(t.PasswordLabel, t.PasswordAgain)
		s.Device, s.Remember, s.Share = true, true, f.ShowShare
	case syncctl.SheetJoin:
		s.Password, s.PasswordLabel = true, t.PasswordLabel
		s.Device, s.Remember, s.Initial, s.Share = true, true, true, f.ShowShare
	case syncctl.SheetUnlock:
		s.Password, s.PasswordLabel = true, t.PasswordLabel
		s.Remember = true
	case syncctl.SheetChangePassword:
		s.Current, s.CurrentLabel = true, t.CurrentPassword
		newPassword(t.NewPassword, t.NewPasswordAgain)
	case syncctl.SheetRemove:
		s.NewKey, s.Destructive = true, true
		if f.NewKey {
			s.Current, s.CurrentLabel = true, t.CurrentPassword
			newPassword(t.NewPassword, t.NewPasswordAgain)
		}
	case syncctl.SheetLeave:
		s.DeleteFiles, s.Destructive = true, true
	case syncctl.SheetConflicts:
		s.Conflicts = true
	}
	// The meter stands only once something is typed.
	s.Strength = s.Strength && f.Strength != syncctl.StrengthNone
	return s
}

// syncSheetCanSubmit: the primary button may be pressed now.
func syncSheetCanSubmit(st syncctl.State) bool {
	if st.Busy || st.Sheet == syncctl.SheetNone {
		return false
	}
	if st.Sheet == syncctl.SheetConflicts {
		return st.CanResolve
	}
	return st.Form.CanSubmit
}

// syncStrengthWeak: the meter is drawn in the error colour.
func syncStrengthWeak(s syncctl.Strength) bool { return s == syncctl.StrengthWeak }

// syncConflictsKey is everything the conflicts' rows show but the
// choices, so that a choice does not build them again.
func syncConflictsKey(rows []syncctl.Conflict, takeAll []syncctl.Storage) string {
	var b strings.Builder
	for _, k := range rows {
		for _, s := range []string{k.ID, k.Subject, k.Kind, k.Local, k.Remote, k.RemoteName, k.RemoteDevice} {
			b.WriteString(s)
			b.WriteByte(0)
		}
		b.WriteByte(1)
	}
	for _, a := range takeAll {
		b.WriteString(string(a.ID))
		b.WriteByte(0)
		b.WriteString(a.Name)
		b.WriteByte(1)
	}
	return b.String()
}

// syncDevicesKey is everything the computers' rows show.
func syncDevicesKey(devices []syncctl.Device, removeLabel string) string {
	var b strings.Builder
	b.WriteString(removeLabel)
	for _, d := range devices {
		b.WriteByte(1)
		for _, s := range []string{d.ID, d.Name, d.Line} {
			b.WriteString(s)
			b.WriteByte(0)
		}
		if d.This {
			b.WriteByte('t')
		}
		if d.CanRemove {
			b.WriteByte('r')
		}
	}
	return b.String()
}

// syncDeviceName proposes this computer's name: the first label of its
// host name.
func syncDeviceName() string {
	host, _ := os.Hostname()
	return syncHostLabel(host)
}

func syncHostLabel(host string) string {
	host = strings.TrimSpace(host)
	if i := strings.IndexByte(host, '.'); i > 0 {
		host = host[:i]
	}
	return host
}
