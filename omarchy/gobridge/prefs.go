// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"fmt"
	"strconv"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendarctl"
	"github.com/schotek/malachi/ui/internal/calendardata"
	"github.com/schotek/malachi/ui/internal/integrations"
)

// Preferences → Calendar (ui/internal/window/preferences_calendar.go)
// without its widgets: the group Display over
// calendarctl.CalendarPreferencesController, then one section per account
// with the calendar capability over a calendarctl.CalendarAccountController,
// in calendar.PreferencesLayout's order (or its empty state), then Add
// CalDAV Calendar…. The rows that exist, their texts, choices and enabled
// state are decided here exactly as the GTK page's render and rebuild do,
// and published as one list of sections, groups and rows (the event
// "prefsState", PrefsState); every control comes back as prefsSet or
// prefsActivate. A failed write is a toast on the Preferences window,
// once ("prefsToast"), never a group's description, as in GTK.
//
// It lives from prefsEnter (the Preferences window opened) to prefsLeave
// (closed) and needs only the calendar source, which prefsEnter makes when
// the Calendar page never showed (the samples too).

// removeTimeout is account.remove's (window/actions.go rpcTimeout).
const removeTimeout = 5 * time.Second

// The kinds of a row (PrefsRow.Kind).
const (
	rowChoice   = "choice"   // a popup: Value among Options
	rowToggle   = "toggle"   // a switch: On
	rowInfo     = "info"     // a property: Title, Subtitle, maybe a button
	rowAction   = "action"   // a button row (Add CalDAV Calendar…, Remove Account)
	rowCalendar = "calendar" // a calendar: check box, colour, name, note
	rowDays     = "days"     // the working days' toggles
)

// PrefsState is the page (the event "prefsState"). Open false: the
// Preferences are closed (nothing else is set).
type PrefsState struct {
	Open bool `json:"open"`
	// Title is the tab's ("Calendar").
	Title string `json:"title"`
	// Saving: a write runs (any section).
	Saving   bool                `json:"saving"`
	Sections []PrefsSectionState `json:"sections"`
}

// PrefsSectionState is a section of calendar.PreferencesLayout.
type PrefsSectionState struct {
	// Kind is "display", "account", "empty" or "add".
	Kind      string `json:"kind"`
	AccountID string `json:"accountId"`
	// Title and Badge head an account's section (its name, its kind
	// capsule, never translated); "" for the others.
	Title  string            `json:"title"`
	Badge  string            `json:"badge"`
	Saving bool              `json:"saving"`
	Groups []PrefsGroupState `json:"groups"`
}

// PrefsGroupState is an Adw.PreferencesGroup.
type PrefsGroupState struct {
	// ID is "display", "account", "invitations", "empty" or "add".
	ID    string `json:"id"`
	Title string `json:"title"`
	Badge string `json:"badge"`
	// Enabled is the group's sensitivity (the Display group while the
	// source loads).
	Enabled bool            `json:"enabled"`
	Rows    []PrefsRowState `json:"rows"`
}

// PrefsRowState is one row.
type PrefsRowState struct {
	ID       string `json:"id"`
	Kind     string `json:"kind"`
	Title    string `json:"title"`
	Subtitle string `json:"subtitle"`
	Enabled  bool   `json:"enabled"`
	// Value is a choice's selected value ("" none selected); Options its
	// choices in order.
	Value   string        `json:"value"`
	Options []PrefsOption `json:"options"`
	// On is a switch's or a calendar's check box.
	On bool `json:"on"`
	// Key, Color and Note are a calendar's: its remote id, "#rrggbb" and
	// "default" / "read only" / "shared · …" ("" none).
	Key   string `json:"key"`
	Color string `json:"color"`
	Note  string `json:"note"`
	// ButtonLabel is an info row's button ("" none: Replace Password…,
	// Forget, Sign In…); ButtonStyle "" | "suggested".
	ButtonLabel string `json:"buttonLabel"`
	ButtonStyle string `json:"buttonStyle"`
	// Destructive: an action row in the destructive style (Remove
	// Account); Icon an action row's icon name ("" none).
	Destructive bool   `json:"destructive"`
	Icon        string `json:"icon"`
	// Dim: the empty state's dim row; Selectable: a property's subtitle
	// is selectable.
	Dim        bool `json:"dim"`
	Selectable bool `json:"selectable"`
	// Days are the working days' toggles from Monday.
	Days []PrefsDay `json:"days"`
}

