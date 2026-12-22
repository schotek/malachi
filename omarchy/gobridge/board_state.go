// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"strconv"

	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/tasks"
	"github.com/schotek/malachi/ui/internal/toolbar"
)

// The board's two states, written after every change of the controller
// from its view model (board.View) with what the GTK page's widgets take
// of it: the header, the page shown (renderStack), the List's navigation
// column and case list (board_list.go), the Columns (board_columns.go),
// the Today page with its calendar (board_today.go,
// board_today_calendar.go), and apart from them the selected case's
// detail (board_detail.go) with its conversation as text cards or as a
// chat (board_conversation.go, board_conversation_chat.go). Every string is plain text, already
// translated; text the assistant wrote carries its mark in front
// (board.AssistantMark), as the GTK widgets put it there. boardbridge.h
// documents every key for the QML side.

// BoardState is the whole page but the detail (the "board.state" event).
type BoardState struct {
	Started bool `json:"started"`
	// Phase is how far the source's data is: "loading", "preparing",
	// "ready", "unavailable", "failed", "unsupported", "off".
	Phase string `json:"phase"`
	// Page is what the page's stack shows: "empty", "list", "columns" or
	// "today" (renderStack).
	Page   string            `json:"page"`
	Style  string            `json:"style"`
	Styles []BoardStyleEntry `json:"styles"`
	// Filter is the list's filter's nick (boardFilterNick); Account the
	// account filter ("" every account).
	Filter  string `json:"filter"`
	Account string `json:"account"`
	// Triage is the header's Triage control (board_assistant.go).
	Triage    BoardTriageControl `json:"triage"`
	Selection string             `json:"selection"`
	// RevealsWhy: the detail's "Why is this here?" box is open.
	RevealsWhy bool `json:"revealsWhy"`
	// InlineDetail: the List has its detail beside it (not narrow);
	// ShowsPanel the controller's (a selection outside the List's own
	// column); PanelOpen: the sliding panel of Columns and Today is in
	// (boardPanelShown).
	InlineDetail bool `json:"inlineDetail"`
	ShowsPanel   bool `json:"showsPanel"`
	PanelOpen    bool `json:"panelOpen"`

	Title        string `json:"title"`
	Subtitle     string `json:"subtitle"`
	AccountTitle string `json:"accountTitle"`
	// Empty is the empty board's page (vm.IsEmpty, page "empty").
	Empty BoardEmpty `json:"empty"`
	// Notice is the banner above the cases while they are partial or old,
	// "" none (shown only when the board is not empty).
	Notice string `json:"notice"`
	// StatusLine is who sorted the board (vm.StatusLine); the GTK window's
	// status bar keeps its sync line in the Board, so the window may leave
	// it out.
	StatusLine string     `json:"statusLine"`
	Texts      BoardTexts `json:"texts"`

	Nav      []BoardNavItem     `json:"nav"`
	Accounts []BoardAccountItem `json:"accounts"`
	// Sections are the List's; SectionsEmpty the List's empty text.
	Sections      []BoardSection `json:"sections"`
	SectionsEmpty string         `json:"sectionsEmpty"`
	Columns       []BoardColumn  `json:"columns"`
	Today         BoardToday     `json:"today"`
}

// BoardStyleEntry is a style of the switch.
type BoardStyleEntry struct {
	Nick  string `json:"nick"`
	Title string `json:"title"`
}

// BoardEmpty is the status page of an empty board.
type BoardEmpty struct {
	Title string `json:"title"`
	Body  string `json:"body"`
}

// BoardTexts are the page's fixed texts.
type BoardTexts struct {
	// Board is the mode's name and the navigation column's caption.
	Board string `json:"board"`
	// Accounts heads the accounts of the navigation column and the
	// account picker.
	Accounts string `json:"accounts"`
	// Close is the panel's close button (its mnemonic stripped).
	Close string `json:"close"`
	// FromAssistant heads the commitments ("✦ From the Assistant").
	FromAssistant string `json:"fromAssistant"`
	// Deadlines heads the Today page's deadlines.
	Deadlines string `json:"deadlines"`
	// MarkPromiseDone is a promise's tick (its tooltip).
	MarkPromiseDone string `json:"markPromiseDone"`
	// AddToCalendar, InCalendar and ShowInCalendar are a deadline's of
	// the Today page (board_deadline.go dueRow).
	AddToCalendar  string `json:"addToCalendar"`
	InCalendar     string `json:"inCalendar"`
	ShowInCalendar string `json:"showInCalendar"`
}

