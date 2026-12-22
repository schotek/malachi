// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"
	"github.com/diamondburned/gotk4/pkg/pango"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/data"
	"github.com/schotek/malachi/ui/internal/syncctl"
)

// A sheet of the sync group (sync_sheet.blp): one dialog per open sheet of
// syncctl.Controller (State.Sheet), built when the sheet opens and shown
// anew from every state (update); syncSheetFieldsOf says which of its
// parts stand. What the user types or turns goes to the controller; the
// primary button is its Submit, Cancel and closing the dialog its Cancel
// (not while a call runs: the dialog cannot close then). The password
// fields are never filled from the controller (it does not give a
// password back) and are emptied when the dialog goes.

// syncSheet is the open sheet's dialog.
type syncSheet struct {
	*adw.Dialog
	group *syncGroup
	kind  syncctl.Sheet

	title                     *adw.WindowTitle
	cancel, primary           *gtk.Button
	spinner                   *gtk.Spinner
	body                      *gtk.Label
	takeAll                   *adw.WrapBox
	conflicts                 *gtk.ListBox
	clamp                     *adw.Clamp
	newKeyList                *gtk.ListBox
	newKey                    *adw.SwitchRow
	passwordBox               *gtk.Box
	current, password, again  *adw.PasswordEntryRow
	strength                  *gtk.LevelBar
	strengthText              *gtk.Label
	problem                   *gtk.Label
	options                   *gtk.ListBox
	device                    *adw.EntryRow
	remember, deleteFiles     *adw.SwitchRow
	initial                   *adw.PreferencesGroup
	initialRows               [3]*adw.ActionRow
	initialChecks             [3]*gtk.CheckButton
	share                     *adw.PreferencesGroup
	shareBoardRow             *adw.ActionRow
	shareSettingsRow          *adw.ActionRow
	shareTasksRow             *adw.ActionRow
	shareBoard, shareSettings *gtk.CheckButton
	shareTasks                *gtk.CheckButton
	errorLabel                *gtk.Label

	// conflictsKey is what the conflicts' rows were built for;
	// conflictRows their choices by conflict.
	conflictsKey string
	conflictRows map[string][2]*gtk.CheckButton

	// setting: a widget is being set from the state (its handler passes).
	setting bool
	// closing: the dialog goes because the state closed the sheet.
	closing bool
	gone    bool
}

// syncInitials are the join sheet's choices in the rows' order.
var syncInitials = [3]api.SyncGroupInitial{api.SyncGroupTakeGroup, api.SyncGroupMerge, api.SyncGroupKeepLocal}

// newSyncSheet builds the dialog of st's sheet.
func newSyncSheet(g *syncGroup, st syncctl.State) *syncSheet {
	b := data.Builder("sync_sheet.ui")
	get := func(id string) any { return b.GetObject(id).Cast() }
	s := &syncSheet{
		Dialog: get("sync_sheet").(*adw.Dialog), group: g, kind: st.Sheet,
		title: get("sync_sheet_title").(*adw.WindowTitle), cancel: get("sync_sheet_cancel").(*gtk.Button),
		primary: get("sync_sheet_primary").(*gtk.Button), spinner: get("sync_sheet_spinner").(*gtk.Spinner),
		body: get("sync_sheet_body").(*gtk.Label), takeAll: get("sync_sheet_take_all").(*adw.WrapBox),
		conflicts: get("sync_sheet_conflicts").(*gtk.ListBox), newKeyList: get("sync_sheet_new_key_list").(*gtk.ListBox),
		newKey: get("sync_sheet_new_key").(*adw.SwitchRow), passwordBox: get("sync_sheet_password_box").(*gtk.Box),
		current: get("sync_sheet_current").(*adw.PasswordEntryRow), password: get("sync_sheet_password").(*adw.PasswordEntryRow),
		again: get("sync_sheet_again").(*adw.PasswordEntryRow), strength: get("sync_sheet_strength").(*gtk.LevelBar),
		strengthText: get("sync_sheet_strength_text").(*gtk.Label), problem: get("sync_sheet_problem").(*gtk.Label),
		options: get("sync_sheet_options").(*gtk.ListBox), device: get("sync_sheet_device").(*adw.EntryRow),
		remember: get("sync_sheet_remember").(*adw.SwitchRow), deleteFiles: get("sync_sheet_delete_files").(*adw.SwitchRow),
		initial:          get("sync_sheet_initial").(*adw.PreferencesGroup),
		share:            get("sync_sheet_share").(*adw.PreferencesGroup),
		shareBoardRow:    get("sync_sheet_share_board_row").(*adw.ActionRow),
		shareSettingsRow: get("sync_sheet_share_settings_row").(*adw.ActionRow),
		shareTasksRow:    get("sync_sheet_share_tasks_row").(*adw.ActionRow),
		shareBoard:       get("sync_sheet_share_board").(*gtk.CheckButton),
		shareSettings:    get("sync_sheet_share_settings").(*gtk.CheckButton),
		shareTasks:       get("sync_sheet_share_tasks").(*gtk.CheckButton),
		errorLabel:       get("sync_sheet_error").(*gtk.Label),
		conflictRows:     map[string][2]*gtk.CheckButton{},
		clamp:            get("sync_sheet_clamp").(*adw.Clamp),
	}
	for i, id := range []string{"group", "merge", "local"} {
		s.initialRows[i] = get("sync_sheet_initial_" + id + "_row").(*adw.ActionRow)
		s.initialChecks[i] = get("sync_sheet_initial_" + id).(*gtk.CheckButton)
	}
	// The strength's blocks: weak and fair in the warning colour, good in
	// the accent, strong in success; weak in the error colour by its
	// style (style.go).
	s.strength.RemoveOffsetValue(gtk.LEVEL_BAR_OFFSET_LOW)
	s.strength.RemoveOffsetValue(gtk.LEVEL_BAR_OFFSET_HIGH)
	s.strength.RemoveOffsetValue(gtk.LEVEL_BAR_OFFSET_FULL)
	s.strength.AddOffsetValue(gtk.LEVEL_BAR_OFFSET_LOW, float64(syncctl.StrengthFair))
	s.strength.AddOffsetValue(gtk.LEVEL_BAR_OFFSET_HIGH, float64(syncctl.StrengthGood))
	s.strength.AddOffsetValue(gtk.LEVEL_BAR_OFFSET_FULL, float64(syncctl.StrengthStrong))
	s.texts(st)
	s.connect()
	// The first field takes the keyboard.
	f := syncSheetFieldsOf(st)
	switch {
	case f.Current:
		s.Dialog.SetFocus(s.current)
	case f.Password:
		s.Dialog.SetFocus(s.password)
	default:
		s.Dialog.SetFocus(s.cancel)
	}
	return s
}

