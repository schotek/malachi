// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"log/slog"
	"slices"
	"sync/atomic"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/apiassistant"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/boardtriage"
	"github.com/schotek/malachi/ui/internal/chatgpt"
)

// Part 4b of the Assistant: the provider it runs on (the GTK window's
// ai_provider.go and the provider parts of chatgpt.go). The setting
// assistant-provider names it (assistant.SourceOf): Claude Code on this
// computer, ChatGPT (Codex), or an AI provider account of the daemon (kind
// ai, Preferences → Integrations), over which the daemon runs the
// assistant itself (ui/internal/apiassistant). The panel, the one-shot
// requests, the ✦ menu's In App, the board's triage and Suggest Reply all
// ask aiProviders which provider is in effect; one aiProviders serves the
// Assistant and the Board (cgo.go sharedAI), as the GTK application has
// one Assistant.
//
// The rules are GTK's: the daemon's ai accounts are listed (account.list,
// again on notify.accountsChanged and on connecting) and the provider over
// the chosen one is made anew per runtime generation; an id the daemon no
// longer has reads as Claude once the list is known, while it is not the
// account counts as the provider, unavailable, so that nothing runs
// Claude Code meanwhile. The account needs no registration of the bridge
// in a Claude app (the daemon starts the bundled bridge itself); its
// consent is the account's (AIConfig.Consent), asked with the account
// dialog's words by the provider's kind; "not found" means the account is
// switched off and "not signed in" that the provider refused its key.
//
// ChatGPT (Codex) is chatgpt.go's: its connection exists only once a real
// run gave its outside world (enableChatGPT); without it a ChatGPT chosen
// reads as a provider that cannot run (unavailableChatGPT): nothing falls
// back to Claude Code behind the user's choice.

// aiAccountsTimeout bounds account.list (the GTK window's rpcTimeout).
const aiAccountsTimeout = 5 * time.Second

// aiProviders is the provider choice and the AI provider accounts.
type aiProviders struct {
	host   Host
	loop   *Loop
	caller assistantpanel.Caller
	log    *slog.Logger

	// accounts are the daemon's ai accounts as last listed (known once
	// a listing answered; listGen drops an older listing's late answer).
	accounts []api.Account
	known    bool
	listGen  int
	// provider is the daemon's assistant over the chosen account for this
	// runtime generation (nil: no account chosen or listed, no caller);
	// sessions are its sessions, which the daemon's notifications feed.
	provider *apiassistant.Provider
	sessions *apiassistant.Sessions
	// generation is the runtime generation (RuntimeGeneration): another
	// provider, or the chosen account's configuration changed. A consent
	// asked under an older one counts as declined.
	generation int
	// setting is the provider setting the generation was made for.
	setting string

	// ChatGPT (chatgpt.go): gpt is its connection (nil: not in this run),
	// gptConn its state as last told on the main loop, gptKeys its
	// settings as last read, codex the panel's provider of this runtime
	// generation, catalog Codex's models.
	gpt       *chatgpt.ConnectionService
	gptDeps   chatGPTDeps
	gptConn   chatgpt.Connection
	gptKeys   atomic.Pointer[chatGPTKeys]
	codex     *chatgpt.Provider
	removeGPT func()
	catalog   chatGPTCatalog

	observers    map[int]func(runtime bool)
	nextObserver int
	stopped      bool
}

// newAIProviders is the provider choice over host's settings; caller
// reaches the daemon (nil: the accounts are never listed).
func newAIProviders(host Host, loop *Loop, caller assistantpanel.Caller, log *slog.Logger) *aiProviders {
	if log == nil {
		log = slog.New(slog.DiscardHandler)
	}
	p := &aiProviders{host: host, loop: loop, caller: caller, log: log, sessions: apiassistant.NewSessions(),
		observers: map[int]func(bool){}}
	p.setting = p.read()
	k := p.readChatGPTKeys()
	p.gptKeys.Store(&k)
	return p
}

// read is the provider setting as stored ("" not stored: Claude).
func (p *aiProviders) read() string {
	var s string
	if raw := p.host.Setting(keyAssistantProvider, nil); raw != nil && json.Unmarshal(raw, &s) == nil {
		return s
	}
	return ""
}

// source is the provider in effect (Assistant.source): an account the
// daemon no longer has reads as Claude once the accounts are known.
func (p *aiProviders) source() assistant.ProviderSource {
	src := assistant.SourceOf(p.read())
	if src == assistant.SourceAccount && p.known {
		if _, ok := p.account(); !ok {
			return assistant.SourceClaude
		}
	}
	return src
}