// BoardRow is a case in the List, a column or the Today page (board.Row).
type BoardRow struct {
	ID    string `json:"id"`
	State string `json:"state"`
	// Person, Time: who and when; Title and Snippet with the assistant's
	// mark in front when the assistant wrote them.
	Person      string   `json:"person"`
	Time        string   `json:"time"`
	Title       string   `json:"title"`
	Snippet     string   `json:"snippet"`
	Assistant   bool     `json:"assistant"`
	Account     string   `json:"account"`
	IssueKey    string   `json:"issueKey"`
	IssueStatus string   `json:"issueStatus"`
	IssueStyle  string   `json:"issueStyle"`
	Due         string   `json:"due"`
	DueOverdue  bool     `json:"dueOverdue"`
	Remind      string   `json:"remind"`
	Badges      []string `json:"badges"`
	Attachments bool     `json:"attachments"`
	CountText   string   `json:"countText"`
	Unread      bool     `json:"unread"`
	Spoken      string   `json:"spoken"`
}

// BoardCommitment is a promise of the user's, with the case it comes from
// (board.CommitmentRow); From is the case's title, marked.
type BoardCommitment struct {
	ID     string `json:"id"`
	CaseID string `json:"caseId"`
	Text   string `json:"text"`
	Quote  string `json:"quote"`
	Due    string `json:"due"`
	From   string `json:"from"`
	Spoken string `json:"spoken"`
}

// BoardNavItem is a filter of the navigation column.
type BoardNavItem struct {
	Filter string `json:"filter"`
	Title  string `json:"title"`
	// Dot is the state of the colour dot, "" none (Overview, Snoozed,
	// Done).
	Dot       string `json:"dot"`
	Count     int    `json:"count"`
	CountText string `json:"countText"`
	Selected  bool   `json:"selected"`
}

// BoardAccountItem is an account of the navigation column and the account
// filter; ID "" is All Accounts.
type BoardAccountItem struct {
	ID        string `json:"id"`
	Title     string `json:"title"`
	Badge     string `json:"badge"`
	Label     string `json:"label"`
	Count     int    `json:"count"`
	CountText string `json:"countText"`
	Selected  bool   `json:"selected"`
}

// BoardSection is a section of the List.
type BoardSection struct {
	// Kind is "state", "snoozed" or "done"; State the state of a "state".
	Kind  string     `json:"kind"`
	State string     `json:"state"`
	Title string     `json:"title"`
	Rows  []BoardRow `json:"rows"`
}

// BoardColumn is a column of the Columns style, its items as the GTK
// column lists them (columnItems).
type BoardColumn struct {
	State     string            `json:"state"`
	Title     string            `json:"title"`
	Count     int               `json:"count"`
	CountText string            `json:"countText"`
	Items     []BoardColumnItem `json:"items"`
}

// BoardColumnItem is a row of a column: "case" (Row), "placeholder"
// (Text: the empty column's), "commitmentsHeading" (Text) or
// "commitment" (Commitment; selecting it selects its case).
type BoardColumnItem struct {
	Kind       string           `json:"kind"`
	Row        *BoardRow        `json:"row,omitempty"`
	Text       string           `json:"text,omitempty"`
	Commitment *BoardCommitment `json:"commitment,omitempty"`
}

// BoardToday is the Today page: its greeting, the calendar's strip
// (board_today_calendar.go), the tiles, its list and the deadlines.
type BoardToday struct {
	Title    string             `json:"title"`
	Phrase   string             `json:"phrase"`
	Calendar BoardTodayCalendar `json:"calendar"`
	// Tasks is the line of today's tasks under the calendar's
	// (board_tasks.go).
	Tasks BoardTodayTasks `json:"tasks"`
	Tiles []BoardTile     `json:"tiles"`
	// Items are its list as the GTK page lists them (todayItems).
	Items     []BoardTodayItem `json:"items"`
	DueGroups []BoardDueGroup  `json:"dueGroups"`
	DueEmpty  string           `json:"dueEmpty"`
}

