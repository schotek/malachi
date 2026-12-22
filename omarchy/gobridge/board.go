// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"bytes"
	"encoding/json"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/boardreply"
	"github.com/schotek/malachi/ui/internal/boardtriage"
)

// The Board of the Omarchy client: the GTK window's board glue
// (ui/internal/window/board.go ensureBoard, newDataSource, setMode's
// enter, onChange, rememberViewState and boardMessagesGate; board_list.go
// applyInlineDetail) without its widgets. The controller and the source
// are the GTK client's own (ui/internal/board); what the GTK page draws is
// written into one JSON state and one JSON detail (board_state.go) with
// the same helpers its widgets call, so that every rule of the layout
// stays in Go, and what the user does comes back as actions
// (board_actions.go). Everything here runs on the main thread: in a call
// of the application, or in a drain of the loop.
//
// Part 1 of the Board: the three styles, the navigation, the selection,
// the panel, the detail and its conversation as text. Part 2: what changes
// a case (Done, Remind, Archive, Delete, the state's menu, Unstar, the
// promises' ticks, Show in Mail, the context menu) and what Archive and
// Delete did for the window's Undo (board_decisions.go). Part 3: Reply
// (or Comment), the samples' suggested reply and the deadlines' events
// (board_reply.go), the chat and the cards' signature badges
// (board_chat.go), the Today page's calendar (board_today_calendar.go).
// Part 4: the triage, Suggest Reply and the suggested reply's inline
// editor (board_assistant.go, board_suggest.go, board_panes.go), the
// board's preferences in the daemon (board_prefs.go) and, beside them on
// Preferences → AI, the user's profile (board_profile.go).

// The settings the board reads and writes (the gschema's names).
const (
	keyBoardDefaultStyle  = "board-default-style"
	keyBoardLastStyle     = "board-last-style"
	keyBoardAccountFilter = "board-account-filter"
)

// What the board hands the window (Host.Emit), each kind prefixed
// "board." so that the application tells them from the Calendar's:
// boardbridge.h lists them for the QML side.
const (
	eventBoardState  = "board.state"
	eventBoardDetail = "board.detail"
	eventBoardToast  = "board.toast"
)

// BoardBridge is the Board's page without its widgets.
type BoardBridge struct {
	host   Host
	loop   *Loop
	caller *Caller
	// rpc is caller as the board's packages take it (nil without one); the
	// tests put a fake daemon here.
	rpc board.Caller
	// samples: the invented sample board instead of the daemon's.
	samples bool
	loc     *time.Location
	now     func() time.Time

	src    board.DataSource
	daemon *board.DaemonSource
	gate   *boardGate
	ctl    *board.Controller

	// entered: the Board shows (enter, until leave); started: the
	// controller exists and has shown once; stopped: Stop ran.
	entered bool
	started bool
	stopped bool
	// narrow: the window has no room for the List's detail beside the
	// list (the GTK board_list_split collapsed below 640sp), as the window
	// last said (setNarrow).
	narrow bool

	// stateOut and detailOut are the two published states: one publish
	// per drain each, only when it differs from the last.
	stateOut  channel
	detailOut channel
	// cards is the fold state of the detail's conversation
	// (board.ConversationCards, board_conversation.go's state).
	cards *board.ConversationCards
	// expanded are the chat's bubbles the user opened, of expandedCase
	// only (board_chat.go).
	expandedCase board.CaseID
	expanded     map[int]bool
	// today is the Today page's calendar strip (board_today_calendar.go).
	today todayStrip
	// todayTasks is the Today page's line of today's tasks
	// (board_tasks.go).
	todayTasks todayTasks

	// prefs are the board's preferences in the daemon (Show the Board, the
	// windows; boardtriage.Preferences), nil for the samples
	// (board_prefs.go); prefsOut their published rows, windows the
	// windows' rows stepped and not written yet.
	prefs        *boardtriage.Preferences
	prefsOut     channel
	prefsWindows *api.BoardWindows
	prefsTimer   int
	// prefsShown: the Preferences page shows them (prefsEnter, until
	// prefsLeave).
	prefsShown bool
	// triageAccounts are the accounts as last listed for Triage These
	// Accounts (nil: not yet), triageAccountsGen orders the lists
	// (board_prefs.go).
	triageAccounts    []api.Account
	triageAccountsGen int
	// profile is the user's profile for Preferences → AI → About You,
	// drafts what its fields hold that the daemon has not yet, by field
	// (board_profile.go); nil for the samples.
	profile *assistantpanel.ProfileStore
	drafts  map[string]*profileDraft
	// profileWatchers follow the profile beside the Preferences (the
	// Assistant's panel: watchProfile), by their ids.
	profileWatchers map[int]func()
	nextWatcher     int
	// assistant is the user's assistant behind the triage and Suggest
	// Reply, once the application attached it (board_assistant.go); nil
	// for the samples and in the tests that do not.
	assistant *boardAssistant
	// language is the UI language for the assistant's prompts (BCP 47).
	language string
	// The suggested reply's inline editor (board_panes.go): the draft's
	// loader, the panes, the window's panes by id, the next id, the case
	// whose pane takes the keyboard once it is made (focusReply), and
	// whether the panes wait for the Board to show again.
	replyEditor    *boardreply.Editor
	replyPanes     *boardreply.Panes[*qtPane]
	panes          map[int]*qtPane
	nextPane       int
	replyFocus     board.CaseID
	replySuspended bool
}

