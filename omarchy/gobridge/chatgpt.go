// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"encoding/json"
	"fmt"
	"net/http"
	"os"
	"path/filepath"
	"slices"
	"strconv"
	"time"

	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/chatgpt"
	"github.com/schotek/malachi/ui/internal/integrations"
)

// Part 4c of the Assistant: ChatGPT (Codex), the provider of the GTK
// window's chatgpt.go, chatgpt_integration.go and the ChatGPT parts of
// preferences_chatgpt.go, over ui/internal/chatgpt unchanged: the
// sign-in with ChatGPT in the browser (ConnectionService: OAuth on a
// loopback callback, the tokens in the Secret Service), Codex found on
// this computer (Locate, Version), its model catalogue (Provider.GetModels)
// and the Codex sessions of the panel, the one-shot requests and the
// board (Provider). The consents are versions in the settings
// (assistant-chatgpt-consent-version, board-triage-chatgpt-consent-version:
// 1 given), the models the settings' (assistant-chatgpt-model,
// board-triage-chatgpt-model: "" the provider's default).
//
// Everything that reaches outside this process comes in chatGPTDeps:
// the token store, the HTTP client of the sign-in, the browser, where
// Codex is and its version. Only a real run has them (cgo.go
// realChatGPTDeps, asked for by MailApp's attach); without them (the C++
// tests, the samples) ChatGPT is listed and says that it could not
// connect, and nothing is stored, asked or started. The Go tests inject
// fakes: a store in memory, an OAuth server on 127.0.0.1, a browser that
// follows the callback itself and a stand-in Codex.

// The settings keys of ChatGPT (the gschema's names).
const (
	keyAssistantCodexPath      = "assistant-codex-path"
	keyAssistantChatGPTModel   = "assistant-chatgpt-model"
	keyAssistantChatGPTConsent = "assistant-chatgpt-consent-version"
	keyBoardChatGPTModel       = "board-triage-chatgpt-model"
	keyBoardChatGPTConsent     = "board-triage-chatgpt-consent-version"
)

// chatGPTConsentVersion is the consent's version GTK counts as given
// (chatgpt.go: == 1).
const chatGPTConsentVersion = 1

// chatGPTCatalogTimeout bounds one model/list of Codex.
const chatGPTCatalogTimeout = time.Minute

// The events of the ChatGPT dialog (assistantbridge.h).
const (
	eventAssistantChatGPT      = "assistant.chatgpt"
	eventAssistantChatGPTShow  = "assistant.chatgptShow"
	eventAssistantChatGPTToast = "assistant.chatgptToast"
	// eventAssistantPrefsToast is a toast on the Preferences window: the
	// Disconnect of ChatGPT's row in Integrations that the provider did
	// not confirm (integrations_page.go removeLocal).
	eventAssistantPrefsToast = "assistant.prefsToast"
)

// chatGPTDeps is how ChatGPT reaches outside the process.
type chatGPTDeps struct {
	// Store keeps the registration and the tokens (the Secret Service in a
	// real run). Required.
	Store chatgpt.CredentialStore
	// HTTP is the client of the sign-in and of Codex's gateway (nil: the
	// package's own, the network).
	HTTP *http.Client
	// Launch opens the sign-in page in the browser.
	Launch func(url string) error
	// Bridge is malachi-mcp, Socket the daemon's socket for it.
	Bridge, Socket string
	// Dir is the sessions' private directory; Env Codex's environment
	// (filtered by assistant.ChildEnv).
	Dir string
	Env []string
	// Prompter builds the prompts (nil: the daemon's assistant.prompt).
	Prompter assistantpanel.Prompter
	// Locate is Codex's path for the setting (nil: chatgpt.Locate),
	// Version its version (nil: chatgpt.Version, which runs it).
	Locate  func(saved string) string
	Version func(ctx context.Context, path string) (string, error)
}

// chatGPTKeys are ChatGPT's settings as last read on the main thread;
// Codex's sessions read them on their goroutines (the host's settings
// are the main thread's only).
type chatGPTKeys struct {
	codexPath, model, boardModel string
	consent, boardConsent        int
}

// chatGPTCatalog is Codex's model catalogue, listed once per key (Codex,
// the connection).
type chatGPTCatalog struct {
	key     string
	gen     int
	models  []chatgpt.Model
	failed  bool
	loading bool
}

