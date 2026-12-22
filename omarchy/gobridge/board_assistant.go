// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"encoding/json"
	"log/slog"
	"os"
	"path/filepath"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/boardreply"
	"github.com/schotek/malachi/ui/internal/boardtriage"
	"github.com/schotek/malachi/ui/internal/chatgpt"
	"github.com/schotek/malachi/ui/internal/mcpsetup"
)

// Part 4 of the Board: the user's assistant behind the board's triage and
// Suggest Reply, the GTK window's Assistant as far as the board needs it
// (ui/internal/window/board_triage.go AttachBoardTriage,
// board_suggest_reply.go AttachBoardReply, board_triage_button.go,
// board_auto_start.go). The logic is the GTK client's own:
// boardtriage.Controller (one run at a time, its consent, its View: the
// Triage control's title, state, progress and tooltip), its Scheduler
// (automatic triage) and boardreply.Controller (Suggest Reply). Here they
// are only made and wired.
//
// The assistant is the provider in effect (assistant-provider,
// ai_provider.go): Claude Code on this computer (assistantpanel.Locator
// finds it, assistantpanel.Request runs it with the malachi-mcp bridge,
// the daemon builds the prompts with assistant.prompt), or an AI provider
// account, over which the daemon runs the assistant itself (the board's
// model is the account's BoardModel, chosen on its dialog; the consents
// are the account's; the board's words of Claude Code are the account's,
// providerBoardTranslator; Set Up in Integrations… opens the account's
// dialog: the event "board.editAccount"). It exists only once the
// application attached it (AttachAssistant, from omboardAssistant:
// MailApp in a real run, never the C++ tests nor the samples), so that
// nothing of a test ever looks for, or starts, an assistant; the Go tests
// attach it with a stand-in claude, a fake daemon and a fake
// registration. Over ChatGPT (Codex, chatgpt.go) the triage runs Codex
// with the board's own model and consent (boardProvider,
// boardProviderSettings), Suggest Reply the panel's provider, and the
// triage's Sign In… is ChatGPT's sign-in in the browser.
//
// As in GTK the triage is available with the Assistant shown
// (assistant-menu, and the bridge registered in a Claude app:
// assistant.Shown) and the In App target (assistant-target "app",
// boardtriage.TriageAvailable); Suggest Reply under the same rule
// (boardreply.ReplyAvailable). A manual run without consent, and the
// first Suggest Reply ever, ask (the event "board.consent", answered with
// the action consent). Automatic triage needs the board's data even
// before the Board shows: the board's source is then made without
// showing it (board_auto_start.go). A manual run's end is a toast.

// The assistant's settings keys (the gschema's names).
const (
	keyAssistantMenu       = "assistant-menu"
	keyAssistantTarget     = "assistant-target"
	keyAssistantModel      = "assistant-model"
	keyAssistantClaudePath = "assistant-claude-path"
	keyAssistantConsent    = "assistant-consent"
	keyAssistantProvider   = "assistant-provider"
	keyBoardTriageConsent  = "board-triage-consent"
	keyBoardTriageModel    = "board-triage-model"
)

// The events of the assistant (boardbridge.h).
const (
	// eventBoardConsent asks the user before mail goes to the assistant:
	// BoardConsent; the answer is the action consent {allowed}.
	eventBoardConsent = "board.consent"
	// eventBoardOpenURL is a web page for the desktop's browser (Get
	// Claude Code…).
	eventBoardOpenURL = "board.openUrl"
	// eventBoardEditAccount opens the dialog of the AI provider account
	// the assistant runs on (Set Up in Integrations…: editAIAccount),
	// ReplaceKey on its key field when the provider refused it.
	eventBoardEditAccount = "board.editAccount"
	// eventBoardAlert is a failure the window shows as a sheet with one
	// answer (BoardAlert): a manual triage whose request did not fit the
	// model's context window, which a toast would not explain.
	eventBoardAlert = "board.alert"
)

// BoardAlert is a failure's sheet: a heading and the body that says
// what to do.
type BoardAlert struct {
	Heading string `json:"heading"`
	Body    string `json:"body"`
}