// texts sets the sheet's fixed texts and its fields' starting values.
func (s *syncSheet) texts(st syncctl.State) {
	t, f := st.Texts, st.Form
	fields := syncSheetFieldsOf(st)
	s.cancel.SetLabel(t.Cancel)
	s.current.SetTitle(fields.CurrentLabel)
	s.password.SetTitle(fields.PasswordLabel)
	s.again.SetTitle(fields.AgainLabel)
	s.device.SetTitle(t.DeviceNameLabel)
	s.device.SetText(f.DeviceName)
	s.remember.SetTitle(t.RememberLabel)
	s.remember.SetSubtitle(t.RememberHint)
	s.deleteFiles.SetTitle(t.LeaveDeleteFiles)
	s.newKey.SetTitle(t.RemoveNewKey)
	s.newKey.SetSubtitle(t.RemoveNewKeyHint)
	s.initial.SetTitle(t.InitialLabel)
	for i, pair := range [3][2]string{{t.InitialGroup, t.InitialGroupHint}, {t.InitialMerge, t.InitialMergeHint},
		{t.InitialLocal, t.InitialLocalHint}} {
		s.initialRows[i].SetTitle(pair[0])
		s.initialRows[i].SetSubtitle(pair[1])
	}
	s.share.SetTitle(t.ShareLabel)
	s.shareBoardRow.SetTitle(t.ShareBoard)
	s.shareSettingsRow.SetTitle(t.ShareSettings)
	s.shareTasksRow.SetTitle(t.ShareTasks)
	if fields.Destructive {
		s.primary.RemoveCSSClass("suggested-action")
		s.primary.AddCSSClass("destructive-action")
	}
}

