// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package window

import (
	"fmt"
	"strings"

	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/glib/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"
	"github.com/diamondburned/gotk4/pkg/pango"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendardata"
	"github.com/schotek/malachi/ui/internal/client"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/style"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksctl"
	"github.com/schotek/malachi/ui/internal/widget"
)

// The tasks' part of Preferences → Calendar (docs/plans/tasks.md W5; the
// Omarchy client's tasks_prefs.go): after the calendar's sections, a
// group Tasks with the two display settings (Tasks in Week and Month,
// Hide Done Tasks) and the default list, then a group per account with
// its Synchronize Tasks switch, its state (Allow Tasks… when Microsoft's
// consent is missing) and its lists (the check box shows a list, the
// default list is marked), the local list's group last. Over
// tasksctl.PreferencesController and the main window's tasks source;
// without a main window the part is not there. Every text is
// ui/internal/tasks'; names of accounts and lists are plain text.

// tasksPrefs is the part while the dialog is open.
type tasksPrefs struct {
	p   *calendarPrefs
	w   *Window
	ctl *tasksctl.PreferencesController

	display  *adw.PreferencesGroup
	inCal    *adw.SwitchRow
	hideDone *prefsCombo
	hideDays []int
	defList  *prefsCombo
	defIDs   []api.TaskListID

	// groups are the accounts' groups; lists their lists' rows by id.
	groups []*adw.PreferencesGroup
	lists  map[api.TaskListID]*prefsCalendarRow
	shape  string
	// layoutSeen is the calendar sections' layout the part was put after.
	layoutSeen string

	token   *board.ObserverToken
	syncing bool
	pending bool
	closed  bool
}

// bindCalendarAndTasks is bindCalendar with the tasks' part after its
// sections.
func (d *PreferencesDialog) bindCalendarAndTasks(b *gtk.Builder, c *client.Client) (unbind func()) {
	unbindCal := d.bindCalendar(b, c)
	p := d.calendarPage
	w := d.calendarWindow()
	if p == nil || w == nil {
		return unbindCal
	}
	t := newTasksPrefs(p, w)
	return func() {
		t.stop()
		unbindCal()
	}
}

func newTasksPrefs(p *calendarPrefs, w *Window) *tasksPrefs {
	tr := i18n.Tr
	t := &tasksPrefs{p: p, w: w, lists: map[api.TaskListID]*prefsCalendarRow{}}
	t.ctl = tasksctl.NewPreferencesController(w.tasksSource(), w.taskOptions())
	t.ctl.OnChange = t.schedule
	t.ctl.OnError = func(m tasksctl.Message) { p.toast(m.Text) }
	t.ctl.OnSignIn = w.tasksSignIn

	t.display = adw.NewPreferencesGroup()
	t.display.SetTitle(glib.MarkupEscapeText(tasks.ViewTitle(tr)))
	t.inCal = adw.NewSwitchRow()
	t.inCal.SetUseMarkup(false)
	t.inCal.SetTitle(tasks.TasksInCalendarTitle(tr))
	t.inCal.NotifyProperty("active", func() {
		if !t.syncing {
			t.ctl.SetTasksInCalendar(t.inCal.Active())
		}
	})
	t.hideDone = newPrefsCombo(adw.NewComboRow())
	t.hideDone.row.SetUseMarkup(false)
	t.hideDone.row.SetTitle(tasks.HideDoneTitle(tr))
	t.hideDone.row.NotifyProperty("selected", func() {
		if i := t.hideDone.selected(); !t.syncing && i >= 0 && i < len(t.hideDays) {
			t.ctl.SetHideDoneDays(t.hideDays[i])
			t.schedule()
		}
	})
	t.defList = newPrefsCombo(adw.NewComboRow())
	t.defList.row.SetUseMarkup(false)
	t.defList.row.SetTitle(tasks.ListsHeading(tr))
	t.defList.row.SetSubtitle(tasks.EmptyBody(tasks.EmptyNothing, "", tr))
	t.defList.row.NotifyProperty("selected", func() {
		if i := t.defList.selected(); !t.syncing && i >= 0 && i < len(t.defIDs) {
			t.ctl.SetDefault(t.defIDs[i])
		}
	})
	t.display.Add(t.inCal)
	t.display.Add(t.hideDone.row)
	t.display.Add(t.defList.row)
	p.page.Add(t.display)

	// The calendar's part puts its sections, its empty state and Add
	// CalDAV Calendar… again at the end when its layout changes: the
	// tasks go after them again, in an idle after the calendar's.
	t.token = p.src.Observe(func(ch calendardata.Change) {
		if ch.Kind == calendardata.ChangeSnapshot {
			glib.IdleAddPriority(glib.PriorityDefaultIdle+10, t.keepLast)
		}
	})
	t.layoutSeen = p.layoutKey

	t.ctl.Start()
	t.render()
	return t
}

func (t *tasksPrefs) stop() {
	if t.closed {
		return
	}
	t.closed = true
	if t.token != nil {
		t.token.Cancel()
		t.token = nil
	}
	t.ctl.Close()
}

// schedule renders on the next idle: a change may come inside a row's
// own notify.
func (t *tasksPrefs) schedule() {
	if t.pending || t.closed {
		return
	}
	t.pending = true
	glib.IdleAdd(func() {
		t.pending = false
		if !t.closed {
			t.render()
		}
	})
}

// keepLast puts the part after the calendar's groups again when their
// layout changed.
func (t *tasksPrefs) keepLast() {
	if t.closed || t.p.closed || t.p.layoutKey == t.layoutSeen {
		return
	}
	t.layoutSeen = t.p.layoutKey
	t.p.page.Remove(t.display)
	t.p.page.Add(t.display)
	for _, g := range t.groups {
		t.p.page.Remove(g)
		t.p.page.Add(g)
	}
}