// PrefsOption is a choice of a popup.
type PrefsOption struct {
	Value string `json:"value"`
	Title string `json:"title"`
}

// PrefsDay is a working day's toggle: its day code, the short weekday,
// on, and enabled (the last working day stays on).
type PrefsDay struct {
	Key     string `json:"key"`
	Title   string `json:"title"`
	On      bool   `json:"on"`
	Enabled bool   `json:"enabled"`
}

// passwordRequest is Replace Password…'s alert (replacePassword): the
// window asks and answers with prefsReplacePassword.
type passwordRequest struct {
	AccountID string `json:"accountId"`
	Title     string `json:"title"`
	Body      string `json:"body"`
	Label     string `json:"label"`
	Cancel    string `json:"cancel"`
	Confirm   string `json:"confirm"`
}

// prefsSession is the page while the Preferences are open (calendarPrefs).
type prefsSession struct {
	prefs    *calendarctl.CalendarPreferencesController
	token    *board.ObserverToken
	layout   []calendar.PrefsSection
	sections []*prefsAccount
	// layoutKey is what the sections were made for (prefsLayoutKey);
	// layoutQueued: a relayout waits in the loop.
	layoutKey    string
	layoutQueued bool
	lastErr      string
	closed       bool
}

// prefsAccount is one account's section (calendarSection).
type prefsAccount struct {
	layout  calendar.PrefsSection
	ctl     *calendarctl.CalendarAccountController
	lastErr string
}

func (s *prefsSession) section(id api.AccountID) *prefsAccount {
	for _, a := range s.sections {
		if a.layout.AccountID == id {
			return a
		}
	}
	return nil
}

// prefsEnter is the Preferences window opened (bindCalendar): the
// controllers made over the source (made now if need be) and the page
// published. A second call publishes again.
func (b *Bridge) prefsEnter() {
	if b.prefs != nil {
		b.prefsChanged()
		return
	}
	src := b.Source()
	s := &prefsSession{}
	b.prefs = s
	s.prefs = calendarctl.NewCalendarPreferencesController(src, b.options())
	s.prefs.OnChange = func() {
		if b.prefs == s {
			b.prefsNotice()
			b.prefsChanged()
		}
	}
	s.prefs.Start()
	// A new snapshot rebuilds the sections whose layout changed: on the
	// next drain, never inside the source's own notification (GTK's
	// scheduleLayout).
	s.token = src.Observe(func(ch calendardata.Change) {
		if ch.Kind != calendardata.ChangeSnapshot || b.prefs != s || s.layoutQueued {
			return
		}
		s.layoutQueued = true
		b.loop.Post(func() {
			s.layoutQueued = false
			if b.prefs == s {
				b.prefsLayout(s)
				b.prefsChanged()
			}
		})
	})
	b.prefsLayout(s)
	b.prefsChanged()
}

// prefsLeave is the Preferences window closed (stop): the controllers
// stop, the page's questions are withdrawn, and open false is published.
func (b *Bridge) prefsLeave() {
	s := b.prefs
	if s == nil {
		return
	}
	b.prefs = nil
	s.closed = true
	if s.token != nil {
		s.token.Cancel()
	}
	s.prefs.Stop()
	for _, a := range s.sections {
		a.ctl.Stop()
	}
	b.withdraw(ownerPrefs)
	b.prefsChanged()
}

// prefsChanged publishes the page in the next drain (nothing before the
// first prefsEnter).
func (b *Bridge) prefsChanged() {
	if b.prefs == nil && b.prefsOut.last == nil {
		return
	}
	b.schedule(&b.prefsOut, eventPrefsState, func() any { return b.PrefsState() })
}