// connect passes what the user does to the controller.
func (s *syncSheet) connect() {
	ctl := s.group.ctl
	live := func() bool { return !s.setting && !s.closing && !s.gone }
	s.cancel.ConnectClicked(func() {
		if live() {
			ctl.Cancel()
		}
	})
	s.primary.ConnectClicked(func() {
		if live() {
			ctl.Submit()
		}
	})
	// Enter in a field presses the primary button, unless it removes or
	// leaves.
	submit := func() {
		st := ctl.State()
		if live() && st.Sheet == s.kind && !syncSheetFieldsOf(st).Destructive && syncSheetCanSubmit(st) {
			ctl.Submit()
		}
	}
	for _, e := range []*adw.PasswordEntryRow{s.current, s.password, s.again} {
		e.ConnectEntryActivated(submit)
	}
	s.device.ConnectEntryActivated(submit)
	s.current.ConnectChanged(func() {
		if live() {
			ctl.SetCurrent(s.current.Text())
		}
	})
	s.password.ConnectChanged(func() {
		if live() {
			ctl.SetPassword(s.password.Text())
		}
	})
	s.again.ConnectChanged(func() {
		if live() {
			ctl.SetAgain(s.again.Text())
		}
	})
	s.device.ConnectChanged(func() {
		if live() {
			ctl.SetDeviceName(s.device.Text())
		}
	})
	s.remember.NotifyProperty("active", func() {
		if live() {
			ctl.SetRemember(s.remember.Active())
		}
	})
	s.deleteFiles.NotifyProperty("active", func() {
		if live() {
			ctl.SetDeleteFiles(s.deleteFiles.Active())
		}
	})
	s.newKey.NotifyProperty("active", func() {
		if live() {
			ctl.SetNewKey(s.newKey.Active())
		}
	})
	for i, c := range s.initialChecks {
		c.ConnectToggled(func() {
			if live() && c.Active() {
				ctl.SetInitial(syncInitials[i])
			}
		})
	}
	s.shareBoard.ConnectToggled(func() {
		if live() {
			ctl.SetShareBoard(s.shareBoard.Active())
		}
	})
	s.shareSettings.ConnectToggled(func() {
		if live() {
			ctl.SetShareSettings(s.shareSettings.Active())
		}
	})
	s.shareTasks.ConnectToggled(func() {
		if live() {
			ctl.SetShareTasks(s.shareTasks.Active())
		}
	})
	s.ConnectClosed(func() {
		s.gone = true
		s.clearPasswords()
		if !s.closing {
			s.group.sheetClosed(s)
		}
	})
}

// clearPasswords empties the password fields (their handlers pass).
func (s *syncSheet) clearPasswords() {
	was := s.setting
	s.setting = true
	for _, e := range []*adw.PasswordEntryRow{s.current, s.password, s.again} {
		e.SetText("")
	}
	s.setting = was
}

// close closes the dialog because the sheet closed.
func (s *syncSheet) close() {
	if s.gone {
		return
	}
	s.closing = true
	s.clearPasswords()
	s.ForceClose()
}

// update shows st (the same sheet as s.kind).
func (s *syncSheet) update(st syncctl.State) {
	if s.gone {
		return
	}
	s.setting = true
	defer func() { s.setting = false }()
	f := st.Form
	fields := syncSheetFieldsOf(st)
	s.title.SetTitle(f.Title)
	s.SetTitle(f.Title)
	s.primary.SetLabel(f.Primary)
	s.primary.SetSensitive(syncSheetCanSubmit(st))
	s.cancel.SetSensitive(!st.Busy)
	s.SetCanClose(!st.Busy)
	s.spinner.SetVisible(st.Busy)
	s.spinner.SetSpinning(st.Busy)
	s.body.SetText(f.Body)
	s.body.SetVisible(f.Body != "")
	s.errorLabel.SetText(st.Error)
	s.errorLabel.SetVisible(st.Error != "")

	// The password fields: only those of this sheet; the labels may change
	// (Remove… with Change the password).
	s.current.SetVisible(fields.Current)
	s.password.SetVisible(fields.Password)
	s.again.SetVisible(fields.Again)
	s.current.SetTitle(fields.CurrentLabel)
	s.password.SetTitle(fields.PasswordLabel)
	s.again.SetTitle(fields.AgainLabel)
	s.passwordBox.SetVisible(fields.Current || fields.Password || fields.Again)
	s.strength.SetVisible(fields.Strength)
	s.strengthText.SetVisible(fields.Strength)
	s.strength.SetValue(float64(f.Strength))
	s.strengthText.SetText(f.StrengthText)
	if syncStrengthWeak(f.Strength) {
		s.strength.AddCSSClass("sync-strength-weak")
		s.strengthText.AddCSSClass("error")
	} else {
		s.strength.RemoveCSSClass("sync-strength-weak")
		s.strengthText.RemoveCSSClass("error")
	}
	s.problem.SetText(f.PasswordProblem)
	s.problem.SetVisible(f.PasswordProblem != "" && (fields.Password || fields.Again))

	s.device.SetVisible(fields.Device)
	s.remember.SetVisible(fields.Remember)
	s.deleteFiles.SetVisible(fields.DeleteFiles)
	s.options.SetVisible(fields.Device || fields.Remember || fields.DeleteFiles)
	if s.remember.Active() != f.Remember {
		s.remember.SetActive(f.Remember)
	}
	if s.deleteFiles.Active() != f.DeleteFiles {
		s.deleteFiles.SetActive(f.DeleteFiles)
	}
	s.newKeyList.SetVisible(fields.NewKey)
	if s.newKey.Active() != f.NewKey {
		s.newKey.SetActive(f.NewKey)
	}
	s.initial.SetVisible(fields.Initial)
	for i, c := range s.initialChecks {
		if on := syncInitials[i] == f.Initial; c.Active() != on && on {
			c.SetActive(true)
		}
	}
	s.share.SetVisible(fields.Share)
	if s.shareBoard.Active() != f.ShareBoard {
		s.shareBoard.SetActive(f.ShareBoard)
	}
	if s.shareSettings.Active() != f.ShareSettings {
		s.shareSettings.SetActive(f.ShareSettings)
	}
	if s.shareTasks.Active() != f.ShareTasks {
		s.shareTasks.SetActive(f.ShareTasks)
	}

	s.takeAll.SetVisible(fields.Conflicts && len(st.TakeAll) > 0)
	s.conflicts.SetVisible(fields.Conflicts && len(st.ConflictRows) > 0)
	if fields.Conflicts {
		s.showConflicts(st)
		s.sizeForConflicts()
	}
	// Nothing while a call runs: what is typed then would not be what
	// was sent.
	for _, w := range []gtk.Widgetter{s.passwordBox, s.options, s.initial, s.share, s.newKeyList, s.conflicts, s.takeAll} {
		gtk.BaseWidget(w).SetSensitive(!st.Busy)
	}
}

