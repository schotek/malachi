// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"math"
	"regexp"
	"strconv"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/accountservices"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendarctl"
	"github.com/schotek/malachi/ui/internal/calendardata"
	"github.com/schotek/malachi/ui/internal/crm"
	"github.com/schotek/malachi/ui/internal/jira"
	"github.com/schotek/malachi/ui/internal/signin"
	"github.com/schotek/malachi/ui/internal/tasks"
)

// The state the window draws, written after every change of the
// controller (calendarPage.apply and the views' update): the header, the
// content's page, the banner and the empty page, the sidebar, the grid of
// the Week or the Day, the Month, the Agenda and the search results, each
// from the calendar helpers the GTK widgets call. Only the view shown has
// its part (the GTK views build only while theirs shows); the others are
// null. calendarbridge.h documents every key for the QML side.

// The metrics of the GTK views in px (calendar_week.go, calendar_allday.go,
// calendar_month.go, calendar_agenda.go): what fits a block or a cell is
// decided with them here, and the window lays out with the same.
const (
	hourHeight      = 60
	axisWidth       = 60
	dayHeaderHeight = 40
	scrollAbove     = 10
	labelAbove      = 10
	titleLine       = 16
	smallLine       = 14
	allDayMaxLanes  = 5

	monthNumberLine   = 22
	monthPillHeight   = 17
	monthPillLine     = monthPillHeight + 1
	monthWeekWidth    = 28
	monthPopoverWidth = 240

	agendaPagingMargin = 200
)

// State is the whole state (the "state" event).
type State struct {
	Started   bool   `json:"started"`
	View      string `json:"view"`
	Page      string `json:"page"`
	Title     string `json:"title"`
	Subtitle  string `json:"subtitle"`
	Loading   bool   `json:"loading"`
	Idle      bool   `json:"idle"`
	Selection string `json:"selection"`
	Filter    string `json:"filter"`

	Search  SearchState `json:"search"`
	Banner  BannerState `json:"banner"`
	Empty   EmptyState  `json:"empty"`
	Status  StatusState `json:"status"`
	Texts   Texts       `json:"texts"`
	Views   []ViewEntry `json:"views"`
	Metrics Metrics     `json:"metrics"`

	Sidebar SidebarState `json:"sidebar"`
	Week    *GridState   `json:"week"`
	Day     *GridState   `json:"day"`
	Month   *MonthState  `json:"month"`
	Agenda  ListState    `json:"agenda"`
	Results ListState    `json:"results"`
}

// SearchState is the search field's.
type SearchState struct {
	Text    string `json:"text"`
	Active  bool   `json:"active"`
	Pending bool   `json:"pending"`
	Total   int    `json:"total"`
}

// BannerState is the banner over the content.
type BannerState struct {
	Shown bool   `json:"shown"`
	Text  string `json:"text"`
}

// EmptyState is the empty page.
type EmptyState struct {
	Shown  bool   `json:"shown"`
	Kind   string `json:"kind"`
	Title  string `json:"title"`
	Body   string `json:"body"`
	Button string `json:"button"`
	// Action is the button's: "turnOnSync" (for Account) or
	// "openPreferences"; "" without a button.
	Action  string `json:"action"`
	Account string `json:"account"`
}

// StatusState is the status bar's while the Calendar shows.
type StatusState struct {
	Line       string `json:"line"`
	Unanswered string `json:"unanswered"`
}

// Texts are the page's fixed texts.
type Texts struct {
	Today           string `json:"today"`
	Previous        string `json:"previous"`
	Next            string `json:"next"`
	NewEvent        string `json:"newEvent"`
	SearchEvents    string `json:"searchEvents"`
	AllDay          string `json:"allDay"`
	SignIn          string `json:"signIn"`
	TurnOn          string `json:"turnOn"`
	NotNow          string `json:"notNow"`
	OpenPreferences string `json:"openPreferences"`
}

// ViewEntry is a view of the switch.
type ViewEntry struct {
	Nick  string `json:"nick"`
	Title string `json:"title"`
}

// Metrics are the constants above, for the window.
type Metrics struct {
	HourHeight         int `json:"hourHeight"`
	AxisWidth          int `json:"axisWidth"`
	DayHeaderHeight    int `json:"dayHeaderHeight"`
	ScrollAbove        int `json:"scrollAbove"`
	LabelAbove         int `json:"labelAbove"`
	AllDayMaxLanes     int `json:"allDayMaxLanes"`
	MonthNumberLine    int `json:"monthNumberLine"`
	MonthPillHeight    int `json:"monthPillHeight"`
	MonthPillLine      int `json:"monthPillLine"`
	MonthWeekWidth     int `json:"monthWeekWidth"`
	MonthPopoverWidth  int `json:"monthPopoverWidth"`
	AgendaPagingMargin int `json:"agendaPagingMargin"`
}