// BoardTile is a count tile ("3 Hot"): Kind "state" or "commitments".
type BoardTile struct {
	Kind    string `json:"kind"`
	State   string `json:"state"`
	Count   int    `json:"count"`
	Title   string `json:"title"`
	ToolTip string `json:"toolTip"`
	Hot     bool   `json:"hot"`
}

// BoardTodayItem is a row of the Today list: "section" (State, Title,
// Count), "empty" (Text), "case" (Row), "more" (Text: "and N more", a
// click shows the List filtered to Waiting for You), "commitmentsHeading"
// (Text) or "commitment" (Commitment).
type BoardTodayItem struct {
	Kind       string           `json:"kind"`
	State      string           `json:"state,omitempty"`
	Title      string           `json:"title,omitempty"`
	Count      int              `json:"count,omitempty"`
	Text       string           `json:"text,omitempty"`
	Row        *BoardRow        `json:"row,omitempty"`
	Commitment *BoardCommitment `json:"commitment,omitempty"`
}

// BoardDueGroup is a group of the Today page's deadlines.
type BoardDueGroup struct {
	Kind    string         `json:"kind"`
	Title   string         `json:"title"`
	Overdue bool           `json:"overdue"`
	Items   []BoardDueItem `json:"items"`
}

// BoardDueItem is a deadline: a click selects its case. Title is marked,
// Quote quoted (board.Quoted). Beside it (board_deadline.go dueRow): Add
// to Calendar… while Offered, In Calendar (Show in Calendar) once its
// event exists (InCalendar).
type BoardDueItem struct {
	CaseID     string `json:"caseId"`
	Label      string `json:"label"`
	Title      string `json:"title"`
	Quote      string `json:"quote"`
	Person     string `json:"person"`
	Offered    bool   `json:"offered"`
	InCalendar bool   `json:"inCalendar"`
}

// BoardDetail is the selected case in full (the "board.detail" event).
type BoardDetail struct {
	// Shown: a case is selected; else only NoSelection counts.
	Shown       bool       `json:"shown"`
	NoSelection BoardEmpty `json:"noSelection"`

	ID         string `json:"id"`
	Account    string `json:"account"`
	State      string `json:"state"`
	StateTitle string `json:"stateTitle"`
	// StateLabel is the state pill's tooltip ("Status").
	StateLabel  string      `json:"stateLabel"`
	Issue       *BoardIssue `json:"issue"`
	Badges      []string    `json:"badges"`
	Title       string      `json:"title"`
	SpokenTitle string      `json:"spokenTitle"`
	Subject     string      `json:"subject"`
	Byline      string      `json:"byline"`
	Remind      string      `json:"remind"`
	IsDone      bool        `json:"isDone"`
	IsSnoozed   bool        `json:"isSnoozed"`
	CanUnstar   bool        `json:"canUnstar"`
	// Actions are what the case allows (the GTK actions' enabled states,
	// board_decisions.go).
	Actions   BoardGates     `json:"actions"`
	Why       BoardWhy       `json:"why"`
	Due       string         `json:"due"`
	DueQuote  string         `json:"dueQuote"`
	Deadline  BoardDeadline  `json:"deadline"`
	Summary   BoardSummary   `json:"summary"`
	Suggested BoardSuggested `json:"suggested"`
	// Reply is the suggested reply's inline editor's slot (board_panes.go);
	// Suggest the Suggest Reply control (board_suggest.go), shown only
	// while the slot is "none".
	Reply       BoardReplySlot  `json:"reply"`
	Suggest     BoardSuggest    `json:"suggest"`
	Commitments BoardPromises   `json:"commitments"`
	Talk        BoardTalk       `json:"conversation"`
	Texts       BoardDetailText `json:"texts"`
}

// BoardIssue is the case's Jira status pill.
type BoardIssue struct {
	Key    string `json:"key"`
	Status string `json:"status"`
	Style  string `json:"style"`
}

