// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"log/slog"
	"os"
	"path/filepath"
	"strings"
	"time"

	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/mcpsetup"
)

// The Assistant menu of the Omarchy client: the GTK window's
// (ui/internal/window/assistant.go: Assistant, assistantMenuCounting,
// handOff, summarizeUnread, askAboutAttachment, bindAskItem) without its
// widgets. The texts, the prompts, the targets, the links and the rules of
// what shows and what can run are ui/internal/assistant's own; here they
// are only asked and wired. The ✦ menu hands the selected mail to Claude
// Code in a terminal: a claude-cli:// link with a prepared question,
// prefilled and unsent, that carries only the API's opaque ids. Claude
// reads the mail itself through the malachi-mcp bridge registered under
// Integrations, so the Assistant exists only while that registration does
// (assistant.Shown). An attachment's menu has "Ask the Assistant…", which
// hands the file over (no bridge needed). Preferences → AI has the
// Assistant group (assistant_prefs.go).
//
// The targets this client opens are Claude Code in a terminal and In App,
// the panel of the main window (assistant_panel.go), which runs the
// provider in effect itself (ai_provider.go: Claude Code, or the daemon's
// assistant over an AI provider account, which needs no registration in a
// Claude app); Claude Desktop (a preview the project does not support on
// Linux, as in GTK) is listed insensitive, and a stored target this client
// does not open reads as Claude Code (GTK's gtkTarget). With In App a
// message action of the menu, Summarize Unread and an attachment's Ask
// run in the panel, which the window brings forward. Every link leaves
// through one seam: the event "assistant.openLink", which the application
// hands to the desktop (the tests' MailApp::Options::open), so that no
// test ever starts a terminal or Claude.
//
// What is known of the bridge and the handler comes only once the
// application attached the assistant (AttachAssistant, from
// omassistantAttach: MailApp in a real run, never the C++ tests nor the
// samples): before that the Assistant is not shown and nothing is looked
// up or run. Over the samples main.cpp's run attaches the sample assistant
// instead (assistant_samples.go), which looks nothing up either.

// What the Assistant hands the window (Host.Emit), each kind prefixed
// "assistant.": assistantbridge.h lists them for the QML side.
const (
	eventAssistantState    = "assistant.state"
	eventAssistantPrefs    = "assistant.prefs"
	eventAssistantOpenLink = "assistant.openLink"
	eventAssistantToast    = "assistant.toast"
	eventAssistantSetUp    = "assistant.setUp"
	// eventAssistantQuitReady: quit waited, Quit may go on (quit).
	eventAssistantQuitReady = "assistant.quitReady"
)

// AssistantConfig is how the Assistant reaches the bridge, the handler and
// Claude Code; every field may be left empty.
type AssistantConfig struct {
	// Bridge is malachi-mcp beside the application ("" none: its
	// registration is never known, the Assistant stays hidden).
	Bridge string `json:"bridge"`
	// Status asks the bridge for its report and calls done on any
	// goroutine (ok false: it could not be told); nil: malachi-mcp status
	// (mcpsetup.Query).
	Status func(bridge string, done func(st mcpsetup.Status, ok bool)) `json:"-"`
	// Handler says whether an application handles a URL scheme's links;
	// nil: the desktop's MIME associations (schemeHandled).
	Handler func(scheme string) bool `json:"-"`
	// Locate is Claude Code's path on this computer ("" not found), for
	// the Assistant Uses row and In App; nil: the Locator's.
	Locate func() string `json:"-"`
	Log    *slog.Logger  `json:"-"`

	// The panel of In App (assistant_panel.go). Socket is the daemon's
	// socket for the bridge ("" the bridge's default); Language the UI
	// language as a BCP 47 tag ("cs"), which the model answers in.
	Socket   string `json:"socket"`
	Language string `json:"language"`
	// Env is Claude Code's environment (filtered by assistant.ChildEnv);
	// nil: this process's. Dir is its private working directory; "": the
	// GTK client's, ~/.cache/malachi/assistant.
	Env []string `json:"-"`
	Dir string   `json:"-"`
	// Caller reaches the daemon (the prompts: assistant.prompt); Prompter
	// builds them instead (the tests). Neither: no panel.
	Caller   assistantpanel.Caller   `json:"-"`
	Prompter assistantpanel.Prompter `json:"-"`
	// Proposals reads and resolves the event proposals of the panel's
	// cards (assistant_calendar.go); nil: Caller's.
	Proposals assistantpanel.EventProposalCaller `json:"-"`
	// Locator finds Claude Code: the Board's when it has one, so that
	// both share what they found; nil: one of the Assistant's own.
	Locator *assistantpanel.Locator `json:"-"`
	// Profile is the user's profile (the Board's store, nil without one):
	// the panel's proposal cards and its header's button; WatchProfile
	// calls f after each of its changes until the returned function.
	Profile      *assistantpanel.ProfileStore   `json:"-"`
	WatchProfile func(f func()) (remove func()) `json:"-"`
	// AI is the provider choice and the AI provider accounts
	// (ai_provider.go), the Board's too; nil: one of the Assistant's own
	// over Caller.
	AI *aiProviders `json:"-"`
	// EnableChatGPT: a real run (MailApp's attach) makes ChatGPT's
	// connection (cgo.go realChatGPTDeps into ChatGPT); ChatGPT is how it
	// reaches outside (chatgpt.go), the Go tests' fakes. Neither: ChatGPT
	// is listed and cannot connect.
	EnableChatGPT bool         `json:"chatgpt"`
	ChatGPT       *chatGPTDeps `json:"-"`
}