// realChatGPTDeps are a real run's: the native store under the user's
// configuration, the system browser through the window (the event
// assistant.openLink), the sessions under ~/.cache/malachi/assistant/
// chatgpt. False in a Flatpak (GTK's initChatGPT) or without the
// directories.
func realChatGPTDeps(h Host, l *Loop, bridge, socket string) (chatGPTDeps, bool) {
	if os.Getenv("FLATPAK_ID") != "" {
		return chatGPTDeps{}, false
	}
	config, err := os.UserConfigDir()
	if err != nil {
		return chatGPTDeps{}, false
	}
	cache, err := os.UserCacheDir()
	if err != nil {
		return chatGPTDeps{}, false
	}
	store, err := chatgpt.NewNativeStore(filepath.Join(config, "malachi", "chatgpt"))
	if err != nil {
		return chatGPTDeps{}, false
	}
	launch := func(url string) error {
		// The window hands it to the desktop; the page's address is never
		// logged (it carries the sign-in's state).
		l.Post(func() {
			if raw, err := json.Marshal(linkEvent{URL: url}); err == nil {
				h.Emit(eventAssistantOpenLink, raw)
			}
		})
		return nil
	}
	return chatGPTDeps{Store: store, Launch: launch, Bridge: bridge, Socket: socket,
		Dir: filepath.Join(cache, "malachi", "assistant", "chatgpt"), Env: os.Environ()}, true
}

// --- the provider ----------------------------------------------------------------

// readChatGPTKeys reads ChatGPT's keys (main thread).
func (p *aiProviders) readChatGPTKeys() chatGPTKeys {
	str := func(key string) string {
		var s string
		if raw := p.host.Setting(key, nil); raw != nil && json.Unmarshal(raw, &s) == nil {
			return s
		}
		return ""
	}
	num := func(key string) int {
		var n int
		if raw := p.host.Setting(key, nil); raw != nil && json.Unmarshal(raw, &n) == nil {
			return n
		}
		return 0
	}
	return chatGPTKeys{codexPath: str(keyAssistantCodexPath), model: str(keyAssistantChatGPTModel),
		boardModel: str(keyBoardChatGPTModel), consent: num(keyAssistantChatGPTConsent),
		boardConsent: num(keyBoardChatGPTConsent)}
}

// keys are ChatGPT's keys as last read (any goroutine).
func (p *aiProviders) keys() chatGPTKeys {
	if k := p.gptKeys.Load(); k != nil {
		return *k
	}
	return chatGPTKeys{}
}

// chatGPTKeysChanged reads ChatGPT's keys again; both bridges call it for
// the keys, only a changed value counts (initChatGPT's OnChanged): Codex's
// path or a model is a new runtime generation, the panel's consent
// withdrawn too (given, the observers are told), the board's consent
// tells the observers.
func (p *aiProviders) chatGPTKeysChanged() {
	if p.stopped {
		return
	}
	before := p.keys()
	after := p.readChatGPTKeys()
	if before == after {
		return
	}
	p.gptKeys.Store(&after)
	switch {
	case before.codexPath != after.codexPath, before.model != after.model, before.boardModel != after.boardModel,
		before.consent != after.consent && after.consent != chatGPTConsentVersion:
		p.runtimeChanged()
	default:
		p.notify(false)
	}
}

// enableChatGPT makes ChatGPT's connection over deps (initChatGPT), once;
// false without a store or when it exists.
func (p *aiProviders) enableChatGPT(deps chatGPTDeps) bool {
	if p.gpt != nil || p.stopped || deps.Store == nil {
		return false
	}
	if deps.Locate == nil {
		deps.Locate = chatgpt.Locate
	}
	if deps.Version == nil {
		deps.Version = chatgpt.Version
	}
	if deps.Prompter == nil && p.caller != nil {
		deps.Prompter = assistantpanel.NewPrompter(p.caller)
	}
	p.gptDeps = deps
	svc := chatgpt.NewConnectionService(deps.HTTP, deps.Store, chatgpt.NewBrowser(deps.Launch))
	p.gpt = svc
	p.removeGPT = svc.Observe(func(c chatgpt.Connection) {
		p.loop.Post(func() {
			if p.stopped || p.gpt != svc {
				return
			}
			before := p.gptConn
			p.gptConn = c
			// Another status or connection is a new runtime generation.
			if c.Status != before.Status || c.ConnectionID != before.ConnectionID {
				p.runtimeChanged()
			} else {
				p.notify(false)
			}
		})
	})
	go func() { _ = svc.Initialize(context.Background()) }()
	p.rebuildCodex()
	p.notify(false)
	return true
}