// prefsToast is a toast on the Preferences window (calendarPrefs.toast).
func (b *Bridge) prefsToast(text string) {
	if text != "" {
		b.emit(eventPrefsToast, textEvent{Text: text})
	}
}

// prefsNotice toasts a new refusal of any controller, once (renderDisplay,
// render: "A failed write is a toast, once").
func (b *Bridge) prefsNotice() {
	s := b.prefs
	if s == nil {
		return
	}
	if e := s.prefs.Error(); e != s.lastErr {
		s.lastErr = e
		b.prefsToast(e)
	}
	for _, a := range s.sections {
		if e := a.ctl.Error(); e != a.lastErr {
			a.lastErr = e
			b.prefsToast(e)
		}
	}
}

// prefsLayoutKey is what decides the sections: their accounts, kinds and
// rows (the GTK page's own key).
func prefsLayoutKey(layout []calendar.PrefsSection) string {
	var sb strings.Builder
	for _, s := range layout {
		fmt.Fprintf(&sb, "%d|%s|%s|%v;", s.Kind, s.AccountID, s.AccountKind, s.Rows)
	}
	return sb.String()
}

// prefsLayout makes the account sections again when the layout changed
// (renderLayout).
func (b *Bridge) prefsLayout(s *prefsSession) {
	src := b.Source()
	layout := calendar.PreferencesLayout(src.Snapshot().Accounts)
	key := prefsLayoutKey(layout)
	if key == s.layoutKey {
		return
	}
	s.layoutKey, s.layout = key, layout
	for _, a := range s.sections {
		a.ctl.Stop()
	}
	s.sections = nil
	for _, l := range layout {
		if l.Kind != calendar.SectionAccount {
			continue
		}
		a := &prefsAccount{layout: l, ctl: calendarctl.NewCalendarAccountController(src, l.AccountID, b.options())}
		b.wirePrefsAccount(s, a)
		s.sections = append(s.sections, a)
	}
	for _, a := range s.sections {
		a.ctl.Start()
	}
}

// wirePrefsAccount connects a section's controller (newCalendarSection).
func (b *Bridge) wirePrefsAccount(s *prefsSession, a *prefsAccount) {
	mine := func() bool { return b.prefs == s && !s.closed }
	c := a.ctl
	c.OnChange = func() {
		if mine() {
			b.prefsNotice()
			b.prefsChanged()
		}
	}
	c.OnQuestion = func(q calendar.Question, answer func(calendarctl.Answer)) {
		if !mine() {
			answer(calendarctl.AnswerCancel)
			return
		}
		b.askOwned(ownerPrefs, q, answer)
	}
	c.OnSignIn = b.prefsSignIn
	c.OnRemove = b.removeAccount
	c.OnAddCalDAV = b.openCalDAV
}

// prefsSignIn is a consent row's Sign In… (calendarPrefs.signIn): the
// window's browser sign-in with the calendar scopes; the samples can only
// say they are a preview.
func (b *Bridge) prefsSignIn(id api.AccountID) {
	if b.samples {
		b.prefsToast(calendar.PreviewOnly(translator{b.host}))
		return
	}
	b.emit(eventSignIn, accountEvent{Account: string(id)})
}

// removeAccount is a CalDAV account's Remove Account (removeAccount): the
// Accounts page's question with its check box, then account.remove; the
// source is asked again afterwards.
func (b *Bridge) removeAccount(id api.AccountID) {
	acc, ok := b.Source().Snapshot().Account(id)
	if !ok {
		return
	}
	if b.samples {
		b.prefsToast(calendar.PreviewOnly(translator{b.host}))
		return
	}
	cancel, confirm := b.host.T("_Cancel"), b.host.T("_Remove")
	deleteLocal := true
	b.askCheckQuestion(questionEvent{Owner: ownerPrefs, Heading: b.host.T("Remove this account?"),
		Body: integrations.RowFor(acc, translator{b.host}).RemoveBody, Confirm: confirm, Cancel: cancel,
		Choices: []questionChoice{{choiceCancel, cancel, styleDefault}, {choiceConfirm, confirm, styleDestructive}},
		Default: choiceCancel,
		Check:   &questionCheck{Title: plainLabel(b.host.T("Also delete _drafts and downloaded data")), Checked: true}},
		func(on bool) { deleteLocal = on },
		func(choice string) {
			if choice == choiceConfirm {
				b.removeAccountNow(id, deleteLocal)
			}
		})
}