// BoardWhy is the "Why is this here?" link and box: Link its text,
// Revealed whether the box is open, Text the reason (marked when the
// assistant's), Source who decided, Notes the lines after it, Stale the
// note that the assistant's notes no longer count.
type BoardWhy struct {
	Link     string   `json:"link"`
	Revealed bool     `json:"revealed"`
	Text     string   `json:"text"`
	Source   string   `json:"source"`
	Notes    []string `json:"notes"`
	Stale    string   `json:"stale"`
}

// BoardSummary is the assistant's summary and tasks (each line with its
// bullet); hidden when both are empty.
type BoardSummary struct {
	Heading      string   `json:"heading"`
	Text         string   `json:"text"`
	TasksHeading string   `json:"tasksHeading"`
	Tasks        []string `json:"tasks"`
	// Items are Tasks with Add to Tasks… or the mark of a task made of
	// each (board_tasks.go); AddTask the button's text.
	Items   []BoardTaskItem `json:"items"`
	AddTask string          `json:"addTask"`
}

// BoardPromises are the case's open commitments under their heading.
type BoardPromises struct {
	Heading string            `json:"heading"`
	Items   []BoardCommitment `json:"items"`
}

// BoardTalk is the conversation: its title, the note instead of the cards
// while it loads or after it failed (Retry: Try Again is offered), and
// the cards, oldest first.
type BoardTalk struct {
	Title   string      `json:"title"`
	Loading bool        `json:"loading"`
	Note    string      `json:"note"`
	Retry   bool        `json:"retry"`
	Cards   []BoardCard `json:"cards"`
	// Chat is the chat layout and its toggle (board_chat.go): while On
	// the bubbles show instead of the cards.
	Chat BoardChat `json:"chat"`
}

// BoardCard is a message of the conversation as text: From ("You" for
// the user's own), Sender always the sender, When the short date, Mine
// the user's own (tinted). Folded: an older card shows three lines of its
// text on one line; Foldable: it may fold (every card but the newest; the
// arrow shows where its text is longer than three lines).
type BoardCard struct {
	From     string `json:"from"`
	Sender   string `json:"sender"`
	When     string `json:"when"`
	Text     string `json:"text"`
	Mine     bool   `json:"mine"`
	Folded   bool   `json:"folded"`
	Foldable bool   `json:"foldable"`
	// Signature is the message's signature verdict's badge.
	Signature BoardBadge `json:"signature"`
}

// BoardDetailText are the detail's fixed texts: TryAgain the failed
// conversation's button, Expand and Collapse a card's arrow; the detail
// header's actions (Done or NotDone, Remind…, Archive, Delete, Reply or
// Comment, Show in Mail, More Actions: the case's menu), Unstar, the
// state pill's Move To and a promise's tick.
type BoardDetailText struct {
	TryAgain        string `json:"tryAgain"`
	Expand          string `json:"expand"`
	Collapse        string `json:"collapse"`
	Done            string `json:"done"`
	NotDone         string `json:"notDone"`
	Remind          string `json:"remind"`
	Archive         string `json:"archive"`
	Delete          string `json:"delete"`
	ShowInMail      string `json:"showInMail"`
	More            string `json:"more"`
	Unstar          string `json:"unstar"`
	MoveTo          string `json:"moveTo"`
	MarkPromiseDone string `json:"markPromiseDone"`
	// Reply is Reply, or Comment on an issue tracker's account
	// (ReplyIsComment).
	Reply          string `json:"reply"`
	ReplyIsComment bool   `json:"replyIsComment"`
}

// --- nicks -------------------------------------------------------------------

// boardStateNick is a state on the wire ("hot", "you", "them", "info").
func boardStateNick(s board.State) string { return string(s.API()) }

// boardStateOf is the state of a nick.
func boardStateOf(nick string) (board.State, bool) {
	for _, s := range board.States {
		if boardStateNick(s) == nick {
			return s, true
		}
	}
	return 0, false
}

// boardFilterNick is a filter's nick: "all", a state's nick, "snoozed",
// "done".
func boardFilterNick(f board.Filter) string {
	switch f.Kind {
	case board.FilterState:
		return boardStateNick(f.State)
	case board.FilterSnoozed:
		return "snoozed"
	case board.FilterDone:
		return "done"
	}
	return "all"
}

