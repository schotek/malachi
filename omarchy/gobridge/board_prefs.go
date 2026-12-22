// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"errors"
	"slices"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/boardtriage"
	"github.com/schotek/malachi/ui/internal/client"
	"github.com/schotek/malachi/ui/internal/integrations"
)

// The board's preferences in the daemon, for Preferences → General →
// Board (the GTK client's preferences_board.go bindBoard): Show the Board
// and how long each state keeps a case (Keep cases for); and for
// Preferences → AI → Board (preferences.go bindBoardTriage,
// boardGroupFor; preferences_board.go bindTriageAccounts), with the
// assistant attached and triage offered, the board's triage: the
// consent, Model (board-triage-model, Claude Code's models; hidden over an
// AI provider account), Triage These Accounts, automatic triage with its
// interval and daily cap, its status and the tokens of the last 24 hours.
// Board View and Open at Launch are settings keys, the application's own
// rows. boardtriage.Preferences is the GTK client's: optimistic, a
// refused write is taken back with a toast. About You, on the AI page
// too, is board_profile.go's.
//
// The rows go to the window as the event "board.prefs" (BoardPrefs)
// while the Preferences page shows (the action prefsEnter, until
// prefsLeave); aiEnter says the AI page came up (the board is listed
// again for its counts, the accounts asked again). A row changed comes
// back as prefsSet {row, on | value}: "show", "window:<state>" (hot, you,
// them, info), "triageConsent", "triageModel" (the position in
// assistant.Models), "triageAccount:<id>", "autoTriage",
// "triageInterval", "triageDaily", and About You's "gender" and "share".
// The windows' steps are written 600 ms after the last one (one write for
// a run of clicks), and at once when the page goes.

// eventBoardPrefs is the board's rows of Preferences (BoardPrefs).
const eventBoardPrefs = "board.prefs"

// boardWindowsDebounce is how long the windows' rows wait after the last
// step before the daemon is told (preferences_board.go).
const boardWindowsDebounce = 600 * time.Millisecond

// triageAccountsTimeout bounds the list of Triage These Accounts (the GTK
// window's rpcTimeout).
const triageAccountsTimeout = 5 * time.Second

// The choices of automatic triage (preferences.go boardTriageIntervals
// and boardTriageDailyCaps).
var (
	boardTriageIntervals = []int{15, 30, 60, 180}
	boardTriageDailyCaps = []int{20, 60, 150}
)

// BoardPrefSwitch is a switch row.
type BoardPrefSwitch struct {
	Title    string `json:"title"`
	Subtitle string `json:"subtitle"`
	On       bool   `json:"on"`
	Enabled  bool   `json:"enabled"`
}

// BoardPrefWindow is one state's row of Keep cases for: State its nick
// (the prefsSet row is "window:" and it), Value the days, Subtitle them
// as words.
type BoardPrefWindow struct {
	State    string `json:"state"`
	Title    string `json:"title"`
	Subtitle string `json:"subtitle"`
	Value    int    `json:"value"`
	Min      int    `json:"min"`
	Max      int    `json:"max"`
}

// BoardPrefWindows is the group Keep cases for.
type BoardPrefWindows struct {
	Title       string            `json:"title"`
	Description string            `json:"description"`
	Enabled     bool              `json:"enabled"`
	Rows        []BoardPrefWindow `json:"rows"`
}

// BoardPrefChoice is a choice row: Options the items' texts, Values
// their values, Index the selected one.
type BoardPrefChoice struct {
	// Hidden: the row is not shown (the board's Model over an AI
	// provider account, whose dialog chooses its board model).
	Hidden bool   `json:"hidden,omitempty"`
	Title  string `json:"title"`
	// Subtitle: why Codex's catalogue is missing (the board's Model over
	// ChatGPT).
	Subtitle string   `json:"subtitle,omitempty"`
	Options  []string `json:"options"`
	Values   []int    `json:"values"`
	Index    int      `json:"index"`
	Enabled  bool     `json:"enabled"`
}

// BoardPrefAccount is an account's switch of Triage These Accounts.
type BoardPrefAccount struct {
	ID    string `json:"id"`
	Title string `json:"title"`
	On    bool   `json:"on"`
}

// BoardPrefAccounts is Triage These Accounts (bindTriageAccounts): its
// line (every account while none is checked, or none any more), and a
// switch per account the triage can read, Enabled once the daemon's
// preferences are known.
type BoardPrefAccounts struct {
	Title    string             `json:"title"`
	Subtitle string             `json:"subtitle"`
	Enabled  bool               `json:"enabled"`
	Rows     []BoardPrefAccount `json:"rows"`
}

