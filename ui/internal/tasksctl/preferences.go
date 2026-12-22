// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasksctl

import (
	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/tasksdata"
)

// The tasks' part of Preferences → Calendar (W5): per account the switch
// "Synchronize tasks" and its lists (the checkbox shows a list, the
// default list is marked; Enter makes the chosen list the default), the
// local list's group last, and the two display settings.

// AccountGroup is an account's group of the tasks.
type AccountGroup struct {
	AccountID api.AccountID
	// Title is the account's address (else its name); "" for the local
	// group, whose Title is LocalGroupTitle.
	Title   string
	Capsule string
	// Sync is the switch; SyncTitle its row.
	Sync      bool
	SyncTitle string
	// Status is the account's state sentence ("" none); Consent offers
	// Allow Tasks….
	Status  string
	Consent bool
	Lists   []tasks.ListRow
	// Note is the local list's line.
	Note  string
	Local bool
}

// PreferencesController is the tasks' part of Preferences.
type PreferencesController struct {
	source tasksdata.DataSource
	opts   Options
	token  *board.ObserverToken

	OnChange func()
	OnError  func(Message)
	// OnSignIn starts the tasks' sign-in of an account.
	OnSignIn func(api.AccountID)
}

// NewPreferencesController is the part over source.
func NewPreferencesController(source tasksdata.DataSource, opts Options) *PreferencesController {
	return &PreferencesController{source: source, opts: opts}
}

// Start follows the source.
func (c *PreferencesController) Start() {
	if c.token == nil {
		c.token = c.source.Observe(func(ch tasksdata.Change) {
			if ch.Kind == tasksdata.ChangeSnapshot && c.OnChange != nil {
				c.OnChange()
			}
		})
	}
}

// Close stops following it.
func (c *PreferencesController) Close() {
	if c.token != nil {
		c.token.Cancel()
		c.token = nil
	}
}

// Groups are the accounts' groups in the daemon's order, the local group
// last.
func (c *PreferencesController) Groups() []AccountGroup {
	snap := c.source.Snapshot()
	tr := c.opts.Env.Tr
	var out []AccountGroup
	for _, a := range snap.Accounts {
		g := AccountGroup{AccountID: a.AccountID, Title: snap.AccountLabel(a.AccountID), Capsule: tasks.Capsule(a.Kind, tr),
			Sync: a.Sync, SyncTitle: tasks.SyncTasksTitle(tr), Status: tasks.StatusText(a, tr),
			Consent: a.Status == api.TaskSyncConsentRequired}
		for _, l := range snap.Lists {
			if l.AccountID == a.AccountID && l.Kind != api.TaskListKindLocal {
				g.Lists = append(g.Lists, tasks.ListRowOf(l, tr))
			}
		}
		out = append(out, g)
	}
	for _, l := range snap.Lists {
		if l.Kind == api.TaskListKindLocal || l.ID == api.TaskListLocal {
			out = append(out, AccountGroup{Title: tasks.LocalGroupTitle(tr), Capsule: tasks.Capsule(api.TaskListKindLocal, tr),
				Lists: []tasks.ListRow{tasks.ListRowOf(l, tr)}, Note: tasks.LocalListNote(tr), Local: true})
		}
	}
	return out
}

// SetSync is an account's switch: account.update with the tasks' part
// of its configuration (the credentials stay).
func (c *PreferencesController) SetSync(id api.AccountID, on bool) {
	acc, ok := c.source.Snapshot().MailAccount(id)
	if !ok {
		return
	}
	cfg := acc.Config
	cfg.Tasks = &api.TasksConfig{Sync: on}
	c.source.UpdateAccount(api.AccountUpdateParams{AccountID: id, Config: cfg}, c.fail)
}

func (c *PreferencesController) fail(e *api.Error) {
	if e != nil && c.OnError != nil {
		c.OnError(c.opts.message(e))
	}
}

// SetVisible is a list's checkbox (Space).
func (c *PreferencesController) SetVisible(id api.TaskListID, on bool) { c.source.SetVisible(id, on) }

// SetDefault makes a list the default (Enter); a read-only list or the
// flagged e-mails cannot be.
func (c *PreferencesController) SetDefault(id api.TaskListID) {
	if _, ok := tasks.ListOf(tasks.WritableLists(c.source.Snapshot().Lists), id); !ok {
		return
	}
	c.source.SetDefault(id, c.fail)
}

// SignIn is Allow Tasks… of a group.
func (c *PreferencesController) SignIn(id api.AccountID) {
	if c.OnSignIn != nil {
		c.OnSignIn(id)
	}
}

// TasksInCalendar is "Tasks in week and month".
func (c *PreferencesController) TasksInCalendar() bool { return c.opts.tasksInCalendar() }

// SetTasksInCalendar changes it.
func (c *PreferencesController) SetTasksInCalendar(on bool) {
	if c.opts.SetTasksInCalendar != nil {
		c.opts.SetTasksInCalendar(on)
	}
}

// HideDoneDays is "Hide done tasks" in days (tasks.HideDoneNever keeps).
func (c *PreferencesController) HideDoneDays() int { return c.opts.hideDone() }

// HideDoneChoices are its choices and their texts; the current value is
// among them even when it is none of tasks.HideDoneChoices.
func (c *PreferencesController) HideDoneChoices() ([]int, []string) {
	days := append([]int(nil), tasks.HideDoneChoices...)
	cur := c.HideDoneDays()
	found := false
	for _, d := range days {
		found = found || d == cur
	}
	if !found && cur > 0 {
		days = append([]int{cur}, days...)
	}
	texts := make([]string, len(days))
	for i, d := range days {
		texts[i] = tasks.HideDoneChoice(d, c.opts.Env.Tr)
	}
	return days, texts
}

// SetHideDoneDays changes it.
func (c *PreferencesController) SetHideDoneDays(days int) {
	if days < 0 {
		return
	}
	if c.opts.SetHideDoneDays != nil {
		c.opts.SetHideDoneDays(days)
	}
}
