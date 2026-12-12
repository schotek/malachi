// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"strings"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
)

// Part 3 of the Assistant: its one-shot requests of the In App target,
// each one question to the provider in effect (the user's Claude Code,
// or the daemon's assistant over an AI provider account: ai_provider.go)
// that reads no mail
// (assistantpanel.Request): the compose window's writing row and its
// rewrite (GTK ui/internal/compose write.go and rewrite.go over
// assistantpanel.Writer and Rewriter) and the search in the user's own
// words (ui/internal/window search_ownwords.go over
// assistantpanel.Searcher), without their widgets. The texts, the prompts,
// the states and the cleaning of the answers are the GTK client's own;
// here they are only made, fed and read.
//
// They run while the one-shot requests can (CanRunInApp of the GTK
// window's Assistant: the panel shows, In App chosen, and its provider can
// run), and a request under way ends when they no longer can or the
// runtime changes (another claude, model or provider). A compose window is
// known by its id (the window's object name): it opens its writing row
// with composeOpen and closes it with composeClose; its state goes out as
// "assistant.compose", and the editor is asked through the window
// (composeTarget, composeApply), which owns it. The first request ever
// asks "Send Mail to Claude?" (the provider's own question) on the
// window that asks
// ("assistant.oneShotConsent": a compose window's id, or "" for the main
// window); the answer is the action oneShotConsent.

// The one-shot requests' events (assistantbridge.h lists them for the QML
// side).
const (
	eventAssistantCompose            = "assistant.compose"
	eventAssistantComposeInstruction = "assistant.composeInstruction"
	eventAssistantComposeFocus       = "assistant.composeFocus"
	eventAssistantComposeTarget      = "assistant.composeTarget"
	eventAssistantComposeApply       = "assistant.composeApply"
	eventAssistantOneShotConsent     = "assistant.oneShotConsent"
	eventAssistantSearch             = "assistant.search"
)

// oneShots are the one-shot requests of the windows.
type oneShots struct {
	composes map[string]*composeAssist
	// consents are the questions "Send Mail to Claude?" on their way, by
	// token.
	consents  map[int]oneShotConsent
	nextToken int
	// The search in the user's own words: searcher is made on first use;
	// searching while the words are with Claude Code, typed what the
	// field held (search_ownwords.go ownWords).
	searcher  *assistantpanel.Searcher
	searching bool
	typed     string
}

// oneShotConsent is a consent question on its way and who waits.
type oneShotConsent struct {
	window string
	done   func(bool)
}

// composeAssist is one compose window's writing row and rewrite
// (write.go writeUI, rewrite.go rewriteUI).
type composeAssist struct {
	id      string
	mode    assistant.WriteMode
	comment bool
	account string
	// hasText: the message has text of the user's own (the pane's
	// OnOwnText).
	hasText bool
	// lastInstruction is the instruction of the request that runs or ran
	// last; need the line about a missing instruction ("" for none);
	// wasRunning whether the row last showed a request under way.
	lastInstruction string
	need            string
	wasRunning      bool
	// writer and rewriter are made on first use.
	writer   *assistantpanel.Writer
	rewriter *assistantpanel.Rewriter
	// The rewrite's panel (GTK's popover): open, on its way (the consent,
	// the editor's passage), and the passage it works on.
	rewriteOpen bool
	opening     bool
	selected    bool
	passage     string
	closed      bool
	out         channel
}