// BoardPrefUsage is the row of the tokens of the last 24 hours: Value
// the sum, Detail by kind, ToolTip the GTK row's tooltip.
type BoardPrefUsage struct {
	Shown   bool   `json:"shown"`
	Title   string `json:"title"`
	Value   string `json:"value"`
	Detail  string `json:"detail"`
	ToolTip string `json:"toolTip"`
}

// BoardPrefTriage is the board's triage, the group Board of Preferences →
// AI (preferences.go boardGroupFor): Description the group's (why it
// cannot run now), Status its status line under StatusTitle.
type BoardPrefTriage struct {
	Shown       bool              `json:"shown"`
	Title       string            `json:"title"`
	Description string            `json:"description"`
	StatusTitle string            `json:"statusTitle"`
	Status      string            `json:"status"`
	Consent     BoardPrefSwitch   `json:"consent"`
	Model       BoardPrefChoice   `json:"model"`
	Accounts    BoardPrefAccounts `json:"accounts"`
	Auto        BoardPrefSwitch   `json:"auto"`
	Interval    BoardPrefChoice   `json:"interval"`
	Daily       BoardPrefChoice   `json:"daily"`
	Usage       BoardPrefUsage    `json:"usage"`
}

// BoardPrefs are the board's rows of Preferences and About You; Shown
// false: no daemon's preferences (the samples), the rows hide.
type BoardPrefs struct {
	Shown   bool             `json:"shown"`
	Show    BoardPrefSwitch  `json:"show"`
	Windows BoardPrefWindows `json:"windows"`
	Triage  BoardPrefTriage  `json:"triage"`
	About   AboutYou         `json:"about"`
}

// initPrefs makes the daemon's board preferences; none for the samples or
// without a daemon.
func (b *BoardBridge) initPrefs() {
	if b.samples || b.rpc == nil {
		return
	}
	b.prefs = boardtriage.NewPreferences(boardtriage.PreferencesConfig{
		Caller: b.rpc, Loop: b.loop, Translator: b.tr(),
		Disconnected: func(err error) bool { return errors.Is(err, client.ErrDisconnected) },
	})
	b.prefs.OnError = func(text string) { b.emit(eventBoardToast, textEvent{Text: text}) }
	b.prefs.Observe(b.prefsChanged)
}

// prefsChanged publishes the rows in the next drain while the page shows.
func (b *BoardBridge) prefsChanged() {
	if !b.prefsShown || b.stopped {
		return
	}
	b.schedule(&b.prefsOut, eventBoardPrefs, func() any { return b.Prefs() })
}

// windowOf is state st's window in w, and withWindow w with it set to n
// (preferences_board.go).
func windowOf(w api.BoardWindows, st board.State) int {
	switch st {
	case board.StateHot:
		return w.Hot
	case board.StateYou:
		return w.You
	case board.StateThem:
		return w.Them
	}
	return w.Info
}

func withWindow(w api.BoardWindows, st board.State, n int) api.BoardWindows {
	switch st {
	case board.StateHot:
		w.Hot = n
	case board.StateYou:
		w.You = n
	case board.StateThem:
		w.Them = n
	default:
		w.Info = n
	}
	return w
}

// shownWindows are the windows the rows show: a step not written yet,
// else the daemon's, else the defaults.
func (b *BoardBridge) shownWindows() api.BoardWindows {
	if b.prefsWindows != nil {
		return *b.prefsWindows
	}
	if prefs, known := b.prefs.Current(); known && boardtriage.ValidWindows(prefs.Windows) {
		return prefs.Windows
	}
	return boardtriage.DefaultWindows
}

// Prefs are the board's rows of Preferences now.
func (b *BoardBridge) Prefs() BoardPrefs {
	if b.prefs == nil {
		return BoardPrefs{}
	}
	tr := b.tr()
	prefs, known := b.prefs.Current()
	out := BoardPrefs{Shown: true,
		Show: BoardPrefSwitch{Title: board.ShowBoardSetting(tr), Subtitle: board.ShowBoardSettingSubtitle(tr),
			On: !known || prefs.Enabled, Enabled: known},
		Windows: BoardPrefWindows{Title: board.WindowsSetting(tr), Description: board.WindowsSettingSubtitle(tr),
			Enabled: known && prefs.Enabled},
	}
	windows := b.shownWindows()
	for _, st := range board.States {
		n := windowOf(windows, st)
		out.Windows.Rows = append(out.Windows.Rows, BoardPrefWindow{State: string(st.API()),
			Title: board.StateName(st, tr), Subtitle: board.Days(n, tr), Value: n, Min: 1, Max: api.MaxBoardWindowDays})
	}
	out.Triage = b.triagePrefs(prefs, known)
	out.About = b.aboutYou()
	return out
}