// closeChatGPT cancels a sign-in and every Codex session (CloseChatGPT).
func (p *aiProviders) closeChatGPT() {
	if p.removeGPT != nil {
		p.removeGPT()
		p.removeGPT = nil
	}
	if p.gpt != nil {
		p.gpt.Close()
	}
}

// locateCodex is Codex's path for the setting ("" not found).
func (p *aiProviders) locateCodex() string { return p.locateCodexAt(p.keys().codexPath) }

// locateCodexAt is Codex's path for saved, an explicit choice
// authoritative ("" empty looks in the usual places).
func (p *aiProviders) locateCodexAt(saved string) string {
	if p.gptDeps.Locate != nil {
		return p.gptDeps.Locate(saved)
	}
	return chatgpt.Locate(saved)
}

// chatGPTReady says whether ChatGPT can run (chatGPTReady): connected and
// Codex found.
func (p *aiProviders) chatGPTReady() bool {
	return p.gpt != nil && p.gpt.IsReady() && p.locateCodex() != ""
}

// chatGPTProblem says why ChatGPT cannot run the message actions
// (chatGPTProblem); "" when it can. bridge is malachi-mcp.
func (p *aiProviders) chatGPTProblem(tr assistant.Translator, bridge string) string {
	t := assistant.ChatGPTText(tr)
	switch {
	case os.Getenv("FLATPAK_ID") != "":
		return t.FlatpakUnavailable
	case p.locateCodex() == "":
		return t.NativeMissingCodex
	case !p.chatGPTReady():
		return t.Reconnect
	case bridge == "":
		return assistant.PanelTexts(tr).ToolsMissing
	}
	return ""
}

// rebuildCodex makes the panel's Codex provider anew (rebuildCodex): its
// model and consent are the panel's.
func (p *aiProviders) rebuildCodex() {
	p.codex = nil
	if p.gpt == nil {
		return
	}
	p.codex = p.newCodex(false)
	_ = p.codex.CleanAbandonedSessions()
}

// newCodex is a Codex provider with the panel's model and consent, or the
// board's (boardProvider).
func (p *aiProviders) newCodex(board bool) *chatgpt.Provider {
	k := p.keys()
	model := k.model
	if board {
		model = k.boardModel
	}
	return chatgpt.NewProvider(chatgpt.Options{
		Executable: p.locateCodex,
		Bridge:     p.gptDeps.Bridge, Socket: p.gptDeps.Socket, Directory: p.gptDeps.Dir, Env: p.gptDeps.Env,
		// A model chosen is a new runtime generation: this one stays.
		Model: func() string { return model },
		HasConsent: func() bool {
			k := p.keys()
			if board {
				return k.boardConsent == chatGPTConsentVersion
			}
			return k.consent == chatGPTConsentVersion
		},
		AcceptConsent: func() { p.setChatGPTConsent(board, true) },
		HTTPClient:    p.gptDeps.HTTP, Prompter: p.gptDeps.Prompter, Translator: translator{p.host},
	}, p.gpt)
}

// boardProvider is the board's triage provider (boardProvider): ChatGPT
// with the board's model and consent, else the panel's.
func (p *aiProviders) boardProvider(tr assistant.Translator) assistantpanel.Provider {
	if p.source() != assistant.SourceChatGPT {
		return p.current(tr)
	}
	if p.gpt == nil {
		return unavailableChatGPT{name: assistant.ChatGPTText(tr).Name}
	}
	return p.newCodex(true)
}

// setChatGPTConsent writes the panel's or the board's consent version
// (1 given, 0 withdrawn): at once for the sessions, the setting on the
// main thread.
func (p *aiProviders) setChatGPTConsent(board, ok bool) {
	v := 0
	if ok {
		v = chatGPTConsentVersion
	}
	k := p.keys()
	key := keyAssistantChatGPTConsent
	if board {
		k.boardConsent, key = v, keyBoardChatGPTConsent
	} else {
		k.consent = v
	}
	p.gptKeys.Store(&k)
	p.loop.Post(func() {
		if raw, err := json.Marshal(v); err == nil {
			p.host.Setting(key, raw)
		}
		p.chatGPTKeysChanged()
		if !ok && !board && !p.stopped {
			// Withdrawn: what runs under it goes (initChatGPT).
			p.runtimeChanged()
			return
		}
		p.notify(false)
	})
}

