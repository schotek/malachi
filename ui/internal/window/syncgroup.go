// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"encoding/json"
	"log/slog"
	"time"

	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/glib/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/settingsync"
	"github.com/schotek/malachi/ui/internal/syncctl"
	"github.com/schotek/malachi/ui/internal/widget"
)

// The sync group (docs/plans/instance-sync.md, docs/api.md §4.25) for the
// whole application: one ui/internal/syncctl Controller as it is, made by
// the main window, which lives as long as the application. It runs from
// the first connection, not only while Preferences shows: the window's
// bar (sync_group_banner in window.blp, State.Bar) follows the group's
// status. Preferences → Sync (syncgroup_page.go) draws the page from the
// controller's state while it is open; the sheets (syncgroup_sheet.go)
// open over Preferences while it is open, else over the main window
// (Enter Password… and Resolve… of the bar). Every rule is the
// controller's; this file only shows its state and passes on what the
// user does. A password goes from its field straight into the controller,
// which sends it in a call's parameters; it is never logged.
//
// The settings of the group (docs/api.md §4.25, Settings) run here too:
// ui/internal/settingsync over the GSettings store (settings.Store
// SyncValues), started again with every connection; what another
// computer changed comes as notify.syncSettingsChanged and is written to
// GSettings without going back.

// syncGroup is the application's sync group. Main loop only.
type syncGroup struct {
	ctl      *syncctl.Controller
	settings *settingsync.Syncer
	log      *slog.Logger

	// banner is the main window's bar (nil without one); openPrefs opens
	// Preferences on the Sync page (Set Up Sync… of an ended group).
	banner    *adw.Banner
	openPrefs func()
	// mainWindow is where a sheet opens while Preferences is closed.
	mainWindow gtk.Widgetter

	// prefs is Preferences while it is open: the sheets open over it, and
	// Open Integrations switches its page.
	prefs *PreferencesDialog
	sheet *syncSheet

	observers map[int]func()
	nextObs   int
	pending   bool
	stopped   bool
}

// newSyncGroup makes the sync group over c (the daemon) and, when values
// is not nil, the settings' syncer over them. Nothing is asked before
// connected.
func newSyncGroup(c syncctl.Caller, values settingsync.Values, log *slog.Logger) *syncGroup {
	if log == nil {
		log = slog.New(slog.DiscardHandler)
	}
	s := &syncGroup{log: log.With("component", "sync-group"), observers: map[int]func(){}}
	s.ctl = syncctl.NewController(c, syncctl.Env{
		Tr:         i18n.Tr,
		ErrorText:  widget.RPCErrorText,
		Post:       func(f func()) { glib.IdleAdd(f) },
		Now:        time.Now,
		When:       widget.FormatDateTime,
		DeviceName: syncDeviceName(),
	})
	s.ctl.OnChange = s.schedule
	s.ctl.OnOpenIntegrations = func() {
		if s.prefs != nil && !s.prefs.closed {
			s.prefs.SetVisiblePageName("integrations")
		}
	}
	if values != nil {
		s.settings = settingsync.New(c, values, settingsync.Env{Post: func(f func()) { glib.IdleAdd(f) }, Log: s.log})
	}
	return s
}

// startSyncGroup makes the window's sync group and binds its bar.
func (w *Window) startSyncGroup(banner *adw.Banner) {
	if w.client == nil {
		return
	}
	var values settingsync.Values
	if w.settings != nil {
		values = w.settings.SyncValues()
	}
	s := newSyncGroup(w.client, values, w.log)
	s.mainWindow = w
	s.openPrefs = func() {
		if s.prefs != nil && !s.prefs.closed {
			s.prefs.SetVisiblePageName("sync")
			return
		}
		d := NewPreferences(w.settings, w.client, w.assist, w.log, w.calendarSource)
		d.SetVisiblePageName("sync")
		d.Present(w)
	}
	s.bindBanner(banner)
	w.syncGroup = s
	appSyncGroup = s
	// Back to the app: what changed elsewhere in the meantime comes at once
	// (syncctl.Controller.Activated holds the rules).
	w.NotifyProperty("is-active", func() {
		if w.IsActive() && !s.stopped {
			s.ctl.Activated()
		}
	})
}

// appSyncGroup is the main window's sync group for Preferences (nil before
// the window, and in tests without one).
var appSyncGroup *syncGroup