// SidebarState is the sidebar (calendarctl.Sidebar).
type SidebarState struct {
	MiniMonth          MiniMonthState   `json:"miniMonth"`
	InvitationsTitle   string           `json:"invitationsTitle"`
	UnansweredTitle    string           `json:"unansweredTitle"`
	Unanswered         int              `json:"unanswered"`
	UnansweredLabel    string           `json:"unansweredLabel"`
	UnansweredSelected bool             `json:"unansweredSelected"`
	Accounts           []SidebarAccount `json:"accounts"`
	AddCalendar        string           `json:"addCalendar"`
	AddCalDAV          string           `json:"addCalDAV"`
	SyncMicrosoft      string           `json:"syncMicrosoft"`
}

// MiniMonthState is the sidebar's month.
type MiniMonthState struct {
	Title       string         `json:"title"`
	Headers     []string       `json:"headers"`
	Days        []MiniMonthDay `json:"days"`
	WeekNumbers []int          `json:"weekNumbers"`
}

// MiniMonthDay is a day of the mini month.
type MiniMonthDay struct {
	Date      string `json:"date"`
	Number    string `json:"number"`
	Label     string `json:"label"`
	InMonth   bool   `json:"inMonth"`
	Today     bool   `json:"today"`
	Weekend   bool   `json:"weekend"`
	Shown     bool   `json:"shown"`
	BandStart bool   `json:"bandStart"`
	BandEnd   bool   `json:"bandEnd"`
}

// SidebarAccount is an account of the sidebar.
type SidebarAccount struct {
	ID           string            `json:"id"`
	Name         string            `json:"name"`
	Badge        string            `json:"badge"`
	Source       string            `json:"source"`
	Calendars    []SidebarCalendar `json:"calendars"`
	StateLine    string            `json:"stateLine"`
	OffersSignIn bool              `json:"offersSignIn"`
	SyncOffer    string            `json:"syncOffer"`
}

// SidebarCalendar is a calendar row of the sidebar.
type SidebarCalendar struct {
	ID      string `json:"id"`
	Name    string `json:"name"`
	Color   string `json:"color"`
	Visible bool   `json:"visible"`
	Note    string `json:"note"`
	Tooltip string `json:"tooltip"`
}

// GridState is the Week's or the Day's time grid.
type GridState struct {
	Days   []GridDay   `json:"days"`
	Hours  []string    `json:"hours"`
	AllDay AllDayState `json:"allDay"`
	Blocks []Block     `json:"blocks"`
	Now    NowLine     `json:"now"`
	// ScrollMinute is where the grid scrolls to at its first show for
	// these days (calendar.ScrollMinute).
	ScrollMinute int `json:"scrollMinute"`
}

// GridDay is a column of the grid and its header.
type GridDay struct {
	Date    string `json:"date"`
	Weekday string `json:"weekday"`
	Number  string `json:"number"`
	Today   bool   `json:"today"`
	Weekend bool   `json:"weekend"`
}

// AllDayState is the all-day row.
type AllDayState struct {
	Caption string `json:"caption"`
	// Lanes are the rows drawn (at most allDayMaxLanes), TotalLanes all
	// of calendar.AllDayLanes'.
	Lanes      int      `json:"lanes"`
	TotalLanes int      `json:"totalLanes"`
	Bars       []AllDay `json:"bars"`
	// Tasks are the days' lines of tasks under the bars, one per day (a
	// day without tasks null); nil none (tasks.go).
	Tasks []*TaskLine `json:"tasks"`
}

// AllDay is a bar of the all-day row.
type AllDay struct {
	Item
	First           int  `json:"first"`
	Last            int  `json:"last"`
	Lane            int  `json:"lane"`
	ContinuesBefore bool `json:"continuesBefore"`
	ContinuesAfter  bool `json:"continuesAfter"`
}

// Item is what every drawn occurrence has.
type Item struct {
	Key   string `json:"key"`
	Title string `json:"title"`
	// State is "normal", "tentative", "unanswered", "declined" or
	// "cancelled" (calendar.BlockState).
	State string `json:"state"`
	// Color is the calendar's "#rrggbb"; "" for the accent (an invitation
	// in no calendar, in a list).
	Color string `json:"color"`
	// Label is the accessible name and tooltip (calendar.BlockLabel).
	Label    string `json:"label"`
	Selected bool   `json:"selected"`
	// CanOpen: a click opens the detail; an invitation in no calendar is
	// only selected.
	CanOpen bool `json:"canOpen"`
}