// editAccountEvent is an account's dialog to open.
type editAccountEvent struct {
	Account    string `json:"account"`
	ReplaceKey bool   `json:"replaceKey"`
}

// tokenDigitSeparator groups the digits of token counts (board_triage.go).
const tokenDigitSeparator = " "

// BoardAssistantConfig is how the board reaches the user's assistant;
// every field may be left empty.
type BoardAssistantConfig struct {
	// Bridge is malachi-mcp beside the application ("" none: the triage
	// stays hidden, as GTK's Assistant without a bridge).
	Bridge string `json:"bridge"`
	// Socket is the daemon's socket for the bridge ("" the bridge's
	// default).
	Socket string `json:"socket"`
	// Language is the UI language as a BCP 47 tag ("cs"), which the model
	// answers in.
	Language string `json:"language"`
	// Env is Claude Code's environment (filtered by assistant.ChildEnv);
	// nil: this process's. Dir is its private working directory; "": the
	// GTK client's, ~/.cache/malachi/assistant.
	Env []string `json:"-"`
	Dir string   `json:"-"`
	// Registered asks whether the bridge is registered in a Claude app
	// and calls done on any goroutine (ok false: it could not be told);
	// nil: malachi-mcp status (mcpsetup.Query).
	Registered func(bridge string, done func(registered, ok bool)) `json:"-"`
	// Prompter builds the prompts; nil: the daemon's assistant.prompt.
	Prompter assistantpanel.Prompter `json:"-"`
	Log      *slog.Logger            `json:"-"`
	// AI is the provider choice and the AI provider accounts
	// (ai_provider.go), the Assistant's too; nil: one of the board's own.
	AI *aiProviders `json:"-"`
}

// boardAssistant is the attached assistant.
type boardAssistant struct {
	cfg       BoardAssistantConfig
	ai        *aiProviders
	locator   *assistantpanel.Locator
	triage    *boardtriage.Controller
	scheduler *boardtriage.Scheduler
	reply     *boardreply.Controller
	// view is the triage's View as of its last change (board_triage_button.go
	// triageView: View looks for Claude Code on disk).
	view       boardtriage.View
	removes    []func()
	replyToken *board.ObserverToken
	// registered: the bridge is registered in a Claude app, as last asked;
	// querying: the question is on its way.
	registered bool
	querying   bool
	// consent is the question on its way: what its answer runs.
	consent func(bool)
	// autoQueued: the board's source is to be made for automatic triage
	// (board_auto_start.go boardAutoStart).
	autoQueued bool
	// giving: Preferences' consent switch gives the consent (the question,
	// then the daemon); givingOn what the switch shows meanwhile.
	giving, givingOn bool
}

// BoardConsent is the question before mail goes to the assistant
// (widget.AskTriageConsent, AskAssistantConsent): Allow is the panel's
// button, the other one the usual Cancel.
type BoardConsent struct {
	Heading string `json:"heading"`
	Body    string `json:"body"`
	Allow   string `json:"allow"`
}

// urlEvent is a web page to open.
type urlEvent struct {
	URL string `json:"url"`
}

// boardSettings are the assistant's settings over the host
// (boardtriage.Settings, assistantpanel.Settings).
type boardSettings struct{ b *BoardBridge }

var _ boardtriage.Settings = boardSettings{}

func (s boardSettings) AssistantModel() assistant.Model {
	return assistant.ParseModel(s.b.readString(keyAssistantModel))
}
func (s boardSettings) AssistantConsent() bool       { return s.b.readBool(keyAssistantConsent, false) }
func (s boardSettings) SetAssistantConsent(v bool)   { s.b.writeBool(keyAssistantConsent, v) }
func (s boardSettings) AssistantClaudePath() string  { return s.b.readString(keyAssistantClaudePath) }
func (s boardSettings) BoardTriageConsent() bool     { return s.b.readBool(keyBoardTriageConsent, false) }
func (s boardSettings) SetBoardTriageConsent(v bool) { s.b.writeBool(keyBoardTriageConsent, v) }
func (s boardSettings) BoardTriageModel() assistant.Model {
	return assistant.ParseModel(s.b.readString(keyBoardTriageModel))
}

