// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"
	"slices"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
)

// What the user does on the Board (the GTK page's handlers: the style
// switch, the account filter, the navigation column, the lists' row
// selection, the panel's close, Escape, the Columns' Left and Right, the
// Today page's "and N more", the detail's Why link, Try Again and the
// cards' arrows), one action each, with its arguments as JSON; and what
// changes a case (board_decisions.go). boardbridge.h lists them for the
// QML side.

// BoardArgs are the arguments of every board action; each reads its own.
type BoardArgs struct {
	// ID is a case's id (select).
	ID string `json:"id"`
	// Delta is −1 or 1 (move, sideways, stepFilter).
	Delta int `json:"delta"`
	// Style is a style's nick ("list", "columns", "today").
	Style string `json:"style"`
	// Filter is a filter's nick ("all", "hot", "you", "them", "info",
	// "snoozed", "done").
	Filter string `json:"filter"`
	// Account is an account's id, "" every account.
	Account string `json:"account"`
	// On is setNarrow's.
	On bool `json:"on"`
	// Index and Folded are a card's arrow (fold).
	Index  int  `json:"index"`
	Folded bool `json:"folded"`
	// State is a state's nick (setState).
	State string `json:"state"`
	// At is a remind preset's time in unix seconds; None ends a remind
	// (remind).
	At   int64 `json:"at"`
	None bool  `json:"none"`
	// Confirmed: Delete's question was answered yes (trash).
	Confirmed bool `json:"confirmed"`
	// Commitment and Done are a promise's tick (setCommitmentDone); Done
	// is also showCaseTask's.
	Commitment string `json:"commitment"`
	Done       bool   `json:"done"`
	// Trash and Moved are an outcome taken back (undoArchive, with ID the
	// case and Account its account).
	Trash bool             `json:"trash"`
	Moved []api.BoardMoved `json:"moved"`
	// Key is an occurrence of the Today page's calendar (openCalendar,
	// respondToday; "" for openCalendar: today).
	Key string `json:"key"`
	// Task is a task of the Today page's line (openTodayTasks; "" the
	// Today group) or of a case's mark In Tasks (showCaseTask, with Done).
	Task string `json:"task"`

	// Part 4 (board_assistant.go, board_suggest.go, board_panes.go,
	// board_prefs.go). Allowed answers the consent's question (consent);
	// Instruction is Suggest Reply's field (suggestReply, with ID the
	// case); Pane is a pane's id with what it reports: Ok (paneSettled),
	// Unsaved, Sending and Lost (paneState), Kind and Text (paneEnded:
	// "sent" with the confirmation, "discarded", "closed", "lost"); Row and
	// Value a Preferences row changed (prefsSet, with On for a switch);
	// Language the UI language for the assistant's prompts (tick). About
	// You (board_profile.go): Row and Text a field and what it holds
	// (profileType, profileFlush), ID a proposal with Accept and, when
	// Edited, Text (profileResolve).
	Allowed     bool   `json:"allowed"`
	Instruction string `json:"instruction"`
	Pane        int    `json:"pane"`
	Ok          bool   `json:"ok"`
	Unsaved     bool   `json:"unsaved"`
	Sending     bool   `json:"sending"`
	Lost        bool   `json:"lost"`
	Kind        string `json:"kind"`
	Text        string `json:"text"`
	Row         string `json:"row"`
	Value       int    `json:"value"`
	Language    string `json:"language"`
	Accept      bool   `json:"accept"`
	Edited      bool   `json:"edited"`
}