// AssistantBridge is the Assistant menu and its settings without their
// widgets.
type AssistantBridge struct {
	host    Host
	loop    *Loop
	samples bool
	stopped bool
	// attached: AttachAssistant (or AttachSampleAssistant) ran.
	attached bool
	// sample is the sample assistant over the samples
	// (assistant_samples.go); nil in a real run.
	sample *sampleAssistant
	cfg    AssistantConfig
	// locator finds Claude Code (AssistantConfig.Locator); language is
	// the UI language the panel's model answers in.
	locator  *assistantpanel.Locator
	language string
	// ai is the provider in effect (ai_provider.go); removeAI stops
	// following it.
	ai       *aiProviders
	removeAI func()
	// panel is In App's (assistant_panel.go); nil without a way to the
	// daemon. prompter builds the prompts of the panel and of the one-shot
	// requests (assistant_oneshot.go, oneShot: made on first use).
	panel    *assistantPanel
	prompter assistantpanel.Prompter
	oneShot  *oneShots

	// status is the bridge's last report (nil: none known yet);
	// querying: a question is on its way.
	status   *mcpsetup.Status
	querying bool
	// handlers are the targets whose links an application handles, as
	// last looked up.
	handlers map[assistant.Target]bool

	stateOut channel
	prefsOut channel
	// prefsShown: Preferences → AI shows the group (prefsEnter, until
	// prefsLeave).
	prefsShown bool
	// gpt is ChatGPT's dialog (chatgpt.go).
	gpt chatGPTDialog
	// quitting: quit ended what runs and waits for the daemon's
	// assistant; quitReady: Quit may go on.
	quitting, quitReady bool
}

// NewAssistantBridge is the Assistant over host; nothing is looked up
// before AttachAssistant.
func NewAssistantBridge(host Host, loop *Loop, samples bool) *AssistantBridge {
	return &AssistantBridge{host: host, loop: loop, samples: samples, handlers: map[assistant.Target]bool{}}
}

// tr is the host's catalogs as the assistant's translator.
func (a *AssistantBridge) tr() assistant.Translator { return translator{a.host} }

// readString and readBool read a key of the settings; the fallback (and
// "") when it cannot be read.
func (a *AssistantBridge) readString(key string) string {
	var s string
	if raw := a.host.Setting(key, nil); raw != nil && json.Unmarshal(raw, &s) == nil {
		return s
	}
	return ""
}

func (a *AssistantBridge) readBool(key string, fallback bool) bool {
	var v bool
	if raw := a.host.Setting(key, nil); raw != nil && json.Unmarshal(raw, &v) == nil {
		return v
	}
	return fallback
}

func (a *AssistantBridge) write(key string, value any) {
	if raw, err := json.Marshal(value); err == nil {
		a.host.Setting(key, raw)
	}
}

// AttachAssistant takes cfg and looks the handler and the bridge up
// (Refresh); false for the samples, after Stop, or a second time.
func (a *AssistantBridge) AttachAssistant(cfg AssistantConfig) bool {
	if a.samples || a.stopped || a.attached {
		return false
	}
	if cfg.Log == nil {
		cfg.Log = slog.New(slog.DiscardHandler)
	}
	if cfg.Status == nil {
		cfg.Status = queryStatus
	}
	if cfg.Handler == nil {
		cfg.Handler = schemeHandled
	}
	if cfg.Env == nil {
		cfg.Env = os.Environ()
	}
	if cfg.Dir == "" {
		if d, err := os.UserCacheDir(); err == nil {
			cfg.Dir = filepath.Join(d, "malachi", "assistant")
		}
	}
	if cfg.Locator == nil {
		cfg.Locator = assistantpanel.NewLocator(assistantSettings{a}, cfg.Env, a.loop, cfg.Dir, cfg.Log)
	}
	a.locator = cfg.Locator
	if cfg.AI == nil {
		cfg.AI = newAIProviders(a.host, a.loop, cfg.Caller, cfg.Log)
	}
	a.ai = cfg.AI
	// ChatGPT's keys as they are now (the shared providers may be older
	// than these settings).
	a.ai.chatGPTKeysChanged()
	if cfg.ChatGPT != nil {
		a.ai.enableChatGPT(*cfg.ChatGPT)
	}
	a.removeAI = a.ai.observe(a.providerChanged)
	if !a.ai.known {
		a.ai.refresh()
	}
	if cfg.Locate == nil {
		// Looked up at every call: one installed meanwhile is found.
		cfg.Locate = a.locator.Locate
	}
	a.cfg = cfg
	a.language = cfg.Language
	a.attached = true
	a.initPanel()
	a.refresh()
	a.changed()
	return true
}