// writeBool writes a boolean key of the settings.
func (b *BoardBridge) writeBool(key string, value bool) {
	if raw, err := json.Marshal(value); err == nil {
		b.host.Setting(key, raw)
	}
}

// AttachAssistant makes the board's triage and Suggest Reply over cfg,
// once (Assistant.AttachBoardTriage and AttachBoardReply): the controllers,
// their sign-in asked, the automatic schedule started. False for the
// samples, after Stop, without a daemon, or a second time.
func (b *BoardBridge) AttachAssistant(cfg BoardAssistantConfig) bool {
	if b.samples || b.stopped || b.assistant != nil || b.rpc == nil || b.prefs == nil {
		return false
	}
	log := cfg.Log
	if log == nil {
		log = slog.New(slog.DiscardHandler)
	}
	if cfg.Env == nil {
		cfg.Env = os.Environ()
	}
	if cfg.Dir == "" {
		if dir, err := os.UserCacheDir(); err == nil {
			cfg.Dir = filepath.Join(dir, "malachi", "assistant")
		}
	}
	if cfg.Prompter == nil {
		cfg.Prompter = assistantpanel.NewPrompter(b.rpc)
	}
	if cfg.Registered == nil {
		cfg.Registered = queryRegistered
	}
	b.language = cfg.Language
	if cfg.AI == nil {
		cfg.AI = newAIProviders(b.host, b.loop, b.rpc, log)
	}
	a := &boardAssistant{cfg: cfg, ai: cfg.AI}
	raw := boardSettings{b}
	a.locator = assistantpanel.NewLocator(raw, cfg.Env, b.loop, cfg.Dir, log)
	// The consents and the Locator over the provider in effect
	// (providerSettings, providerLocator of the GTK window).
	settings := providerConsents{ai: a.ai, raw: raw}
	locator := aiLocator{ai: a.ai, claude: a.locator}
	provider := func() assistantpanel.Provider { return a.ai.current(b.tr()) }
	// The triage's own over ChatGPT: the board's model and consent
	// (Assistant.boardProvider).
	triageProvider := func() assistantpanel.Provider { return a.ai.boardProvider(b.tr()) }
	// One request each, not the panel's (newRequest).
	request := func(provider func() assistantpanel.Provider) *assistantpanel.Request {
		return assistantpanel.NewRequest(assistantpanel.RequestConfig{
			Prompter: cfg.Prompter, Language: func() string { return b.language },
			Settings: raw, Locator: a.locator, Loop: b.loop, Log: log, Directory: cfg.Dir, Env: cfg.Env,
			Provider: provider,
		})
	}
	available := func() bool { return !b.stopped && b.assistantAvailable() }
	a.triage = boardtriage.New(boardtriage.Config{
		Caller: b.rpc, Settings: providerConsents{ai: a.ai, raw: raw, board: true}, Locator: locator,
		Preferences: b.prefs, Request: request(triageProvider),
		Loop: b.loop, Log: log, Translator: providerBoardTranslator{a.ai, b.tr()}, Bridge: cfg.Bridge,
		Socket: cfg.Socket, Available: available, Location: b.loc,
		Number: func(n int64) string { return boardtriage.GroupDigits(n, tokenDigitSeparator) },
	})
	a.triage.Source = a.ai.triageSource
	// ChatGPT's board model (the run's model id); Claude Code's is the
	// settings', an account's the daemon's.
	a.triage.ModelID = func() string {
		if a.ai.source() == assistant.SourceChatGPT {
			return a.ai.keys().boardModel
		}
		return ""
	}
	// A consent given to another provider (or account configuration)
	// never counts (ConsentIdentity: the runtime generation).
	a.triage.ConsentIdentity = func() int { return a.ai.generation }
	a.triage.Consent = func(done func(bool)) { b.askConsent(true, done) }
	a.triage.OnRefresh = b.refreshSource
	a.reply = boardreply.NewController(boardreply.Config{
		Caller: b.rpc, Settings: settings, Locator: locator, Request: request(provider), Loop: b.loop, Log: log,
		Bridge: cfg.Bridge, Socket: cfg.Socket, Available: available,
	})
	a.reply.Consent = func(done func(bool)) { b.askConsent(false, done) }
	a.reply.OnRefresh = b.refreshSource
	b.assistant = a
	a.removes = append(a.removes,
		a.triage.Observe(b.triageChanged),
		// A manual run's own result (OnManualRunEnded).
		a.triage.ObserveEnded(b.triageEnded),
	)
	a.replyToken = a.reply.Observe(b.changed)
	a.removes = append(a.removes, a.ai.observe(b.providerChanged))
	// The accounts, when one is chosen and nobody listed them yet (the
	// Assistant lists them for its choice anyway).
	if !a.ai.known && assistant.IsAccountProvider(b.readString(keyAssistantProvider)) {
		a.ai.refresh()
	}
	a.triage.CheckSignIn()
	a.reply.CheckSignIn()
	a.scheduler = boardtriage.NewScheduler(a.triage, b.loop, log)
	a.scheduler.Start()
	a.view = a.triage.View()
	b.queryRegistered()
	b.autoStart()
	b.changed()
	return true
}