// account is the account the setting names, as last listed.
func (p *aiProviders) account() (api.Account, bool) {
	id := assistant.AccountOf(p.read())
	if id == "" {
		return api.Account{}, false
	}
	for _, acc := range p.accounts {
		if acc.ID == id {
			return acc, true
		}
	}
	return api.Account{}, false
}

// ready says whether the chosen account can run now (apiReady): it
// exists, is switched on and the provider has not refused its key. Its
// consent is asked when a request runs.
func (p *aiProviders) ready() bool {
	acc, ok := p.account()
	return ok && acc.Enabled && acc.State.Status != api.SyncAuthRequired
}

// problem says why the chosen account cannot run the message actions
// (apiProblem); "" when it can. bridge is the bundled malachi-mcp.
func (p *aiProviders) problem(tr assistant.Translator, bridge string) string {
	x := assistant.APIText(tr)
	acc, ok := p.account()
	switch {
	case bridge == "":
		return assistant.PanelTexts(tr).ToolsMissing
	case !ok:
		return x.AccountMissing
	case !acc.Enabled:
		return x.BoardAccountOff
	case acc.State.Status == api.SyncAuthRequired:
		return x.BoardKeyRefused
	}
	return ""
}

// current is the provider of the panel, the one-shot requests and the
// board's Suggest Reply (Assistant.Provider): nil for Claude Code, the
// daemon's assistant over the account (or one that cannot run yet), or
// Codex (one that cannot run without ChatGPT's connection).
func (p *aiProviders) current(tr assistant.Translator) assistantpanel.Provider {
	switch p.source() {
	case assistant.SourceAccount:
		if p.provider != nil {
			return p.provider
		}
		return unavailableAPI{name: p.brand(tr)}
	case assistant.SourceChatGPT:
		if p.codex != nil {
			return p.codex
		}
		return unavailableChatGPT{name: assistant.ChatGPTText(tr).Name}
	}
	return nil
}

// brand names the provider for the compose window's assistant bar and
// while no provider exists yet (ProviderBrand, apiBrand): Claude, ChatGPT,
// or the chosen account's name.
func (p *aiProviders) brand(tr assistant.Translator) string {
	switch p.source() {
	case assistant.SourceChatGPT:
		return assistant.ChatGPTBrand
	case assistant.SourceAccount:
		acc, ok := p.account()
		if !ok {
			return assistant.APIText(tr).AccountMissing
		}
		return aiAccountName(tr, acc)
	}
	return assistant.ClaudeBrand
}

// aiAccountName names an account as the Assistant Uses row does: its
// name, else its provider kind.
func aiAccountName(tr assistant.Translator, acc api.Account) string {
	choices := assistant.ProviderChoices(assistant.ProviderChoiceState{}, assistant.ProviderChoiceState{},
		[]api.Account{acc}, tr)
	if len(choices) < 3 {
		return assistant.APIText(tr).AccountMissing
	}
	return choices[2].Name
}

// footer is the panel's footer: where the mail goes (syncShown).
func (p *aiProviders) footer(tr assistant.Translator) string {
	switch p.source() {
	case assistant.SourceChatGPT:
		return assistant.ChatGPTText(tr).Footer
	case assistant.SourceAccount:
		acc, _ := p.account()
		return fmt.Sprintf(assistant.APIText(tr).Footer, assistant.Destination(tr, acc))
	}
	return assistant.PanelTexts(tr).Footer
}

// consent is the chosen account's consent (apiConsent): the provider's,
// which counts an accepted one at once, else the account's as listed.
func (p *aiProviders) consent() bool {
	if p.provider != nil {
		return p.provider.HasConsent()
	}
	acc, ok := p.account()
	return ok && acc.Config.AI != nil && acc.Config.AI.Consented()
}

// acceptConsent records the consent on the chosen account (account.update
// through the provider).
func (p *aiProviders) acceptConsent() {
	if p.provider != nil {
		p.provider.AcceptConsent()
	}
}