// ComposeAssistState is a compose window's writing row and rewrite as the
// window draws them (compose_extras.blp assistant_row and the rewrite
// popover). Shown false hides both. Brand is the provider, Title the
// heading with it; Assistant the button's name. Placeholder is the
// field's, Tip the instruction while it runs; Go the arrow's name (Write
// a Reply…, Stop while Running). The preview: Preview the text so far,
// Wait the line until the first text, PreviewShown whether it shows;
// Buttons whether Replace, Try Again and Discard show (the finished
// text). Note is what went wrong, or the instruction missing.
type ComposeAssistState struct {
	Window       string              `json:"window"`
	Shown        bool                `json:"shown"`
	Brand        string              `json:"brand"`
	Title        string              `json:"title"`
	Assistant    string              `json:"assistant"`
	Placeholder  string              `json:"placeholder"`
	Tip          string              `json:"tip"`
	Running      bool                `json:"running"`
	Go           string              `json:"go"`
	Preview      string              `json:"preview"`
	Wait         string              `json:"wait"`
	PreviewShown bool                `json:"previewShown"`
	Buttons      bool                `json:"buttons"`
	Replace      string              `json:"replace"`
	Retry        string              `json:"retry"`
	Discard      string              `json:"discard"`
	Note         string              `json:"note"`
	Rewrite      ComposeRewriteState `json:"rewrite"`
}

// ComposeRewriteState is the rewrite's panel (rewrite.go render): Open
// whether it shows; Title Rewrite Selection or Rewrite Your Text; Presets
// the ready-made rewrites; Custom the field's placeholder, Enabled
// whether the presets and the field take a request (a passage, nothing
// running); Rewriting the line while it runs; Result the answer so far or
// finished, Error what went wrong; CanApply whether Replace and Insert
// Below can put the answer into the message.
type ComposeRewriteState struct {
	Open        bool          `json:"open"`
	Title       string        `json:"title"`
	Presets     []PanelAction `json:"presets"`
	Custom      string        `json:"custom"`
	Enabled     bool          `json:"enabled"`
	Running     bool          `json:"running"`
	Rewriting   string        `json:"rewriting"`
	Result      string        `json:"result"`
	Error       string        `json:"error"`
	CanApply    bool          `json:"canApply"`
	Replace     string        `json:"replace"`
	InsertBelow string        `json:"insertBelow"`
	Discard     string        `json:"discard"`
}

// The events of a compose window: the field's text set by the row, the
// keyboard to a field ("instruction", "custom"), the editor's passage
// asked for, an answer to put into the message (own: in place of the
// user's own text, which the editor notes first).
type composeTextEvent struct {
	Window string `json:"window"`
	Text   string `json:"text"`
}

type composeFocusEvent struct {
	Window string `json:"window"`
	Field  string `json:"field"`
}

type composeWindowEvent struct {
	Window string `json:"window"`
}

type composeApplyEvent struct {
	Window string `json:"window"`
	Text   string `json:"text"`
	Below  bool   `json:"below"`
	Own    bool   `json:"own"`
}

// oneShotConsentEvent asks "Send Mail to Claude?" on a window ("" the
// main one); the action oneShotConsent {token, allowed} answers.
type oneShotConsentEvent struct {
	Token   int    `json:"token"`
	Window  string `json:"window"`
	Heading string `json:"heading"`
	Body    string `json:"body"`
	Allow   string `json:"allow"`
}

// searchEvent ends a conversion: Text goes into the search field, the
// query (Search: searched for as if typed and Enter pressed) or the words
// typed before.
type searchEvent struct {
	Text   string `json:"text"`
	Search bool   `json:"search"`
}

// shots are the one-shot requests, made on first use.
func (a *AssistantBridge) shots() *oneShots {
	if a.oneShot == nil {
		a.oneShot = &oneShots{composes: map[string]*composeAssist{}, consents: map[int]oneShotConsent{}}
	}
	return a.oneShot
}

// canRunInApp says whether the one-shot requests can run (the GTK
// window's Assistant.CanRunInApp): the panel shows (In App chosen, the
// Assistant shown, a way to the daemon) and its provider can run: Claude
// Code found when the handlers were last looked up, or the chosen AI
// provider account usable (appReady).
func (a *AssistantBridge) canRunInApp() bool {
	return a.prompter != nil && a.panelShown() && a.appReady()
}