// Stop ends the Assistant: no answer is taken any more, and the panel's
// Claude Code ends.
func (a *AssistantBridge) Stop() {
	if a.stopped {
		return
	}
	a.stopped = true
	if a.removeAI != nil {
		a.removeAI()
		a.removeAI = nil
	}
	a.stopPanel()
	a.stopOneShots()
	a.stopChatGPT()
}

// apiSessionStopWait bounds quit's wait for the sessionStop calls of the
// daemon's assistant (the GTK window's apiSessionStopWait: a sessionStop
// answers in milliseconds; a daemon that does not answer is not waited
// for). A variable for the tests.
var apiSessionStopWait = 2 * time.Second

// quit is the action "quit": the application quits (MailApp::requestClose,
// the GTK client's main.go shutdown). As there, the panel's conversation
// and the one-shot requests end (CloseAssistant), the board's replies,
// Suggest Reply and triage (CloseBoardReplies, StopBoardReply,
// StopBoardTriage) while the connection still stands (ChatGPT's
// connection, CloseChatGPT, closes with the bridges at omgoShutdown, as
// it needs no daemon), and the sessionStop calls of the daemon's
// assistant (an AI provider account, Terminate's) are waited for
// (WaitAPISessions, at most apiSessionStopWait). GTK blocks its main
// loop for that; here the calls go through the application's main loop,
// so the wait runs off it: quit says false and emits
// assistant.quitReady once Quit may go on, and true when asked again
// after that (or with nothing attached, nothing to wait for).
func (a *AssistantBridge) quit() bool {
	switch {
	case a.quitReady:
		return true
	case a.quitting:
		return false
	case !a.attached || a.ai == nil:
		return true
	}
	a.quitting = true
	ai := a.ai
	a.Stop()
	if b := boardBridge; b != nil && b.assistant != nil && b.assistant.ai == ai {
		b.Stop()
	}
	// After what the stops above posted (an end on the loop adds its
	// sessionStop then).
	a.loop.Post(func() {
		sessions := ai.sessions
		go func() {
			sessions.Wait(apiSessionStopWait)
			a.loop.Post(func() {
				a.quitReady = true
				a.emit(eventAssistantQuitReady, struct{}{})
			})
		}()
	})
	return false
}

// providerChanged follows the provider in effect (runtimeChanged and
// notify of the GTK Assistant): a new runtime generation ends what runs
// (the panel's conversation, the one-shot requests); availability and
// the choice's entries are looked at again either way.
func (a *AssistantBridge) providerChanged(runtime bool) {
	if a.stopped {
		return
	}
	if runtime {
		if a.panel != nil {
			a.panel.ctl.ProviderChanged()
		}
		a.oneShotsChanged(true)
	}
	a.changed()
}

// source is the provider in effect (Claude Code before attach).
func (a *AssistantBridge) source() assistant.ProviderSource {
	if a.ai == nil {
		return assistant.SourceClaude
	}
	return a.ai.source()
}

// provider is the panel's and the one-shot requests' provider
// (Assistant.Provider): nil for Claude Code.
func (a *AssistantBridge) provider() assistantpanel.Provider {
	if a.sample != nil {
		return a.sample.provider
	}
	if a.ai == nil {
		return nil
	}
	return a.ai.current(a.tr())
}

// appReady says whether the provider other than Claude Code can run the
// panel now: the bundled bridge and a usable account, or ChatGPT
// connected with Codex found (RefreshHandlers).
func (a *AssistantBridge) appReady() bool {
	switch a.source() {
	case assistant.SourceAccount:
		return a.cfg.Bridge != "" && a.ai.ready()
	case assistant.SourceChatGPT:
		return a.cfg.Bridge != "" && a.ai.chatGPTReady()
	}
	return a.handlers[assistant.App]
}

// assistantSettings are the settings the Locator reads.
type assistantSettings struct{ a *AssistantBridge }

