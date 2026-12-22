// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"
	"errors"
	"strconv"
	"time"
	"unicode"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/tasks"
)

// What the user does on the page (the GTK page's handlers, its sidebar's,
// its views' and calendar_keys.go), one action each, with its arguments
// as JSON. calendarbridge.h lists them for the QML side.

// Args are the arguments of every action; each reads its own.
type Args struct {
	// View is a view's nick ("day", "week", "month", "agenda").
	View string `json:"view"`
	// Dir is −1 or 1.
	Dir int `json:"dir"`
	// Date is a day, "2006-01-02", in the local zone.
	Date string `json:"date"`
	// Minute is a minute of Date's day (newEventAt "slot").
	Minute int `json:"minute"`
	// Origin is newEventAt's: "slot", "allDay" or "monthCell".
	Origin string `json:"origin"`
	// Key is an occurrence's key (calendar.OccurrenceKey).
	Key      string `json:"key"`
	Calendar string `json:"calendar"`
	Account  string `json:"account"`
	Visible  bool   `json:"visible"`
	Text     string `json:"text"`
	Delta    int    `json:"delta"`
	Height   int    `json:"height"`
	// ID and Choice answer a question (answerQuestion): a choice's id;
	// Answer is the same for the older "answer".
	ID     int    `json:"id"`
	Choice string `json:"choice"`
	Answer string `json:"answer"`
	// A key press (action "key"): Char the key's character, lower case,
	// or Special ("left", "right", "up", "down", "return", "delete",
	// "escape"); Ctrl and Shift its modifiers (a key with Alt or Super is
	// never the calendar's and is not sent); InText: the keyboard is in a
	// text field; PopoverOpen: the detail or another popup is open.
	Char        string `json:"char"`
	Special     string `json:"special"`
	Ctrl        bool   `json:"ctrl"`
	Shift       bool   `json:"shift"`
	InText      bool   `json:"inText"`
	PopoverOpen bool   `json:"popoverOpen"`

	// The detail's (detail.go): Response "accepted", "tentative" or
	// "declined", WithoutReply Decline Without Reply; URL a link of the
	// notes.
	Response     string `json:"response"`
	WithoutReply bool   `json:"withoutReply"`
	URL          string `json:"url"`

	// The editor's (editor.go). Hour with Minute is a time of day; On a
	// switch; Zone an IANA name; Repeat a Repeat choice's id; Frequency,
	// Interval and Days (day codes "MO" …) the Custom… popover's draft;
	// Minutes an alert (-1 None); Index an attendee's place; Name and
	// Address an attendee picked; Mode ("create", "link", "none"),
	// Provider and URL a video call; Path a file to attach, Attachment an
	// attachment's id.
	Hour       int      `json:"hour"`
	On         bool     `json:"on"`
	Zone       string   `json:"zone"`
	Repeat     string   `json:"repeat"`
	Frequency  string   `json:"frequency"`
	Interval   int      `json:"interval"`
	Days       []string `json:"days"`
	Minutes    int      `json:"minutes"`
	Index      int      `json:"index"`
	Name       string   `json:"name"`
	Address    string   `json:"address"`
	Mode       string   `json:"mode"`
	Provider   string   `json:"provider"`
	Path       string   `json:"path"`
	Attachment string   `json:"attachment"`

	// Preferences → Calendar's (prefs.go): AccountID the section ("" the
	// Display group and the buttons outside the accounts), Row a row's id,
	// Value a choice's value (Key a calendar's remote id or a day code, On
	// a switch or a check box), Password Replace Password…'s new one.
	// Checked is a question's check box as answered (answerQuestion).
	AccountID string      `json:"accountId"`
	Row       string      `json:"row"`
	Value     looseString `json:"value"`
	Checked   *bool       `json:"checked"`

	// The Add CalDAV sheet's (caldav.go): the fields (Name above), a
	// found calendar's Href. Password is never logged nor published.
	Server   string `json:"server"`
	Username string `json:"username"`
	Password string `json:"password"`
	Href     string `json:"href"`

	// The invitation cards' (invitation.go): Handle names a card; cardOpen
	// gives the message (AccountID above, MessageID), its Card as
	// message.get sent it and PartID; Start and End are Propose New
	// Time…'s ("2006-01-02T15:04", local); cardTarget's calendar is Value,
	// cardRespond's Response and WithoutReply above.
	Handle    string          `json:"handle"`
	MessageID string          `json:"messageId"`
	Card      json.RawMessage `json:"card"`
	PartID    string          `json:"partId"`
	Start     string          `json:"start"`
	End       string          `json:"end"`

	// The notifications' (alerts.go): alertActivated's Key (the
	// notification's), Action ("default", "join", "snooze") and Target
	// (the alert's notification's, as it was sent); the invitation
	// buttons' AccountID and MessageID above.
	Action string   `json:"action"`
	Target []string `json:"target"`

	// The tasks' (tasks.go): Scope a scope's key ("group:today",
	// "list:…"), Task a task's id, List a task list's id, Field the
	// editor's field to open at ("due").
	Scope string `json:"scope"`
	Task  string `json:"task"`
	List  string `json:"list"`
	Field string `json:"field"`
}

