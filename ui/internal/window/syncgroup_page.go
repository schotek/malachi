// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/glib/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/syncctl"
)

// Preferences → Sync (sync_page in preferences.blp; docs/plans/
// instance-sync.md §7) over the application's sync group (syncgroup.go):
// the page by the group's phase as syncctl.Controller's State says it.
// Without a web storage account the sentence and Open Integrations;
// without a group the storage account (a choice when there are several),
// why an earlier group ended and Set Up Sync…; in a group the status line
// with Sync Now (or Unlock… while locked), this computer's name, the
// conflicts with Resolve…, the changes that wait, the remembered key, the
// computers with Remove…, the switches of what is shared (for a daemon
// that knows them; else their lines) and Change Password…, Lock and
// Leave the Sync Group…. The progress and the last error under them.
// Every text is ui/internal/syncctl's; names of other computers are
// plain text.

// syncPage is the page's widgets while Preferences is open.
type syncPage struct {
	group *syncGroup
	page  *adw.PreferencesPage

	setupGroup, statusGroup, devicesGroup *adw.PreferencesGroup
	sharedGroup, actionsGroup             *adw.PreferencesGroup
	noStorage, ended, setupRow            *adw.ActionRow
	openIntegrations, setup               *gtk.Button
	storage                               *adw.ComboRow
	statusRow, deviceRow, conflictsRow    *adw.ActionRow
	waitingRow, keyRow                    *adw.ActionRow
	unlock, syncNow, resolve              *gtk.Button
	shareBoardRow, shareSettingsRow       *adw.ActionRow
	shareTasksRow                         *adw.ActionRow
	shareBoard, shareSettings, shareTasks *gtk.Switch
	changePassword, lock, leave           *gtk.Button
	progressBox                           *gtk.Box
	progressSpinner                       *gtk.Spinner
	progress, errorLabel                  *gtk.Label

	// storages are the ids of the storage row's items; storagesKey what
	// they were built for.
	storages    []api.AccountID
	storagesKey string
	// deviceRows are the computers' rows; devicesKey what they were
	// built for.
	deviceRows []*adw.ActionRow
	devicesKey string

	setting bool
	closed  bool
}

// bindSync fills the Sync page from the application's sync group and
// keeps it with it; without one (no window, no daemon) the page is
// hidden.
func (d *PreferencesDialog) bindSync(b *gtk.Builder) (unbind func()) {
	get := func(id string) any { return b.GetObject(id).Cast() }
	page := get("sync_page").(*adw.PreferencesPage)
	g := appSyncGroup
	if g == nil {
		page.SetVisible(false)
		return func() {}
	}
	p := newSyncPage(g, get)
	g.prefsOpened(d)
	remove := g.observe(p.render)
	p.render()
	return func() {
		p.closed = true
		remove()
		g.prefsClosed(d)
	}
}