// removeAccountNow is account.remove off the main thread (the caller
// waits there for the answer), its outcome back on the loop.
func (b *Bridge) removeAccountNow(id api.AccountID, deleteLocal bool) {
	caller := b.caller
	if caller == nil {
		return
	}
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), removeTimeout)
		defer cancel()
		err := caller.Call(ctx, api.MethodAccountRemove,
			api.AccountRemoveParams{AccountID: id, DeleteLocalData: deleteLocal}, &api.AccountRemoveResult{})
		b.loop.Post(func() {
			if err != nil {
				if b.prefs != nil {
					b.prefsToast(b.host.RPCText(b.host.T("Removing the account"), FailureJSON(err)))
				}
				return
			}
			if b.source != nil {
				b.source.Refresh()
			}
		})
	}()
}

// plainLabel is a GTK label without its mnemonic: "_Forget" is "Forget",
// "__" a real underscore.
func plainLabel(s string) string {
	var sb strings.Builder
	r := []rune(s)
	for i := 0; i < len(r); i++ {
		if r[i] == '_' {
			if i+1 < len(r) && r[i+1] == '_' {
				sb.WriteRune('_')
				i++
			}
			continue
		}
		sb.WriteRune(r[i])
	}
	return sb.String()
}

// trimLabelColon is a field label without its trailing colon (the GTK
// page's own, for the working day's start and end).
func trimLabelColon(s string) string {
	return strings.TrimRight(strings.TrimSpace(s), ":：")
}

// ---------------------------------------------------------------------------
// The state
// ---------------------------------------------------------------------------

// PrefsState is the page as the GTK page shows it now.
func (b *Bridge) PrefsState() PrefsState {
	s := b.prefs
	if s == nil {
		return PrefsState{Sections: []PrefsSectionState{}}
	}
	tr := translator{b.host}
	out := PrefsState{Open: true, Title: calendar.TabTitle(tr), Saving: s.prefs.Saving(), Sections: []PrefsSectionState{}}
	tasksIn := false
	for _, l := range s.layout {
		switch l.Kind {
		case calendar.SectionDisplay:
			out.Sections = append(out.Sections, b.prefsDisplay(s))
		case calendar.SectionAccount:
			if a := s.section(l.AccountID); a != nil {
				if sec, ok := b.prefsAccountState(a); ok {
					out.Saving = out.Saving || sec.Saving
					out.Sections = append(out.Sections, sec)
				}
			}
		case calendar.SectionEmpty:
			out.Sections = append(out.Sections, PrefsSectionState{Kind: "empty", Groups: []PrefsGroupState{{
				ID: "empty", Enabled: true, Rows: []PrefsRowState{{ID: "empty", Kind: rowInfo, Enabled: true, Dim: true,
					Title: calendar.NoCalendarsTitle(tr), Subtitle: calendar.NoCalendarsBody(tr)}}}}})
		case calendar.SectionAdd:
			// The tasks' part before Add CalDAV Calendar…, the page's last.
			out.Sections = append(out.Sections, b.tasksPrefsSections()...)
			tasksIn = true
			out.Sections = append(out.Sections, PrefsSectionState{Kind: "add", Groups: []PrefsGroupState{{
				ID: "add", Enabled: true, Rows: []PrefsRowState{{ID: "addCalDAV", Kind: rowAction, Enabled: true,
					Title: calendar.AddCalDAV(tr), Icon: "list-add-symbolic"}}}}})
		}
	}
	if !tasksIn {
		out.Sections = append(out.Sections, b.tasksPrefsSections()...)
	}
	return out
}