// Block is a block of the time grid.
type Block struct {
	Item
	Day             int    `json:"day"`
	Top             int    `json:"top"`
	Bottom          int    `json:"bottom"`
	Column          int    `json:"column"`
	Columns         int    `json:"columns"`
	ContinuesBefore bool   `json:"continuesBefore"`
	ContinuesAfter  bool   `json:"continuesAfter"`
	Time            string `json:"time"`
	Place           string `json:"place"`
	Recurring       bool   `json:"recurring"`
	VideoCall       bool   `json:"videoCall"`
	Attendees       int    `json:"attendees"`
	ShowTime        bool   `json:"showTime"`
	ShowPlace       bool   `json:"showPlace"`
	ShowSymbols     bool   `json:"showSymbols"`
}

// NowLine is the red line of now.
type NowLine struct {
	Shown  bool `json:"shown"`
	Day    int  `json:"day"`
	Minute int  `json:"minute"`
}

// MonthState is the Month.
type MonthState struct {
	Title     string     `json:"title"`
	Headers   []string   `json:"headers"`
	RowHeight int        `json:"rowHeight"`
	Rows      []MonthRow `json:"rows"`
}

// MonthRow is a week row of the Month.
type MonthRow struct {
	Week      int         `json:"week"`
	WeekLabel string      `json:"weekLabel"`
	Lanes     int         `json:"lanes"`
	Capacity  int         `json:"capacity"`
	Filled    bool        `json:"filled"`
	Cells     []MonthCell `json:"cells"`
	Bars      []MonthBar  `json:"bars"`
}

// MonthCell is a day of the Month.
type MonthCell struct {
	Date     string      `json:"date"`
	Number   string      `json:"number"`
	Label    string      `json:"label"`
	Heading  string      `json:"heading"`
	Today    bool        `json:"today"`
	InMonth  bool        `json:"inMonth"`
	Weekend  bool        `json:"weekend"`
	Pills    []MonthPill `json:"pills"`
	More     int         `json:"more"`
	MoreText string      `json:"moreText"`
	All      []MonthPill `json:"all"`
	// Task is the day's line of tasks under its pills (nil none).
	Task *TaskLine `json:"task"`
}

// MonthBar is a bar across days of a week row.
type MonthBar struct {
	Item
	StartCol        int  `json:"startCol"`
	EndCol          int  `json:"endCol"`
	Lane            int  `json:"lane"`
	ContinuesBefore bool `json:"continuesBefore"`
	ContinuesAfter  bool `json:"continuesAfter"`
	Visible         bool `json:"visible"`
}

// MonthPill is a line of a cell.
type MonthPill struct {
	Item
	Time   string `json:"time"`
	AllDay bool   `json:"allDay"`
	Filled bool   `json:"filled"`
}

// ListState is the Agenda's or the results' list.
type ListState struct {
	Heading   string      `json:"heading"`
	Empty     string      `json:"empty"`
	ShowEmpty bool        `json:"showEmpty"`
	Paging    bool        `json:"paging"`
	Entries   []ListEntry `json:"entries"`
}

// ListEntry is a day's heading (Heading set, nothing else) or an
// occurrence's row.
type ListEntry struct {
	Heading string `json:"heading,omitempty"`
	*ListItem
}

// ListItem is an occurrence's row of a list.
type ListItem struct {
	Item
	Time        string `json:"time"`
	Place       string `json:"place"`
	Badge       string `json:"badge"`
	BadgeFilled bool   `json:"badgeFilled"`
}

