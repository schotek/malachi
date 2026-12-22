// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package syncctl

import (
	"fmt"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
)

// Translator translates a msgid of the malachi domain: the board's, so
// that the conflicts name the states in its words.
type Translator = board.Translator

// Strings are the fixed texts of the page, its sheets and its bars.
type Strings struct {
	// The page.
	PageTitle, PageIntro, NoStorage, OpenIntegrations     string
	StorageLabel, SetUp, Checking                         string
	ThisComputer, DeviceNameLabel, Devices, ThisDevice    string
	Remove, SyncNow, Syncing, ChangePassword, Lock, Leave string
	Unlock, RememberLabel, RememberHint, ConflictsLabel   string
	Resolve, WhatIsShared, WhatIsSharedBoard              string
	KeyRememberedNote                                     string
	// The scopes: the switches (and the sheets' check boxes) of what this
	// computer shares, WhatIsSharedBoard, WhatIsSharedSettings and
	// WhatIsSharedTasks their lines.
	ShareBoard, ShareSettings, WhatIsSharedSettings string
	ShareTasks, WhatIsSharedTasks                   string
	ShareLabel                                      string

	// The sheets.
	CreateTitle, JoinTitle, UnlockTitle, ChangePasswordTitle string
	PasswordLabel, PasswordAgain, CurrentPassword            string
	NewPassword, NewPasswordAgain, PasswordWarning           string
	Create, Join, Cancel, Save                               string
	InitialLabel, InitialGroup, InitialMerge, InitialLocal   string
	InitialGroupHint, InitialMergeHint, InitialLocalHint     string
	RemoveTitle, RemoveBody, RemoveNewKey, RemoveNewKeyHint  string
	LeaveTitle, LeaveBody, LeaveDeleteFiles, LeaveAction     string
	ConflictsTitle, ConflictsIntro, TakeThis, TakeAll        string
	Unsupported                                              string

	// The main window's bars.
	LockedBar, EnterPassword, ConflictsAction string

	// A device whose rounds run on demand (the Android app,
	// MALACHI_SYNC_GROUP_ROUNDS=on-demand): the page's intro, the line
	// where a storage holds no group yet (a group is made on a computer),
	// and the note told once after it joins.
	OnDemandIntro, OnDemandNoGroup              string
	OnDemandNoteTitle, OnDemandNote, OnDemandOK string
}