// Action runs the board action name with its arguments' JSON; true when
// it was one and could be done. Every action but enter, leave and
// setNarrow waits for the first enter.
func (b *BoardBridge) Action(name string, raw []byte) bool {
	if b.stopped {
		return false
	}
	var a BoardArgs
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
	case "setNarrow":
		// The List's room for its detail (board_list_split's collapsed).
		if a.On != b.narrow {
			b.narrow = a.On
			b.applyInlineDetail()
		}
		return true
	case "consent":
		// The answer to board.consent (also Preferences' question).
		return b.answerConsent(a.Allowed)
	case "prefsEnter":
		return b.prefsEnter()
	case "prefsLeave":
		return b.prefsLeave()
	case "prefsSet":
		return b.prefsSet(a.Row, a.On, a.Value)
	case "aiEnter":
		return b.aiEnter()
	case "profileType":
		return b.profileType(a.Row, a.Text)
	case "profileFlush":
		return b.profileFlush(a.Row)
	case "profileResolve":
		return b.profileResolve(a.ID, a.Accept, a.Edited, a.Text)
	case "paneState":
		return b.paneState(a.Pane, a.Unsaved, a.Sending, a.Lost)
	case "paneSettled":
		return b.paneSettled(a.Pane, a.Ok)
	case "paneEnded":
		return b.paneEnded(a.Pane, a.Kind, a.Text)
	case "paneSendFailed":
		return b.paneSendFailed(a.Pane)
	case "paneDiscard":
		return b.paneDiscard(a.Pane)
	}
	if a.Language != "" && name == "tick" {
		b.language = a.Language
	}
	if b.ctl == nil || !b.started {
		return false
	}
	c := b.ctl
	switch name {
	case "tick":
		// The texts again (a new language), the dates of a new day.
		c.Refresh()
		b.changed()
		b.prefsChanged()
	case "triage":
		// The header's Triage control.
		return b.triageClicked()
	case "suggestReply":
		return b.suggestReply(a.ID, a.Instruction)
	case "stopSuggestReply":
		return b.stopSuggestReply()
	case "retryReply":
		return b.retryReply()
	case "select":
		c.Select(board.CaseID(a.ID))
	case "closePanel":
		// The panel's close button and Escape on an open panel
		// (EscapeClosePanel): nothing selected.
		c.Select("")
	case "move":
		return b.move(a.Delta)
	case "sideways":
		return b.sideways(a.Delta)
	case "setStyle":
		s, ok := boardStyleOf(a.Style)
		if !ok {
			return false
		}
		c.SetStyle(s)
		b.applyInlineDetail()
	case "setFilter":
		f, ok := boardFilterOf(a.Filter)
		if !ok {
			return false
		}
		c.SetFilter(f)
	case "stepFilter":
		return b.stepFilter(a.Delta)
	case "setAccount":
		if a.Account != "" && !slices.ContainsFunc(c.View().Accounts, func(i board.AccountItem) bool {
			return i.Filter == api.AccountID(a.Account)
		}) {
			return false
		}
		c.SetAccount(api.AccountID(a.Account))
	case "toggleWhy":
		if c.State().Selection == "" {
			return false
		}
		c.ToggleWhy()
	case "showWaitingForYou":
		c.ShowWaitingForYou()
		b.applyInlineDetail()
	case "retryMessages":
		c.RetryMessages()
	case "fold":
		return b.fold(a.Index, a.Folded)
	case "toggleChat":
		// The chat's toggle and the key c: Mail's setting.
		if c.View().Detail == nil {
			return false
		}
		b.toggleChat()
	case "expandBubble":
		return b.expandBubble(a.Index)
	case "addToCalendar", "showDeadlineEvent":
		// The detail's deadline, a deadline of the Today page and the
		// case's menu: on case id (the selection without one), not
		// selected first (the Today page's button acts beside its row).
		id := board.CaseID(a.ID)
		if id == "" {
			id = c.State().Selection
		}
		if name == "addToCalendar" {
			return b.addToCalendar(id)
		}
		return b.showDeadlineEvent(id)
	case "addTaskFromDue", "addTaskFromItem":
		// The detail's deadline and to-dos and the case's menu
		// (board_tasks.go): on case id, else the selection.
		id := board.CaseID(a.ID)
		if id == "" {
			id = c.State().Selection
		}
		if name == "addTaskFromDue" {
			return b.addTaskFromDue(id)
		}
		return b.addTaskFromItem(id, a.Index)
	case "openTodayTasks":
		return b.openTodayTasks(a.Task)
	case "showCaseTask":
		// The mark In Tasks of a to-do or the deadline: Task, Done.
		return b.showCaseTask(a.Task, a.Done)
	case "openCalendar":
		return b.openCalendar(a.Key)
	case "respondToday":
		return b.respondToday(a.Key)
	default:
		handled, ok := b.decide(name, a)
		return handled && ok
	}
	return true
}