// State is the state now. Before the first enter only started (false).
func (b *Bridge) State() State {
	if b.ctl == nil || !b.started {
		return State{}
	}
	c := b.ctl
	env := b.env()
	tr := env.Tr
	now := b.now()
	colors := b.colors()

	s := State{
		Started: true, View: c.View().Nick(), Page: b.page(), Title: c.Title(), Subtitle: c.Subtitle(),
		Loading: c.Loading(), Idle: c.Idle(), Selection: c.Selection(), Filter: filterName(c.Filter()),
		Search: SearchState{Text: c.SearchText(), Active: c.Searching(), Pending: c.SearchPending(), Total: c.SearchTotal()},
		Status: StatusState{Line: c.StatusLine(), Unanswered: c.UnansweredLine()},
		Texts: Texts{Today: calendar.Today(tr), Previous: calendar.Previous(tr), Next: calendar.Next(tr),
			NewEvent: calendar.NewEvent(tr), SearchEvents: calendar.SearchEvents(tr), AllDay: calendar.AllDay(tr),
			SignIn: calendar.SignIn(tr), TurnOn: accountservices.TurnOn(tr), NotNow: accountservices.NotNow(tr),
			OpenPreferences: calendar.OpenPreferences(tr)},
		Metrics: Metrics{HourHeight: hourHeight, AxisWidth: axisWidth, DayHeaderHeight: dayHeaderHeight,
			ScrollAbove: scrollAbove, LabelAbove: labelAbove, AllDayMaxLanes: allDayMaxLanes,
			MonthNumberLine: monthNumberLine, MonthPillHeight: monthPillHeight, MonthPillLine: monthPillLine,
			MonthWeekWidth: monthWeekWidth, MonthPopoverWidth: monthPopoverWidth, AgendaPagingMargin: agendaPagingMargin},
	}
	for _, v := range calendar.Views {
		s.Views = append(s.Views, ViewEntry{Nick: v.Nick(), Title: calendar.ViewTitle(v, tr)})
	}
	// The Tasks view is not one of the calendar's views in the window: the
	// window's bar shows it beside Calendar (Main.qml).
	if b.tasks.shown {
		// The Tasks view: its own list, heading and search; the
		// calendar's sidebar stays.
		tc := b.ensureTasks()
		// The bar as the Board's: the view's name, under it the
		// scope and its open tasks ("Today · 4 tasks").
		s.View, s.Page, s.Title = tasks.ViewNick, tasks.ViewNick, tasks.ViewTitle(tr)
		s.Subtitle = tc.Title() + " · " + tasks.TaskCount(b.openTasksShown(), tr)
		s.Loading, s.Selection, s.Filter = false, "", filterName(calendarctl.FilterNone)
		s.Search = SearchState{Text: b.tasks.search, Active: b.tasks.search != "", Pending: b.tasks.search != "" && !b.tasks.hasFound,
			Total: len(b.tasks.found)}
		s.Banner = b.banner()
		s.Sidebar = b.sidebar(colors)
		s.Agenda, s.Results = ListState{Entries: []ListEntry{}}, ListState{Entries: []ListEntry{}}
		return s
	}
	s.Banner = b.banner()
	s.Empty = b.empty()
	s.Sidebar = b.sidebar(colors)
	switch c.View() {
	case calendar.ViewWeek:
		s.Week = b.grid(false, colors, now)
	case calendar.ViewDay:
		s.Day = b.grid(true, colors, now)
	case calendar.ViewMonth:
		s.Month = b.month(colors, now)
	}
	s.Agenda, s.Results = b.lists(colors, now)
	return s
}

// page is the content's page (calendarPage.page): the empty state, the
// search results, the Agenda (also the Unanswered filter), else the view.
func (b *Bridge) page() string {
	c := b.ctl
	switch {
	case b.emptyShown():
		return "empty"
	case c.Searching():
		return "search"
	case c.Filter() != calendarctl.FilterNone:
		return calendar.ViewAgenda.Nick()
	}
	return c.View().Nick()
}

func (b *Bridge) emptyShown() bool {
	_, ok := b.ctl.EmptyKind()
	return ok
}

func filterName(f calendarctl.Filter) string {
	if f == calendarctl.FilterUnanswered {
		return "unanswered"
	}
	return "none"
}

// banner is shown while calendars the page has cannot be reached
// (applyBanner).
func (b *Bridge) banner() BannerState {
	s := b.ctl.Snapshot()
	offline := len(s.CalendarAccounts) > 0 &&
		(s.Phase == calendardata.PhaseFailed || s.Phase == calendardata.PhaseUnavailable)
	if !offline {
		return BannerState{}
	}
	return BannerState{Shown: true, Text: calendar.OfflineLine(translator{b.host})}
}

// empty is the empty page (apply, applyEmptySyncOffer): its button turns
// sync on for the one account offered, else opens Preferences.
func (b *Bridge) empty() EmptyState {
	kind, ok := b.ctl.EmptyKind()
	if !ok {
		return EmptyState{}
	}
	tr := translator{b.host}
	e := EmptyState{Shown: true, Kind: emptyKindName(kind), Title: calendar.EmptyTitle(kind, tr),
		Body: calendar.EmptyBody(kind, tr)}
	if kind != calendar.EmptySyncOff && kind != calendar.EmptyNoAccounts {
		return e
	}
	if id, ok := b.ctl.EmptySyncOffer(); ok {
		e.Button, e.Action, e.Account = accountservices.TurnOn(tr), "turnOnSync", string(id)
		return e
	}
	e.Button, e.Action = calendar.OpenPreferences(tr), "openPreferences"
	return e
}

func emptyKindName(k calendar.EmptyKind) string {
	switch k {
	case calendar.EmptySyncOff:
		return "syncOff"
	case calendar.EmptyLoading:
		return "loading"
	case calendar.EmptyNoBackend:
		return "noBackend"
	}
	return "noAccounts"
}

// ---------------------------------------------------------------------------
// Colours
// ---------------------------------------------------------------------------