// looseString is a JSON string, number or boolean read as its text (a
// choice's value from QML may arrive as a number); null is "".
type looseString string

func (s *looseString) UnmarshalJSON(raw []byte) error {
	var text string
	if err := json.Unmarshal(raw, &text); err == nil {
		*s = looseString(text)
		return nil
	}
	var v any
	if err := json.Unmarshal(raw, &v); err != nil {
		return err
	}
	switch x := v.(type) {
	case nil:
		*s = ""
	case float64:
		*s = looseString(strconv.FormatFloat(x, 'f', -1, 64))
	case bool:
		*s = looseString(strconv.FormatBool(x))
	default:
		return errors.New("not a value")
	}
	return nil
}

// Action runs the action name with its arguments' JSON; true when it was
// one (for "key": when the key was the calendar's). Every action but
// enter, the answers, the notifications', the invitation cards', the
// Preferences' and the CalDAV sheet's waits for the first enter.
func (b *Bridge) Action(name string, raw []byte) bool {
	if name == "caldavMailAccount" {
		// {id} is an account's id here, not a question's number.
		return b.caldavMailAccount(raw)
	}
	var a Args
	if len(raw) > 0 {
		if err := json.Unmarshal(raw, &a); err != nil {
			return false
		}
	}
	switch name {
	case "enter":
		b.Enter()
		return true
	case "leave":
		b.Leave()
		return true
	case "answer":
		return b.AnswerQuestion(a.ID, a.Answer)
	case "answerQuestion":
		return b.answerQuestion(a.ID, a.Choice, a.Checked)
	case "tick":
		// The texts of the Preferences and of the sheet follow a new
		// language too; the rest of tick waits for the first enter.
		b.prefsChanged()
		b.caldavChanged()
		b.cardsChanged()
	}
	if taken, ok := b.notifAction(name, a); ok {
		return taken
	}
	if taken, ok := b.tasksAction(name, a); ok {
		return taken
	}
	if taken, ok := b.cardAction(name, a); ok {
		return taken
	}
	if taken, ok := b.prefsAction(name, a); ok {
		return taken
	}
	if taken, ok := b.caldavAction(name, a); ok {
		return taken
	}
	// The editor's, before the Calendar's view exists: the Board opens
	// New Event (Add to Calendar…) without entering the Calendar.
	if taken, ok := b.editorAction(name, a); ok {
		return taken
	}
	if b.ctl == nil {
		return false
	}
	c := b.ctl
	switch name {
	case "tick":
		// The now line, today and "synced … ago" move; the texts of the
		// detail and the editor follow a new language.
		b.changed()
		b.detailChanged()
		b.editorChanged()
		b.tasksTick(b.now())
		return true
	case "today", "previous", "next":
		if b.tasks.shown {
			// Not in the Tasks view (W1: no days to step through).
			return false
		}
	}
	switch name {
	case "today":
		c.Today()
	case "previous":
		c.Step(-1)
	case "next":
		c.Step(1)
	case "setView":
		if a.View == tasks.ViewNick {
			b.showTasks()
			return true
		}
		v, ok := calendar.ParseView(a.View)
		if !ok {
			return false
		}
		b.setCalendarView(v)
	case "goTo":
		day, ok := b.day(a.Date)
		if !ok {
			return false
		}
		c.GoTo(day)
	case "show":
		return b.show(a)
	case "stepMiniMonth":
		c.StepMiniMonth(a.Dir)
	case "setVisible":
		if a.Calendar == "" {
			return false
		}
		c.SetVisible(api.CalendarID(a.Calendar), a.Visible)
	case "search":
		if b.tasks.shown {
			b.setTaskSearch(a.Text)
			return true
		}
		c.SetSearch(a.Text)
	case "clearSearch":
		if b.tasks.shown {
			b.clearTaskSearch()
			return true
		}
		c.ClearSearch()
	case "showUnanswered":
		c.ShowUnanswered()
	case "clearFilter":
		c.ClearFilter()
	case "select":
		c.Select(a.Key)
	case "moveSelection":
		c.MoveSelection(a.Delta)
	case "open":
		return b.open(a.Key)
	case "newEvent":
		c.NewEvent()
	case "newEventAt":
		return b.newEventAt(a)
	case "loadMoreAgenda":
		c.LoadMoreAgenda()
	case "monthRowHeight":
		if a.Height < 0 || a.Height == b.monthRowHeight {
			return true
		}
		b.monthRowHeight = a.Height
		b.changed()
	case "signIn":
		c.SignIn(api.AccountID(a.Account))
	case "turnOnSync":
		c.TurnOnSync(api.AccountID(a.Account))
	case "dismissSyncOffer":
		c.DismissSyncOffer(api.AccountID(a.Account))
	case "key":
		p, ok := press(a)
		if !ok {
			return false
		}
		if taken, handled := b.tasksKey(p, a); handled {
			return taken
		}
		return c.HandleKey(p, a.InText, a.PopoverOpen)
	default:
		if taken, ok := b.detailAction(name, a); ok {
			return taken
		}
		return false
	}
	return true
}