// newSyncPage binds the page's widgets (get looks them up by id) to g.
func newSyncPage(g *syncGroup, get func(string) any) *syncPage {
	p := &syncPage{group: g,
		page:             get("sync_page").(*adw.PreferencesPage),
		setupGroup:       get("sync_setup_group").(*adw.PreferencesGroup),
		statusGroup:      get("sync_status_group").(*adw.PreferencesGroup),
		devicesGroup:     get("sync_devices_group").(*adw.PreferencesGroup),
		sharedGroup:      get("sync_shared_group").(*adw.PreferencesGroup),
		actionsGroup:     get("sync_actions_group").(*adw.PreferencesGroup),
		noStorage:        get("sync_no_storage_row").(*adw.ActionRow),
		ended:            get("sync_ended_row").(*adw.ActionRow),
		setupRow:         get("sync_setup_row").(*adw.ActionRow),
		openIntegrations: get("sync_open_integrations").(*gtk.Button),
		setup:            get("sync_setup_button").(*gtk.Button),
		storage:          get("sync_storage_row").(*adw.ComboRow),
		statusRow:        get("sync_status_row").(*adw.ActionRow),
		deviceRow:        get("sync_device_row").(*adw.ActionRow),
		conflictsRow:     get("sync_conflicts_row").(*adw.ActionRow),
		waitingRow:       get("sync_waiting_row").(*adw.ActionRow),
		keyRow:           get("sync_key_row").(*adw.ActionRow),
		unlock:           get("sync_unlock_button").(*gtk.Button),
		syncNow:          get("sync_now_button").(*gtk.Button),
		resolve:          get("sync_resolve_button").(*gtk.Button),
		shareBoardRow:    get("sync_share_board_row").(*adw.ActionRow),
		shareSettingsRow: get("sync_share_settings_row").(*adw.ActionRow),
		shareTasksRow:    get("sync_share_tasks_row").(*adw.ActionRow),
		shareBoard:       get("sync_share_board").(*gtk.Switch),
		shareSettings:    get("sync_share_settings").(*gtk.Switch),
		shareTasks:       get("sync_share_tasks").(*gtk.Switch),
		changePassword:   get("sync_change_password_button").(*gtk.Button),
		lock:             get("sync_lock_button").(*gtk.Button),
		leave:            get("sync_leave_button").(*gtk.Button),
		progressBox:      get("sync_progress_box").(*gtk.Box),
		progressSpinner:  get("sync_progress_spinner").(*gtk.Spinner),
		progress:         get("sync_progress_label").(*gtk.Label),
		errorLabel:       get("sync_error_label").(*gtk.Label),
	}
	t := g.ctl.State().Texts
	p.page.SetTitle(t.PageTitle)
	p.page.SetDescription(glib.MarkupEscapeText(t.PageIntro))
	p.noStorage.SetTitle(t.NoStorage)
	p.openIntegrations.SetLabel(t.OpenIntegrations)
	p.storage.SetTitle(t.StorageLabel)
	p.setupRow.SetTitle(t.SetUp)
	p.setup.SetLabel(t.SetUp)
	p.unlock.SetLabel(t.Unlock)
	p.syncNow.SetLabel(t.SyncNow)
	p.deviceRow.SetTitle(t.ThisComputer)
	p.conflictsRow.SetTitle(t.ConflictsLabel)
	p.resolve.SetLabel(t.Resolve)
	p.devicesGroup.SetTitle(glib.MarkupEscapeText(t.Devices))
	p.sharedGroup.SetTitle(glib.MarkupEscapeText(t.WhatIsShared))
	p.shareBoardRow.SetTitle(t.ShareBoard)
	p.shareBoardRow.SetSubtitle(t.WhatIsSharedBoard)
	p.shareSettingsRow.SetTitle(t.ShareSettings)
	p.shareSettingsRow.SetSubtitle(t.WhatIsSharedSettings)
	p.shareTasksRow.SetTitle(t.ShareTasks)
	p.shareTasksRow.SetSubtitle(t.WhatIsSharedTasks)
	p.changePassword.SetLabel(t.ChangePassword)
	p.lock.SetLabel(t.Lock)
	p.leave.SetLabel(t.Leave)

	ctl := g.ctl
	live := func() bool { return !p.setting && !p.closed }
	p.openIntegrations.ConnectClicked(func() {
		if live() {
			ctl.OpenIntegrations()
		}
	})
	p.setup.ConnectClicked(func() {
		if live() {
			ctl.SetUp()
		}
	})
	p.storage.NotifyProperty("selected", func() {
		if !live() {
			return
		}
		if i := int(p.storage.Selected()); i >= 0 && i < len(p.storages) {
			ctl.ChooseStorage(p.storages[i])
		}
	})
	p.unlock.ConnectClicked(func() {
		if live() {
			ctl.Unlock()
		}
	})
	p.syncNow.ConnectClicked(func() {
		if live() {
			ctl.SyncNow()
		}
	})
	p.resolve.ConnectClicked(func() {
		if live() {
			ctl.Resolve()
		}
	})
	p.changePassword.ConnectClicked(func() {
		if live() {
			ctl.ChangePassword()
		}
	})
	p.lock.ConnectClicked(func() {
		if live() {
			ctl.Lock()
		}
	})
	p.leave.ConnectClicked(func() {
		if live() {
			ctl.Leave()
		}
	})
	scopes := func() {
		if live() {
			ctl.SetScopes(syncctl.Scopes{Board: p.shareBoard.Active(), Settings: p.shareSettings.Active(),
				Tasks: p.shareTasks.Active()})
		}
	}
	p.shareBoard.NotifyProperty("active", scopes)
	p.shareSettings.NotifyProperty("active", scopes)
	p.shareTasks.NotifyProperty("active", scopes)
	return p
}