// newRequest is a one-shot request on the provider in effect (the user's
// Claude Code in the panel's private directory, or the daemon's assistant
// over an AI provider account: Assistant.NewRequest); its consent question
// is on window.
func (a *AssistantBridge) newRequest(window string) *assistantpanel.Request {
	cfg := a.cfg
	req := assistantpanel.NewRequest(assistantpanel.RequestConfig{
		Prompter: a.prompter, Settings: assistantSettings{a}, Locator: a.locator, Loop: a.loop, Log: cfg.Log,
		Directory: cfg.Dir, Env: cfg.Env, Language: func() string { return a.language },
		Provider: a.provider,
	})
	req.Consent = func(done func(bool)) { a.askOneShotConsent(window, done) }
	return req
}

// askOneShotConsent asks "Send Mail to Claude?" (or the provider's own
// question) on window (AskAssistantConsent); done gets the answer once,
// a yes given under an older runtime generation as a no.
func (a *AssistantBridge) askOneShotConsent(window string, done func(bool)) {
	o := a.shots()
	o.nextToken++
	o.consents[o.nextToken] = oneShotConsent{window: window, done: a.currentOnly(done)}
	q := a.consentQuestion()
	a.emit(eventAssistantOneShotConsent, oneShotConsentEvent{Token: o.nextToken, Window: window,
		Heading: q.Heading, Body: q.Body, Allow: q.Allow})
}

// dropConsents answers no to the questions on window: the window went.
func (a *AssistantBridge) dropConsents(window string) {
	o := a.shots()
	for token, c := range o.consents {
		if c.window == window {
			delete(o.consents, token)
			c.done(false)
		}
	}
}

// oneShotAction runs an action of the one-shot requests; handled says
// whether name is one, ok whether it was taken.
func (a *AssistantBridge) oneShotAction(name string, args AssistantArgs) (ok, handled bool) {
	switch name {
	case "oneShotConsent":
		o := a.shots()
		c, found := o.consents[args.Token]
		if !found {
			return false, true
		}
		delete(o.consents, args.Token)
		c.done(args.Allowed)
		return true, true
	case "searchConvert":
		return a.searchConvert(args.Text), true
	case "searchCancel":
		return a.cancelSearch(), true
	case "composeOpen":
		return a.composeOpen(args), true
	case "composeClose":
		return a.composeClose(args.Window), true
	case "composeSet", "composeQuick", "writeStart", "writeRetry", "writeStop", "writeReplace", "rewriteTarget",
		"rewriteStart", "rewriteActivate", "rewriteApply", "rewriteClose":
	default:
		return false, false
	}
	c := a.shots().composes[args.Window]
	if c == nil || !a.attached {
		return false, true
	}
	switch name {
	case "composeSet":
		c.account = args.Account
		if c.hasText != args.HasText {
			// setHasText: the field asks how to change the text, or for
			// a message again.
			c.hasText = args.HasText
			c.need = ""
		}
		a.composeChanged(c)
		return true, true
	}
	if !a.canWrite(c) {
		return false, true
	}
	switch name {
	case "composeQuick":
		return a.composeQuick(c), true
	case "writeStart":
		return a.writeStart(c, args), true
	case "writeRetry":
		if c.writer == nil || c.writer.Running() {
			return false, true
		}
		a.writeRequest(c, c.lastInstruction, args)
		return true, true
	case "writeStop":
		a.writeCancel(c)
		return true, true
	case "writeReplace":
		return a.writeReplace(c), true
	case "rewriteTarget":
		return a.rewritePresent(c, args.Selected, args.Text), true
	case "rewriteStart":
		if !c.rewriteOpen {
			return false, true
		}
		r, custom := assistant.Rewrite(args.Item), ""
		if r == assistant.Custom {
			custom = args.Text
		} else if !knownRewrite(r) {
			return false, true
		}
		return a.rewriteStart(c, r, custom), true
	case "rewriteActivate":
		// Return in the instruction field: its words are sent; with none,
		// an answer that is there replaces the passage.
		if !c.rewriteOpen {
			return false, true
		}
		if strings.TrimSpace(args.Text) != "" {
			return a.rewriteStart(c, assistant.Custom, args.Text), true
		}
		return a.rewriteApply(c, false), true
	case "rewriteApply":
		return a.rewriteApply(c, args.Below), true
	case "rewriteClose":
		if !c.rewriteOpen && !c.opening {
			return false, true
		}
		a.rewriteClose(c)
		return true, true
	}
	return false, true
}