// boardFilterOf is the filter of a nick.
func boardFilterOf(nick string) (board.Filter, bool) {
	switch nick {
	case "all":
		return board.Filter{Kind: board.FilterAll}, true
	case "snoozed":
		return board.Filter{Kind: board.FilterSnoozed}, true
	case "done":
		return board.Filter{Kind: board.FilterDone}, true
	}
	if s, ok := boardStateOf(nick); ok {
		return board.Filter{Kind: board.FilterState, State: s}, true
	}
	return board.Filter{}, false
}

// boardStyleOf is the style of a nick; false for anything else (ParseStyle
// would read it as the List).
func boardStyleOf(nick string) (board.Style, bool) {
	for _, s := range board.Styles {
		if s.Nick() == nick {
			return s, true
		}
	}
	return board.StyleList, false
}

func boardPhaseNick(p board.Phase) string {
	switch p {
	case board.PhaseLoading:
		return "loading"
	case board.PhasePreparing:
		return "preparing"
	case board.PhaseUnavailable:
		return "unavailable"
	case board.PhaseFailed:
		return "failed"
	case board.PhaseUnsupported:
		return "unsupported"
	case board.PhaseOff:
		return "off"
	}
	return "ready"
}

func boardDueNick(k board.DueGroup) string {
	switch k {
	case board.DueOverdue:
		return "overdue"
	case board.DueToday:
		return "today"
	case board.DueTomorrow:
		return "tomorrow"
	case board.DueThisWeek:
		return "thisWeek"
	}
	return "later"
}

// boardCountText is a count's badge: nothing below one (boardCountText of
// board_list.go).
func boardCountText(n int) string {
	if n <= 0 {
		return ""
	}
	return strconv.Itoa(n)
}

// marked is text with the assistant's mark in front when the assistant
// wrote it (boardTitleText, boardSnippetText).
func marked(s string, assistant bool) string {
	if assistant && s != "" {
		return board.AssistantMark + " " + s
	}
	return s
}

// --- the state ------------------------------------------------------------------

// State is the board's state now; only Started before the first enter.
func (b *BoardBridge) State() BoardState {
	if b.ctl == nil || !b.started {
		return BoardState{}
	}
	tr := b.tr()
	st := b.ctl.State()
	vm := b.ctl.View()
	out := BoardState{
		Started: true, Phase: boardPhaseNick(vm.Phase), Style: st.Style.Nick(), Filter: boardFilterNick(st.Filter),
		Account: string(st.Account), Selection: string(vm.Selection), RevealsWhy: st.RevealsWhy,
		InlineDetail: st.InlineDetail, ShowsPanel: vm.ShowsPanel,
		PanelOpen: !vm.IsEmpty && vm.Selection != "" && st.Style != board.StyleList,
		Title:     board.BoardName(tr), Subtitle: vm.Subtitle, AccountTitle: vm.AccountTitle,
		Empty:      BoardEmpty{Title: vm.EmptyTitle, Body: vm.EmptyBody},
		StatusLine: vm.StatusLine, SectionsEmpty: board.SectionEmpty(tr),
		Texts: BoardTexts{
			Board: board.BoardName(tr), Accounts: board.AccountsCaption(tr),
			Close: toolbar.StripMnemonic(board.Close(tr)), FromAssistant: board.FromAssistant(tr),
			Deadlines: board.Deadlines(tr), MarkPromiseDone: board.MarkPromiseDone(tr),
			AddToCalendar: board.AddToCalendar(tr), InCalendar: board.InCalendar(tr),
			ShowInCalendar: calendar.ShowInCalendar(tr),
		},
	}
	if vm.Notice != "" && !vm.IsEmpty {
		out.Notice = vm.Notice
	}
	out.Triage = b.triageControlOf(vm)
	switch {
	case vm.IsEmpty:
		out.Page = "empty"
	default:
		out.Page = st.Style.Nick()
	}
	for _, s := range board.Styles {
		out.Styles = append(out.Styles, BoardStyleEntry{Nick: s.Nick(), Title: board.StyleTitle(s, tr)})
	}
	for _, n := range vm.Nav {
		item := BoardNavItem{Filter: boardFilterNick(n.Filter), Title: n.Title, Count: n.Count,
			CountText: boardCountText(n.Count), Selected: n.Selected}
		if n.HasDot {
			item.Dot = boardStateNick(n.Dot)
		}
		out.Nav = append(out.Nav, item)
	}
	for _, a := range vm.Accounts {
		out.Accounts = append(out.Accounts, BoardAccountItem{ID: string(a.Filter), Title: a.Title, Badge: a.Badge,
			Label: a.Label, Count: a.Count, CountText: boardCountText(a.Count), Selected: a.Selected})
	}
	for _, sec := range vm.Sections {
		s := BoardSection{Title: sec.Title, Rows: boardRows(sec.Rows)}
		switch sec.Kind {
		case board.SectionSnoozed:
			s.Kind = "snoozed"
		case board.SectionDone:
			s.Kind = "done"
		default:
			s.Kind, s.State = "state", boardStateNick(sec.State)
		}
		out.Sections = append(out.Sections, s)
	}
	for _, col := range vm.Columns {
		out.Columns = append(out.Columns, BoardColumn{
			State: boardStateNick(col.State), Title: col.Title, Count: len(col.Rows),
			CountText: boardCountText(len(col.Rows)), Items: columnItems(col, vm.Commitments, col.State == board.StateHot, tr),
		})
	}
	out.Today = todayOf(vm, tr)
	out.Today.Calendar = b.todayCalendarOf()
	out.Today.Tasks = b.todayTasksOf()
	return out
}