// render shows the controller's state.
func (p *syncPage) render() {
	if p.closed {
		return
	}
	p.setting = true
	defer func() { p.setting = false }()
	st := p.group.ctl.State()
	part := syncPagePartOf(st)
	inGroup := part == syncPageGroup
	unlocked := syncUnlocked(st)

	// Without a group.
	p.setupGroup.SetVisible(part == syncPageNoStorage || part == syncPageSetUp)
	p.noStorage.SetVisible(part == syncPageNoStorage)
	p.storage.SetVisible(part == syncPageSetUp && len(st.Storages) > 0)
	p.showStorages(st)
	p.ended.SetTitle(st.Ended)
	p.ended.SetVisible(part == syncPageSetUp && st.Ended != "")
	p.setupRow.SetVisible(part == syncPageSetUp)
	p.setup.SetSensitive(st.CanSetUp)

	// The group.
	p.statusGroup.SetVisible(inGroup)
	p.statusRow.SetTitle(st.StatusLine)
	p.statusRow.SetVisible(st.StatusLine != "")
	p.unlock.SetVisible(st.Phase == api.SyncGroupLocked)
	p.unlock.SetSensitive(!st.Busy)
	p.syncNow.SetVisible(unlocked)
	p.syncNow.SetSensitive(st.CanSyncNow)
	p.deviceRow.SetSubtitle(st.DeviceName)
	p.deviceRow.SetVisible(st.DeviceName != "")
	p.conflictsRow.SetSubtitle(conflictsLine(st))
	p.conflictsRow.SetVisible(st.Conflicts > 0)
	p.resolve.SetSensitive(unlocked && !st.Busy)
	p.waitingRow.SetTitle(st.Waiting)
	p.waitingRow.SetVisible(st.Waiting != "")
	p.keyRow.SetTitle(st.KeyNote)
	p.keyRow.SetVisible(st.KeyNote != "")

	p.devicesGroup.SetVisible(inGroup && len(st.Devices) > 0)
	p.showDevices(st)

	p.sharedGroup.SetVisible(inGroup)
	p.shareBoard.SetVisible(st.ShowScopes)
	p.shareSettings.SetVisible(st.ShowScopes)
	p.shareTasks.SetVisible(st.ShowScopes)
	// Without scopes the rows are the sentences of what is shared; with
	// them Tasks only for a daemon that shares tasks.
	p.shareTasksRow.SetVisible(!st.ShowScopes || st.ShowTasks)
	p.shareBoard.SetSensitive(st.CanSetScopes)
	p.shareSettings.SetSensitive(st.CanSetScopes)
	p.shareTasks.SetSensitive(st.CanSetScopes)
	p.shareBoardRow.SetActivatable(st.ShowScopes && st.CanSetScopes)
	p.shareSettingsRow.SetActivatable(st.ShowScopes && st.CanSetScopes)
	p.shareTasksRow.SetActivatable(st.ShowScopes && st.ShowTasks && st.CanSetScopes)
	if st.ShowScopes {
		if p.shareBoard.Active() != st.Scopes.Board {
			p.shareBoard.SetActive(st.Scopes.Board)
		}
		if p.shareSettings.Active() != st.Scopes.Settings {
			p.shareSettings.SetActive(st.Scopes.Settings)
		}
		if p.shareTasks.Active() != st.Scopes.Tasks {
			p.shareTasks.SetActive(st.Scopes.Tasks)
		}
	}

	p.changePassword.SetVisible(inGroup && unlocked)
	p.lock.SetVisible(inGroup && unlocked)
	p.leave.SetVisible(inGroup)
	p.changePassword.SetSensitive(!st.Busy)
	p.lock.SetSensitive(!st.Busy)
	p.leave.SetSensitive(!st.Busy)
	p.progress.SetText(st.Progress)
	p.progressBox.SetVisible(st.Progress != "")
	p.progressSpinner.SetSpinning(st.Progress != "")
	// The error of a sheet shows on the sheet.
	pageError := ""
	if st.Sheet == syncctl.SheetNone {
		pageError = st.Error
	}
	p.errorLabel.SetText(pageError)
	p.errorLabel.SetVisible(pageError != "")
	p.actionsGroup.SetVisible(inGroup || st.Progress != "" || pageError != "")
}

// conflictsLine is the conflicts row's line: the bar's sentence.
func conflictsLine(st syncctl.State) string {
	if st.Bar.Kind == "conflicts" {
		return st.Bar.Text
	}
	return ""
}

// showStorages fills the storage row when the accounts changed and
// selects the chosen one.
func (p *syncPage) showStorages(st syncctl.State) {
	key := ""
	for _, s := range st.Storages {
		key += string(s.ID) + "\x00" + s.Name + "\x01"
	}
	if key != p.storagesKey {
		p.storagesKey = key
		p.storages = p.storages[:0]
		names := make([]string, 0, len(st.Storages))
		for _, s := range st.Storages {
			p.storages = append(p.storages, s.ID)
			names = append(names, s.Name)
		}
		p.storage.SetModel(gtk.NewStringList(names))
	}
	for i, id := range p.storages {
		if id == st.Storage && int(p.storage.Selected()) != i {
			p.storage.SetSelected(uint(i))
		}
	}
	p.storage.SetSensitive(!st.Busy && len(p.storages) > 1)
}

// showDevices builds the computers' rows when they changed.
func (p *syncPage) showDevices(st syncctl.State) {
	key := syncDevicesKey(st.Devices, st.Texts.Remove)
	if key == p.devicesKey {
		return
	}
	p.devicesKey = key
	for _, r := range p.deviceRows {
		p.devicesGroup.Remove(r)
	}
	p.deviceRows = p.deviceRows[:0]
	ctl := p.group.ctl
	for _, d := range st.Devices {
		row := adw.NewActionRow()
		row.SetUseMarkup(false)
		row.SetTitle(d.Name)
		row.SetSubtitle(d.Line)
		if d.CanRemove {
			id := d.ID
			b := gtk.NewButtonWithLabel(st.Texts.Remove)
			b.SetVAlign(gtk.AlignCenter)
			b.ConnectClicked(func() {
				if !p.setting && !p.closed {
					ctl.Remove(id)
				}
			})
			row.AddSuffix(b)
		}
		p.devicesGroup.Add(row)
		p.deviceRows = append(p.deviceRows, row)
	}
}