// consentQuestion is "Send Mail to …?" before mail goes to the provider in
// effect (AskAssistantConsent): Claude's, ChatGPT's, or the account
// dialog's words by its provider's kind (askAPIConsent).
func (p *aiProviders) consentQuestion(tr assistant.Translator) BoardConsent {
	panel := assistant.PanelTexts(tr)
	q := BoardConsent{Heading: panel.ConsentHeading, Body: panel.ConsentBody, Allow: panel.Allow}
	switch p.source() {
	case assistant.SourceChatGPT:
		t := assistant.ChatGPTText(tr)
		q.Heading, q.Body = t.ConsentHeading, t.ConsentBody
	case assistant.SourceAccount:
		acc, _ := p.account()
		provider := api.AIOpenAICompatible
		if acc.Config.AI != nil {
			provider = acc.Config.AI.Provider
		}
		q.Heading, q.Body = apiConsentTexts(tr, provider)
	}
	return q
}

// triageConsentQuestion is the board's question (askTriageConsent).
func (p *aiProviders) triageConsentQuestion(tr board.Translator) BoardConsent {
	q := BoardConsent{Heading: board.TriageConsentHeading(tr), Body: board.TriageConsentBody(tr),
		Allow: assistant.PanelTexts(tr).Allow}
	switch p.source() {
	case assistant.SourceChatGPT:
		t := assistant.ChatGPTText(tr)
		q.Heading, q.Body = t.BoardConsentHeading, t.BoardConsentBody
	case assistant.SourceAccount:
		acc, _ := p.account()
		q.Body = fmt.Sprintf(assistant.APIText(tr).BoardConsentBody, assistant.Destination(tr, acc))
	}
	return q
}

// apiConsentTexts are the heading and the body of an account's consent by
// its provider's kind: the msgids of ui/internal/aiaccount ConsentTexts
// (Heading, Body: Common and Specific), which this archive cannot import
// (that package has the GTK dialog too).
func apiConsentTexts(tr assistant.Translator, provider api.AIProvider) (heading, body string) {
	common := tr.T("The assistant sends the prompt, the text you write, the mail it reads for you and that mail's attachments to the provider. It can read mail and prepare drafts; it cannot send, delete or move messages.")
	var specific string
	switch provider {
	case api.AIAnthropic:
		heading = tr.T("Send Mail to Anthropic?")
		specific = tr.T("They go to Anthropic under its API terms, which do not use data sent through the API for training by default.")
	case api.AIOpenAI:
		heading = tr.T("Send Mail to OpenAI?")
		specific = tr.T("They go to OpenAI under its API terms, which do not use data sent through the API for training by default.")
	default:
		heading = tr.T("Send Mail to Your Server?")
		specific = tr.T("They go to the server at the address you set. Over http they travel unencrypted.")
	}
	return heading, common + "\n\n" + specific
}

// triageSource is the board run's source as the daemon records it: Claude
// Code's, ChatGPT's, or "api:<provider>" of the account.
func (p *aiProviders) triageSource() string {
	switch p.source() {
	case assistant.SourceChatGPT:
		return "malachi-chatgpt"
	case assistant.SourceAccount:
		acc, _ := p.account()
		if acc.Config.AI != nil {
			return "api:" + string(acc.Config.AI.Provider)
		}
		return "api:" + string(api.AIOpenAICompatible)
	}
	return assistant.TriageSource
}

// choices are the entries of Assistant Uses (providerChoices): Claude
// Code with claude's state, ChatGPT (chosen once connected with Codex
// found; bridge is malachi-mcp, for why not), and every AI provider
// account.
func (p *aiProviders) choices(tr assistant.Translator, claude assistant.ProviderChoiceState,
	bridge string) []assistant.ProviderChoice {
	gpt := assistant.ProviderChoiceState{Available: p.chatGPTReady()}
	if !gpt.Available {
		gpt.Problem = p.chatGPTProblem(tr, bridge)
	}
	return assistant.ProviderChoices(claude, gpt, p.accounts, tr)
}

// --- the accounts -------------------------------------------------------------

// refresh lists the accounts again (refreshAIAccounts); nothing without a
// caller.
func (p *aiProviders) refresh() {
	if p.caller == nil || p.stopped {
		return
	}
	p.listGen++
	gen := p.listGen
	caller := p.caller
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), aiAccountsTimeout)
		defer cancel()
		var res api.AccountListResult
		err := caller.Call(ctx, api.MethodAccountList, api.AccountListParams{}, &res)
		p.loop.Post(func() {
			if gen != p.listGen || p.stopped {
				return
			}
			if err != nil {
				p.log.Debug("account.list for the assistant", "err", err)
				return
			}
			p.set(res.Accounts)
		})
	}()
}