// calendarPalette is the fallback colour of calendar i (style.CalendarPalette).
var calendarPalette = []string{
	"#3584e4", "#2ec27e", "#e5a50a", "#e66100", "#c01c28", "#813d9c", "#865e3c", "#1c71d8",
	"#26a269", "#f5c211", "#ed333b", "#9141ac",
}

// colorPattern is the only colour taken from the daemon (style
// calendarColorPattern).
var colorPattern = regexp.MustCompile(`^#[0-9a-fA-F]{6}$`)

// calendarColor is calendar i's colour (style.CalendarColor): c in lower
// case when it is "#rrggbb", else the palette's.
func calendarColor(c string, i int) string {
	if colorPattern.MatchString(c) {
		return strings.ToLower(c)
	}
	return calendarPalette[max(0, i)%len(calendarPalette)]
}

// colorTable is each calendar's colour by its index in calendar.list,
// disabled ones included (applyColors, colorClass).
type colorTable struct {
	index  map[api.CalendarID]int
	colors []string
}

func (b *Bridge) colors() colorTable { return colorsOf(b.Source().Snapshot().CalendarAccounts) }

// colorsOf is the colour table of the calendars of accounts (the board's
// Today strip, todayCalendarColors, takes it too).
func colorsOf(accounts []api.CalendarAccount) colorTable {
	t := colorTable{index: map[api.CalendarID]int{}}
	for _, a := range accounts {
		for _, k := range a.Calendars {
			if _, ok := t.index[k.ID]; ok {
				continue
			}
			t.index[k.ID] = len(t.colors)
			t.colors = append(t.colors, calendarColor(k.Color, len(t.colors)))
		}
	}
	return t
}

// of is calendar id's colour; an unknown calendar has the first
// calendar's, as its class is the first one's.
func (t colorTable) of(id api.CalendarID) string {
	i := t.index[id]
	if i < len(t.colors) {
		return t.colors[i]
	}
	return calendarPalette[0]
}

// ---------------------------------------------------------------------------
// Items
// ---------------------------------------------------------------------------

func stateName(s calendar.BlockState) string {
	switch s {
	case calendar.BlockTentative:
		return "tentative"
	case calendar.BlockUnanswered:
		return "unanswered"
	case calendar.BlockDeclined:
		return "declined"
	case calendar.BlockCancelled:
		return "cancelled"
	}
	return "normal"
}

// item is what every drawn occurrence has; title as the view writes it.
func (b *Bridge) item(o api.Occurrence, title string, state calendar.BlockState, colors colorTable, env calendar.Env) Item {
	key := calendar.OccurrenceKey(o)
	return Item{Key: key, Title: title, State: stateName(state), Color: colors.of(o.CalendarID),
		Label: calendar.BlockLabel(o, env), Selected: key != "" && key == b.ctl.Selection(), CanOpen: o.EventID != ""}
}

// cleanTitle is a title for a pill or a list row: cleaned, Untitled when
// empty (calendarTitle, calendarMonth.titleOf).
func cleanTitle(s string, tr calendar.Translator) string {
	if s = board.CleanLine(s, api.MaxEventTitleBytes); s == "" {
		return calendar.Untitled(tr)
	}
	return s
}

func dateText(t time.Time) string { return t.Format(time.DateOnly) }

func weekend(d time.Time) bool { return d.Weekday() == time.Saturday || d.Weekday() == time.Sunday }

// ---------------------------------------------------------------------------
// The sidebar
// ---------------------------------------------------------------------------

func (b *Bridge) sidebar(colors colorTable) SidebarState {
	env := b.env()
	tr := env.Tr
	sb := b.ctl.Sidebar()
	m := sb.MiniMonth
	mini := MiniMonthState{Title: m.Title, Headers: m.Headers, WeekNumbers: m.WeekNumbers[:]}
	for _, d := range m.Days {
		mini.Days = append(mini.Days, MiniMonthDay{Date: dateText(d.Date), Number: d.Number,
			Label: calendar.LongDateText(d.Date, env), InMonth: d.InMonth, Today: d.Today, Weekend: d.Weekend,
			Shown: d.Shown, BandStart: d.BandStart, BandEnd: d.BandEnd})
	}
	label := sb.UnansweredTitle
	if sb.Unanswered > 0 {
		label = calendar.Dot(label, strconv.Itoa(sb.Unanswered), tr)
	}
	out := SidebarState{MiniMonth: mini, InvitationsTitle: sb.InvitationsTitle, UnansweredTitle: sb.UnansweredTitle,
		Unanswered: sb.Unanswered, UnansweredLabel: label,
		UnansweredSelected: b.ctl.Filter() == calendarctl.FilterUnanswered, Accounts: []SidebarAccount{},
		AddCalendar: sb.AddCalendar, AddCalDAV: sb.AddCalDAV, SyncMicrosoft: sb.SyncMicrosoft}
	for _, a := range sb.Accounts {
		acc := SidebarAccount{ID: string(a.AccountID), Name: a.Name, Badge: accountBadge(a), Source: string(a.Source),
			Calendars: []SidebarCalendar{}, StateLine: a.StateLine, OffersSignIn: a.OffersSignIn, SyncOffer: a.SyncOffer}
		for _, k := range a.Calendars {
			tip := k.Name
			if k.Note != "" {
				tip = calendar.Dot(k.Name, k.Note, tr)
			}
			acc.Calendars = append(acc.Calendars, SidebarCalendar{ID: string(k.ID), Name: k.Name,
				Color: colors.of(k.ID), Visible: k.Visible, Note: k.Note, Tooltip: tip})
		}
		out.Accounts = append(out.Accounts, acc)
	}
	return out
}