// stopAssistant ends the triage and Suggest Reply as the application quits
// (StopBoardTriage, StopBoardReply): the schedule stops, a run or a
// request under way ends as cancelled. Nothing is waited for: the
// daemon's calls go through the main thread this runs on, and the daemon
// ends a run it was not told about itself.
func (b *BoardBridge) stopAssistant() {
	a := b.assistant
	if a == nil {
		return
	}
	a.scheduler.Stop()
	a.triage.CancelAndEnd(0)
	a.triage.Close()
	a.reply.CancelAndCleanUp(0)
	a.reply.Close()
	for _, r := range a.removes {
		r()
	}
	a.removes = nil
	a.replyToken.Cancel()
	if a.consent != nil {
		a.consent = nil
	}
}

// assistantAvailable is Config.Available: the Assistant shown with the In
// App target (boardtriage.TriageAvailable, boardreply.ReplyAvailable);
// shown is assistant-menu with the bridge registered (assistant.Shown),
// or assistant-menu alone with another provider than Claude Code and In
// App (the daemon or Codex runs the bridge).
func (b *BoardBridge) assistantAvailable() bool {
	a := b.assistant
	if a == nil {
		return false
	}
	source := a.ai.source()
	nick := b.readString(keyAssistantTarget)
	if nick == "" {
		// Not stored: the gschema's default, In App.
		nick = string(assistant.App)
	}
	target := assistant.ParseTarget(nick)
	if target != assistant.App && target != assistant.Code {
		// gtkTarget: a target this client does not support reads as Code.
		target = assistant.Code
	}
	shown := assistant.Shown(b.readBool(keyAssistantMenu, true), a.registered)
	if source != assistant.SourceClaude && target == assistant.App {
		shown = b.readBool(keyAssistantMenu, true)
	}
	return boardtriage.TriageAvailable(shown, target)
}

// providerChanged follows the provider in effect: a new runtime
// generation ends a run or a reply under way and asks availability, the
// consent and the sign-in again (runtimeChanged of the GTK Assistant);
// else availability and the sign-in only (an account's state, the other
// accounts).
func (b *BoardBridge) providerChanged(runtime bool) {
	a := b.assistant
	if a == nil || b.stopped {
		return
	}
	if runtime {
		a.triage.Cancel()
		a.triage.SettingsChanged()
		a.reply.Cancel()
	}
	a.triage.AvailabilityChanged()
	a.triage.CheckSignIn()
	a.reply.AvailabilityChanged()
	a.reply.CheckSignIn()
	b.changed()
	b.prefsChanged()
}