func boardRowOf(r board.Row) BoardRow {
	return BoardRow{
		ID: string(r.ID), State: boardStateNick(r.State), Person: r.Person, Time: r.Time,
		Title: marked(r.Title, r.TitleIsAssistant), Snippet: marked(r.Snippet, r.SnippetIsAssistant),
		Assistant: r.MarksAssistant(), Account: r.Account, IssueKey: r.IssueKey, IssueStatus: r.IssueStatus,
		IssueStyle: string(r.IssueStyle), Due: r.Due, DueOverdue: r.DueOverdue, Remind: r.Remind,
		Badges: nonNil(r.Badges), Attachments: r.Attachments, CountText: r.CountText, Unread: r.Unread,
		Spoken: r.Spoken,
	}
}

func boardRows(rows []board.Row) []BoardRow {
	out := make([]BoardRow, 0, len(rows))
	for _, r := range rows {
		out = append(out, boardRowOf(r))
	}
	return out
}

func boardCommitmentOf(k board.CommitmentRow) BoardCommitment {
	return BoardCommitment{ID: string(k.ID), CaseID: string(k.CaseID), Text: k.Text, Quote: k.Quote, Due: k.Due,
		From: marked(k.From, k.FromIsAssistant), Spoken: k.SpokenFrom}
}

// nonNil is a list that is written [] rather than null.
func nonNil(s []string) []string {
	if s == nil {
		return []string{}
	}
	return s
}

// columnItems is a column's rows as the GTK column lists them: its cases
// (or its placeholder), then on the first column the commitments under
// their heading (board_columns.go columnItems).
func columnItems(col board.Column, commitments []board.CommitmentRow, first bool, tr board.Translator) []BoardColumnItem {
	var items []BoardColumnItem
	if len(col.Rows) == 0 {
		items = append(items, BoardColumnItem{Kind: "placeholder", Text: col.EmptyText})
	} else {
		for _, r := range col.Rows {
			row := boardRowOf(r)
			items = append(items, BoardColumnItem{Kind: "case", Row: &row})
		}
	}
	if first && len(commitments) > 0 {
		items = append(items, BoardColumnItem{Kind: "commitmentsHeading", Text: board.FromAssistant(tr)})
		for _, k := range commitments {
			c := boardCommitmentOf(k)
			items = append(items, BoardColumnItem{Kind: "commitment", Commitment: &c})
		}
	}
	return items
}