// accountBadge is the capsule after an account's heading
// (calendarAccountBadge, accountHeaderBadge): CALDAV for a CalDAV account,
// else the mail account's kind, else the calendar source's provider.
// Protocol and product names, never translated.
func accountBadge(a calendarctl.SidebarAccount) string {
	switch {
	case a.Source == api.CalendarSourceCalDAV:
		return "CALDAV"
	case a.Account != nil:
		switch {
		case jira.IsJira(a.Account.Config):
			return jira.KindBadge
		case a.Account.Config.Protocol() == api.AccountEway:
			return crm.KindBadge
		}
		switch signin.Provider(a.Account.Config) {
		case signin.ProviderGoogle:
			return "GOOGLE"
		case signin.ProviderMicrosoft365:
			return "M365"
		}
		return "IMAP"
	case a.Source == api.CalendarSourceGraph:
		return "M365"
	case a.Source == api.CalendarSourceGoogle:
		return "GOOGLE"
	}
	return ""
}

// ---------------------------------------------------------------------------
// The Week and the Day
// ---------------------------------------------------------------------------

// grid is the Week's (day false) or the Day's time grid
// (calendarWeek.update, build, makeBlock; calendarAllDay.set).
func (b *Bridge) grid(day bool, colors colorTable, now time.Time) *GridState {
	c := b.ctl
	env := b.env()
	tr := env.Tr
	loc := b.loc
	days := c.Range().Days()
	occ := c.Occurrences()
	declined := c.ShowDeclined()
	today := calendar.StartOfDay(now, loc)

	g := &GridState{Days: []GridDay{}, Hours: []string{}, Blocks: []Block{},
		ScrollMinute: calendar.ScrollMinute(c.Snapshot().Preferences.WorkingHours)}
	for _, d := range days {
		g.Days = append(g.Days, GridDay{Date: dateText(d), Weekday: calendar.ShortWeekdayText(d, env),
			Number: calendar.DayText(d, env), Today: d.Equal(today), Weekend: weekend(d)})
	}
	first := today
	if len(days) > 0 {
		first = days[0]
	}
	for h := 1; h < 24; h++ {
		g.Hours = append(g.Hours, calendar.TimeText(time.Date(first.Year(), first.Month(), first.Day(), h, 0, 0, 0, loc), env))
	}

	bars, lanes := calendar.AllDayLanes(occ, days, loc, declined)
	g.AllDay = AllDayState{Caption: calendar.AllDay(tr), Lanes: min(lanes, allDayMaxLanes), TotalLanes: lanes, Bars: []AllDay{},
		Tasks: b.weekTaskLines(days)}
	for _, bar := range bars {
		// Bars in further lanes are not drawn; the Agenda and the Month
		// list them.
		if bar.Lane >= allDayMaxLanes {
			continue
		}
		o := bar.Occurrence
		g.AllDay.Bars = append(g.AllDay.Bars, AllDay{Item: b.item(o, calendar.BlockTitle(o, tr), bar.State, colors, env),
			First: bar.First, Last: bar.Last, Lane: bar.Lane,
			ContinuesBefore: bar.ContinuesBefore, ContinuesAfter: bar.ContinuesAfter})
	}

	for i, d := range days {
		for _, blk := range calendar.LayoutDay(occ, d, loc, declined) {
			g.Blocks = append(g.Blocks, b.block(blk, i, day, colors, env))
		}
	}
	if len(days) > 0 {
		r := calendar.Range{From: days[0], To: calendar.AddDays(days[len(days)-1], 1)}
		if d, minute, ok := calendar.NowLine(now, r, loc); ok {
			g.Now = NowLine{Shown: true, Day: d, Minute: minute}
		}
	}
	return g
}