// knownRewrite says whether r is one of the presets.
func knownRewrite(r assistant.Rewrite) bool {
	for _, x := range assistant.Rewrites {
		if x == r {
			return true
		}
	}
	return false
}

// writeModeOf is the window's kind as the bar names it (quoted.go
// writeMode); an unknown one is a new message.
func writeModeOf(mode string) assistant.WriteMode {
	switch m := assistant.WriteMode(mode); m {
	case assistant.WriteReply, assistant.WriteReplyAll, assistant.WriteForward, assistant.WriteEdit:
		return m
	}
	return assistant.WriteNew
}

// composeOpen is a compose window's row (wireWrite, wireRewrite): Claude
// Code is looked up now, so that the row reflects it from the start.
func (a *AssistantBridge) composeOpen(args AssistantArgs) bool {
	if !a.attached || a.stopped || args.Window == "" {
		return false
	}
	o := a.shots()
	c := o.composes[args.Window]
	if c == nil {
		c = &composeAssist{id: args.Window}
		o.composes[args.Window] = c
	}
	c.mode, c.comment, c.account, c.hasText = writeModeOf(args.Mode), args.Comment, args.Account, args.HasText
	a.refreshHandlers()
	a.composeChanged(c)
	return true
}

// composeClose ends it all with the window (writeUI and rewriteUI close).
func (a *AssistantBridge) composeClose(window string) bool {
	o := a.shots()
	c := o.composes[window]
	if c == nil {
		return false
	}
	delete(o.composes, window)
	c.closed = true
	if c.writer != nil {
		c.writer.Cancel()
	}
	if c.rewriter != nil {
		c.rewriter.Cancel()
	}
	a.dropConsents(window)
	return true
}

// canWrite says whether a compose window's row can write: the one-shot
// requests can run, never for a comment (write.go available).
func (a *AssistantBridge) canWrite(c *composeAssist) bool {
	return !c.closed && !c.comment && a.canRunInApp()
}

// oneShotsChanged follows what the one-shot requests depend on (sync): a
// request under way ends, the rewrite's panel closes and the search's
// words come back when they can no longer run; runtime says that the
// runtime changed (another claude, model or provider), which ends them
// too.
func (a *AssistantBridge) oneShotsChanged(runtime bool) {
	if a.oneShot == nil || a.stopped {
		return
	}
	o := a.oneShot
	for _, c := range o.composes {
		if runtime || !a.canWrite(c) {
			if c.writer != nil {
				c.writer.Cancel()
			}
			if c.rewriteOpen || c.opening {
				a.rewriteClose(c)
			}
		}
		a.composeChanged(c)
	}
	if o.searching && (runtime || !a.canRunInApp()) {
		a.cancelSearch()
	}
}

// --- the writing row (write.go) ----------------------------------------------

// writerFor is the window's writer, made on first use.
func (a *AssistantBridge) writerFor(c *composeAssist) *assistantpanel.Writer {
	if c.writer != nil {
		return c.writer
	}
	c.writer = assistantpanel.NewWriter(a.tr(), a.newRequest(c.id))
	// The daemon appends the note of the window's account to the prompt.
	c.writer.Account = func() api.AccountID { return api.AccountID(c.account) }
	c.writer.OnState = func(assistantpanel.RewriteState) { a.writeRender(c) }
	return c.writer
}

// composeQuick is the Assistant button: the ready-made rewrites of what is
// written; with nothing written there is nothing to rewrite and the button
// leads to the field (quick).
func (a *AssistantBridge) composeQuick(c *composeAssist) bool {
	if !c.hasText {
		a.emit(eventAssistantComposeFocus, composeFocusEvent{Window: c.id, Field: "instruction"})
		return true
	}
	return a.rewriteClicked(c)
}