// signInChatGPT signs in with ChatGPT in the browser (Continue with
// ChatGPT, Reconnect to ChatGPT) and calls done on the main loop; the
// board's triage asks again whether its provider is signed in.
func (p *aiProviders) signInChatGPT(ctx context.Context, done func(error)) {
	svc := p.gpt
	if svc == nil || p.stopped {
		done(context.Canceled)
		return
	}
	go func() {
		err := svc.SignIn(ctx)
		p.loop.Post(func() {
			if !p.stopped && err == nil {
				p.notify(false)
			}
			done(err)
		})
	}()
}

// reconnectChatGPT is the panel's Reconnect to ChatGPT
// (assistantpanel.Controller.ReconnectProvider): ctx is the panel's.
func (p *aiProviders) reconnectChatGPT(ctx context.Context, done func(ok bool)) {
	if p.gpt == nil || p.stopped {
		done(false)
		return
	}
	p.signInChatGPT(ctx, func(err error) { done(err == nil && !p.stopped) })
}

// disconnectChatGPT signs out (Disconnect): a sign-in under way is
// cancelled first; done gets whether the provider confirmed it.
func (p *aiProviders) disconnectChatGPT(done func(confirmed bool, err error)) {
	svc := p.gpt
	if svc == nil {
		return
	}
	svc.CancelSignIn()
	go func() {
		confirmed, err := svc.Disconnect(context.Background())
		p.loop.Post(func() { done(confirmed, err) })
	}()
}

// chatGPTModels is Codex's catalogue for the connection and Codex now,
// listed once per key while ChatGPT is ready (bindProviderModel); failed
// says it could not be listed. The observers are told when it comes.
func (p *aiProviders) chatGPTModels() (models []chatgpt.Model, failed bool) {
	key := p.locateCodex() + "\x00" + p.gptConn.ConnectionID + "\x00" + strconv.Itoa(int(p.gptConn.Status))
	if p.catalog.key != key {
		p.catalog = chatGPTCatalog{key: key, gen: p.catalog.gen + 1}
		if p.codex != nil && p.chatGPTReady() {
			runtime, gen := p.codex, p.catalog.gen
			p.catalog.loading = true
			go func() {
				ctx, cancel := context.WithTimeout(context.Background(), chatGPTCatalogTimeout)
				defer cancel()
				models, err := runtime.GetModels(ctx)
				p.loop.Post(func() {
					if p.stopped || p.catalog.gen != gen {
						return
					}
					p.catalog.loading = false
					if err != nil {
						p.catalog.failed = true
					} else {
						p.catalog.models = append([]chatgpt.Model{}, models...)
					}
					p.notify(false)
				})
			}()
		}
	}
	return p.catalog.models, p.catalog.failed
}

// chatGPTModelChoice is a Model row over ChatGPT (bindProviderModel's
// fill): the provider's default first, then the catalogue, then current
// when the catalogue lacks it; ids are the entries' values.
func (p *aiProviders) chatGPTModelChoice(tr assistant.Translator, current string) (ids, labels []string, index int,
	subtitle string) {
	t := assistant.ChatGPTText(tr)
	models, failed := p.chatGPTModels()
	ids, labels = []string{""}, []string{t.DefaultModel}
	for _, m := range models {
		if m.ID == "" || slices.Contains(ids, m.ID) {
			continue
		}
		ids = append(ids, m.ID)
		if m.Name != "" {
			labels = append(labels, m.Name)
		} else {
			labels = append(labels, m.ID)
		}
	}
	if !slices.Contains(ids, current) {
		ids = append(ids, current)
		labels = append(labels, current)
	}
	if failed {
		subtitle = t.ModelsUnavailable
	}
	return ids, labels, slices.Index(ids, current), subtitle
}

// --- the dialog ------------------------------------------------------------------

// ChatGPTButton is a button of the dialog.
type ChatGPTButton struct {
	Label   string `json:"label"`
	Shown   bool   `json:"shown"`
	Enabled bool   `json:"enabled"`
}