// block is a block of the grid with what fits its height
// (calendarWeek.makeBlock): the title always, then the time, in the Day
// view the place, then the symbols (recurring, in the Day view the video
// call, the attendees), each while a line fits.
func (b *Bridge) block(blk calendar.Block, column int, day bool, colors colorTable, env calendar.Env) Block {
	o := blk.Occurrence
	out := Block{Item: b.item(o, calendar.BlockTitle(o, env.Tr), blk.State, colors, env), Day: column,
		Top: blk.Top, Bottom: blk.Bottom, Column: blk.Column, Columns: max(1, blk.Columns),
		ContinuesBefore: blk.ContinuesBefore, ContinuesAfter: blk.ContinuesAfter,
		Time: calendar.TimeRangeText(blk.Start, blk.End, env), Recurring: o.Recurring,
		VideoCall: day && o.VideoCall, Attendees: o.AttendeeCount}
	if day {
		out.Place = calendar.BlockPlace(o)
	}
	room := (blk.Bottom-blk.Top)*hourHeight/60 - 2 - 2
	used := titleLine
	fits := func() bool {
		if used+smallLine > room {
			return false
		}
		used += smallLine
		return true
	}
	out.ShowTime = fits()
	out.ShowPlace = out.Place != "" && fits()
	out.ShowSymbols = (out.Recurring || out.VideoCall || out.Attendees > 0) && fits()
	return out
}

// ---------------------------------------------------------------------------
// The Month
// ---------------------------------------------------------------------------

// month is the Month (calendarMonth.update, rebuild, build, refill,
// fill): the pills a cell holds come from the row's height the window
// reported (monthRowHeight); until it has, the rows are not filled.
func (b *Bridge) month(colors colorTable, now time.Time) *MonthState {
	c := b.ctl
	env := b.env()
	tr := env.Tr
	loc := b.loc
	weekStart := c.WeekStart()
	grid := calendar.MonthCells(c.Anchor(), weekStart, now, loc)
	occ := c.Occurrences()
	declined := c.ShowDeclined()
	height := b.monthRowHeight
	var byDay map[api.Date][]api.Task
	if len(grid.Cells) > 0 {
		byDay = b.rangeTaskDays(grid.Cells[0].Day, calendar.AddDays(grid.Cells[len(grid.Cells)-1].Day, 1))
	}

	m := &MonthState{Title: calendar.MonthYearText(grid.Month, env), Headers: calendar.WeekdayHeaders(weekStart, env),
		RowHeight: height, Rows: []MonthRow{}}
	for r := range 6 {
		n := grid.WeekNumbers[r]
		var days [7]time.Time
		row := MonthRow{Week: n, WeekLabel: calendar.WeekLabel(n, tr), Cells: []MonthCell{}, Bars: []MonthBar{}}
		for col := range 7 {
			days[col] = grid.Cells[r*7+col].Day
		}
		spans := calendar.MonthLanes(occ, days, loc, declined)
		row.Lanes = calendar.LaneCount(spans)
		for _, s := range spans {
			title := s.Title
			if title == "" {
				title = calendar.Untitled(tr)
			}
			row.Bars = append(row.Bars, MonthBar{Item: b.item(s.Occurrence, title, s.State, colors, env),
				StartCol: s.StartCol, EndCol: s.EndCol, Lane: s.Lane,
				ContinuesBefore: s.ContinuesBefore, ContinuesAfter: s.ContinuesAfter,
				// A lane the row has no room for is not drawn.
				Visible: height <= 0 || monthNumberLine+(s.Lane+1)*monthPillLine <= height})
		}
		row.Filled = height > 0
		var lines [7]*TaskLine
		withTasks := false
		for col := range 7 {
			if c, ok := tasks.MonthCell(byDay[calendar.DateOf(days[col], loc)], b.taskSnapshotLists(), now, b.taskEnv()); ok {
				lines[col], withTasks = b.taskLine(c), true
			}
		}
		if row.Filled {
			row.Capacity = calendar.CellCapacity(float64(height-monthNumberLine), monthPillLine, row.Lanes, monthPillLine)
			if withTasks {
				// The line of tasks takes a pill's place.
				row.Capacity = max(0, row.Capacity-1)
			}
		}
		for col := range 7 {
			cell := grid.Cells[r*7+col]
			mc := MonthCell{Date: dateText(cell.Day), Number: calendar.DayText(cell.Day, env),
				Label: calendar.LongDateText(cell.Day, env), Heading: calendar.WeekdayDateText(cell.Day, env),
				Today: cell.Today, InMonth: cell.InMonth, Weekend: cell.Weekend, Pills: []MonthPill{}, All: []MonthPill{},
				Task: lines[col]}
			if row.Filled {
				shown, more := calendar.CellItems(occ, cell.Day, row.Capacity, loc, declined)
				for _, p := range shown {
					mc.Pills = append(mc.Pills, b.pill(p, colors, env))
				}
				if more > 0 {
					mc.More, mc.MoreText = more, calendar.More(more, tr)
					all, _ := calendar.CellItems(occ, cell.Day, math.MaxInt, loc, declined)
					for _, p := range all {
						mc.All = append(mc.All, b.pill(p, colors, env))
					}
				}
			}
			row.Cells = append(row.Cells, mc)
		}
		m.Rows = append(m.Rows, row)
	}
	return m
}