// writeStart is the arrow or Return in the field (start): an instruction
// that is needed and missing is asked for under the field (false);
// otherwise the request goes with what the window flushed (args: the
// subject, the user's own text and the prepared original).
func (a *AssistantBridge) writeStart(c *composeAssist, args AssistantArgs) bool {
	if c.writer != nil && c.writer.Running() {
		return false
	}
	text := strings.TrimSpace(args.Text)
	if text == "" && assistant.NeedsInstruction(c.mode, c.hasText) {
		c.need = assistant.WriteTexts(a.tr(), c.mode).Need(c.hasText)
		a.composeChanged(c)
		a.emit(eventAssistantComposeFocus, composeFocusEvent{Window: c.id, Field: "instruction"})
		return false
	}
	a.writeRequest(c, text, args)
	return true
}

// writeRequest sends instruction (request).
func (a *AssistantBridge) writeRequest(c *composeAssist, instruction string, args AssistantArgs) {
	c.lastInstruction = instruction
	c.need = ""
	a.writerFor(c).Start(c.mode, instruction, args.Subject, args.Own, args.Quote)
}

// writeCancel is Stop or Discard: the request under way ends, the answer
// goes (cancel).
func (a *AssistantBridge) writeCancel(c *composeAssist) {
	if c.writer != nil {
		c.writer.Cancel()
	}
	a.writeRender(c)
}

// writeReplace is Replace: the answer goes into the editor as plain text
// in place of the user's own text, and the row empties (apply).
func (a *AssistantBridge) writeReplace(c *composeAssist) bool {
	if c.writer == nil {
		return false
	}
	st := c.writer.State()
	if st.Kind != assistantpanel.RewriteDone {
		return false
	}
	a.emit(eventAssistantComposeApply, composeApplyEvent{Window: c.id, Text: st.Text, Own: true})
	a.setInstruction(c, "")
	a.writeCancel(c)
	return true
}

// setInstruction is the row's own change of the field.
func (a *AssistantBridge) setInstruction(c *composeAssist, text string) {
	a.emit(eventAssistantComposeInstruction, composeTextEvent{Window: c.id, Text: text})
}

// writeRender follows the writer's state (render): the field makes room
// for the note that the assistant works, and gets the instruction back
// after Stop or a failure.
func (a *AssistantBridge) writeRender(c *composeAssist) {
	var st assistantpanel.RewriteState
	if c.writer != nil {
		st = c.writer.State()
	}
	running := st.Kind == assistantpanel.RewriteRunning
	text := ""
	if st.Kind == assistantpanel.RewriteRunning || st.Kind == assistantpanel.RewriteDone {
		text = st.Text
	}
	switch {
	case running && !c.wasRunning:
		a.setInstruction(c, "")
	case !running && c.wasRunning && text == "":
		a.setInstruction(c, c.lastInstruction)
	}
	c.wasRunning = running
	a.composeChanged(c)
}

// --- the rewrite (rewrite.go) ----------------------------------------------------

// rewriterFor is the window's rewriter, made on first use.
func (a *AssistantBridge) rewriterFor(c *composeAssist) *assistantpanel.Rewriter {
	if c.rewriter != nil {
		return c.rewriter
	}
	c.rewriter = assistantpanel.NewRewriter(a.tr(), a.newRequest(c.id))
	// The daemon appends the note of the window's account to the prompt.
	c.rewriter.Account = func() api.AccountID { return api.AccountID(c.account) }
	c.rewriter.OnState = func(assistantpanel.RewriteState) { a.composeChanged(c) }
	return c.rewriter
}

// rewriteClicked is the Assistant button with text in the message
// (clicked): the panel, or it closes. The first request ever asks for
// consent first, then the window is asked for the editor's passage
// (composeTarget), whose answer opens the panel (rewriteTarget).
func (a *AssistantBridge) rewriteClicked(c *composeAssist) bool {
	if c.rewriteOpen {
		a.rewriteClose(c)
		return true
	}
	if c.opening {
		return false
	}
	c.opening = true
	ask := func() { a.emit(eventAssistantComposeTarget, composeWindowEvent{Window: c.id}) }
	settings := providerSettingsOf(a)
	if settings.AssistantConsent() {
		ask()
		return true
	}
	a.askOneShotConsent(c.id, func(allowed bool) {
		if allowed {
			settings.SetAssistantConsent(true)
		}
		if !allowed || c.closed || !a.canWrite(c) {
			c.opening = false
			return
		}
		ask()
	})
	return true
}