// Texts are the fixed texts.
func Texts(tr Translator) Strings {
	return Strings{
		// TRANSLATORS: a page of Preferences: sharing the board between the user's computers through their web storage.
		PageTitle: tr.T("Sync"),
		PageIntro: tr.T("Share the board, settings and tasks between your computers through a folder of your web storage. The files are encrypted with a password only you know."),
		// TRANSLATORS: the Sync page when no web storage account exists.
		NoStorage:        tr.T("Add a web storage account in Integrations first."),
		OpenIntegrations: tr.T("Open Integrations"),
		StorageLabel:     tr.T("Web Storage"),
		// TRANSLATORS: button of the Sync page: create a sync group or join the one in the folder.
		SetUp:    tr.T("Set Up Sync…"),
		Checking: tr.T("Looking at the folder…"),
		// TRANSLATORS: the Sync page: heading of this computer's name in the group.
		ThisComputer:    tr.T("This Computer"),
		DeviceNameLabel: tr.T("Computer Name"),
		// TRANSLATORS: the Sync page: heading of the list of the computers in the group.
		Devices: tr.T("Computers"),
		// TRANSLATORS: the Sync page: beside the name of the computer the app runs on.
		ThisDevice: tr.T("this computer"),
		Remove:     tr.T("Remove…"),
		SyncNow:    tr.T("Sync Now"),
		Syncing:    tr.T("Syncing…"),
		// TRANSLATORS: the Sync page: change the password of the sync group.
		ChangePassword: tr.T("Change Password…"),
		// TRANSLATORS: the Sync page: forget the key until the password is typed again.
		Lock: tr.T("Lock"),
		// TRANSLATORS: the Sync page: take this computer out of the sync group.
		Leave:  tr.T("Leave the Sync Group…"),
		Unlock: tr.T("Unlock…"),
		// TRANSLATORS: a check box when typing the sync password.
		RememberLabel: tr.T("Remember for 30 days"),
		RememberHint:  tr.T("The key stays in the keyring of this computer; then Malachi Mail asks for the password again."),
		// TRANSLATORS: the Sync page: decisions made differently on two computers.
		ConflictsLabel: tr.T("Conflicts"),
		Resolve:        tr.T("Resolve…"),
		// TRANSLATORS: the Sync page: heading of what the computers share.
		WhatIsShared:      tr.T("What Is Shared"),
		WhatIsSharedBoard: tr.T("The board: states, done and reminders, the assistant's notes, promises, deadline events and triage runs. The drafts of suggested replies stay on each computer."),
		// TRANSLATORS: the Sync page: a switch under What Is Shared.
		ShareBoard: board.BoardName(tr),
		// TRANSLATORS: the Sync page: a switch under What Is Shared, the preferences shared with the user's other computers.
		ShareSettings:        tr.C("sync scope", "Settings"),
		WhatIsSharedSettings: tr.T("Appearance, behaviour and consents to the assistant. Paths to programs and window sizes stay on each computer."),
		// TRANSLATORS: the Sync page: a switch under What Is Shared, the tasks of the local task list.
		ShareTasks:        tr.C("sync scope", "Tasks"),
		WhatIsSharedTasks: tr.T("The tasks on this computer, with the messages they were made from and the reminders you dismissed. Tasks of Microsoft To Do and CalDAV stay with their servers."),
		// TRANSLATORS: the sheets that create or join a sync group: heading of the check boxes Board, Settings and Tasks.
		ShareLabel: tr.T("Share"),
		// TRANSLATORS: the Sync page; %s is a date.
		KeyRememberedNote: tr.T("The key is remembered until %s."),

		// TRANSLATORS: title of the sheet that creates a sync group.
		CreateTitle: tr.T("Create a Sync Group"),
		// TRANSLATORS: title of the sheet that joins the sync group in the folder.
		JoinTitle:           tr.T("Join the Sync Group"),
		UnlockTitle:         tr.T("Unlock Sync"),
		ChangePasswordTitle: tr.T("Change the Sync Password"),
		PasswordLabel:       tr.T("Password"),
		PasswordAgain:       tr.T("Password Again"),
		CurrentPassword:     tr.T("Current Password"),
		NewPassword:         tr.T("New Password"),
		NewPasswordAgain:    tr.T("New Password Again"),
		PasswordWarning:     tr.T("A forgotten password cannot be recovered: keep it somewhere safe. Your web storage never sees it."),
		Create:              tr.T("Create"),
		Join:                tr.T("Join"),
		Cancel:              tr.T("Cancel"),
		Save:                tr.T("Save"),
		// TRANSLATORS: the join sheet: what happens with what this computer already decided on the board.
		InitialLabel:     tr.T("What This Computer Has"),
		InitialGroup:     tr.T("Take the Group's"),
		InitialMerge:     tr.T("Merge"),
		InitialLocal:     tr.T("Keep This Computer's"),
		InitialGroupHint: tr.T("The group's decisions win; what only this computer decided stays here."),
		InitialMergeHint: tr.T("Both are kept; you choose where they differ."),
		InitialLocalHint: tr.T("This computer's decisions win and go to the others."),
		// TRANSLATORS: title of the question before removing a computer from the sync group; %s is its name.
		RemoveTitle: tr.T("Remove “%s”?"),
		RemoveBody:  tr.T("Its files are deleted from the web storage. If the computer is lost, change the password too: whoever has it could join again with the remembered key."),
		// TRANSLATORS: check box of that question.
		RemoveNewKey:     tr.T("Change the password"),
		RemoveNewKeyHint: tr.T("Every other computer then joins again with the new password."),
		LeaveTitle:       tr.T("Leave the Sync Group?"),
		LeaveBody:        tr.T("This computer stops syncing; the board here stays as it is."),
		LeaveDeleteFiles: tr.T("Delete this computer's files from the web storage"),
		// TRANSLATORS: the button of that question.
		LeaveAction: tr.T("Leave"),
		// TRANSLATORS: title of the dialog of sync conflicts.
		ConflictsTitle: tr.T("Sync Conflicts"),
		ConflictsIntro: tr.T("These cases and settings were changed differently on two computers. Choose which version applies; the choice goes to every computer."),
		// TRANSLATORS: a choice in the conflicts dialog.
		TakeThis: tr.T("This Computer"),
		// TRANSLATORS: a button of the conflicts dialog; %s is a computer's name.
		TakeAll:     tr.T("All as on “%s”"),
		Unsupported: tr.T("A newer Malachi Mail made the sync group in this folder; update this one to join it."),

		LockedBar:       tr.T("Sync is locked: the board is not shared until you type the password."),
		EnterPassword:   tr.T("Enter Password…"),
		ConflictsAction: tr.T("Resolve…"),

		OnDemandIntro: tr.T("Share the board and tasks with your computers through a folder of your web storage. The files are encrypted with a password only you know."),
		// TRANSLATORS: on a phone, where a sync group can only be joined.
		OnDemandNoGroup:   tr.T("This folder has no sync group yet. Set up sync on a computer first, then join it here."),
		OnDemandNoteTitle: tr.T("Sync Is Not Automatic Here"),
		OnDemandNote:      tr.T("This device syncs the board and tasks when you open them, when the app comes back with one of them open, shortly after you change something there, and when you tap Sync Now. Nothing syncs in the background."),
		OnDemandOK:        tr.T("Close"),
	}
}

// ConflictsBar is the main window's bar while n conflicts wait.
func ConflictsBar(n int, tr Translator) string {
	// TRANSLATORS: a bar of the main window.
	return fmt.Sprintf(tr.N("%d decision differs between your computers.", "%d decisions differ between your computers.", n), n)
}