// pill is a line of a cell (calendarMonth.pillButton): the time unless
// the occurrence is all day or began an earlier day; an all-day or
// unanswered one filled with the colour.
func (b *Bridge) pill(p calendar.Pill, colors colorTable, env calendar.Env) MonthPill {
	o := p.Occurrence
	out := MonthPill{Item: b.item(o, cleanTitle(o.Title, env.Tr), p.State, colors, env), AllDay: o.AllDay,
		Filled: o.AllDay || p.State == calendar.BlockUnanswered}
	if !o.AllDay && !p.ContinuesBefore {
		out.Time = calendar.TimeText(p.Start, env)
	}
	return out
}

// ---------------------------------------------------------------------------
// The Agenda and the results
// ---------------------------------------------------------------------------

// lists are the Agenda (also the Unanswered filter) and the search
// results (calendarAgenda.update).
func (b *Bridge) lists(colors colorTable, now time.Time) (ListState, ListState) {
	c := b.ctl
	env := b.env()

	agenda := ListState{Entries: []ListEntry{}}
	if days, ok := c.Agenda(); ok {
		for _, d := range days {
			agenda.Entries = append(agenda.Entries, ListEntry{Heading: d.Heading})
			for _, it := range d.Items {
				agenda.Entries = append(agenda.Entries, ListEntry{ListItem: b.listItem(it, calendar.ItemTime(it, env),
					board.CleanLine(it.Occurrence.Location, api.MaxEventLocationBytes), colors, env)})
			}
		}
	}
	shown := !c.Searching()
	agenda.Paging = c.View() == calendar.ViewAgenda && c.Filter() == calendarctl.FilterNone && shown
	if shown {
		agenda.Heading, agenda.Empty = c.ListHeading(), c.EmptyListText()
	}
	agenda.ShowEmpty = agenda.Empty != "" && !c.Loading()

	results := ListState{Entries: []ListEntry{}}
	found, has := c.SearchResults()
	if has {
		results.Heading, results.Empty = c.ListHeading(), c.EmptyListText()
		names := c.Snapshot().CalendarName
		for _, o := range found {
			s, e, ok := calendar.Span(o, b.loc)
			if !ok {
				continue
			}
			// No day headings: the day before each row's time, the
			// calendar after its place (resultEntries).
			it := calendar.AgendaItem{Occurrence: o, Start: s, End: e, DayOf: 1, Days: 1, State: calendar.StateOf(o)}
			day := calendar.DayHeading(calendar.StartOfDay(s, b.loc), now, env)
			place := board.CleanLine(o.Location, api.MaxEventLocationBytes)
			if o.CalendarID != "" {
				if name := board.CleanLine(names(o.CalendarID), api.MaxEventLocationBytes); name != "" {
					if place == "" {
						place = name
					} else {
						place = calendar.Dot(place, name, env.Tr)
					}
				}
			}
			results.Entries = append(results.Entries, ListEntry{ListItem: b.listItem(it,
				calendar.Dot(day, calendar.ItemTime(it, env), env.Tr), place, colors, env)})
		}
	}
	results.ShowEmpty = results.Empty != "" && !c.Loading()
	return agenda, results
}

// listItem is an occurrence's row (calendarList.itemRow): the capsule is
// the answer (unanswered, tentative, declined), Cancelled, or "Day 2 of
// 3" of a longer one; an unanswered one's is filled with the colour. An
// occurrence in no calendar has the accent ("" colour).
func (b *Bridge) listItem(it calendar.AgendaItem, when, place string, colors colorTable, env calendar.Env) *ListItem {
	o := it.Occurrence
	tr := env.Tr
	out := &ListItem{Item: b.item(o, cleanTitle(o.Title, tr), it.State, colors, env), Time: when, Place: place}
	if o.CalendarID == "" {
		out.Color = ""
	}
	switch it.State {
	case calendar.BlockUnanswered, calendar.BlockTentative, calendar.BlockDeclined:
		out.Badge = calendar.ResponseLabel(o.MyResponse, tr)
	case calendar.BlockCancelled:
		out.Badge = calendar.BlockStateText(calendar.BlockCancelled, tr)
	}
	if out.Badge == "" && it.Days > 1 {
		out.Badge = calendar.DayOfText(it.DayOf, it.Days, tr)
	}
	out.BadgeFilled = out.Badge != "" && it.State == calendar.BlockUnanswered
	return out
}