func (s assistantSettings) AssistantModel() assistant.Model {
	return assistant.ParseModel(s.a.readString(keyAssistantModel))
}
func (s assistantSettings) AssistantConsent() bool     { return s.a.readBool(keyAssistantConsent, false) }
func (s assistantSettings) SetAssistantConsent(v bool) { s.a.write(keyAssistantConsent, v) }
func (s assistantSettings) AssistantClaudePath() string {
	return s.a.readString(keyAssistantClaudePath)
}
func (s assistantSettings) BoardTriageConsent() bool {
	return s.a.readBool(keyBoardTriageConsent, false)
}
func (s assistantSettings) SetBoardTriageConsent(v bool) { s.a.write(keyBoardTriageConsent, v) }
func (s assistantSettings) BoardTriageModel() assistant.Model {
	return assistant.ParseModel(s.a.readString(keyBoardTriageModel))
}

// providerSettings are the consents over the provider in effect
// (providerSettings of the GTK window, ai_provider.go).
func providerSettingsOf(a *AssistantBridge) providerConsents {
	return providerConsents{ai: a.ai, raw: assistantSettings{a}}
}

// consentQuestion is the question before mail goes to the provider in
// effect (AskAssistantConsent).
func (a *AssistantBridge) consentQuestion() BoardConsent {
	if a.ai == nil {
		t := assistant.PanelTexts(a.tr())
		return BoardConsent{Heading: t.ConsentHeading, Body: t.ConsentBody, Allow: t.Allow}
	}
	return a.ai.consentQuestion(a.tr())
}

// currentOnly is done for a consent asked now: a yes given after the
// runtime changed (another provider, the account's configuration) is a
// no (AskAssistantConsent rejects approvals from a stale provider).
func (a *AssistantBridge) currentOnly(done func(bool)) func(bool) {
	if a.ai == nil {
		return done
	}
	gen := a.ai.generation
	return func(ok bool) { done(ok && gen == a.ai.generation) }
}

// queryStatus asks malachi-mcp for its report, on a goroutine (the GTK
// Assistant's query); the Board asks the same (queryRegistered).
func queryStatus(bridge string, done func(st mcpsetup.Status, ok bool)) {
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), mcpsetup.Timeout)
		defer cancel()
		st, err := mcpsetup.Query(ctx, bridge)
		done(st, err == nil)
	}()
}

// refresh looks the handlers up now and asks the bridge for its status
// (Assistant.Refresh); the menu and the settings use the last known one
// meanwhile.
func (a *AssistantBridge) refresh() {
	if !a.attached || a.stopped || a.sample != nil {
		return
	}
	a.refreshHandlers()
	a.query()
}

// refreshHandlers looks up whether an application handles the links of
// each target this client opens, and for In App whether the panel finds
// Claude Code and the bridge (RefreshHandlers).
func (a *AssistantBridge) refreshHandlers() {
	// Nothing to look up with before the attach, nor over the samples: a
	// setting changed then has no handler to ask.
	if !a.attached || a.sample != nil {
		return
	}
	changed := false
	for _, t := range assistant.Targets {
		var found bool
		switch {
		case t == assistant.App:
			found = a.panel != nil && a.cfg.Bridge != "" && a.cfg.Locate() != ""
		case supportedTarget(t):
			found = a.cfg.Handler(t.Scheme())
		}
		if found != a.handlers[t] {
			a.handlers[t] = found
			changed = true
		}
	}
	if changed {
		a.changed()
	}
}

// query asks the bridge for its status, unless one is asked already or
// there is no bridge. A failed answer keeps the last known one.
func (a *AssistantBridge) query() {
	if a.cfg.Bridge == "" || a.querying {
		return
	}
	a.querying = true
	a.cfg.Status(a.cfg.Bridge, func(st mcpsetup.Status, ok bool) {
		a.loop.Post(func() {
			a.querying = false
			if ok && !a.stopped {
				a.apply(st)
			}
		})
	})
}

// apply takes a status the bridge reported (its query, or Preferences →
// Integrations after a change: Assistant.Apply).
func (a *AssistantBridge) apply(st mcpsetup.Status) {
	if a.status != nil && sameStatus(*a.status, st) {
		return
	}
	a.status = &st
	a.changed()
}

// sameStatus says whether two reports say the same of the clients.
func sameStatus(x, y mcpsetup.Status) bool {
	if len(x.Clients) != len(y.Clients) {
		return false
	}
	for i := range x.Clients {
		if x.Clients[i].ID != y.Clients[i].ID || x.Clients[i].Registered != y.Clients[i].Registered {
			return false
		}
	}
	return true
}

// supportedTarget says whether this client opens target t: Claude Code in
// a terminal and In App, the panel.
func supportedTarget(t assistant.Target) bool { return t == assistant.Code || t == assistant.App }

// target is the chosen target as this client uses it: one it does not
// open reads as Claude Code (gtkTarget); not stored, the gschema's
// default, In App.
func (a *AssistantBridge) target() assistant.Target {
	if a.sample != nil {
		// The sample assistant is the panel's, whatever is stored.
		return assistant.App
	}
	nick := a.readString(keyAssistantTarget)
	if nick == "" {
		return assistant.App
	}
	if t := assistant.ParseTarget(nick); supportedTarget(t) {
		return t
	}
	return assistant.Code
}