// columnEmptyText is a state's column's empty text (boardColumnEmptyText).
func columnEmptyText(vm board.ViewModel, state board.State) string {
	for _, col := range vm.Columns {
		if col.State == state {
			return col.EmptyText
		}
	}
	return vm.SectionsEmptyText
}

// todayOf is the Today page (board_today.go apply, todayItems,
// renderDue, renderTodayTiles).
func todayOf(vm board.ViewModel, tr board.Translator) BoardToday {
	t := vm.Today
	out := BoardToday{Title: t.Title, Phrase: t.Phrase, DueEmpty: t.DueEmpty}
	for _, tile := range t.Tiles {
		bt := BoardTile{Kind: "state", Count: tile.Count, Title: tile.Title, ToolTip: tile.ToolTip}
		if tile.Kind == board.TileCommitments {
			bt.Kind = "commitments"
		} else {
			bt.State = boardStateNick(tile.State)
			bt.Hot = tile.State == board.StateHot
		}
		out.Tiles = append(out.Tiles, bt)
	}
	cases := func(rows []board.Row) {
		for _, r := range rows {
			row := boardRowOf(r)
			out.Items = append(out.Items, BoardTodayItem{Kind: "case", Row: &row})
		}
	}
	section := func(s board.State, count int) {
		out.Items = append(out.Items, BoardTodayItem{Kind: "section", State: boardStateNick(s),
			Title: board.StateName(s, tr), Count: count})
	}
	section(board.StateHot, len(t.Hot))
	if len(t.Hot) == 0 {
		out.Items = append(out.Items, BoardTodayItem{Kind: "empty", Text: columnEmptyText(vm, board.StateHot)})
	} else {
		cases(t.Hot)
	}
	section(board.StateYou, len(t.You)+t.YouMore)
	if len(t.You) == 0 {
		out.Items = append(out.Items, BoardTodayItem{Kind: "empty", Text: columnEmptyText(vm, board.StateYou)})
	} else {
		cases(t.You)
	}
	if t.YouMore > 0 {
		out.Items = append(out.Items, BoardTodayItem{Kind: "more", Count: t.YouMore, Text: board.AndMore(t.YouMore, tr)})
	}
	if len(t.Commitments) > 0 {
		out.Items = append(out.Items, BoardTodayItem{Kind: "commitmentsHeading", Text: board.FromAssistant(tr),
			Count: len(t.Commitments)})
		for _, k := range t.Commitments {
			c := boardCommitmentOf(k)
			out.Items = append(out.Items, BoardTodayItem{Kind: "commitment", Commitment: &c})
		}
	}
	for _, g := range t.DueGroups {
		group := BoardDueGroup{Kind: boardDueNick(g.Kind), Title: g.Title, Overdue: g.Kind == board.DueOverdue}
		for _, it := range g.Items {
			item := BoardDueItem{CaseID: string(it.CaseID), Label: it.Label, Title: marked(it.Title, it.TitleIsAssistant),
				Person: it.Person, Offered: it.Event == "" && it.Offered, InCalendar: it.Event != ""}
			if it.Quote != "" {
				item.Quote = board.Quoted(it.Quote, tr)
			}
			group.Items = append(group.Items, item)
		}
		out.DueGroups = append(out.DueGroups, group)
	}
	return out
}

// --- the detail -----------------------------------------------------------------