// NewBoardBridge is the board over host: the samples when samples is set,
// else the daemon's through caller. Nothing is made before the first
// enter.
func NewBoardBridge(host Host, loop *Loop, caller *Caller, samples bool) *BoardBridge {
	b := &BoardBridge{host: host, loop: loop, caller: caller, samples: samples, loc: namedLocal(), now: time.Now,
		cards: board.NewConversationCards(0), expanded: map[int]bool{}, panes: map[int]*qtPane{}}
	if caller != nil {
		b.rpc = caller
	}
	b.initPrefs()
	b.initProfile()
	return b
}

// tr is the host's catalogs as the board's translator.
func (b *BoardBridge) tr() board.Translator { return translator{b.host} }

// env is how the board writes its texts with dates: the application's
// catalogs and strftime, the local zone (ensureBoard's board.Env with
// boardEnv).
func (b *BoardBridge) env() board.Env {
	return board.Env{Tr: b.tr(), Dates: boardDates{host: b.host, loc: b.loc}, Loc: b.loc}
}

// readString is a string key of the settings; "" when it cannot be read.
func (b *BoardBridge) readString(key string) string {
	var s string
	if raw := b.host.Setting(key, nil); raw != nil && json.Unmarshal(raw, &s) == nil {
		return s
	}
	return ""
}

func (b *BoardBridge) writeString(key, value string) {
	if raw, err := json.Marshal(value); err == nil {
		b.host.Setting(key, raw)
	}
}

// newSource is the board's source (newDataSource): the samples in samples
// mode, else the daemon's, started.
func (b *BoardBridge) newSource() {
	if b.samples {
		b.src = board.NewDummySource(true, b.now(), b.loc, b.tr())
		return
	}
	d := board.NewDaemonSource(b.rpc, b.loop, b.tr(), board.DaemonOptions{})
	// Every listing goes to the triage too (its queue, counts and last run).
	d.OnSnapshot = b.boardSnapshot
	b.daemon, b.src = d, d
}

// ensure makes the source and the controller and wires them
// (ensureBoard). A second call does nothing.
func (b *BoardBridge) ensure() {
	if b.ctl != nil {
		return
	}
	b.newSource()
	// The source behind a gate: a conversation the controller asks for
	// while the window shows Mail loads once the Board shows.
	b.gate = &boardGate{DataSource: b.src, shown: func() bool { return b.entered }}
	opts := board.ControllerOptions{
		Env: b.env(), Now: func() time.Time { return b.now() },
		DefaultStyle: func() string { return b.readString(keyBoardDefaultStyle) },
		LastStyle:    func() string { return b.readString(keyBoardLastStyle) },
		SavedAccount: func() string { return b.readString(keyBoardAccountFilter) },
	}
	c := board.NewController(b.gate, opts)
	c.OnChange = b.onChange
	c.OnToast = func(text string) { b.emit(eventBoardToast, textEvent{Text: text}) }
	c.OnArchived = b.onArchived
	b.ctl = c
	if b.daemon != nil {
		b.daemon.Start()
	}
	b.initReplies()
	b.applyInlineDetail()
}