// known and registered: a status answered; the bridge is registered in
// at least one Claude app, as last reported.
func (a *AssistantBridge) known() bool      { return a.status != nil }
func (a *AssistantBridge) registered() bool { return a.status != nil && a.status.Registered() }

// shown says whether the Assistant appears at all (assistant.Shown): with
// a provider other than Claude Code and In App, no registration in a
// Claude app is needed (the daemon or the provider runs the bridge).
func (a *AssistantBridge) shown() bool {
	if !a.attached || a.stopped {
		return false
	}
	if a.sample != nil {
		return true
	}
	if a.source() != assistant.SourceClaude && a.target() == assistant.App {
		return a.readBool(keyAssistantMenu, true)
	}
	return assistant.Shown(a.readBool(keyAssistantMenu, true), a.registered())
}

// availability is what is known about target t (targetAvailability): an
// application handles its links, the bridge is registered in its client;
// a target this client does not open has nothing.
func (a *AssistantBridge) availability(t assistant.Target) assistant.Availability {
	if !supportedTarget(t) {
		return assistant.Availability{}
	}
	if t == assistant.App {
		if a.sample != nil {
			return assistant.Availability{Handler: true, Registered: true}
		}
		if a.source() != assistant.SourceClaude {
			// The provider's own: no registration needed.
			return assistant.Availability{Handler: a.appReady(), Registered: true}
		}
		// Claude Code and the bridge were found, the bridge is registered
		// in any client.
		return assistant.Availability{Handler: a.handlers[t], Registered: a.registered()}
	}
	return assistant.Availability{Handler: a.handlers[t],
		Registered: a.status != nil && a.status.RegisteredIn(t.ClientID())}
}

// pick is the chosen target and whether it can run an action
// (assistant.Pick): the message actions and Summarize Unread need the
// bridge, handing over a file does not.
func (a *AssistantBridge) pick(needsBridge bool) (assistant.Target, bool) {
	return assistant.Pick(a.target(), a.availability(assistant.Desktop), a.availability(assistant.Code),
		a.availability(assistant.App), needsBridge)
}

// problem says why target t cannot run the message actions; "" when it
// can.
func (a *AssistantBridge) problem(t assistant.Target) string {
	if t == assistant.App {
		switch a.source() {
		case assistant.SourceAccount:
			return a.ai.problem(a.tr(), a.cfg.Bridge)
		case assistant.SourceChatGPT:
			return a.ai.chatGPTProblem(a.tr(), a.cfg.Bridge)
		}
	}
	return assistant.Problem(a.tr(), t, a.availability(t))
}

// AssistantState is what the windows show of the Assistant: Shown the ✦
// action (Title its name) and, in an attachment's menu, AskFile with
// CanAskFile whether the file can be handed over now (bindAskItem:
// canAskFile; with In App the part's type decides too: canAskFile).
// OpensPanel: the main window's ✦ opens the panel instead of its menu
// (assistant.ButtonOpensPanel, In App chosen). InApp: the one-shot
// requests can run (assistant_oneshot.go: the compose window's writing
// row and rewrite, the search in the user's own words); OwnWords the
// search's name, Converting the search field's placeholder while
// Searching (its words are with Claude Code).
type AssistantState struct {
	Shown      bool   `json:"shown"`
	Title      string `json:"title"`
	AskFile    string `json:"askFile"`
	CanAskFile bool   `json:"canAskFile"`
	OpensPanel bool   `json:"opensPanel"`
	InApp      bool   `json:"inApp"`
	OwnWords   string `json:"ownWords"`
	Converting string `json:"converting"`
	Searching  bool   `json:"searching"`
}

// State is the Assistant's state now.
func (a *AssistantBridge) State() AssistantState {
	texts := assistant.Texts(a.tr())
	ok := false
	if a.target() == assistant.App {
		_, ok = a.pick(true)
		ok = ok && a.panel != nil
	} else {
		_, ok = a.pick(false)
	}
	search := assistant.SearchTexts(a.tr())
	return AssistantState{Shown: a.shown(), Title: texts.Assistant, AskFile: texts.AskFile, CanAskFile: a.shown() && ok,
		OpensPanel: a.panelShown() && assistant.ButtonOpensPanel(a.target(), true),
		InApp:      a.canRunInApp(), OwnWords: search.OwnWords, Converting: search.Converting, Searching: a.searching()}
}

// MenuArgs say what an Assistant menu is opened on: Count the rows (a
// message window's one; several leave out Draft a Reply…), Messages
// whether the message actions may run on them (something is selected,
// nothing of the Outbox), Unread whether Summarize Unread in This Folder
// is offered (the main window's menu) and UnreadEnabled whether its
// folder can be summarised (canSummarizeUnread).
type MenuArgs struct {
	Count         int  `json:"count"`
	Messages      bool `json:"messages"`
	Unread        bool `json:"unread"`
	UnreadEnabled bool `json:"unreadEnabled"`
}