// prefsChoice is a popup row: v selected when it is a choice ("" none,
// as GTK selects nothing).
func prefsChoice[T comparable](id, title string, choices []calendarctl.PreferenceChoice[T], v T, str func(T) string) PrefsRowState {
	r := PrefsRowState{ID: id, Kind: rowChoice, Title: title, Enabled: true, Options: []PrefsOption{}}
	for _, ch := range choices {
		r.Options = append(r.Options, PrefsOption{Value: str(ch.Value), Title: ch.Title})
		if ch.Value == v {
			r.Value = str(ch.Value)
		}
	}
	return r
}

func itoa(n int) string { return strconv.Itoa(n) }

func same(s string) string { return s }

// prefsDisplay is the group Display (renderDisplay), insensitive while the
// source loads or the daemon has no calendar.
func (b *Bridge) prefsDisplay(s *prefsSession) PrefsSectionState {
	tr := translator{b.host}
	c := s.prefs
	phase := b.Source().Snapshot().Phase
	enabled := phase != calendardata.PhaseLoading && phase != calendardata.PhaseUnsupported
	pr := c.Preferences()

	days := c.WorkingDayChoices()
	on := 0
	for _, ch := range days {
		if c.IsWorkingDay(ch.Value) {
			on++
		}
	}
	dayRow := PrefsRowState{ID: "workDays", Kind: rowDays, Title: calendar.WorkingHoursSetting(tr),
		Subtitle: calendar.WorkingHoursSubtitle(tr), Enabled: true, Days: []PrefsDay{}}
	for _, ch := range days {
		active := c.IsWorkingDay(ch.Value)
		dayRow.Days = append(dayRow.Days, PrefsDay{Key: ch.Value, Title: ch.Title, On: active, Enabled: !(active && on <= 1)})
	}
	declined := PrefsRowState{ID: "declined", Kind: rowToggle, Title: calendar.DeclinedSetting(tr), Enabled: true, On: pr.ShowDeclined}
	rows := []PrefsRowState{
		prefsChoice("weekStart", calendar.WeekStartSetting(tr), c.WeekStartChoices(), pr.WeekStart,
			func(w api.WeekStart) string { return string(w) }),
		prefsChoice("duration", calendar.DurationSetting(tr), c.DurationChoices(), pr.DefaultDurationMinutes, itoa),
		prefsChoice("alert", calendar.AlertSetting(tr), c.AlertChoices(), pr.DefaultAlertMinutes, itoa),
		declined,
		dayRow,
		prefsChoice("workStart", trimLabelColon(calendar.FieldLabel(calendar.FieldStart, tr)),
			c.WorkingTimeChoices(pr.WorkingHours.Start), pr.WorkingHours.Start, same),
		prefsChoice("workEnd", trimLabelColon(calendar.FieldLabel(calendar.FieldEnd, tr)),
			c.WorkingTimeChoices(pr.WorkingHours.End), pr.WorkingHours.End, same),
	}
	for i := range rows {
		rows[i].Enabled = enabled
	}
	return PrefsSectionState{Kind: "display", Saving: c.Saving(), Groups: []PrefsGroupState{{
		ID: "display", Title: calendar.DisplayGroup(tr), Enabled: enabled, Rows: rows}}}
}