// assistantSettingChanged follows the assistant's keys changed elsewhere:
// the consents (SettingsChanged), what makes it available and where
// Claude Code is (AvailabilityChanged), the triage's model (its row).
func (b *BoardBridge) assistantSettingChanged(key string) {
	a := b.assistant
	if a == nil || b.stopped {
		return
	}
	switch key {
	case keyAssistantConsent, keyBoardTriageConsent:
		a.triage.SettingsChanged()
		b.changed()
		b.prefsChanged()
	case keyAssistantProvider:
		// Another provider: automatic triage never silently follows it,
		// and the daemon's assistant preference stays only with the new
		// provider's board consent (boardtriage ProviderChanged); the
		// provider itself is made anew (ai.settingChanged tells
		// providerChanged).
		a.ai.settingChanged()
		a.triage.ProviderChanged(true)
		a.reply.AvailabilityChanged()
		b.changed()
		b.prefsChanged()
	case keyAssistantMenu, keyAssistantTarget, keyAssistantClaudePath:
		a.triage.AvailabilityChanged()
		a.reply.AvailabilityChanged()
		b.changed()
	case keyBoardTriageModel:
		// Preferences → AI → Board → Model.
		b.prefsChanged()
	case keyAssistantCodexPath, keyAssistantChatGPTModel, keyAssistantChatGPTConsent, keyBoardChatGPTModel,
		keyBoardChatGPTConsent:
		// ChatGPT's (initChatGPT's OnChanged): the board's consent asks
		// the triage again, the rest is a new runtime generation
		// (providerChanged).
		a.ai.chatGPTKeysChanged()
		if key == keyBoardChatGPTConsent {
			a.triage.SettingsChanged()
		}
		b.changed()
		b.prefsChanged()
	}
}

// queryRegistered asks malachi-mcp whether it is registered in a Claude
// app: the Assistant menu's query (assistant.go queryStatus), on a
// goroutine.
func queryRegistered(bridge string, done func(registered, ok bool)) {
	queryStatus(bridge, func(st mcpsetup.Status, ok bool) { done(ok && st.Registered(), ok) })
}

// queryRegistered asks the bridge again, unless a question is on its way;
// a changed answer makes the triage and Suggest Reply look again whether
// they are available. A failed answer keeps the last one.
func (b *BoardBridge) queryRegistered() {
	a := b.assistant
	if a == nil || a.querying || a.cfg.Bridge == "" || b.stopped {
		return
	}
	a.querying = true
	a.cfg.Registered(a.cfg.Bridge, func(registered, ok bool) {
		b.loop.Post(func() {
			a.querying = false
			if b.stopped || !ok || registered == a.registered {
				return
			}
			a.registered = registered
			a.triage.AvailabilityChanged()
			a.reply.AvailabilityChanged()
			b.changed()
		})
	})
}

// triageChanged is the triage's Observe: its View read once (the Triage
// control and the state use the copy), automatic triage's need for the
// board's data looked at, the state published.
func (b *BoardBridge) triageChanged() {
	a := b.assistant
	if a == nil || b.stopped {
		return
	}
	a.view = a.triage.View()
	b.autoStart()
	b.changed()
	b.prefsChanged()
}

// triageEnded is a run that ended: a manual run's result is a toast, unless
// the user declined the consent, or a sheet (eventBoardAlert) when its
// request did not fit the model's context window; an automatic run's is
// the status line's (manualRunToasts). The state still says the run is active here: the
// result is read once it changed, right after.
func (b *BoardBridge) triageEnded() {
	a := b.assistant
	e, ok := a.triage.LastEnded()
	if !ok || e.Trigger != boardtriage.Manual || (e.Failed && e.Failure == board.FailDeclined) {
		return
	}
	if e.Failed && e.Failure == board.FailPromptTruncated {
		b.loop.Post(func() {
			if b.stopped {
				return
			}
			tr := b.tr()
			b.emit(eventBoardAlert, BoardAlert{
				Heading: board.TriageFailed(board.FailPromptTruncated, tr),
				Body:    assistant.APIFailureTexts(tr).PromptTruncated,
			})
		})
		return
	}
	b.loop.Post(func() {
		if b.stopped {
			return
		}
		if text := a.triage.View().Result; text != "" {
			b.emit(eventBoardToast, textEvent{Text: text})
		}
	})
}