// rewritePresent opens the panel on the editor's passage (present).
func (a *AssistantBridge) rewritePresent(c *composeAssist, selected bool, passage string) bool {
	if !c.opening {
		return false
	}
	c.opening = false
	rw := a.rewriterFor(c)
	rw.Cancel()
	c.selected, c.passage, c.rewriteOpen = selected, passage, true
	a.composeChanged(c)
	if strings.TrimSpace(passage) != "" {
		a.emit(eventAssistantComposeFocus, composeFocusEvent{Window: c.id, Field: "custom"})
	}
	return true
}

// rewriteStart asks for rewrite r (custom: the user's own instruction).
func (a *AssistantBridge) rewriteStart(c *composeAssist, r assistant.Rewrite, custom string) bool {
	if c.rewriter == nil || c.rewriter.Running() {
		return false
	}
	return c.rewriter.Start(r, custom, c.passage)
}

// rewriteApply is Replace or Insert Below: the panel goes, and the answer
// goes into the editor as plain text (apply).
func (a *AssistantBridge) rewriteApply(c *composeAssist, below bool) bool {
	if c.rewriter == nil || !c.rewriteOpen {
		return false
	}
	st := c.rewriter.State()
	if st.Kind != assistantpanel.RewriteDone {
		return false
	}
	a.emit(eventAssistantComposeApply, composeApplyEvent{Window: c.id, Text: st.Text, Below: below})
	a.rewriteClose(c)
	return true
}

// rewriteClose closes the panel (Discard, Escape, an apply): a running
// request ends.
func (a *AssistantBridge) rewriteClose(c *composeAssist) {
	c.rewriteOpen, c.opening = false, false
	if c.rewriter != nil {
		c.rewriter.Cancel()
	}
	a.composeChanged(c)
}

// --- the window's state ---------------------------------------------------------

// composeChanged publishes a compose window's state in the next drain.
func (a *AssistantBridge) composeChanged(c *composeAssist) {
	if c.closed || a.stopped {
		return
	}
	a.schedule(&c.out, eventAssistantCompose, func() any { return a.composeState(c) })
}

// composeState is a compose window's row and rewrite now (render of both).
func (a *AssistantBridge) composeState(c *composeAssist) ComposeAssistState {
	tr := a.tr()
	out := ComposeAssistState{Window: c.id, Rewrite: ComposeRewriteState{Presets: []PanelAction{}}}
	if !a.canWrite(c) {
		return out
	}
	texts := assistant.WriteTexts(tr, c.mode)
	ct := assistant.ComposeTexts(tr)
	discard := a.plainLabel("_Discard")
	out.Shown = true
	// The provider in effect names the bar (ProviderBrand).
	out.Brand = assistant.ClaudeBrand
	if a.ai != nil {
		out.Brand = a.ai.brand(tr)
	}
	out.Title = assistant.WriteBarTitleFor(tr, out.Brand)
	out.Assistant = assistant.Texts(tr).Assistant
	out.Replace, out.Retry, out.Discard = ct.Replace, a.host.T("Try Again"), discard

	var st assistantpanel.RewriteState
	if c.writer != nil {
		st = c.writer.State()
	}
	running := st.Kind == assistantpanel.RewriteRunning
	failure := ""
	switch st.Kind {
	case assistantpanel.RewriteRunning, assistantpanel.RewriteDone:
		out.Preview = st.Text
	case assistantpanel.RewriteFailed:
		failure = st.Text
	}
	out.Running = running
	out.Wait = texts.Writing
	out.PreviewShown = running || out.Preview != ""
	out.Buttons = st.Kind == assistantpanel.RewriteDone
	out.Placeholder, out.Go = texts.Placeholder(c.mode, c.hasText), texts.Write
	if running {
		out.Placeholder, out.Go = texts.Writing, assistant.PanelTexts(tr).Stop
		out.Tip = c.lastInstruction
	}
	out.Note = failure
	if out.Note == "" && !running {
		out.Note = c.need
	}

	rw := &out.Rewrite
	rw.Open = c.rewriteOpen
	rw.Title = ct.RewriteText
	if c.selected {
		rw.Title = ct.RewriteSelection
	}
	rw.Custom, rw.Rewriting = ct.Custom, ct.Rewriting
	rw.Replace, rw.InsertBelow, rw.Discard = ct.Replace, ct.InsertBelow, discard
	var rs assistantpanel.RewriteState
	if c.rewriter != nil {
		rs = c.rewriter.State()
	}
	rw.Running = rs.Kind == assistantpanel.RewriteRunning
	rw.Enabled = strings.TrimSpace(c.passage) != "" && !rw.Running
	for _, r := range assistant.Rewrites {
		rw.Presets = append(rw.Presets, PanelAction{ID: string(r), Label: assistant.RewriteLabel(tr, r), Enabled: rw.Enabled})
	}
	switch rs.Kind {
	case assistantpanel.RewriteRunning:
		rw.Result = rs.Text
	case assistantpanel.RewriteDone:
		rw.Result, rw.CanApply = rs.Text, true
	case assistantpanel.RewriteFailed:
		rw.Error = rs.Text
	}
	return out
}