// set keeps the ai accounts among accounts (setAIAccounts): the chosen
// account's configuration or switch changed, or the provider in effect, is
// a new runtime generation; its state alone or the other accounts only
// tell the observers.
func (p *aiProviders) set(accounts []api.Account) {
	var ai []api.Account
	for _, acc := range accounts {
		if acc.Config.Protocol() == api.AccountAI {
			ai = append(ai, acc)
		}
	}
	before, hadBefore := p.account()
	knownBefore := p.known
	wasAPI := p.source() == assistant.SourceAccount
	same := p.known && slices.EqualFunc(ai, p.accounts, sameAIAccount)
	p.accounts = ai
	p.known = true
	if same {
		return
	}
	after, hasAfter := p.account()
	switch {
	case !knownBefore && assistant.IsAccountProvider(p.read()),
		hadBefore != hasAfter, wasAPI != (p.source() == assistant.SourceAccount),
		hasAfter && !sameAIAccountConfig(before, after) && !consentGained(before, after):
		p.runtimeChanged()
	default:
		if hasAfter && consentGained(before, after) && p.provider != nil && !p.provider.HasConsent() {
			// Given on the account's dialog: the provider takes it.
			p.rebuild()
		}
		p.notify(false)
	}
}

// consentGained says whether y is x with the current consent given and
// nothing else changed. Unlike GTK's setAIAccounts this is no new runtime
// generation: the consent the user just gave (AcceptConsent's
// account.update comes back as notify.accountsChanged) would otherwise
// end the very question it was given for.
func consentGained(x, y api.Account) bool {
	if x.Config.AI == nil || y.Config.AI == nil || !y.Config.AI.Consented() {
		return false
	}
	a, b := x, y
	ax, bx := *x.Config.AI, *y.Config.AI
	ax.Consent, bx.Consent = nil, nil
	a.Config.AI, b.Config.AI = &ax, &bx
	return sameAIAccountConfig(a, b)
}

// sameAIAccount says whether two listings of an account agree in what the
// assistant looks at: the configuration, the switch and the state.
func sameAIAccount(x, y api.Account) bool {
	return sameAIAccountConfig(x, y) && x.State.Status == y.State.Status
}

// sameAIAccountConfig says whether two listings of an account agree in
// its id, name, switch and AI configuration (the consent included).
func sameAIAccountConfig(x, y api.Account) bool {
	if x.ID != y.ID || x.Enabled != y.Enabled || x.Config.Name != y.Config.Name {
		return false
	}
	if (x.Config.AI == nil) != (y.Config.AI == nil) {
		return false
	}
	if x.Config.AI == nil {
		return true
	}
	a, b := *x.Config.AI, *y.Config.AI
	if (a.Consent == nil) != (b.Consent == nil) || (a.Consent != nil && a.Consent.Version != b.Consent.Version) {
		return false
	}
	a.Consent, b.Consent = nil, nil
	return a == b
}

// settingChanged follows assistant-provider: another provider is a new
// runtime generation. Both bridges call it for the key; only a value
// other than the one the generation was made for counts.
func (p *aiProviders) settingChanged() {
	if p.stopped || p.read() == p.setting {
		return
	}
	if !p.known && assistant.IsAccountProvider(p.read()) {
		p.refresh()
	}
	p.runtimeChanged()
}

// runtimeChanged makes the provider anew (rebuildAPI) and tells the
// observers that what runs under way must go.
func (p *aiProviders) runtimeChanged() {
	p.generation++
	p.setting = p.read()
	p.rebuildCodex()
	p.rebuild()
	p.notify(true)
}

// rebuild is the provider over the chosen account, nil while none is
// chosen and listed or there is no caller.
func (p *aiProviders) rebuild() {
	p.provider = nil
	if p.source() != assistant.SourceAccount || p.caller == nil {
		return
	}
	acc, ok := p.account()
	if !ok {
		return
	}
	p.provider = apiassistant.New(p.caller, p.loop, acc, p.sessions, p.log)
}

// observe calls f after each change (runtime: a new generation) until the
// returned function.
func (p *aiProviders) observe(f func(runtime bool)) (remove func()) {
	p.nextObserver++
	id := p.nextObserver
	p.observers[id] = f
	return func() { delete(p.observers, id) }
}

func (p *aiProviders) notify(runtime bool) {
	if p.stopped {
		return
	}
	ids := make([]int, 0, len(p.observers))
	for id := range p.observers {
		ids = append(ids, id)
	}
	slices.Sort(ids)
	for _, id := range ids {
		if f, ok := p.observers[id]; ok {
			f(runtime)
		}
	}
}

// handle takes a notification of the daemon: true for
// notify.assistantEvent, which goes to its session.
func (p *aiProviders) handle(method string, params json.RawMessage) bool {
	return p.sessions.Handle(method, params)
}