// prefsAccountState is an account's section (calendarSection.render and
// rebuild): false while the account is not in the snapshot (the GTK group
// is hidden then).
func (b *Bridge) prefsAccountState(a *prefsAccount) (PrefsSectionState, bool) {
	tr := translator{b.host}
	c := a.ctl
	acc, loaded := c.Account()
	if !loaded {
		return PrefsSectionState{}, false
	}
	title := integrations.RowFor(acc, tr).Title
	badge := detailBadge(acc)

	var rows, defaults []calendarctl.CalendarRow
	if c.SyncOn() {
		rows, defaults = c.Rows(), c.DefaultChoices()
	}
	consent := c.IsGraph() && c.SyncOn() && c.ConsentRequired()
	info := func(id, title, subtitle string) PrefsRowState {
		return PrefsRowState{ID: id, Kind: rowInfo, Title: title, Subtitle: subtitle, Enabled: true}
	}
	var group, invite []PrefsRowState
	for _, r := range a.layout.Rows {
		switch r {
		case calendar.RowServer:
			if c.IsCalDAV() {
				row := info("server", calendar.CalDAVField(calendar.CalDAVServer, tr), c.ServerHost())
				row.Selectable = true
				group = append(group, row)
			}
		case calendar.RowUsername:
			if c.IsCalDAV() {
				row := info("username", calendar.CalDAVField(calendar.CalDAVUsername, tr), c.Username())
				row.Selectable = true
				group = append(group, row)
			}
		case calendar.RowReplacePassword:
			if c.IsCalDAV() {
				row := info("password", calendar.CalDAVField(calendar.CalDAVPassword, tr), calendar.PasswordNote(tr))
				row.ButtonLabel = calendar.ReplacePassword(tr)
				group = append(group, row)
			}
		case calendar.RowMailAccount:
			if c.IsCalDAV() {
				row := PrefsRowState{ID: "mailAccount", Kind: rowChoice, Title: calendar.MailAccountSetting(tr), Enabled: true,
					Options: []PrefsOption{{Value: "", Title: calendar.NoMailAccount(tr)}}}
				for _, m := range c.MailAccounts() {
					row.Options = append(row.Options, PrefsOption{Value: string(m.ID), Title: m.Name})
					if m.ID == c.MailAccountID() {
						row.Value = string(m.ID)
					}
				}
				group = append(group, row)
			}
		case calendar.RowCertificate:
			if c.IsCalDAV() {
				row := info("certificate", calendar.CertificateLabel(tr), c.CertificateText())
				if c.CertificatePinned() {
					row.ButtonLabel = plainLabel(b.host.T("_Forget"))
				}
				group = append(group, row)
			}
		case calendar.RowSync:
			if c.ShowsSyncSwitch() {
				group = append(group, PrefsRowState{ID: "sync", Kind: rowToggle, Title: calendar.SyncSetting(tr),
					Enabled: true, On: c.SyncOn()})
			}
			if consent {
				row := info("consent", calendar.ConsentLine(tr), calendar.SyncConsentNote(tr))
				row.ButtonLabel, row.ButtonStyle = calendar.SignIn(tr), "suggested"
				group = append(group, row)
			}
		case calendar.RowCalendars:
			for i, cr := range rows {
				group = append(group, PrefsRowState{ID: "calendar", Kind: rowCalendar, Title: cr.Name, Key: cr.RemoteID,
					On: cr.Enabled, Enabled: cr.CanToggle(), Color: calendarColor(cr.Color, i), Note: cr.Note})
			}
		case calendar.RowDefaultCalendar:
			if c.SyncOn() && len(defaults) > 0 {
				row := PrefsRowState{ID: "defaultCalendar", Kind: rowChoice, Title: calendar.DefaultCalendarSetting(tr),
					Enabled: true, Options: []PrefsOption{}}
				for _, d := range defaults {
					row.Options = append(row.Options, PrefsOption{Value: d.RemoteID, Title: d.Name})
					if d.IsDefault {
						row.Value = d.RemoteID
					}
				}
				group = append(group, row)
			}
		case calendar.RowKeep:
			if c.SyncOn() {
				row := PrefsRowState{ID: "keep", Kind: rowChoice, Title: calendar.KeepSetting(tr), Enabled: true,
					Options: []PrefsOption{}}
				for _, d := range c.KeepChoices() {
					row.Options = append(row.Options, PrefsOption{Value: itoa(d), Title: calendar.KeepTitle(d, tr)})
					if d == c.KeepDays() {
						row.Value = itoa(d)
					}
				}
				group = append(group, row)
			}
		case calendar.RowRemove:
			if c.IsCalDAV() {
				group = append(group, PrefsRowState{ID: "remove", Kind: rowAction, Title: calendar.RemoveAccount(tr),
					Enabled: true, Destructive: true})
			}
		case calendar.RowCard:
			invite = append(invite, PrefsRowState{ID: "card", Kind: rowToggle, Title: calendar.CardSetting(tr),
				Enabled: true, On: c.InvitationCard()})
		case calendar.RowTentative:
			invite = append(invite, PrefsRowState{ID: "tentative", Kind: rowToggle, Title: calendar.TentativeSetting(tr),
				Subtitle: calendar.TentativeSubtitle(tr), Enabled: true, On: c.ShowUnanswered()})
		case calendar.RowAfterAnswer:
			row := PrefsRowState{ID: "afterAnswer", Kind: rowChoice, Title: calendar.AfterAnswerSetting(tr), Enabled: true,
				Options: []PrefsOption{}}
			for _, x := range calendar.AfterAnswers {
				row.Options = append(row.Options, PrefsOption{Value: string(x), Title: calendar.AfterAnswerTitle(x, tr)})
			}
			// GTK selects the first (Keep in Inbox) unless another matches.
			row.Value = string(calendar.AfterAnswers[0])
			for _, x := range calendar.AfterAnswers {
				if x == c.AfterAnswer() {
					row.Value = string(x)
				}
			}
			invite = append(invite, row)
		}
	}
	if group == nil {
		group = []PrefsRowState{}
	}
	out := PrefsSectionState{Kind: "account", AccountID: string(a.layout.AccountID), Title: title, Badge: badge,
		Saving: c.Saving(), Groups: []PrefsGroupState{{ID: "account", Title: title, Badge: badge, Enabled: true, Rows: group}}}
	if len(invite) > 0 {
		out.Groups = append(out.Groups, PrefsGroupState{ID: "invitations", Title: calendar.InvitationsGroup(tr),
			Enabled: true, Rows: invite})
	}
	return out, true
}