// EndedText is the page's (and the bar's) sentence after the instance
// left its group without Leave.
func EndedText(e api.SyncGroupEnded, tr Translator) string {
	switch e {
	case api.SyncGroupRemoved:
		return tr.T("This computer was removed from the sync group.")
	case api.SyncGroupReplaced:
		return tr.T("The sync group got a new password. Join it again with the new password.")
	}
	return ""
}

// StatusLine is the page's line about the last round, and the status
// bar's note: "Synced 2 minutes ago", the error, or nothing before the
// first round.
func StatusLine(st api.SyncGroupStatus, now time.Time, tr Translator) string {
	switch st.Phase {
	case api.SyncGroupLocked:
		return tr.T("Sync is locked")
	case api.SyncGroupError:
		return fmt.Sprintf(tr.T("Sync failed: %s"), ErrorText(st.LastError, tr))
	case api.SyncGroupRunning:
		if st.LastSync.IsZero() {
			return tr.T("Not synced yet")
		}
		// TRANSLATORS: %s is a relative time such as "2 minutes ago".
		return fmt.Sprintf(tr.T("Synced %s"), board.RelativeTime(st.LastSync, now, tr))
	}
	return ""
}

// ErrorText is the user's words for a failed round's lastError (an error
// code name and a technical message, never shown as such).
func ErrorText(lastError string, tr Translator) string {
	// "name (code): message", api.Error's text
	code, _, _ := strings.Cut(lastError, " ")
	switch code {
	case "syncGroupCorrupt":
		return tr.T("a file of the group is damaged or was changed")
	case "syncGroupFormatUnsupported":
		return tr.T("a newer Malachi Mail changed the group")
	case "authFailed", "authRequired", "remoteAccessDenied":
		return tr.T("the web storage refused the sign-in")
	case "remoteQuotaExceeded":
		return tr.T("the web storage is full")
	}
	return tr.T("the web storage could not be reached")
}

// DeviceLine is the line under a computer of the list.
func DeviceLine(d api.SyncGroupDevice, now time.Time, tr Translator) string {
	if d.This {
		return Texts(tr).ThisDevice
	}
	if d.LastSeen.IsZero() {
		return ""
	}
	// TRANSLATORS: under a computer of the sync group; %s is a relative time such as "2 hours ago".
	return fmt.Sprintf(tr.T("Last synced %s"), board.RelativeTime(d.LastSeen, now, tr))
}

// WaitingLine says how many changes of the others wait for mail ("" none).
func WaitingLine(n int, tr Translator) string {
	if n <= 0 {
		return ""
	}
	return fmt.Sprintf(tr.N("%d change from another computer waits for mail this computer does not have yet.",
		"%d changes from other computers wait for mail this computer does not have yet.", n), n)
}

// PasswordProblem is what is wrong with a new password and its repeat
// ("" nothing). An empty repeat is no problem yet.
func PasswordProblem(pw, again string, tr Translator) string {
	switch {
	case pw == "":
		return ""
	case utf8.RuneCountInString(pw) < api.MinSyncGroupPasswordRunes:
		return fmt.Sprintf(tr.N("Use at least %d character.", "Use at least %d characters.", api.MinSyncGroupPasswordRunes), api.MinSyncGroupPasswordRunes)
	case len(pw) > api.MaxSyncGroupPasswordBytes:
		return tr.T("The password is too long.")
	case again != "" && again != pw:
		return tr.T("The passwords differ.")
	}
	return ""
}

// VersionText is one side of a conflict in words: the state's name, Done
// or Not done, a reminder's time or No reminder. when formats a moment.
func VersionText(kind string, v api.SyncConflictVersion, when func(time.Time) string, tr Translator) string {
	switch kind {
	case "state":
		if s, ok := board.StateFromAPI(v.State); ok {
			return board.StateName(s, tr)
		}
		// TRANSLATORS: a side of a sync conflict: the state is left to the rules.
		return tr.T("Decided by the rules")
	case "done":
		if v.Done {
			// TRANSLATORS: a side of a sync conflict: the case is done.
			return tr.T("Done")
		}
		return tr.T("Not done")
	case "remind":
		if v.Remind.IsZero() {
			return tr.T("No reminder")
		}
		// TRANSLATORS: a side of a sync conflict; %s is when the case comes back.
		return fmt.Sprintf(tr.T("Remind %s"), when(v.Remind))
	}
	return ""
}

// KindText names what a conflict is about.
func KindText(kind string, tr Translator) string {
	switch kind {
	case "state":
		return board.StateLabel(tr)
	case "done":
		// TRANSLATORS: what a sync conflict is about: whether the case is done.
		return tr.T("Done")
	case "remind":
		// TRANSLATORS: what a sync conflict is about: when the case comes back.
		return tr.T("Reminder")
	case api.SyncConflictSetting:
		// TRANSLATORS: what a sync conflict is about: a preference shared by the user's computers.
		return tr.C("sync conflict", "Setting")
	}
	return ""
}