// MenuItem is a row of the window's menu (Picker.qml): its id is what
// pick runs ("" a heading or a line that only says something).
type MenuItem struct {
	ID      string `json:"id"`
	Label   string `json:"label"`
	Enabled bool   `json:"enabled"`
	Section bool   `json:"section"`
	Depth   int    `json:"depth"`
}

// AssistantMenu is the ✦ menu: its title and its rows.
type AssistantMenu struct {
	Title string     `json:"title"`
	Items []MenuItem `json:"items"`
}

// checkedMark marks the chosen target, as the Board's menus mark their
// choice (Main.qml).
const checkedMark = "● "

// Menu is the Assistant menu (assistantMenuCounting): the message actions
// for the rows ("act:" and the action), Summarize Unread in This Folder
// ("unread"), "Open In" with the targets ("target:" and the nick; one this
// client does not open insensitive, the chosen one marked) and, while the
// chosen target cannot run the message actions, a line that says why
// above "Set Up the Assistant…" ("setup"). Opening it looks again (the
// menu uses what is known now). Empty while the Assistant is not shown.
func (a *AssistantBridge) Menu(args MenuArgs) AssistantMenu {
	if !a.shown() {
		return AssistantMenu{Items: []MenuItem{}}
	}
	a.refresh()
	tr := a.tr()
	texts := assistant.Texts(tr)
	target, ok := a.pick(true)
	count := max(args.Count, 1)
	out := AssistantMenu{Title: texts.Assistant}
	for _, act := range assistant.MessageActionsFor(count) {
		out.Items = append(out.Items, MenuItem{ID: "act:" + string(act), Label: assistant.LabelFor(tr, act, count),
			Enabled: ok && args.Messages})
	}
	if args.Unread {
		out.Items = append(out.Items, MenuItem{ID: "unread", Label: assistant.Label(tr, assistant.Unread),
			Enabled: ok && args.UnreadEnabled, Section: true})
	}
	out.Items = append(out.Items, MenuItem{Label: texts.OpenIn, Section: true})
	for _, t := range assistant.Targets {
		label := assistant.TargetName(tr, t)
		if t == target {
			label = checkedMark + label
		}
		out.Items = append(out.Items, MenuItem{ID: "target:" + string(t), Label: label, Enabled: supportedTarget(t),
			Depth: 1})
	}
	if !ok {
		out.Items = append(out.Items, MenuItem{Label: a.problem(target), Section: true},
			MenuItem{ID: "setup", Label: texts.SetUp, Enabled: true})
	}
	return out
}

// AssistantArgs are the arguments of every action of the Assistant; each
// reads its own.
type AssistantArgs struct {
	// Item is a menu row's id (pick); Account, IDs (newest first) and
	// Count the rows it acts on, Folder the folder of Summarize Unread.
	Item    string   `json:"item"`
	Account string   `json:"account"`
	IDs     []string `json:"ids"`
	Count   int      `json:"count"`
	Folder  string   `json:"folder"`
	// Path is the attachment's file (askFile).
	Path string `json:"path"`
	// The panel (assistant_panel.go). A context (panelContext, a menu's
	// message action with In App): Account and IDs (newest first), Count
	// its messages, Partial only the newest known, Subject and Thread;
	// with the folder Summarize Unread acts on (FolderAccount, Folder,
	// FolderOK). An attachment (askAttachment, canAskFile): Account,
	// Message, Part, ContentType, Subject, Thread.
	Subject       string `json:"subject"`
	Thread        string `json:"thread"`
	Partial       bool   `json:"partial"`
	FolderAccount string `json:"folderAccount"`
	FolderOK      bool   `json:"folderOk"`
	Message       string `json:"message"`
	Part          string `json:"part"`
	ContentType   string `json:"contentType"`
	// Text is the question (panelSubmit) or a proposal's edit; ItemID a
	// transcript item (panelRetry, panelOffer, panelDraft, panelLink) and
	// URL a link of its answer; ID a proposal, Accept and Edited what was
	// done with it; Token a resolve's (panelResolved); Allowed the
	// consent's answer; Language the UI's (tick).
	Text     string `json:"text"`
	ItemID   int    `json:"itemId"`
	URL      string `json:"url"`
	ID       string `json:"id"`
	Accept   bool   `json:"accept"`
	Edited   bool   `json:"edited"`
	Token    int    `json:"token"`
	Allowed  bool   `json:"allowed"`
	Language string `json:"language"`
	// The one-shot requests (assistant_oneshot.go): Window a compose
	// window's id, Mode its kind (api.WriteMode), Comment whether it
	// writes a comment, HasText whether it has text of the user's own;
	// Text the instruction or the search's words, Subject, Own and Quote
	// what the window flushed for a request; Item a rewrite's preset;
	// Selected and Text the editor's passage (rewriteTarget); Below
	// Insert Below.
	Window   string `json:"window"`
	Mode     string `json:"mode"`
	Comment  bool   `json:"comment"`
	HasText  bool   `json:"hasText"`
	Own      string `json:"own"`
	Quote    string `json:"quote"`
	Selected bool   `json:"selected"`
	Below    bool   `json:"below"`
	// Clients are a report of the bridge (applyStatus).
	Clients []mcpsetup.Client `json:"clients"`
	// Prefs: chatgptDisconnect comes from ChatGPT's row in Preferences →
	// Integrations (chatgpt.go).
	Prefs bool `json:"prefs"`
	// Row and On or Value: a row of Preferences changed (prefsSet).
	Row   string `json:"row"`
	On    bool   `json:"on"`
	Value int    `json:"value"`
	// The panel's calendar parts (assistant_calendar.go): ID a card's
	// proposal, Index its event (panelEventEdit), Calendar the calendar
	// chosen on it (panelEventCalendar).
	Index    int    `json:"index"`
	Calendar string `json:"calendar"`
	// List is a task list's id (panelTaskList).
	List string `json:"list"`
}