// ---------------------------------------------------------------------------
// The actions
// ---------------------------------------------------------------------------

// prefsAction runs a Preferences action; ok false when name is none.
// Every one but prefsEnter is false while the Preferences are closed.
func (b *Bridge) prefsAction(name string, a Args) (taken, ok bool) {
	switch name {
	case "prefsEnter":
		b.prefsEnter()
		b.tasksPrefsEnter()
		return true, true
	case "prefsLeave":
		b.prefsLeave()
		b.tasksPrefsLeave()
		return true, true
	case "prefsSet", "prefsActivate", "prefsReplacePassword":
	default:
		return false, false
	}
	if name != "prefsReplacePassword" && isTasksRow(a.Row) {
		taken = b.tasksPrefsRow(name, a)
		b.prefsOut.last = nil
		b.prefsChanged()
		return taken, true
	}
	s := b.prefs
	if s == nil {
		return false, true
	}
	switch name {
	case "prefsSet":
		taken = b.prefsSet(s, a)
		// Always published again, so that a control the change was
		// refused for (the last working day, a start after the end) shows
		// the stored value once more.
		b.prefsOut.last = nil
		b.prefsChanged()
	case "prefsActivate":
		taken = b.prefsActivate(s, a)
	case "prefsReplacePassword":
		sec := s.section(api.AccountID(a.AccountID))
		if sec == nil || !sec.ctl.IsCalDAV() || a.Password == "" {
			return false, true
		}
		sec.ctl.ReplacePassword(a.Password)
		taken = true
	}
	return taken, true
}