// groupsShape is what decides the account groups' rows; the check boxes
// and the default mark are updated in place.
func groupsShape(groups []tasksctl.AccountGroup) string {
	var b strings.Builder
	for _, g := range groups {
		fmt.Fprintf(&b, "%s\x1f%s\x1f%s\x1f%v\x1f%v\x1f%s\x1f%v\x1f%s\x1e", g.AccountID, g.Title, g.Capsule, g.Local,
			g.Sync, g.Status, g.Consent, g.Note)
		for _, l := range g.Lists {
			fmt.Fprintf(&b, "%s\x1f%s\x1f%s\x1f%v\x1e", l.ID, l.Title, l.Color, l.ReadOnly)
		}
	}
	return b.String()
}

func (t *tasksPrefs) render() {
	c := t.ctl
	t.syncing = true
	defer func() { t.syncing = false }()

	t.inCal.SetActive(c.TasksInCalendar())
	days, texts := c.HideDoneChoices()
	t.hideDays = days
	at := -1
	for i, d := range days {
		if d == c.HideDoneDays() {
			at = i
		}
	}
	t.hideDone.fill(texts, at)

	groups := c.Groups()
	var defTitles []string
	t.defIDs = t.defIDs[:0]
	def := -1
	for _, g := range groups {
		for _, l := range g.Lists {
			if l.ReadOnly {
				continue
			}
			if l.IsDefault {
				def = len(t.defIDs)
			}
			defTitles = append(defTitles, l.Title)
			t.defIDs = append(t.defIDs, l.ID)
		}
	}
	t.defList.fill(defTitles, def)
	t.defList.row.SetVisible(len(defTitles) > 0)

	if s := groupsShape(groups); s != t.shape {
		t.shape = s
		t.rebuild(groups)
	}
	for _, g := range groups {
		for _, l := range g.Lists {
			if r := t.lists[l.ID]; r != nil {
				note := ""
				if l.IsDefault {
					note = tasks.DefaultBadge(i18n.Tr)
				}
				if r.check.Active() != l.Visible {
					r.check.SetActive(l.Visible)
				}
				if r.note.Text() != note {
					r.note.SetText(note)
				}
				r.note.SetVisible(note != "")
			}
		}
	}
}

// rebuild makes the account groups again, after the display group.
func (t *tasksPrefs) rebuild(groups []tasksctl.AccountGroup) {
	tr := i18n.Tr
	for _, g := range t.groups {
		t.p.page.Remove(g)
	}
	t.groups = nil
	t.lists = map[api.TaskListID]*prefsCalendarRow{}
	i := 0
	for _, g := range groups {
		grp := adw.NewPreferencesGroup()
		title := g.Title
		if g.Local {
			title = tasks.LocalGroupTitle(tr)
		}
		grp.SetTitle(glib.MarkupEscapeText(title))
		if g.Capsule != "" {
			grp.SetHeaderSuffix(widget.NewKindBadge(g.Capsule))
		}
		rows := 0
		if !g.Local {
			sw := adw.NewSwitchRow()
			sw.SetUseMarkup(false)
			sw.SetTitle(g.SyncTitle)
			sw.SetActive(g.Sync)
			acc := g.AccountID
			sw.NotifyProperty("active", func() {
				if !t.syncing {
					t.ctl.SetSync(acc, sw.Active())
				}
			})
			grp.Add(sw)
			rows++
		}
		if g.Status != "" || g.Consent {
			r := adw.NewActionRow()
			r.SetUseMarkup(false)
			text := g.Status
			if text == "" {
				text = tasks.ConsentBanner(g.Title, tr)
			}
			r.SetTitle(text)
			r.SetTitleLines(0)
			if g.Consent {
				b := gtk.NewButtonWithLabel(tasks.AllowTasks(tr))
				b.SetVAlign(gtk.AlignCenter)
				b.AddCSSClass("suggested-action")
				acc := g.AccountID
				b.ConnectClicked(func() { t.ctl.SignIn(acc) })
				r.AddSuffix(b)
			}
			grp.Add(r)
			rows++
		}
		if g.Note != "" {
			r := adw.NewActionRow()
			r.SetUseMarkup(false)
			r.SetTitle(g.Note)
			r.SetTitleLines(0)
			r.AddCSSClass("dim-label")
			grp.Add(r)
			rows++
		}
		for _, l := range g.Lists {
			grp.Add(t.listRow(i, l))
			i++
			rows++
		}
		if rows == 0 {
			continue
		}
		t.groups = append(t.groups, grp)
		t.p.page.Add(grp)
	}
}

// listRow is a list's row: its check box (shown or hidden) and colour
// before the name, "default" after it.
func (t *tasksPrefs) listRow(i int, l tasks.ListRow) *adw.ActionRow {
	row := adw.NewActionRow()
	row.SetUseMarkup(false)
	row.SetTitle(l.Title)
	check := gtk.NewCheckButton()
	check.SetActive(l.Visible)
	check.SetVAlign(gtk.AlignCenter)
	id := l.ID
	check.ConnectToggled(func() {
		if !t.syncing {
			t.ctl.SetVisible(id, check.Active())
		}
	})
	row.AddPrefix(check)
	row.AddPrefix(prefsSwatch(style.CalendarColor(l.Color, i)))
	row.SetActivatableWidget(check)
	note := gtk.NewLabel("")
	note.SetUseMarkup(false)
	note.SetEllipsize(pango.EllipsizeEnd)
	note.AddCSSClass("dim-label")
	note.AddCSSClass("caption")
	note.SetVisible(false)
	row.AddSuffix(note)
	t.lists[id] = &prefsCalendarRow{row: row, check: check, note: note}
	return row
}