// Action runs an action of the window with its arguments' JSON; true when
// it was taken (quit: true when Quit may go on at once).
func (a *AssistantBridge) Action(name string, raw []byte) bool {
	// Quit is asked again after it stopped the Assistant.
	if name == "quit" {
		return a.quit()
	}
	if a.stopped {
		return false
	}
	var args AssistantArgs
	if len(raw) > 0 {
		if err := json.Unmarshal(raw, &args); err != nil {
			return false
		}
	}
	if ok, handled := a.oneShotAction(name, args); handled {
		return ok
	}
	if ok, handled := a.panelAction(name, args); handled {
		return ok
	}
	if ok, handled := a.chatGPTAction(name, args); handled {
		return ok
	}
	switch name {
	case "askAttachment":
		return a.askAttachment(args)
	case "canAskFile":
		return a.canAskFile(args.ContentType)
	case "refresh":
		// A window shows the Assistant again (its menu, an attachment's).
		if !a.attached {
			return false
		}
		a.refresh()
		return true
	case "pick":
		return a.pickItem(args)
	case "askFile":
		return a.askFile(args.Path)
	case "applyStatus":
		// Integrations → MCP's report after a status, install or
		// uninstall (Assistant.Apply).
		if !a.attached {
			return false
		}
		a.apply(mcpsetup.Status{Clients: args.Clients})
		return true
	case "prefsEnter":
		return a.prefsEnter()
	case "prefsLeave":
		return a.prefsLeave()
	case "prefsSet":
		return a.prefsSet(args.Row, args.On, args.Value)
	case "tick":
		// Another language: every text again.
		if args.Language != "" {
			a.language = args.Language
		}
		a.stateOut.last, a.prefsOut.last = nil, nil
		if a.panel != nil {
			a.panel.out.last = nil
		}
		a.gpt.out.last = nil
		a.forgetOneShots()
		a.changed()
		return true
	}
	return false
}

// pickItem runs a row of the menu.
func (a *AssistantBridge) pickItem(args AssistantArgs) bool {
	if !a.shown() {
		return false
	}
	tr := a.tr()
	switch item := args.Item; {
	case strings.HasPrefix(item, "target:"):
		t := assistant.Target(strings.TrimPrefix(item, "target:"))
		if !supportedTarget(t) || a.sample != nil {
			// Over the samples the target stays In App, and nothing is
			// written.
			return false
		}
		if t != a.target() || a.readString(keyAssistantTarget) != string(t) {
			a.write(keyAssistantTarget, string(t))
			a.changed()
		}
		return true
	case item == "setup":
		a.emit(eventAssistantSetUp, struct{}{})
		return true
	case item == "unread":
		target, ok := a.pick(true)
		if !ok {
			return false
		}
		if target == assistant.App {
			if a.panel == nil || args.Account == "" || args.Folder == "" {
				return false
			}
			a.reveal()
			a.panel.ctl.SummarizeUnread(args.Account, args.Folder)
			return true
		}
		prompt, err := assistant.UnreadPrompt(tr, args.Account, args.Folder)
		if err != nil {
			a.failed(err)
			return true
		}
		a.openLink(assistant.Link(target, prompt))
		return true
	case strings.HasPrefix(item, "act:"):
		act := assistant.Action(strings.TrimPrefix(item, "act:"))
		target, ok := a.pick(true)
		if !ok || (act == assistant.DraftReply && args.Count > 1) {
			// A reply answers one message (assistant.MessageActionsFor).
			return false
		}
		if target == assistant.App {
			// In the panel, the main window brought forward (run,
			// runAbout): on the rows' messages as one context.
			ctx := contextOf(AssistantArgs{Account: args.Account, IDs: args.IDs, Count: len(args.IDs),
				Subject: args.Subject, Thread: args.Thread})
			if a.panel == nil || ctx == nil {
				return false
			}
			a.reveal()
			a.panel.ctl.RunOn(act, *ctx)
			return true
		}
		prompt, err := assistant.Prompt(tr, target, act, assistant.Selection{AccountID: args.Account, MessageIDs: args.IDs})
		if err != nil {
			a.failed(err)
			return true
		}
		a.openLink(assistant.Link(target, prompt))
		return true
	}
	return false
}