// --- the search in the user's own words (search_ownwords.go) -----------------------

// searchConvert converts the search field's words and searches for the
// query (searchInOwnWords): meanwhile the field shows "Converting the
// search…" and takes no typing (the state's searching); the event
// "assistant.search" ends it, a failure is a toast and the words stay.
func (a *AssistantBridge) searchConvert(words string) bool {
	o := a.shots()
	if !a.canRunInApp() || o.searching {
		return false
	}
	if o.searcher == nil {
		o.searcher = assistantpanel.NewSearcher(a.tr(), a.newRequest(""))
	}
	started := o.searcher.Convert(words, func(out assistantpanel.SearchOutcome) {
		switch out.Kind {
		case assistantpanel.SearchQuery:
			a.endSearch(out.Text, true)
		case assistantpanel.SearchFailed:
			a.endSearch("", false)
			a.emit(eventAssistantToast, textEvent{Text: out.Text})
		default:
			a.endSearch("", false)
		}
	})
	if !started {
		return false
	}
	o.searching, o.typed = true, words
	a.changed()
	return true
}

// cancelSearch ends a conversion under way (the search closed, the
// target changed); the typed words come back.
func (a *AssistantBridge) cancelSearch() bool {
	o := a.shots()
	if !o.searching {
		return false
	}
	o.searcher.Cancel()
	a.endSearch("", false)
	return true
}

// endSearch: the field takes typing again and shows query, or the words
// typed before (query "": a failure).
func (a *AssistantBridge) endSearch(query string, search bool) {
	o := a.shots()
	if !o.searching {
		return
	}
	o.searching = false
	text := o.typed
	if query != "" {
		text = query
	}
	o.typed = ""
	a.emit(eventAssistantSearch, searchEvent{Text: text, Search: search && query != ""})
	a.changed()
}

// searching says whether the search's words are with Claude Code.
func (a *AssistantBridge) searching() bool { return a.oneShot != nil && a.oneShot.searching }

// stopOneShots ends every one-shot request for good (the application
// quits).
func (a *AssistantBridge) stopOneShots() {
	o := a.oneShot
	if o == nil {
		return
	}
	for id := range o.composes {
		a.composeClose(id)
	}
	if o.searcher != nil {
		o.searcher.Cancel()
	}
	for token, c := range o.consents {
		delete(o.consents, token)
		c.done(false)
	}
}

// forgetOneShots drops what was published last, for the texts again (a
// new language).
func (a *AssistantBridge) forgetOneShots() {
	if a.oneShot == nil {
		return
	}
	for _, c := range a.oneShot.composes {
		c.out.last = nil
	}
}