// connectionChanged: the connection came (the accounts listed again) or
// went (every session of the daemon's assistant with it).
func (p *aiProviders) connectionChanged(connected bool) {
	if p.stopped {
		return
	}
	if connected {
		p.refresh()
		return
	}
	p.sessions.Disconnected()
}

// stop ends the choice: no listing is taken any more, nobody is told.
func (p *aiProviders) stop() {
	p.stopped = true
	p.listGen++
	p.observers = map[int]func(bool){}
	p.catalog.gen++
	p.closeChatGPT()
}

// --- providers that cannot run --------------------------------------------------

// unavailableAPI stands in for the provider over an account that cannot be
// used yet (no caller, not listed yet); its name is the account's.
type unavailableAPI struct{ name string }

func (u unavailableAPI) Name() string   { return u.name }
func (unavailableAPI) Model() string    { return "" }
func (unavailableAPI) HasConsent() bool { return false }
func (unavailableAPI) AcceptConsent()   {}
func (unavailableAPI) Open(context.Context, assistantpanel.SessionSpec) (assistantpanel.Session, error) {
	return nil, errors.New("api_unavailable")
}

// unavailableChatGPT is ChatGPT without its connection (not in this run).
type unavailableChatGPT struct{ name string }

func (u unavailableChatGPT) Name() string   { return u.name }
func (unavailableChatGPT) Model() string    { return "" }
func (unavailableChatGPT) HasConsent() bool { return false }
func (unavailableChatGPT) AcceptConsent()   {}
func (unavailableChatGPT) Open(context.Context, assistantpanel.SessionSpec) (assistantpanel.Session, error) {
	return nil, errors.New("chatgpt_unavailable")
}

// --- the board's words ------------------------------------------------------------

// providerSwaps are the board's msgids that speak of Claude Code
// (board.ProviderSwappedTexts), read once.
var providerSwaps = board.ProviderSwappedTexts()

// providerBoardTranslator says the board's texts of Claude Code in the
// words of an AI provider account while one is in effect
// (providerBoardTranslator of the GTK window).
type providerBoardTranslator struct {
	ai *aiProviders
	board.Translator
}

func (t providerBoardTranslator) T(msgid string) string {
	if t.ai != nil && t.ai.source() == assistant.SourceChatGPT {
		return t.chatGPT(msgid)
	}
	if t.ai == nil || t.ai.source() != assistant.SourceAccount {
		return t.Translator.T(msgid)
	}
	words := assistant.APIText(t.Translator)
	if swap, ok := providerSwaps[msgid]; ok {
		switch swap {
		case board.SwapNotFound:
			return words.BoardAccountOff
		case board.SwapNotSignedIn:
			return words.BoardKeyRefused
		case board.SwapConsent:
			acc, _ := t.ai.account()
			return fmt.Sprintf(words.BoardConsentBody, assistant.Destination(t.Translator, acc))
		}
	}
	// The assistant's own texts of Claude Code's sign-in that the triage
	// shows: over an account both buttons open its settings.
	switch msgid {
	case "Claude Code was not found on this computer":
		return words.BoardAccountOff
	case "Claude Code is not signed in. Sign in under AI in the preferences.":
		return words.BoardKeyRefused
	case "Get Claude Code…", "Sign In…":
		return words.SetUpInIntegrations
	}
	return t.Translator.T(msgid)
}

// chatGPT says the board's texts of Claude Code in ChatGPT's words
// (providerBoardTranslator's usesChatGPT).
func (t providerBoardTranslator) chatGPT(msgid string) string {
	words := assistant.ChatGPTText(t.Translator)
	if swap, ok := providerSwaps[msgid]; ok {
		switch swap {
		case board.SwapNotFound:
			return words.NativeMissingCodex
		case board.SwapNotSignedIn:
			return words.Reconnect
		case board.SwapConsent:
			return words.BoardConsentBody
		}
	}
	// The assistant's own texts of Claude Code's sign-in that the triage
	// shows (assistant.SignInTexts, PanelTexts).
	switch msgid {
	case "Claude Code was not found on this computer":
		return words.NativeMissingCodex
	case "Claude Code is not signed in. Sign in under AI in the preferences.":
		return words.Reconnect
	case "Get Claude Code…":
		return words.Install
	case "Sign In…":
		return words.SignIn
	case "Waiting for the sign-in in your browser…":
		return words.Connecting
	}
	return t.Translator.T(msgid)
}