// ChatGPTDialog is the ChatGPT integration's dialog
// (chatgpt_integration.go bind's update): the group's description,
// Codex (its path and version, or why not; Choose…, Get Codex…), the
// account (its state; Continue with ChatGPT, Disconnect), the panel's
// Model and Manage usage.
type ChatGPTDialog struct {
	Open          bool                `json:"open"`
	Title         string              `json:"title"`
	Description   string              `json:"description"`
	CodexTitle    string              `json:"codexTitle"`
	CodexSubtitle string              `json:"codexSubtitle"`
	Choose        ChatGPTButton       `json:"choose"`
	Install       ChatGPTButton       `json:"install"`
	AccountTitle  string              `json:"accountTitle"`
	AccountState  string              `json:"accountState"`
	SignIn        ChatGPTButton       `json:"signIn"`
	Disconnect    ChatGPTButton       `json:"disconnect"`
	Model         AssistantPrefChoice `json:"model"`
	UsageTitle    string              `json:"usageTitle"`
	Usage         ChatGPTButton       `json:"usage"`
}

// chatGPTDialog is the dialog's state in the Assistant.
type chatGPTDialog struct {
	open bool
	out  channel
	// busy: Continue with ChatGPT runs from here.
	busy bool
	// removing: the Disconnect of ChatGPT's row in Preferences →
	// Integrations runs (its Remove insensitive meanwhile,
	// integrations_page.go removeLocal).
	removing bool
	// The version of Codex as last asked (versionPath's; failedPath: it
	// could not be read), gen the question's.
	version, versionPath, failedPath, asking string
	gen                                      int
	cancel                                   context.CancelFunc
}

// ChatGPT is the dialog now.
func (a *AssistantBridge) ChatGPT() ChatGPTDialog {
	tr := a.tr()
	t := assistant.ChatGPTText(tr)
	panel := assistant.PanelTexts(tr)
	ai := a.ai
	flatpak := os.Getenv("FLATPAK_ID") != ""
	ready := ai != nil && ai.gpt != nil && !flatpak
	out := ChatGPTDialog{Open: a.gpt.open, Title: t.Name, Description: t.Description, CodexTitle: t.Codex,
		AccountTitle: a.host.T("Account"), UsageTitle: t.Usage}
	switch {
	case flatpak:
		out.Description = t.FlatpakUnavailable
	case !ready:
		out.Description = t.ConnectionFailed
	}
	var conn chatgpt.Connection
	if ready {
		conn = ai.gptConn
	}
	connected := conn.Status == chatgpt.Connected
	out.AccountState = t.Disconnected
	switch conn.Status {
	case chatgpt.Connected:
		out.AccountState = fmt.Sprintf(t.Connected, conn.Email)
	case chatgpt.SigningIn:
		out.AccountState = t.Connecting
	case chatgpt.ReconnectRequired:
		out.AccountState = t.Reconnect
	}
	out.SignIn = ChatGPTButton{Label: t.SignIn, Shown: !connected,
		Enabled: ready && !a.gpt.busy && conn.Status != chatgpt.SigningIn}
	out.Disconnect = ChatGPTButton{Label: t.Disconnect, Enabled: ready,
		Shown: connected || conn.Status == chatgpt.SigningIn || conn.Status == chatgpt.ReconnectRequired}
	out.Usage = ChatGPTButton{Label: t.Usage, Shown: true, Enabled: connected}
	path := ""
	if ai != nil {
		path = ai.locateCodex()
	}
	out.CodexSubtitle = t.NativeMissingCodex
	if path != "" {
		out.CodexSubtitle = path
		if a.gpt.versionPath == path && a.gpt.version != "" {
			out.CodexSubtitle += " · " + a.gpt.version
		}
	}
	out.Choose = ChatGPTButton{Label: panel.Choose, Shown: true, Enabled: !flatpak}
	out.Install = ChatGPTButton{Label: t.Install, Shown: path == "", Enabled: true}
	out.Model = AssistantPrefChoice{Shown: true, Title: panel.Model, Enabled: connected}
	if ai != nil {
		ids, labels, index, subtitle := ai.chatGPTModelChoice(tr, ai.keys().model)
		out.Model.Options, out.Model.Index, out.Model.Subtitle = labels, index, subtitle
		for range ids {
			out.Model.Usable = append(out.Model.Usable, true)
		}
	}
	return out
}