// triagePrefs is the board's triage group (boardGroupFor): turning off is
// always possible once the daemon's preferences are known, turning on
// needs a triage that can run; automatic triage only with consent, its
// interval and cap only while it is on; nothing while consent is being
// given.
func (b *BoardBridge) triagePrefs(prefs api.BoardPreferences, known bool) BoardPrefTriage {
	a := b.assistant
	if a == nil {
		return BoardPrefTriage{}
	}
	tr := b.tr()
	v := a.view
	if !v.Offered() {
		return BoardPrefTriage{}
	}
	ready := v.Control == boardtriage.ControlTriage || v.Control == boardtriage.ControlStop
	consent := a.triage.ConsentGiven()
	if a.giving {
		consent = a.givingOn
	}
	auto := known && prefs.AutoTriage
	minutes, cases := api.DefaultBoardAutoTriageMinutes, api.DefaultBoardAutoTriageDailyCases
	if known {
		minutes, cases = prefs.AutoTriageMinutes, prefs.AutoTriageDailyCases
	}
	schedule := known && consent && auto && ready && !a.giving
	return BoardPrefTriage{Shown: true,
		// The group's title and the status row's are preferences.blp's.
		Title: b.host.T("Board"), StatusTitle: b.host.T("Status"),
		Description: boardtriage.SettingsDescription(v, tr), Status: boardtriage.SettingsStatus(v),
		Consent: BoardPrefSwitch{Title: board.TriageSettingsConsent(tr), Subtitle: board.TriageSettingsConsentSubtitle(tr),
			On: consent, Enabled: known && !a.giving && (ready || consent)},
		Model:    b.triageModel(),
		Accounts: b.triageAccountRows(prefs, known),
		Auto: BoardPrefSwitch{Title: board.TriageSettingsAutomatic(tr), On: auto,
			Enabled: known && !a.giving && (auto || (consent && ready))},
		Interval: prefChoice(board.TriageSettingsInterval(tr), boardTriageIntervals, minutes,
			func(m int) string { return board.TriageInterval(m, tr) }, schedule),
		Daily: prefChoice(board.TriageSettingsDaily(tr), boardTriageDailyCaps, cases,
			func(n int) string { return board.TriageDailyCap(n, tr) }, schedule),
		Usage: BoardPrefUsage{Shown: v.UsageShown, Title: board.TriageSettingsUsage(tr), Value: v.UsageValue,
			Detail: v.UsageDetail, ToolTip: v.UsageToolTip},
	}
}

// triageModel is the row Model (bindProviderModel with Claude Code):
// assistant.Models by name, the one of board-triage-model chosen; it can
// be chosen whenever the group shows (the next run takes it). Its values
// are the models' positions. Over an AI provider account the row hides:
// the account's dialog in Integrations chooses its board model. Over
// ChatGPT: Codex's catalogue with the provider's default first
// (board-triage-chatgpt-model), the values the entries' positions.
func (b *BoardBridge) triageModel() BoardPrefChoice {
	tr := b.tr()
	current := assistant.ParseModel(b.readString(keyBoardTriageModel))
	c := BoardPrefChoice{Title: assistant.PanelTexts(tr).Model, Enabled: true}
	if a := b.assistant; a != nil && a.ai.source() == assistant.SourceAccount {
		c.Hidden, c.Enabled = true, false
	}
	if a := b.assistant; a != nil && a.ai.source() == assistant.SourceChatGPT {
		ids, labels, index, subtitle := a.ai.chatGPTModelChoice(tr, a.ai.keys().boardModel)
		c.Options, c.Index, c.Subtitle = labels, index, subtitle
		for i := range ids {
			c.Values = append(c.Values, i)
		}
		return c
	}
	for i, m := range assistant.Models {
		c.Options = append(c.Options, assistant.ModelName(tr, m))
		c.Values = append(c.Values, i)
		if m == current {
			c.Index = i
		}
	}
	return c
}