// --- the Locator and the settings over the provider ------------------------------

// aiLocator is the board's Locator over the provider in effect
// (providerLocator): Claude Code on disk; for an account "found" while it
// exists and is switched on and "signed in" while the provider has not
// refused its key; Codex found while ChatGPT's connection exists, signed
// in while it is ready.
type aiLocator struct {
	ai     *aiProviders
	claude *assistantpanel.Locator
}

func (l aiLocator) Locate() string {
	switch l.ai.source() {
	case assistant.SourceChatGPT:
		if l.ai.codex == nil {
			return ""
		}
		return l.ai.locateCodex()
	case assistant.SourceAccount:
		if acc, ok := l.ai.account(); ok && acc.Enabled {
			return string(acc.ID)
		}
		return ""
	}
	return l.claude.Locate()
}

func (l aiLocator) Refresh() {
	switch l.ai.source() {
	case assistant.SourceChatGPT:
	case assistant.SourceAccount:
		l.ai.refresh()
	default:
		l.claude.Refresh()
	}
}

func (l aiLocator) SigningIn() bool {
	switch l.ai.source() {
	case assistant.SourceChatGPT:
		return l.ai.gpt != nil && l.ai.gptConn.Status == chatgpt.SigningIn
	case assistant.SourceAccount:
		return false
	}
	return l.claude.SigningIn()
}

func (l aiLocator) SignedIn(done func(assistantpanel.SignIn)) {
	switch l.ai.source() {
	case assistant.SourceChatGPT:
		done(assistantpanel.SignIn{Known: true, SignedIn: l.ai.chatGPTReady()})
		return
	case assistant.SourceAccount:
		acc, ok := l.ai.account()
		done(assistantpanel.SignIn{Known: true, SignedIn: ok && acc.State.Status != api.SyncAuthRequired})
		return
	}
	l.claude.SignedIn(done)
}

func (l aiLocator) OnSignInChange(f func()) func() {
	remove := l.ai.observe(func(bool) { f() })
	legacy := l.claude.OnSignInChange(f)
	return func() { remove(); legacy() }
}

// providerConsents are the consents over the provider in effect
// (providerSettings of the GTK window): Claude Code's are the settings'
// keys (raw); an account's both are the account's (its dialog asked it,
// AcceptConsent writes a newer text's version to the daemon; withdrawing
// leaves it, the daemon's board preference is what stops the triage);
// ChatGPT's are versions in the settings, the panel's and the board's
// (board: the triage's, boardProviderSettings, whose panel consent is
// the board's too and never written).
type providerConsents struct {
	ai    *aiProviders
	raw   boardtriage.Settings
	board bool
}

var _ boardtriage.Settings = providerConsents{}

func (s providerConsents) AssistantModel() assistant.Model { return s.raw.AssistantModel() }
func (s providerConsents) AssistantClaudePath() string     { return s.raw.AssistantClaudePath() }
func (s providerConsents) BoardTriageModel() assistant.Model {
	return s.raw.BoardTriageModel()
}

func (s providerConsents) AssistantConsent() bool {
	switch s.ai.source() {
	case assistant.SourceChatGPT:
		k := s.ai.keys()
		if s.board {
			return k.boardConsent == chatGPTConsentVersion
		}
		return k.consent == chatGPTConsentVersion
	case assistant.SourceAccount:
		return s.ai.consent()
	}
	return s.raw.AssistantConsent()
}

func (s providerConsents) SetAssistantConsent(ok bool) {
	switch s.ai.source() {
	case assistant.SourceChatGPT:
		if !s.board {
			s.ai.setChatGPTConsent(false, ok)
		}
	case assistant.SourceAccount:
		if ok {
			s.ai.acceptConsent()
		}
	default:
		s.raw.SetAssistantConsent(ok)
	}
}

func (s providerConsents) BoardTriageConsent() bool {
	switch s.ai.source() {
	case assistant.SourceChatGPT:
		return s.ai.keys().boardConsent == chatGPTConsentVersion
	case assistant.SourceAccount:
		return s.ai.consent()
	}
	return s.raw.BoardTriageConsent()
}

func (s providerConsents) SetBoardTriageConsent(ok bool) {
	switch s.ai.source() {
	case assistant.SourceChatGPT:
		s.ai.setChatGPTConsent(true, ok)
	case assistant.SourceAccount:
		if ok {
			s.ai.acceptConsent()
		}
	default:
		s.raw.SetBoardTriageConsent(ok)
	}
}