// chatGPTChanged publishes the dialog while it is open, and asks Codex
// for its version when it is not known for the path found.
func (a *AssistantBridge) chatGPTChanged() {
	if !a.gpt.open || a.stopped {
		return
	}
	a.askCodexVersion()
	a.schedule(&a.gpt.out, eventAssistantChatGPT, func() any { return a.ChatGPT() })
}

// askCodexVersion asks Codex for its version (codex --version) in the
// background, once per path; only with ChatGPT's connection made (a real
// run, or a test's stand-in).
func (a *AssistantBridge) askCodexVersion() {
	ai := a.ai
	if ai == nil || ai.gpt == nil || ai.gptDeps.Version == nil {
		return
	}
	path := ai.locateCodex()
	if path == "" || path == a.gpt.asking || path == a.gpt.failedPath ||
		(path == a.gpt.versionPath && a.gpt.version != "") {
		return
	}
	if a.gpt.cancel != nil {
		a.gpt.cancel()
	}
	a.gpt.gen++
	gen := a.gpt.gen
	ctx, cancel := context.WithCancel(context.Background())
	a.gpt.cancel, a.gpt.asking = cancel, path
	version := ai.gptDeps.Version
	go func() {
		v, err := version(ctx, path)
		a.loop.Post(func() {
			if a.stopped || gen != a.gpt.gen {
				return
			}
			a.gpt.asking = ""
			if err != nil {
				a.gpt.failedPath = path
				return
			}
			a.gpt.versionPath, a.gpt.version = path, v
			a.changed()
		})
	}()
}

// chatGPTAction runs an action of the dialog; handled false for another.
//
//	chatgptOpen            the dialog (Integrations → ChatGPT): the window
//	                       is asked to show it (assistant.chatgptShow)
//	chatgptClose           the window went
//	chatgptSignIn          Continue with ChatGPT
//	chatgptDisconnect      Disconnect; {prefs}: the Remove of ChatGPT's
//	                       row in Preferences → Integrations, after its
//	                       question (integrations_page.go removeLocal):
//	                       the row's Remove insensitive while it runs,
//	                       its toast on Preferences (assistant.prefsToast)
//	chatgptChoose {path}   Choose…: a native Codex executable
//	chatgptInstall         Get Codex… (its page)
//	chatgptUsage           Manage usage (ChatGPT's page)
//	chatgptModel {value}   the Model row's entry
func (a *AssistantBridge) chatGPTAction(name string, args AssistantArgs) (ok, handled bool) {
	switch name {
	case "chatgptOpen", "chatgptClose", "chatgptSignIn", "chatgptDisconnect", "chatgptChoose", "chatgptInstall",
		"chatgptUsage", "chatgptModel":
	default:
		return false, false
	}
	if !a.attached || a.ai == nil {
		return false, true
	}
	ai := a.ai
	t := assistant.ChatGPTText(a.tr())
	toast := func(text string) {
		if a.gpt.open {
			a.emit(eventAssistantChatGPTToast, textEvent{Text: text})
		}
	}
	switch name {
	case "chatgptOpen":
		a.gpt.open = true
		a.gpt.out.last = nil
		a.emit(eventAssistantChatGPTShow, struct{}{})
		a.changed()
	case "chatgptClose":
		if !a.gpt.open {
			return false, true
		}
		a.gpt.open = false
		a.gpt.gen++
		if a.gpt.cancel != nil {
			a.gpt.cancel()
			a.gpt.cancel = nil
		}
		a.gpt.asking = ""
	case "chatgptSignIn":
		if ai.gpt == nil || a.gpt.busy || ai.gptConn.Status == chatgpt.SigningIn {
			return false, true
		}
		a.gpt.busy = true
		a.changed()
		ai.signInChatGPT(context.Background(), func(err error) {
			a.gpt.busy = false
			if a.stopped {
				return
			}
			if err != nil {
				toast(t.ConnectionFailed)
			}
			a.changed()
		})
	case "chatgptDisconnect":
		if ai.gpt == nil || (args.Prefs && a.gpt.removing) {
			return false, true
		}
		prefs := args.Prefs
		if prefs {
			a.gpt.removing = true
			a.changed()
		}
		ai.disconnectChatGPT(func(confirmed bool, err error) {
			if prefs {
				a.gpt.removing = false
			}
			if a.stopped {
				return
			}
			if err != nil || !confirmed {
				if prefs {
					// The row's Remove: the toast on Preferences, as
					// GTK's d.AddToast there.
					a.emit(eventAssistantPrefsToast, textEvent{Text: t.RevocationUnconfirmed})
				} else {
					toast(t.RevocationUnconfirmed)
				}
			}
			a.changed()
		})
	case "chatgptChoose":
		// Only a native Codex is taken (Locate on the chosen file).
		if os.Getenv("FLATPAK_ID") != "" || args.Path == "" || ai.locateCodexAt(args.Path) == "" {
			return false, true
		}
		a.write(keyAssistantCodexPath, args.Path)
		a.gpt.failedPath = ""
		ai.chatGPTKeysChanged()
		a.changed()
	case "chatgptInstall":
		a.openLink(chatgpt.InstallURL)
	case "chatgptUsage":
		if ai.gptConn.Status != chatgpt.Connected {
			return false, true
		}
		a.openLink(chatgpt.UsageURL)
	case "chatgptModel":
		if ai.gptConn.Status != chatgpt.Connected {
			return false, true
		}
		return a.setChatGPTModel(keyAssistantChatGPTModel, args.Value), true
	}
	return true, true
}