// autoStart makes the board's source when automatic triage wants its data
// and the Board has not shown yet (watchBoardAutoStart): once, after the
// notification that asked for it.
func (b *BoardBridge) autoStart() {
	a := b.assistant
	if a == nil || a.autoQueued || b.ctl != nil || b.stopped || !a.triage.WantsBoardData() {
		return
	}
	a.autoQueued = true
	b.loop.Post(func() {
		if b.ctl == nil && !b.stopped && a.triage.WantsBoardData() {
			b.ensure()
		}
		a.autoQueued = false
	})
}

// boardSnapshot is every listing of the daemon's source for the triage
// (BoardTriage.BoardChanged).
func (b *BoardBridge) boardSnapshot(s board.Snapshot) {
	if a := b.assistant; a != nil && !b.stopped {
		a.triage.BoardChanged(triageSnapshot(s))
	}
}

// refreshSource lists the board again (the triage's and Suggest Reply's
// OnRefresh).
func (b *BoardBridge) refreshSource() {
	if b.src != nil && !b.stopped {
		b.src.Refresh()
	}
}

// askConsent asks the user before mail goes to the assistant: the triage's
// question (triage) or the panel's; an earlier question still open is
// answered no.
func (b *BoardBridge) askConsent(triage bool, done func(bool)) {
	a := b.assistant
	if a == nil || b.stopped {
		done(false)
		return
	}
	if prev := a.consent; prev != nil {
		a.consent = nil
		prev(false)
	}
	// A yes given after the runtime changed counts as no
	// (AskAssistantConsent, askTriageConsent).
	gen := a.ai.generation
	a.consent = func(ok bool) { done(ok && gen == a.ai.generation) }
	tr := b.tr()
	// The provider in effect asks in its own words: Claude's, or the
	// account dialog's by its provider's kind and the board's naming
	// where the mail goes.
	q := a.ai.consentQuestion(tr)
	if triage {
		q = a.ai.triageConsentQuestion(tr)
	}
	b.emit(eventBoardConsent, q)
}

// answerConsent is the question's answer; false when none is open.
func (b *BoardBridge) answerConsent(allowed bool) bool {
	a := b.assistant
	if a == nil || a.consent == nil {
		return false
	}
	done := a.consent
	a.consent = nil
	done(allowed)
	return true
}

// BoardTriageControl is the Triage control in the board's header
// (board_triage_button.go renderTriageButton): Shown when triage is
// offered; Control what a click does ("triage" starts a run, "stop" stops
// it, "install" opens Claude Code's page, "signIn" runs its sign-in,
// "unavailable" nothing); Title, Enabled and ToolTip the button's;
// Running with Progress the activity beside it.
type BoardTriageControl struct {
	Shown    bool   `json:"shown"`
	Control  string `json:"control"`
	Title    string `json:"title"`
	Enabled  bool   `json:"enabled"`
	ToolTip  string `json:"toolTip"`
	Running  bool   `json:"running"`
	Progress string `json:"progress"`
}

// controlNick is a control's name for the window.
func controlNick(c boardtriage.Control) string {
	switch c {
	case boardtriage.ControlTriage:
		return "triage"
	case boardtriage.ControlStop:
		return "stop"
	case boardtriage.ControlGetClaudeCode:
		return "install"
	case boardtriage.ControlSignIn:
		return "signIn"
	case boardtriage.ControlUnavailable:
		return "unavailable"
	}
	return ""
}

// triageControlOf is the Triage control now: the samples' inert preview
// (shown while their assistant's notes are on and the board is), else the
// triage's View.
func (b *BoardBridge) triageControlOf(vm board.ViewModel) BoardTriageControl {
	if b.samples {
		t := board.Triage(b.tr())
		return BoardTriageControl{Shown: vm.AssistantOn && vm.Phase != board.PhaseOff, Control: "triage", Title: t,
			Enabled: true, ToolTip: t}
	}
	a := b.assistant
	if a == nil {
		return BoardTriageControl{}
	}
	v := a.view
	if !v.Offered() {
		return BoardTriageControl{}
	}
	return BoardTriageControl{Shown: true, Control: controlNick(v.Control), Title: v.Title, Enabled: v.Enabled,
		ToolTip: v.ToolTip, Running: v.Running, Progress: v.Progress}
}