// prefsSet is a control's new value: Value for a popup (one of its
// options), On for a switch or a check box (Key the calendar or the day).
func (b *Bridge) prefsSet(s *prefsSession, a Args) bool {
	v := string(a.Value)
	if a.AccountID == "" {
		c := s.prefs
		pr := c.Preferences()
		switch a.Row {
		case "weekStart":
			for _, ch := range c.WeekStartChoices() {
				if string(ch.Value) == v {
					c.SetWeekStart(ch.Value)
					return true
				}
			}
		case "duration":
			for _, ch := range c.DurationChoices() {
				if itoa(ch.Value) == v {
					c.SetDefaultDuration(ch.Value)
					return true
				}
			}
		case "alert":
			for _, ch := range c.AlertChoices() {
				if itoa(ch.Value) == v {
					c.SetDefaultAlert(ch.Value)
					return true
				}
			}
		case "declined":
			c.SetShowDeclined(a.On)
			return true
		case "workDays":
			for _, ch := range c.WorkingDayChoices() {
				if ch.Value == a.Key {
					c.SetWorkingDay(a.Key, a.On)
					return true
				}
			}
		case "workStart":
			for _, ch := range c.WorkingTimeChoices(pr.WorkingHours.Start) {
				if ch.Value == v {
					c.SetWorkingStart(v)
					return true
				}
			}
		case "workEnd":
			for _, ch := range c.WorkingTimeChoices(pr.WorkingHours.End) {
				if ch.Value == v {
					c.SetWorkingEnd(v)
					return true
				}
			}
		}
		return false
	}
	sec := s.section(api.AccountID(a.AccountID))
	if sec == nil {
		return false
	}
	c := sec.ctl
	switch a.Row {
	case "mailAccount":
		if !c.IsCalDAV() {
			return false
		}
		if v == "" {
			c.SetMailAccount("")
			return true
		}
		for _, m := range c.MailAccounts() {
			if string(m.ID) == v {
				c.SetMailAccount(m.ID)
				return true
			}
		}
	case "sync":
		if !c.ShowsSyncSwitch() {
			return false
		}
		c.SetSync(a.On)
		return true
	case "calendar":
		for _, r := range c.Rows() {
			if r.RemoteID == a.Key && r.CanToggle() {
				c.SetEnabled(a.On, a.Key)
				return true
			}
		}
	case "defaultCalendar":
		for _, r := range c.DefaultChoices() {
			if r.RemoteID == v {
				c.SetDefaultCalendar(v)
				return true
			}
		}
	case "keep":
		for _, d := range c.KeepChoices() {
			if itoa(d) == v {
				c.SetKeepDays(d)
				return true
			}
		}
	case "card":
		c.SetInvitationCard(a.On)
		return true
	case "tentative":
		c.SetShowUnanswered(a.On)
		return true
	case "afterAnswer":
		for _, x := range calendar.AfterAnswers {
			if string(x) == v {
				c.SetAfterAnswer(x)
				return true
			}
		}
	}
	return false
}

// prefsActivate is a row's button: Add CalDAV Calendar… (no account),
// Replace Password… (the event "prefsPassword"), Forget, Sign In…,
// Remove Account (its question).
func (b *Bridge) prefsActivate(s *prefsSession, a Args) bool {
	if a.AccountID == "" {
		if a.Row == "addCalDAV" {
			b.openCalDAV()
			return true
		}
		return false
	}
	sec := s.section(api.AccountID(a.AccountID))
	if sec == nil {
		return false
	}
	c := sec.ctl
	tr := translator{b.host}
	switch a.Row {
	case "password":
		if !c.IsCalDAV() {
			return false
		}
		b.emit(eventPrefsPassword, passwordRequest{AccountID: a.AccountID, Title: calendar.ReplacePasswordTitle(tr),
			Body: calendar.PasswordNote(tr), Label: calendar.CalDAVField(calendar.CalDAVPassword, tr),
			Cancel: plainLabel(b.host.T("_Cancel")), Confirm: b.host.T("Replace")})
		return true
	case "certificate":
		if !c.CertificatePinned() {
			return false
		}
		c.ForgetCertificate()
		return true
	case "consent":
		if !c.IsGraph() {
			return false
		}
		c.SignIn()
		return true
	case "remove":
		if !c.IsCalDAV() {
			return false
		}
		c.Remove()
		return true
	}
	return false
}