// Enter is the Board shown (setMode's ModeBoard): the controller made and
// its source started on the first, the conversation held back loaded, the
// style of Board View taken (BoardWillShow) and a board that could not be
// listed asked for again (BoardShown); the state published.
func (b *BoardBridge) Enter() {
	if b.stopped {
		return
	}
	b.entered = true
	b.ensure()
	b.started = true
	b.gate.flush()
	// The suggested reply's pane comes back (ResumeBoardReplies); the
	// bridge's registration is looked at again (the Assistant's refresh).
	b.resumeReplies()
	b.queryRegistered()
	b.ctl.BoardWillShow()
	// The style taken may not be the List's: its detail beside it follows.
	b.applyInlineDetail()
	b.ctl.BoardShown()
	// The Today page's calendar follows the calendar's source from the
	// first entry on (bindTodayCalendar).
	b.attachTodayCalendar()
	b.attachTodayTasks()
	b.changed()
}

// Leave is the Board left for another mode: the controller keeps its
// state for the next entry; a conversation it asks for meanwhile waits.
func (b *BoardBridge) Leave() {
	b.entered = false
	// A live pane is parked and saved (suspendBoardReplies).
	b.suspendReplies()
}

// onChange is the controller's OnChange: the style and the account filter
// remembered, one publish of each state for every change before the next
// drain.
func (b *BoardBridge) onChange(c board.Changes) {
	b.rememberViewState(c)
	b.updateReplies()
	b.changed()
}

// rememberViewState writes the style and the account filter the user is
// looking at for the next launch (board-last-style, board-account-filter),
// only once the board has shown: the List the controller holds before
// that is not a choice.
func (b *BoardBridge) rememberViewState(c board.Changes) {
	if b.ctl == nil || !b.ctl.HasShown() {
		return
	}
	if c.Has(board.ChangeStyle) {
		b.writeString(keyBoardLastStyle, b.ctl.State().Style.Nick())
	}
	if c.Has(board.ChangeFilters) {
		b.writeString(keyBoardAccountFilter, string(b.ctl.State().Account))
	}
}

// applyInlineDetail keeps the controller's InlineDetail following whether
// the List has room for the detail beside it: false whenever another style
// shows (board_list.go applyInlineDetail).
func (b *BoardBridge) applyInlineDetail() {
	if b.ctl == nil {
		return
	}
	if b.ctl.State().Style != board.StyleList {
		b.ctl.SetInlineDetail(false)
		return
	}
	b.ctl.SetInlineDetail(!b.narrow)
}

// Notify is a daemon notification: notify.boardChanged lists the board
// again, notify.messagesChanged of an account and notify.signaturesChanged
// ask for the shown conversation again (its verdicts; the GTK window's
// boardChanged and boardVerdictsChanged). A source not made yet needs
// none: its first listing reads everything. notify.assistantProfileChanged
// reads the profile again while the Preferences show (board_profile.go).
func (b *BoardBridge) Notify(method string, params json.RawMessage) {
	if method == api.NotifyAssistantProfileChanged {
		b.refreshProfile()
		return
	}
	if method == api.NotifyBoardChanged {
		// The preferences follow also while the board was never shown.
		var n api.BoardChangedNotification
		if json.Unmarshal(params, &n) == nil {
			b.reloadPrefs(n)
		}
	}
	if b.daemon == nil || b.stopped {
		return
	}
	switch method {
	case api.NotifyBoardChanged:
		var n api.BoardChangedNotification
		if json.Unmarshal(params, &n) != nil {
			return
		}
		b.daemon.BoardChanged(n)
	case api.NotifyMessagesChanged:
		var n api.MessagesChangedNotification
		if json.Unmarshal(params, &n) != nil {
			return
		}
		b.daemon.ReloadConversations(n.AccountID)
	case api.NotifySignaturesChanged:
		b.daemon.ReloadConversations("")
	}
}

// AccountsChanged is notify.accountsChanged (boardAccountsChanged): the
// accounts' names and badges are listed again; while the Preferences show,
// the profile's accounts and Triage These Accounts too.
func (b *BoardBridge) AccountsChanged() {
	if b.stopped {
		return
	}
	if b.daemon != nil {
		b.daemon.AccountsChanged()
	}
	b.refreshProfile()
	if b.prefsShown {
		b.listTriageAccounts()
	}
}

// ConnectionChanged mirrors the daemon connection into the source
// (boardConnectionChanged).
func (b *BoardBridge) ConnectionChanged(connected bool) {
	if b.stopped {
		return
	}
	if b.daemon != nil {
		b.daemon.ConnectionChanged(connected)
	}
	// The board's preferences are asked for again, or their answers on the
	// way dropped (BoardTriage.ConnectionChanged).
	if b.prefs != nil {
		b.prefs.ConnectionChanged(connected)
	}
	// The profile is read again as the daemon comes
	// (profileConnectionChanged).
	if connected {
		b.refreshProfile()
	}
}