// keyboardRows are the cases the keyboard walks with Up and Down in the
// style shown: the List's rows in order; the cases of the column that
// holds the selection (else of the first column that has any); the Today
// page's cases. A commitment's row selects its case and is the mouse's.
func (b *BoardBridge) keyboardRows() []board.CaseID {
	vm := b.ctl.View()
	var ids []board.CaseID
	add := func(rows []board.Row) {
		for _, r := range rows {
			ids = append(ids, r.ID)
		}
	}
	switch b.ctl.State().Style {
	case board.StyleColumns:
		if i, _ := columnOf(vm, vm.Selection); i >= 0 {
			add(vm.Columns[i].Rows)
			break
		}
		for _, col := range vm.Columns {
			if len(col.Rows) > 0 {
				add(col.Rows)
				break
			}
		}
	case board.StyleToday:
		add(vm.Today.Hot)
		add(vm.Today.You)
	default:
		for _, sec := range vm.Sections {
			add(sec.Rows)
		}
	}
	return ids
}

// move selects the case delta rows away (Up −1, Down 1) among
// keyboardRows; without a selection Down takes the first and Up the last.
func (b *BoardBridge) move(delta int) bool {
	if delta != -1 && delta != 1 {
		return false
	}
	ids := b.keyboardRows()
	if len(ids) == 0 {
		return false
	}
	i := slices.Index(ids, b.ctl.View().Selection)
	next := 0
	switch {
	case i < 0 && delta < 0:
		next = len(ids) - 1
	case i >= 0:
		next = min(max(i+delta, 0), len(ids)-1)
		if next == i {
			return true
		}
	}
	b.ctl.Select(ids[next])
	return true
}

// columnOf is the column of the Columns that holds case id and its row in
// it; -1 when none does.
func columnOf(vm board.ViewModel, id board.CaseID) (column, row int) {
	if id == "" {
		return -1, -1
	}
	for i, col := range vm.Columns {
		for j, r := range col.Rows {
			if r.ID == id {
				return i, j
			}
		}
	}
	return -1, -1
}

// sideways is Left (−1) or Right (1) in the Columns: the neighbouring
// column's case at the same position (board.SidewaysTarget, the GTK
// columns' sideways); false in another style or without a selection.
func (b *BoardBridge) sideways(delta int) bool {
	if b.ctl.State().Style != board.StyleColumns {
		return false
	}
	vm := b.ctl.View()
	from, position := columnOf(vm, vm.Selection)
	if from < 0 {
		return false
	}
	counts := make([]int, len(vm.Columns))
	for i, col := range vm.Columns {
		counts[i] = len(col.Rows)
	}
	col, row, ok := board.SidewaysTarget(counts, from, position, delta)
	if ok {
		b.ctl.Select(vm.Columns[col].Rows[row].ID)
	}
	return true
}

// stepFilter selects the filter delta places away in the navigation
// column (Overview, the four states, Snoozed, Done), without wrapping.
func (b *BoardBridge) stepFilter(delta int) bool {
	if delta != -1 && delta != 1 {
		return false
	}
	nav := b.ctl.View().Nav
	i := slices.IndexFunc(nav, func(n board.NavItem) bool { return n.Selected })
	next := min(max(i+delta, 0), len(nav)-1)
	if i < 0 || next == i {
		return i >= 0
	}
	b.ctl.SetFilter(nav[next].Filter)
	return true
}

// fold is a card's arrow (board_conversation.go userFold): the card at
// index folds or opens; the newest never folds.
func (b *BoardBridge) fold(index int, folded bool) bool {
	if !b.cards.Foldable(index) || b.ctl.View().Detail == nil || b.cards.CaseID() != b.ctl.View().Detail.ID {
		return false
	}
	if b.cards.IsFolded(index) != folded {
		b.cards.SetFolded(index, folded)
		b.changed()
	}
	return true
}