// Detail is the selected case's detail now (board_detail.go renderDetail),
// with the conversation's cards (board_conversation.go apply); the empty
// placeholder's texts without a selection.
func (b *BoardBridge) Detail() BoardDetail {
	tr := b.tr()
	out := BoardDetail{NoSelection: BoardEmpty{Title: board.NoSelectionTitle(tr), Body: board.NoSelectionBody(tr)}}
	if b.ctl == nil || !b.started {
		return out
	}
	vm := b.ctl.View()
	d := vm.Detail
	if d == nil {
		b.cards = board.NewConversationCards(0)
		return out
	}
	out.Shown = true
	out.ID, out.Account = string(d.ID), string(d.AccountID)
	out.State, out.StateTitle, out.StateLabel = boardStateNick(d.State), d.StateTitle, board.StateLabel(tr)
	if d.Issue != nil {
		out.Issue = &BoardIssue{Key: d.Issue.Key, Status: d.Issue.Status, Style: string(d.Issue.Style)}
	}
	out.Badges = nonNil(d.Badges)
	out.Title, out.SpokenTitle = marked(d.Title, d.TitleIsAssistant), d.SpokenTitle
	out.Subject, out.Byline, out.Remind = d.Subject, d.Byline, d.RemindText
	out.IsDone, out.IsSnoozed, out.CanUnstar = d.IsDone, d.IsSnoozed, d.CanUnstar
	out.Actions = boardGatesFor(*d, b.samples)
	out.Why = BoardWhy{Link: board.WhyLink(tr), Revealed: b.ctl.State().RevealsWhy, Text: marked(d.Why, d.WhyIsAssistant),
		Source: d.SourceText, Notes: nonNil(d.WhyNotes), Stale: d.StaleNote}
	if d.Due != "" {
		out.Due = board.AssistantMark + " " + d.Due
		if d.DueQuote != "" {
			out.DueQuote = board.Quoted(d.DueQuote, tr)
		}
		out.Deadline = b.deadlineOf(*d)
	}
	out.Suggested = b.suggestedOf(*d)
	out.Reply = b.replySlotOf(*d)
	if out.Reply.Kind == "none" {
		out.Suggest = b.suggestOf(*d)
	}
	out.Summary = BoardSummary{Tasks: []string{}, Items: b.caseTaskItems(*d), AddTask: tasks.AddToTasks(tr)}
	if d.Summary != "" {
		out.Summary.Heading, out.Summary.Text = board.SummaryHeading(tr), d.Summary
	}
	if len(d.Tasks) > 0 {
		out.Summary.TasksHeading = board.TasksHeading(tr)
		for _, t := range d.Tasks {
			out.Summary.Tasks = append(out.Summary.Tasks, "• "+t)
		}
	}
	out.Commitments = BoardPromises{Heading: board.FromAssistant(tr), Items: []BoardCommitment{}}
	for _, k := range vm.Commitments {
		if k.CaseID == d.ID {
			out.Commitments.Items = append(out.Commitments.Items, boardCommitmentOf(k))
		}
	}
	out.Talk = b.talkOf(*d)
	out.Texts = BoardDetailText{TryAgain: board.TryAgain(tr), Expand: tr.T("Expand"), Collapse: tr.T("Collapse"),
		Done: board.Done(tr), NotDone: board.NotDone(tr), Remind: board.Remind(tr), Archive: board.Archive(tr),
		Delete: board.Delete(tr), ShowInMail: board.ShowInMail(tr), More: tr.T("More Actions"),
		Unstar: board.Unstar(tr), MoveTo: board.MoveTo(tr), MarkPromiseDone: board.MarkPromiseDone(tr),
		Reply: b.replyLabel(*d), ReplyIsComment: b.caseComments(*d)}
	return out
}

// talkOf is the conversation of d: the note while it loads or after it
// failed, else the cards with their folds (board.ConversationCards, which
// keeps a card's fold while the case stays selected) and their signature
// badges, and the chat (board_chat.go). The cards show the text board.get
// carries (the quoted history and the signature cut), not the bodies'
// HTML: see boardbridge.h.
func (b *BoardBridge) talkOf(d board.Detail) BoardTalk {
	out := BoardTalk{Title: d.ConversationTitle, Loading: d.MessagesLoading, Note: d.MessagesNote, Retry: d.MessagesRetry,
		Cards: []BoardCard{}}
	busy := d.MessagesLoading || d.MessagesNote != ""
	out.Chat = b.chatOf(d, !busy)
	if busy {
		if b.cards.CaseID() != d.ID {
			b.cards = board.NewConversationCards(0)
		}
		return out
	}
	b.cards.Apply(board.ConversationKeyOf(d))
	for i, m := range d.Messages {
		out.Cards = append(out.Cards, BoardCard{From: m.From, Sender: m.Sender, When: m.When, Text: m.Text, Mine: m.Mine,
			Folded: b.cards.IsFolded(i), Foldable: b.cards.Foldable(i), Signature: b.badgeOf(m)})
	}
	return out
}