// day parses a day of the local zone.
func (b *Bridge) day(s string) (time.Time, bool) {
	t, err := time.ParseInLocation(time.DateOnly, s, b.loc)
	return t, err == nil
}

// open is a click on a block, a bar, a pill or a row (calendarWeek.open,
// calendarMonth.open; a list row's activation): the occurrence selected
// and its detail opened; an invitation in no calendar has no event and is
// only selected. The occurrence is looked for among what the page shows.
func (b *Bridge) open(key string) bool {
	if key == "" {
		return false
	}
	c := b.ctl
	for _, list := range [][]api.Occurrence{c.ShownOccurrences(), c.Occurrences()} {
		for _, o := range list {
			if calendar.OccurrenceKey(o) != key {
				continue
			}
			if o.EventID == "" {
				c.Select(key)
			} else {
				c.OpenDetail(o)
			}
			return true
		}
	}
	return false
}

// newEventAt is a double click on empty time (origin "slot", at Minute of
// Date's day), on the all-day row ("allDay") or on a month cell
// ("monthCell").
func (b *Bridge) newEventAt(a Args) bool {
	day, ok := b.day(a.Date)
	if !ok {
		return false
	}
	switch a.Origin {
	case "slot":
		m := max(0, min(calendar.DayMinutes-1, a.Minute))
		at := time.Date(day.Year(), day.Month(), day.Day(), m/60, m%60, 0, 0, b.loc)
		b.ctl.NewEventAt(at, calendar.OriginSlot)
	case "allDay":
		b.ctl.NewEventAt(day, calendar.OriginAllDay)
	case "monthCell":
		b.ctl.NewEventAt(day, calendar.OriginMonthCell)
	default:
		return false
	}
	return true
}

// show is Show in Calendar (showInCalendar): Date (empty: today) in the
// Day view, the occurrence Key selected and its detail opened once the
// day has loaded; no Key shows the day alone.
func (b *Bridge) show(a Args) bool {
	day := b.now()
	if a.Date != "" {
		d, ok := b.day(a.Date)
		if !ok {
			return false
		}
		day = d
	}
	b.hideTasks()
	b.pendingDetail = a.Key
	b.ctl.Show(day, calendar.ViewDay, a.Key)
	b.openPendingDetail()
	return true
}

// press is a key as calendar.KeyFor reads it on Linux (calendarPress): Ctrl
// is Primary, Shift stands for the keys' Alt and Control.
func press(a Args) (calendar.Press, bool) {
	p := calendar.Press{Primary: a.Ctrl, Shift: a.Shift, ShiftModifier: true}
	switch a.Special {
	case "left":
		p.Special = calendar.SpecialLeft
	case "right":
		p.Special = calendar.SpecialRight
	case "up":
		p.Special = calendar.SpecialUp
	case "down":
		p.Special = calendar.SpecialDown
	case "return":
		p.Special = calendar.SpecialReturn
	case "delete":
		p.Special = calendar.SpecialDelete
	case "escape":
		p.Special = calendar.SpecialEscape
	case "space":
		p.Rune = ' '
	case "":
		r := []rune(a.Char)
		if len(r) != 1 {
			return calendar.Press{}, false
		}
		p.Rune = unicode.ToLower(r[0])
	default:
		return calendar.Press{}, false
	}
	return p, true
}