// connected: the status, the storage accounts and the settings document
// are asked again (a new daemon may be in another phase).
func (s *syncGroup) connected() {
	if s == nil || s.stopped {
		return
	}
	s.ctl.Start()
	if s.settings != nil {
		s.settings.Start()
	}
}

// notify takes notify.syncGroupState and notify.syncSettingsChanged;
// false for any other method.
func (s *syncGroup) notify(method string, params json.RawMessage) bool {
	if s == nil || s.stopped {
		return false
	}
	if s.settings != nil && s.settings.Notify(method, params) {
		return true
	}
	if method != api.NotifySyncGroupState {
		return false
	}
	var n api.SyncGroupStateNotification
	if err := json.Unmarshal(params, &n); err != nil {
		s.log.Warn("bad notify.syncGroupState payload", "err", err)
		return true
	}
	s.ctl.HandleStatus(n.Status)
	return true
}

// accountsChanged is notify.accountsChanged: a web storage account may
// have come or gone.
func (s *syncGroup) accountsChanged() {
	if s != nil && !s.stopped {
		s.ctl.HandleAccountsChanged()
	}
}

// observe calls f after every change of the state; remove ends it.
func (s *syncGroup) observe(f func()) (remove func()) {
	s.nextObs++
	id := s.nextObs
	s.observers[id] = f
	return func() { delete(s.observers, id) }
}

// schedule renders on the next idle: a change comes inside a widget's own
// handler (a field typed in), which must not be changed under it.
func (s *syncGroup) schedule() {
	if s.pending || s.stopped {
		return
	}
	s.pending = true
	glib.IdleAdd(func() {
		s.pending = false
		if !s.stopped {
			s.render()
		}
	})
}

// render shows the state: the bar, the sheet, the observers (the page).
func (s *syncGroup) render() {
	st := s.ctl.State()
	s.renderBanner(st)
	s.renderSheet(st)
	for _, f := range s.observers {
		f()
	}
}

// bindBanner makes b the window's bar of the group.
func (s *syncGroup) bindBanner(b *adw.Banner) {
	if b == nil {
		return
	}
	s.banner = b
	b.ConnectButtonClicked(func() {
		switch s.ctl.State().Bar.Kind {
		case "locked":
			s.ctl.Unlock()
		case "conflicts":
			s.ctl.Resolve()
		case "ended":
			if s.openPrefs != nil {
				s.openPrefs()
			}
		}
	})
}

func (s *syncGroup) renderBanner(st syncctl.State) {
	if s.banner == nil {
		return
	}
	bar := st.Bar
	if bar.Kind == "" {
		s.banner.SetRevealed(false)
		return
	}
	s.banner.SetTitle(bar.Text)
	s.banner.SetButtonLabel(bar.Action)
	s.banner.SetRevealed(true)
}

// sheetParent is where a sheet opens: Preferences while open, else the
// main window.
func (s *syncGroup) sheetParent() gtk.Widgetter {
	if s.prefs != nil && !s.prefs.closed {
		return s.prefs
	}
	return s.mainWindow
}

// renderSheet opens, keeps or closes the sheet's dialog by st.Sheet.
func (s *syncGroup) renderSheet(st syncctl.State) {
	if s.sheet != nil && (st.Sheet == syncctl.SheetNone || s.sheet.kind != st.Sheet) {
		s.sheet.close()
		s.sheet = nil
	}
	if st.Sheet == syncctl.SheetNone {
		return
	}
	if s.sheet == nil {
		parent := s.sheetParent()
		if parent == nil {
			// Nowhere to ask (no window): the sheet is not left open
			// unseen.
			s.ctl.Cancel()
			return
		}
		s.sheet = newSyncSheet(s, st)
		s.sheet.update(st)
		s.sheet.Present(parent)
		return
	}
	s.sheet.update(st)
}

// sheetClosed: the user closed the sheet's dialog (Escape, Cancel).
func (s *syncGroup) sheetClosed(sh *syncSheet) {
	if s.sheet != sh {
		return
	}
	s.sheet = nil
	s.ctl.Cancel()
}

// prefsOpened and prefsClosed follow Preferences: a sheet open over it
// when it closes is cancelled (one under way stays, over the window).
func (s *syncGroup) prefsOpened(d *PreferencesDialog) { s.prefs = d }

func (s *syncGroup) prefsClosed(d *PreferencesDialog) {
	if s.prefs != d {
		return
	}
	s.prefs = nil
	if s.sheet != nil && !s.ctl.State().Busy {
		s.ctl.Cancel()
	}
}