// triageAccountRows is Triage These Accounts (bindTriageAccounts' update):
// a switch per account the triage can read (a calendar-only CalDAV
// account never is), its line once the daemon's preferences are known
// (None only once the accounts are in: before that every list would look
// like one of gone accounts).
func (b *BoardBridge) triageAccountRows(prefs api.BoardPreferences, known bool) BoardPrefAccounts {
	tr := b.tr()
	out := BoardPrefAccounts{Title: board.TriageSettingsAccounts(tr), Rows: []BoardPrefAccount{}}
	for _, a := range boardtriage.TriageCandidates(b.triageAccounts) {
		out.Rows = append(out.Rows, BoardPrefAccount{ID: string(a.ID),
			Title: integrations.RowFor(a, tr).Title, On: boardtriage.TriageAccountChecked(prefs.TriageAccounts, a)})
	}
	out.Enabled = known && len(out.Rows) > 0
	if known {
		switch boardtriage.TriageAccountsSubtitle(prefs.TriageAccounts, b.triageAccounts) {
		case boardtriage.TriageAccountsAll:
			out.Subtitle = board.TriageSettingsAccountsAll(tr)
		case boardtriage.TriageAccountsNone:
			if b.triageAccounts != nil {
				out.Subtitle = board.TriageSettingsAccountsNone(tr)
			}
		}
	}
	return out
}

// listTriageAccounts asks for the accounts of Triage These Accounts
// (bindTriageAccounts' reload): only with the triage there; a list that
// fails keeps the last one.
func (b *BoardBridge) listTriageAccounts() {
	if b.assistant == nil || b.rpc == nil || b.stopped {
		return
	}
	b.triageAccountsGen++
	my := b.triageAccountsGen
	rpc := b.rpc
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), triageAccountsTimeout)
		defer cancel()
		var res api.AccountListResult
		err := rpc.Call(ctx, api.MethodAccountList, api.AccountListParams{}, &res)
		b.loop.Post(func() {
			if b.stopped || my != b.triageAccountsGen || err != nil {
				return
			}
			b.triageAccounts = slices.Clone(res.Accounts)
			if b.triageAccounts == nil {
				b.triageAccounts = []api.Account{}
			}
			b.prefsChanged()
		})
	}()
}

// setTriageAccount is an account's switch of Triage These Accounts: the
// list written, unless the last checked account would be unchecked.
func (b *BoardBridge) setTriageAccount(id string, on bool) bool {
	prefs, known := b.prefs.Current()
	if !known || b.assistant == nil {
		return false
	}
	next, ok := boardtriage.ToggleTriageAccount(prefs.TriageAccounts, b.triageAccounts, api.AccountID(id), on)
	if !ok {
		// The last checked account stays checked.
		b.prefsChanged()
		return false
	}
	b.prefs.SetTriageAccounts(next, nil)
	return true
}

// aiEnter: Preferences → AI came up: the board is listed again, so the
// tokens of the last 24 hours are current, and its accounts asked again
// (bindBoardTriage's relist).
func (b *BoardBridge) aiEnter() bool {
	if b.prefs == nil || b.stopped {
		return false
	}
	if a := b.assistant; a != nil {
		a.triage.RelistBoard()
	}
	b.listTriageAccounts()
	return true
}

// prefChoice is a choice row of values with selected among them (one
// another client chose shows as it is: choiceValues).
func prefChoice(title string, values []int, selected int, label func(int) string, enabled bool) BoardPrefChoice {
	if !slices.Contains(values, selected) {
		values = append(slices.Clip(values), selected)
	}
	c := BoardPrefChoice{Title: title, Values: values, Index: slices.Index(values, selected), Enabled: enabled}
	for _, v := range values {
		c.Options = append(c.Options, label(v))
	}
	return c
}

// prefsEnter: the Preferences page shows: the daemon's preferences asked
// for should none have come yet, Claude Code's sign-in looked at again.
// reloadPrefs reads the board's preferences again after a change of
// every account (board.setPreferences here, in another window or on
// another computer of the sync group): Preferences → AI → Board and the
// automatic triage follow them. Preferences never read, or being written
// (their answer brings the stored ones), are left.
func (b *BoardBridge) reloadPrefs(n api.BoardChangedNotification) {
	if b.prefs == nil || b.stopped || len(n.AccountIDs) > 0 {
		return
	}
	if _, known := b.prefs.Current(); known && b.prefs.Idle() {
		b.prefs.Load(nil)
	}
}

func (b *BoardBridge) prefsEnter() bool {
	if b.prefs == nil || b.stopped {
		return false
	}
	b.prefsShown = true
	if _, known := b.prefs.Current(); !known {
		b.prefs.Load(nil)
	}
	// What the profile holds may be older than the page (bindProfile).
	if b.profile != nil {
		b.profile.Refresh()
	}
	if a := b.assistant; a != nil {
		a.triage.CheckSignIn()
	}
	b.prefsOut.last = nil
	b.prefsChanged()
	return true
}

// prefsLeave: the page went: a step not written yet still goes.
func (b *BoardBridge) prefsLeave() bool {
	if b.prefs == nil {
		return false
	}
	if b.prefsWindows != nil {
		b.writeWindows()
	}
	// What is typed in About You is saved as the dialog closes.
	b.flushProfile()
	b.prefsShown = false
	return true
}