// askFile is an attachment's "Ask the Assistant…" once the part is
// written (askAboutAttachment): the file handed to Claude Code in a
// terminal, its private directory as the working directory. It needs the
// handler, not the bridge: Claude reads the file, not the mail.
func (a *AssistantBridge) askFile(path string) bool {
	if !a.shown() {
		return false
	}
	// Asked again: the download may have taken a while.
	a.refreshHandlers()
	target, ok := a.pick(false)
	if !ok || target == assistant.App {
		// In App asks in the panel (askAttachment), never with a file.
		return false
	}
	link, err := assistant.FileLink(target, path, assistant.FilePrompt(a.tr(), target))
	if err != nil {
		a.failed(err)
		return true
	}
	a.openLink(link)
	return true
}

// openLink hands a claude-cli:// link to the application, which hands it
// to the desktop: the one way out of the Assistant. The link of a file
// names the attachment, so it is never logged.
func (a *AssistantBridge) openLink(link string) {
	a.emit(eventAssistantOpenLink, linkEvent{URL: link})
}

// failed reports a prompt or a link that could not be built
// (assistantFailed): ids missing, a prompt too long even for one message,
// a path that is not clean.
func (a *AssistantBridge) failed(err error) {
	a.cfg.Log.Warn("assistant", "err", err)
	// TRANSLATORS: %s is a technical error message.
	a.emit(eventAssistantToast, textEvent{Text: fmt.Sprintf(a.host.T("The link could not be opened: %s"), err)})
}

// SettingsChanged follows the assistant's keys changed elsewhere: whether
// it shows, the target, the provider, Claude Code's path.
func (a *AssistantBridge) SettingsChanged(key string) {
	if a.stopped {
		return
	}
	switch key {
	case keyAssistantClaudePath:
		// Another claude chosen: what was asked of the last one goes.
		if a.locator != nil {
			a.locator.Refresh()
		}
		a.refreshHandlers()
		a.oneShotsChanged(true)
		a.changed()
	case keyAssistantProvider, keyAssistantModel:
		// Another runtime: the one-shot requests under way end
		// (RuntimeGeneration); another provider also ends the panel's
		// conversation (ai.settingChanged tells providerChanged).
		if key == keyAssistantProvider && a.ai != nil {
			a.ai.settingChanged()
		}
		a.oneShotsChanged(true)
		a.changed()
	case keyAssistantMenu, keyAssistantTarget:
		a.changed()
	case keyAssistantCodexPath, keyAssistantChatGPTModel, keyAssistantChatGPTConsent, keyBoardChatGPTModel,
		keyBoardChatGPTConsent:
		// ChatGPT's (initChatGPT's OnChanged): another Codex or model is
		// a new runtime (ai.chatGPTKeysChanged tells providerChanged).
		if a.ai != nil {
			a.ai.chatGPTKeysChanged()
		}
		a.oneShotsChanged(true)
		a.changed()
	}
}

// changed publishes the state and, while Preferences show it, the group,
// in the next drain.
func (a *AssistantBridge) changed() {
	if a.stopped {
		return
	}
	a.schedule(&a.stateOut, eventAssistantState, func() any { return a.State() })
	if a.prefsShown {
		a.schedule(&a.prefsOut, eventAssistantPrefs, func() any { return a.Prefs() })
	}
	a.panelChanged()
	a.oneShotsChanged(false)
	a.chatGPTChanged()
}

// schedule publishes the state of ch as kind in the next drain, only when
// it differs from the last.
func (a *AssistantBridge) schedule(ch *channel, kind string, state func() any) {
	if ch.queued {
		return
	}
	ch.queued = true
	a.loop.Post(func() {
		ch.queued = false
		if a.stopped {
			return
		}
		raw, err := json.Marshal(state())
		if err == nil && !bytes.Equal(raw, ch.last) {
			ch.last = raw
			a.host.Emit(kind, raw)
		}
	})
}

// emit hands the window an event with its JSON.
func (a *AssistantBridge) emit(kind string, payload any) {
	if raw, err := json.Marshal(payload); err == nil {
		a.host.Emit(kind, raw)
	}
}