// triageClicked is a click on the Triage control (onTriageClicked): the
// samples say it is not in this preview; else, by the controller's View of
// this moment, a manual run starts or stops, Claude Code's page opens, or
// its own sign-in runs.
func (b *BoardBridge) triageClicked() bool {
	if b.samples {
		b.emit(eventBoardToast, textEvent{Text: board.Later(b.tr())})
		return true
	}
	a := b.assistant
	if a == nil {
		return false
	}
	switch a.triage.View().Control {
	case boardtriage.ControlTriage:
		a.triage.Start(boardtriage.Manual, 0)
	case boardtriage.ControlStop:
		a.triage.Cancel()
	case boardtriage.ControlGetClaudeCode, boardtriage.ControlSignIn:
		if a.ai.source() == assistant.SourceAccount {
			// Set Up in Integrations…: the account's dialog, on its key
			// when the provider refused it (onTriageClicked).
			acc, ok := a.ai.account()
			if !ok {
				return false
			}
			b.emit(eventBoardEditAccount, editAccountEvent{Account: string(acc.ID),
				ReplaceKey: acc.State.Status == api.SyncAuthRequired})
			return true
		}
		if a.ai.source() == assistant.SourceChatGPT {
			return b.chatGPTClicked(a.triage.View().Control == boardtriage.ControlGetClaudeCode)
		}
		if a.triage.View().Control == boardtriage.ControlGetClaudeCode {
			b.emit(eventBoardOpenURL, urlEvent{URL: assistant.InstallURL})
			return true
		}
		a.locator.SignIn(func(r assistantpanel.SignInResult) {
			if b.stopped {
				return
			}
			switch r.Outcome {
			case assistantpanel.SignInFailed:
				b.emit(eventBoardToast, textEvent{Text: assistant.SignInFailedText(b.tr(), r.Reason)})
			case assistantpanel.SignInTimedOut:
				b.emit(eventBoardToast, textEvent{Text: assistant.SignInTexts(b.tr()).TimedOut})
			}
		})
	default:
		return false
	}
	return true
}

// chatGPTClicked is the Triage control over ChatGPT (onTriageClicked,
// triageSignIn): Get Codex… opens Codex's page, Sign In… ChatGPT's sign-in
// in the browser (a failure is a toast).
func (b *BoardBridge) chatGPTClicked(install bool) bool {
	a := b.assistant
	if install {
		b.emit(eventBoardOpenURL, urlEvent{URL: chatgpt.InstallURL})
		return true
	}
	if a.ai.gpt == nil || a.ai.gptConn.Status == chatgpt.SigningIn {
		return false
	}
	a.ai.signInChatGPT(context.Background(), func(err error) {
		if err != nil && !b.stopped {
			b.emit(eventBoardToast, textEvent{Text: assistant.ChatGPTText(b.tr()).ConnectionFailed})
		}
	})
	return true
}

// triageSnapshot is what a listing says about the triage, as the
// controller takes it (board_triage.go triageSnapshot).
func triageSnapshot(s board.Snapshot) boardtriage.Snapshot {
	return boardtriage.Snapshot{
		Phase:     s.Phase,
		Assistant: s.Annotated,
		Triage: api.BoardTriage{
			LastRun:            apiRun(s.Run),
			AnnotatedTodayAuto: s.Triage.AnnotatedToday,
			Queue:              s.Triage.Queue,
			Usage24h:           s.Triage.Usage24h,
		},
	}
}

// apiRun is the daemon's run behind the board's r (board_triage.go apiRun).
func apiRun(r *board.Run) *api.BoardRun {
	if r == nil {
		return nil
	}
	out := &api.BoardRun{
		At: r.Started, Trigger: api.BoardTrigger(r.Trigger), Source: r.Model, Annotated: r.Annotated,
		Error: api.BoardRunError(r.Error),
	}
	if !r.Running {
		ended := r.Date
		out.EndedAt = &ended
	}
	return out
}