// prefsSet is a row changed by the user.
func (b *BoardBridge) prefsSet(row string, on bool, value int) bool {
	p := b.prefs
	if p == nil || b.stopped {
		return false
	}
	prefs, known := p.Current()
	switch {
	case row == "show":
		if !known {
			return false
		}
		if on {
			p.SetEnabled(true, nil)
			return true
		}
		// Turned off, nothing runs on its own either.
		p.Update(false, func(bp *api.BoardPreferences) {
			bp.Enabled = false
			bp.AutoTriage = false
		}, nil)
		return true
	case strings.HasPrefix(row, "window:"):
		nick := strings.TrimPrefix(row, "window:")
		i := slices.IndexFunc(board.States, func(st board.State) bool { return string(st.API()) == nick })
		if !known || !prefs.Enabled || i < 0 || value < 1 || value > api.MaxBoardWindowDays {
			return false
		}
		w := withWindow(b.shownWindows(), board.States[i], value)
		b.prefsWindows = &w
		b.prefsTimer++
		gen := b.prefsTimer
		b.loop.After(boardWindowsDebounce, func() {
			if gen == b.prefsTimer && b.prefsWindows != nil && !b.stopped {
				b.writeWindows()
			}
		})
		b.prefsChanged()
		return true
	case row == "triageConsent":
		return b.setTriageConsent(on)
	case row == "triageModel" && b.assistant != nil && b.assistant.ai.source() == assistant.SourceChatGPT:
		ai := b.assistant.ai
		current := ai.keys().boardModel
		ids, _, _, _ := ai.chatGPTModelChoice(b.tr(), current)
		if value < 0 || value >= len(ids) || ids[value] == current {
			return false
		}
		b.writeString(keyBoardChatGPTModel, ids[value])
		ai.chatGPTKeysChanged()
		b.prefsChanged()
		return true
	case row == "triageModel":
		if b.assistant == nil || b.triageModel().Hidden || value < 0 || value >= len(assistant.Models) {
			return false
		}
		m := assistant.Models[value]
		if m == assistant.ParseModel(b.readString(keyBoardTriageModel)) {
			return false
		}
		b.writeString(keyBoardTriageModel, string(m))
		b.prefsChanged()
		return true
	case strings.HasPrefix(row, "triageAccount:"):
		return b.setTriageAccount(strings.TrimPrefix(row, "triageAccount:"), on)
	case row == "gender" || row == "share":
		return b.profileSet(row, on, value)
	case row == "autoTriage":
		if !known || prefs.AutoTriage == on {
			return false
		}
		p.Update(false, func(bp *api.BoardPreferences) { bp.AutoTriage = on }, nil)
		return true
	case row == "triageInterval":
		if !known || value <= 0 || prefs.AutoTriageMinutes == value {
			return false
		}
		p.Update(false, func(bp *api.BoardPreferences) { bp.AutoTriageMinutes = value }, nil)
		return true
	case row == "triageDaily":
		if !known || value <= 0 || prefs.AutoTriageDailyCases == value {
			return false
		}
		p.Update(false, func(bp *api.BoardPreferences) { bp.AutoTriageDailyCases = value }, nil)
		return true
	}
	return false
}

// writeWindows tells the daemon the windows the rows show.
func (b *BoardBridge) writeWindows() {
	w := *b.prefsWindows
	b.prefsWindows = nil
	b.prefsTimer++
	prefs, known := b.prefs.Current()
	if known && w != prefs.Windows {
		b.prefs.SetWindows(w, nil)
	}
	b.prefsChanged()
}

// setTriageConsent is the consent switch (bindBoardTriage): turned on, it
// asks "Let the Assistant Triage the Board?" first unless consent is
// given already, then gives it; turned off, the consent is withdrawn (a
// run stops, automatic triage goes off).
func (b *BoardBridge) setTriageConsent(on bool) bool {
	a := b.assistant
	if a == nil || a.giving {
		return false
	}
	c := a.triage
	if !on {
		c.WithdrawConsent()
		b.prefsChanged()
		return true
	}
	a.giving, a.givingOn = true, true
	b.prefsChanged()
	finish := func(bool) {
		a.giving, a.givingOn = false, false
		b.prefsChanged()
	}
	if !c.NeedsConsent() {
		c.GiveConsent(false, finish)
		return true
	}
	b.askConsent(true, func(allowed bool) {
		if !allowed || b.stopped {
			finish(false)
			return
		}
		c.GiveConsent(false, finish)
	})
	return true
}