// Stop ends the board: no answer is taken any more.
func (b *BoardBridge) Stop() {
	if b.stopped {
		return
	}
	b.stopAssistant()
	b.closeReplies()
	if b.daemon != nil {
		b.daemon.Stop()
	}
	b.entered = false
	b.stopped = true
}

// changed publishes both states in the next drain, once for every change
// made before it.
func (b *BoardBridge) changed() {
	if !b.started || b.stopped {
		return
	}
	b.schedule(&b.stateOut, eventBoardState, func() any { return b.State() })
	b.schedule(&b.detailOut, eventBoardDetail, func() any { return b.Detail() })
}

// schedule publishes the state of ch as kind in the next drain, only when
// it differs from the last.
func (b *BoardBridge) schedule(ch *channel, kind string, state func() any) {
	if ch.queued {
		return
	}
	ch.queued = true
	b.loop.Post(func() {
		ch.queued = false
		if b.stopped {
			return
		}
		raw, err := json.Marshal(state())
		if err == nil && !bytes.Equal(raw, ch.last) {
			ch.last = raw
			b.host.Emit(kind, raw)
		}
	})
}

// emit hands the window an event with its JSON.
func (b *BoardBridge) emit(kind string, payload any) {
	raw, err := json.Marshal(payload)
	if err != nil {
		return
	}
	b.host.Emit(kind, raw)
}

// boardGate is the board's source with LoadMessages held back while the
// Board does not show (the GTK window's boardMessagesGate): the controller
// asks for the selected case's conversation on every change, and one the
// user does not look at is not loaded. The last case asked for loads when
// the Board shows (flush). Everything else goes straight to the source.
type boardGate struct {
	board.DataSource
	shown   func() bool
	pending board.CaseID
}

// LoadMessages loads id's conversation now, or once the Board shows.
func (g *boardGate) LoadMessages(id board.CaseID) {
	if g.shown() {
		g.pending = ""
		g.DataSource.LoadMessages(id)
		return
	}
	g.pending = id
}

// flush loads the conversation held back, if any.
func (g *boardGate) flush() {
	if id := g.pending; id != "" && g.shown() {
		g.pending = ""
		g.DataSource.LoadMessages(id)
	}
}

// UndoArchive passes Undo through to the source when it can move the
// messages back (board.ArchiveUndoer, the daemon's), else only reopens the
// case, as Controller.UndoArchive does for such a source.
func (g *boardGate) UndoArchive(o board.ArchiveOutcome) {
	if u, ok := g.DataSource.(board.ArchiveUndoer); ok {
		u.UndoArchive(o)
		return
	}
	g.DataSource.SetDone(o.Case, false)
}

// boardDates implements board.Dates over the host's strftime and catalogs:
// the GTK client's widget.FormatDate, FormatTime, FormatDateTime and
// FormatWeekday with the same msgids, in the local zone.
type boardDates struct {
	host Host
	loc  *time.Location
}

func (d boardDates) in(t time.Time) time.Time {
	if d.loc == nil {
		return t.Local()
	}
	return t.In(d.loc)
}

// Date is the time today, the day and month in now's year, else the full
// date; "" for a zero time (widget.FormatDate).
func (d boardDates) Date(t, now time.Time) string {
	if t.IsZero() {
		return ""
	}
	t, now = d.in(t), d.in(now)
	ty, tm, td := t.Date()
	ny, nm, nd := now.Date()
	switch {
	case ty == ny && tm == nm && td == nd:
		return d.Time(t)
	case ty == ny:
		// xgettext:no-c-format
		return d.host.Strftime(t, d.host.T("%-d %b"))
	default:
		// xgettext:no-c-format
		return d.host.Strftime(t, d.host.T("%Y-%m-%d"))
	}
}

// Time is a wall-clock time (widget.FormatTime).
func (d boardDates) Time(t time.Time) string {
	// xgettext:no-c-format
	return d.host.Strftime(d.in(t), d.host.T("%H:%M"))
}

// DateTime is a full date with the time (widget.FormatDateTime).
func (d boardDates) DateTime(t time.Time) string {
	// xgettext:no-c-format
	return d.host.Strftime(d.in(t), d.host.T("%a, %-d %b %Y at %H:%M"))
}

// Weekday is the abbreviated weekday (widget.FormatWeekday, "%a").
func (d boardDates) Weekday(t time.Time) string {
	return d.host.Strftime(d.in(t), "%a")
}