// setChatGPTModel writes the entry value of the panel's Model row over
// ChatGPT to key; false out of range or unchanged.
func (a *AssistantBridge) setChatGPTModel(key string, value int) bool {
	current := a.ai.keys().model
	ids, _, _, _ := a.ai.chatGPTModelChoice(a.tr(), current)
	if value < 0 || value >= len(ids) || ids[value] == current {
		return false
	}
	a.write(key, ids[value])
	a.ai.chatGPTKeysChanged()
	a.changed()
	return true
}

// AssistantPrefChatGPT is ChatGPT on Preferences → Integrations
// (integrations_page.go): connected, the row of Connected Services
// (integrations.LocalRowFor) with Settings; else its entry of Available
// Services with Add…. Both open the dialog (chatgptOpen). The row also
// has its Remove (CanRemove: Disconnect, RemoveLabel) with the question
// it asks first (RemoveHeading, RemoveBody); Removing while that
// Disconnect runs (chatgptDisconnect {prefs}).
type AssistantPrefChatGPT struct {
	Shown         bool   `json:"shown"`
	Connected     bool   `json:"connected"`
	Title         string `json:"title"`
	Subtitle      string `json:"subtitle"`
	Badge         string `json:"badge"`
	Label         string `json:"label"`
	CanRemove     bool   `json:"canRemove"`
	RemoveLabel   string `json:"removeLabel"`
	RemoveHeading string `json:"removeHeading"`
	RemoveBody    string `json:"removeBody"`
	Removing      bool   `json:"removing"`
}

// chatGPTPrefs is the Integrations page's ChatGPT.
func (a *AssistantBridge) chatGPTPrefs() AssistantPrefChatGPT {
	if a.ai == nil {
		return AssistantPrefChatGPT{}
	}
	tr := a.tr()
	page := integrations.Texts(tr)
	state := integrations.ChatGPTState{CodexFound: a.ai.locateCodex() != ""}
	if a.ai.gpt != nil && a.ai.gptConn.Status == chatgpt.Connected {
		state.Connected, state.Account = true, a.ai.gptConn.Email
	}
	if row, shown := integrations.LocalRowFor(integrations.LocalChatGPT, integrations.ClaudeState{}, state, tr); shown {
		return AssistantPrefChatGPT{Shown: true, Connected: true, Title: row.Title, Subtitle: row.Subtitle,
			Badge: row.Badge, Label: page.Settings, CanRemove: row.CanRemove, RemoveLabel: row.RemoveLabel,
			RemoveHeading: row.RemoveHeading, RemoveBody: row.RemoveBody, Removing: a.gpt.removing}
	}
	for _, s := range integrations.Catalog(tr) {
		if s.Local == integrations.LocalChatGPT {
			return AssistantPrefChatGPT{Shown: true, Title: s.Name, Subtitle: s.Description, Badge: s.Badge,
				Label: page.Add}
		}
	}
	return AssistantPrefChatGPT{}
}

// stopChatGPT ends the dialog's question of Codex's version.
func (a *AssistantBridge) stopChatGPT() {
	a.gpt.gen++
	if a.gpt.cancel != nil {
		a.gpt.cancel()
		a.gpt.cancel = nil
	}
}