// sizeForConflicts gives the conflicts' sheet room: each row shows two
// versions side by side, and a list of them in a 480 px dialog that only
// follows its content's natural height came out as a slit.
func (s *syncSheet) sizeForConflicts() {
	s.clamp.SetMaximumSize(760)
	s.SetContentWidth(800)
	s.SetContentHeight(640)
}

// showConflicts builds the conflicts' rows when they changed and shows
// the choices.
func (s *syncSheet) showConflicts(st syncctl.State) {
	ctl := s.group.ctl
	if key := syncConflictsKey(st.ConflictRows, st.TakeAll); key != s.conflictsKey {
		s.conflictsKey = key
		for child := s.takeAll.FirstChild(); child != nil; child = s.takeAll.FirstChild() {
			s.takeAll.Remove(child)
		}
		for _, a := range st.TakeAll {
			id := string(a.ID)
			b := gtk.NewButtonWithLabel(a.Name)
			b.ConnectClicked(func() {
				if !s.setting && !s.gone {
					ctl.ChooseAll(id)
				}
			})
			s.takeAll.Append(b)
		}
		s.conflicts.RemoveAll()
		s.conflictRows = map[string][2]*gtk.CheckButton{}
		for _, k := range st.ConflictRows {
			s.conflicts.Append(s.conflictRow(k, st.Texts.TakeThis))
		}
	}
	for _, k := range st.ConflictRows {
		pair, ok := s.conflictRows[k.ID]
		if !ok {
			continue
		}
		if on := k.Take == "local"; pair[0].Active() != on {
			pair[0].SetActive(on)
		}
		if on := k.Take == "remote"; pair[1].Active() != on {
			pair[1].SetActive(on)
		}
	}
}

// conflictRow is a conflict: what it is about, and both versions to
// choose, each under its computer's name.
func (s *syncSheet) conflictRow(k syncctl.Conflict, thisComputer string) gtk.Widgetter {
	ctl := s.group.ctl
	box := gtk.NewBox(gtk.OrientationVertical, 6)
	box.SetMarginTop(12)
	box.SetMarginBottom(12)
	box.SetMarginStart(12)
	box.SetMarginEnd(12)
	subject := syncPlainLabel(k.Subject, "heading")
	box.Append(subject)
	if k.Kind != "" {
		box.Append(syncPlainLabel(k.Kind, "dim-label", "caption"))
	}
	side := func(name, value, take string, group *gtk.CheckButton) *gtk.CheckButton {
		c := gtk.NewCheckButton()
		if group != nil {
			c.SetGroup(group)
		}
		inner := gtk.NewBox(gtk.OrientationVertical, 2)
		inner.Append(syncPlainLabel(name, "caption-heading"))
		inner.Append(syncPlainLabel(value))
		c.SetChild(inner)
		id := k.ID
		c.ConnectToggled(func() {
			if !s.setting && !s.gone && c.Active() {
				ctl.Choose(id, take)
			}
		})
		box.Append(c)
		return c
	}
	local := side(thisComputer, k.Local, "local", nil)
	remote := side(k.RemoteName, k.Remote, "remote", local)
	s.conflictRows[k.ID] = [2]*gtk.CheckButton{local, remote}
	row := gtk.NewListBoxRow()
	row.SetActivatable(false)
	row.SetChild(box)
	return row
}

// plainLabel is a wrapping label of plain text (never markup) with the
// style classes.
func syncPlainLabel(text string, classes ...string) *gtk.Label {
	l := gtk.NewLabel(text)
	l.SetUseMarkup(false)
	l.SetWrap(true)
	l.SetWrapMode(pango.WrapWordChar)
	l.SetXAlign(0)
	for _, c := range classes {
		l.AddCSSClass(c)
	}
	return l
}
