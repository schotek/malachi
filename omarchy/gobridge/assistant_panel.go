// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"fmt"
	"regexp"
	"strconv"
	"strings"
	"unicode"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// Part 2 of the Assistant: the panel of the main window (the In App
// target), the GTK window's assistant_panel.go and assistant_panel_profile.go
// without their widgets. The conversation itself is the GTK client's own
// assistantpanel.Controller: the questions, the consent, the context it
// follows and pins, Claude Code located (assistantpanel.Locator, the
// Board's own when it has one) and run with the malachi-mcp bridge, or the
// daemon's assistant over an AI provider account (ai_provider.go), the
// answers, the tool steps and the errors. Here it is only made, fed and
// read: the window's selection comes in as panelContext, every click as
// an action, and the panel goes out as one state (PanelState, the event
// "assistant.panel"), whose transcript the window keeps in a model by the
// items' keys.
//
// Everything the model or mail wrote leaves here as plain text: an answer
// is read with assistant.Markdown into blocks and runs (a word with its
// style: bold, italic, code, a link's destination), which the window draws
// with plain-text items, never markup. A link of an answer opens only
// through the event "assistant.answerLink", which the window turns into
// "Open This Link?" with the destination, and only when the answer it was
// clicked in has that link.
//
// The panel exists once the Assistant is attached with a way to the daemon
// (AssistantConfig.Caller or Prompter); it shows while the Assistant is
// shown and In App chosen (panelShown). Over the samples only the sample
// assistant attaches it (assistant_samples.go).

// The panel's events (assistantbridge.h lists them for the QML side).
const (
	eventAssistantPanel        = "assistant.panel"
	eventAssistantConsent      = "assistant.consent"
	eventAssistantPanelReveal  = "assistant.panelReveal"
	eventAssistantPanelFocus   = "assistant.panelFocus"
	eventAssistantPanelRestore = "assistant.panelRestore"
	eventAssistantPanelResolve = "assistant.panelResolve"
	eventAssistantAnswerLink   = "assistant.answerLink"
	eventAssistantOpenDraft    = "assistant.openDraft"
)

// panelActions are the panel's quick actions, the calendar's last
// (assistant.PanelActionsWith): those show while the Calendar is ready
// (calendarActionsShown, assistant_calendar.go).
var panelActions = assistant.PanelActionsWith(true)

// assistantPanel is the panel's controller and what the window told it.
type assistantPanel struct {
	ctl *assistantpanel.Controller
	out channel
	// consent is the question "Send Mail to Claude?" on its way.
	consent func(bool)
	// resolves are the folded conversations whose members the window is
	// asked for, by token.
	resolves    map[int]panelResolve
	nextResolve int
	// The folder Summarize Unread in This Folder acts on, and whether it
	// can (canSummarizeUnread: one is selected, not an Outbox, no search).
	folderAccount, folderID string
	folderOK                bool
	// answers are the blocks of each answer as last read, by item id.
	answers map[int]panelAnswer
	// proposals are what the user did with each proposal card, by id.
	proposals     map[string]*panelProposal
	removeProfile func()
	// events are the event proposals of the cards (the GTK application's
	// one store; nil without a daemon); calendar is what the panel
	// follows of the Calendar (assistant_calendar.go).
	events   *assistantpanel.EventProposalStore
	calendar panelCalendar
	// tasks are the task proposals of the cards (assistant_tasks.go; nil
	// without a daemon).
	tasks *assistantpanel.TaskProposalStore
}

// panelResolve is a context whose members are asked for, and who waits.
type panelResolve struct {
	ctx  assistantpanel.Context
	done func(assistant.Selection)
}

// panelAnswer is an answer's Markdown and what it was read into.
type panelAnswer struct {
	text   string
	blocks []PanelBlock
	links  map[string]bool
}

// panelProposal is a proposal card's outcome (proposalOutcome) and the
// text it showed last.
type panelProposal struct {
	saved, dismissed, busy bool
	text                   string
}

// initPanel makes the panel's controller over cfg; none without a way to
// the daemon.
func (a *AssistantBridge) initPanel() {
	cfg := a.cfg
	prompter := cfg.Prompter
	if prompter == nil && cfg.Caller != nil {
		prompter = assistantpanel.NewPrompter(cfg.Caller)
	}
	if prompter == nil {
		return
	}
	ctl := assistantpanel.New(assistantpanel.Config{
		Translator: a.tr(), Settings: assistantSettings{a}, Locator: a.locator, Loop: a.loop, Log: cfg.Log,
		Bridge: cfg.Bridge, Socket: cfg.Socket, Directory: cfg.Dir, Env: cfg.Env, Prompter: prompter,
		Language: func() string { return a.language },
		// The provider in effect (Assistant.Provider): nil runs Claude
		// Code, else the daemon's assistant over an AI provider account.
		Provider: a.provider,
	})
	// Reconnect to ChatGPT: its sign-in in the browser, the panel's
	// context (window.go's ReconnectProvider = reconnectChatGPT).
	ctl.ReconnectProvider = func(ctx context.Context, done func(bool)) {
		if a.ai == nil {
			done(false)
			return
		}
		a.ai.reconnectChatGPT(ctx, done)
	}
	a.prompter = prompter
	p := &assistantPanel{ctl: ctl, resolves: map[int]panelResolve{}, answers: map[int]panelAnswer{},
		proposals: map[string]*panelProposal{}}
	a.panel = p
	ctl.Consent = a.askPanelConsent
	ctl.ResolveContext = a.resolvePanelContext
	ctl.OpenDraft = func(ref assistant.DraftRef) {
		a.emit(eventAssistantOpenDraft, panelDraftEvent{Account: ref.AccountID, Draft: ref.DraftID})
	}
	ctl.OnChange = func(assistantpanel.Change) { a.panelChanged() }
	ctl.OnState = a.panelChanged
	ctl.OnFocusInput = func() { a.emit(eventAssistantPanelFocus, struct{}{}) }
	ctl.OnRestoreInput = func(text string) { a.emit(eventAssistantPanelRestore, textEvent{Text: text}) }
	ctl.OpenCalendar = func(ref assistant.CalendarRef) { a.openCalendarRef(ref) }
	// The event proposals of the cards (AttachEventProposals): through the
	// daemon's caller.
	events := cfg.Proposals
	if events == nil && cfg.Caller != nil {
		events = cfg.Caller
	}
	if events != nil {
		p.events = assistantpanel.NewEventProposalStore(events, a.loop, cfg.Log.With("part", "event proposals"))
		p.events.OnChange = func(string) { a.panelChanged() }
		// The task proposals of the cards, through the same caller; this
		// panel shows their cards (assistant_tasks.go).
		p.tasks = assistantpanel.NewTaskProposalStore(events, a.loop, cfg.Log.With("part", "task proposals"))
		p.tasks.OnChange = func(string) { a.panelChanged() }
		ctl.ShowsTaskProposals = true
	}
	if cfg.WatchProfile != nil {
		p.removeProfile = cfg.WatchProfile(a.panelChanged)
	}
}

// stopPanel ends a running Claude Code for good (the application quits).
func (a *AssistantBridge) stopPanel() {
	p := a.panel
	if p == nil {
		return
	}
	p.ctl.Close()
	p.stopCalendar()
	if p.removeProfile != nil {
		p.removeProfile()
		p.removeProfile = nil
	}
	if done := p.consent; done != nil {
		p.consent = nil
		done(false)
	}
}

// panelShown says whether the panel exists for the window: the Assistant
// is shown and In App chosen (Assistant.panelShown).
func (a *AssistantBridge) panelShown() bool {
	return a.panel != nil && a.shown() && a.target() == assistant.App
}

// panelChanged publishes the panel in the next drain.
func (a *AssistantBridge) panelChanged() {
	if a.panel == nil || a.stopped {
		return
	}
	a.schedule(&a.panel.out, eventAssistantPanel, func() any { return a.PanelState() })
}

// panelFooter says where the mail goes (syncShown's tooltip of the
// field): to Anthropic through Claude Code, or to the account's provider.
func (a *AssistantBridge) panelFooter() string {
	if a.sample != nil {
		return sampleFooter
	}
	if a.ai == nil {
		return assistant.PanelTexts(a.tr()).Footer
	}
	return a.ai.footer(a.tr())
}

// reveal asks the window for the panel: the main window comes forward,
// in Mail, with the panel open.
func (a *AssistantBridge) reveal() { a.emit(eventAssistantPanelReveal, struct{}{}) }

// askPanelConsent asks "Send Mail to Claude?" before the first question
// ever (AskAssistantConsent: over an AI provider account the account
// dialog's question by its provider's kind, "Send Mail to Anthropic?"); an
// earlier question still open is answered no. The answer is the action
// consent {allowed}; a yes after the runtime changed counts as no.
func (a *AssistantBridge) askPanelConsent(done func(bool)) {
	p := a.panel
	if prev := p.consent; prev != nil {
		p.consent = nil
		prev(false)
	}
	p.consent = a.currentOnly(done)
	a.emit(eventAssistantConsent, a.consentQuestion())
}

// resolvePanelContext asks the window for a folded conversation's members
// (assistant_panel.go resolve): the event "assistant.panelResolve" with a
// token, answered by panelResolved.
func (a *AssistantBridge) resolvePanelContext(c assistantpanel.Context, done func(assistant.Selection)) {
	p := a.panel
	p.nextResolve++
	p.resolves[p.nextResolve] = panelResolve{ctx: c, done: done}
	a.emit(eventAssistantPanelResolve, panelResolveEvent{Token: p.nextResolve, Account: c.Selection.AccountID,
		IDs: c.Selection.MessageIDs})
}

// panelResolveEvent asks for the members of a folded conversation (or of
// several rows) that still shows selected: Account and IDs are what the
// context knows now.
type panelResolveEvent struct {
	Token   int      `json:"token"`
	Account string   `json:"account"`
	IDs     []string `json:"ids"`
}

// panelDraftEvent is a draft card's Open Draft.
type panelDraftEvent struct {
	Account string `json:"account"`
	Draft   string `json:"draft"`
}

// --- the state ------------------------------------------------------------------

// PanelState is the panel as the window draws it (assistant_panel.blp):
// Shown false hides it. Title and Subtitle are the header's ("Claude
// Code · Sonnet"), Show and Hide the toggle's names, New New
// Conversation's; Chip the context it follows or what the conversation is
// about; Actions the quick actions; Bar "Another message is selected";
// Pending the action that waits for the user's words; Placeholder and
// Footer the question field's (the footer says where the mail goes). Send
// and Stop are the field's button, the one by Running; CanSend whether a
// question can be sent with words, SendsEmpty whether without (Draft a
// Reply…), StopEnabled whether Stop can. Waiting: the spinner under the
// transcript. Items are the transcript.
type PanelState struct {
	Shown       bool          `json:"shown"`
	Title       string        `json:"title"`
	Subtitle    string        `json:"subtitle"`
	Show        string        `json:"show"`
	Hide        string        `json:"hide"`
	New         string        `json:"newLabel"`
	NewEnabled  bool          `json:"newEnabled"`
	Profile     PanelProfile  `json:"profile"`
	Chip        PanelChip     `json:"chip"`
	Actions     []PanelAction `json:"actions"`
	Bar         PanelBar      `json:"bar"`
	Pending     PanelPending  `json:"pending"`
	Placeholder string        `json:"placeholder"`
	Footer      string        `json:"footer"`
	Running     bool          `json:"running"`
	Waiting     bool          `json:"waiting"`
	Send        string        `json:"send"`
	Stop        string        `json:"stop"`
	CanSend     bool          `json:"canSend"`
	SendsEmpty  bool          `json:"sendsEmpty"`
	StopEnabled bool          `json:"stopEnabled"`
	Items       []PanelItem   `json:"items"`
}

// PanelProfile is the header's button to Preferences → AI → About You:
// shown with a daemon that has the profile, Tip counting the pending
// proposals.
type PanelProfile struct {
	Shown bool   `json:"shown"`
	Tip   string `json:"tip"`
}

// PanelChip is the context chip: Label what it follows (or what the
// conversation is about), Icon "all", "message", "conversation" or
// "several", Removable its remove button (Remove its name).
type PanelChip struct {
	Label     string `json:"label"`
	Icon      string `json:"icon"`
	Removable bool   `json:"removable"`
	Remove    string `json:"remove"`
}

// PanelAction is a quick action: ID its assistant.Action.
type PanelAction struct {
	ID      string `json:"id"`
	Label   string `json:"label"`
	Enabled bool   `json:"enabled"`
}

// PanelBar is "Another message is selected" with New Conversation and Add
// to Conversation.
type PanelBar struct {
	Shown bool   `json:"shown"`
	Label string `json:"label"`
	New   string `json:"newLabel"`
	Add   string `json:"add"`
}

// PanelPending is the line over the field while an action waits ("" none),
// Cancel its button's name.
type PanelPending struct {
	Label  string `json:"label"`
	Cancel string `json:"cancel"`
}

// PanelItem is one item of the transcript, Key its identity in the
// window's model. Kind is "user" (Label the action, Text the words),
// "answer" (Blocks, Streaming), "activity" (Label, Done), "draft" (Label
// "A draft is ready", Action Open Draft), "error" (Text; Retry with
// RetryLabel; Offer "signIn", "install" or "reconnect" with OfferLabel),
// "note" (Text)
// "proposal" (Proposal), "calendar" (Label the event's day, Action Show in
// Calendar) or "event" (Event, the card of events the assistant proposed;
// assistant_calendar.go).
type PanelItem struct {
	Key        string              `json:"key"`
	ID         int                 `json:"id"`
	Kind       string              `json:"kind"`
	Label      string              `json:"label"`
	Text       string              `json:"text"`
	Streaming  bool                `json:"streaming"`
	Done       bool                `json:"done"`
	Retry      bool                `json:"retry"`
	RetryLabel string              `json:"retryLabel"`
	Offer      string              `json:"offer"`
	OfferLabel string              `json:"offerLabel"`
	Action     string              `json:"action"`
	Blocks     []PanelBlock        `json:"blocks"`
	Proposal   *PanelProposal      `json:"proposal"`
	Event      *PanelEventProposal `json:"event"`
	Task       *PanelTaskProposal  `json:"task"`
}

// PanelBlock is a block of an answer: Kind "paragraph", "heading",
// "bullet", "numbered", "code" or "quote"; Level a heading's (1–3) or a
// list item's nesting; Prefix a list item's marker ("•", "3."); Runs its
// text.
type PanelBlock struct {
	Kind   string     `json:"kind"`
	Level  int        `json:"level"`
	Prefix string     `json:"prefix"`
	Runs   []PanelRun `json:"runs"`
}

// PanelRun is plain text in one style. Whole: the block's one run, which
// wraps by itself; otherwise a word, Space when a space follows it, and
// Break a new line of the block. Link is the destination of a link's word.
type PanelRun struct {
	Text   string `json:"text"`
	Bold   bool   `json:"bold"`
	Italic bool   `json:"italic"`
	Code   bool   `json:"code"`
	Link   string `json:"link"`
	Space  bool   `json:"space"`
	Break  bool   `json:"br"`
	Whole  bool   `json:"whole"`
}

// PanelProposal is a note the assistant proposed for the user's profile
// (assistant_panel_profile.go proposalRow): Text read from the profile
// store, never from the answer; Detail its account ("For the account …")
// or, once saved, "Saved to your profile"; Buttons Save, Edit… and
// Dismiss while the store has it; Hidden once dismissed; Busy while a
// change is on its way. Heading and Cancel are Edit…'s field's, Limit its
// most characters.
type PanelProposal struct {
	ID      string `json:"id"`
	Title   string `json:"title"`
	Text    string `json:"text"`
	Detail  string `json:"detail"`
	Buttons bool   `json:"buttons"`
	Busy    bool   `json:"busy"`
	Hidden  bool   `json:"hidden"`
	Save    string `json:"save"`
	Edit    string `json:"edit"`
	Dismiss string `json:"dismiss"`
	Cancel  string `json:"cancel"`
	Limit   int    `json:"limit"`
}

// plainLabel is a msgid's translation without its mnemonic underline.
func (a *AssistantBridge) plainLabel(msgid string) string {
	return strings.ReplaceAll(a.host.T(msgid), "_", "")
}

// PanelState is the panel now (updateState and the rows).
func (a *AssistantBridge) PanelState() PanelState {
	p := a.panel
	if p == nil || !a.panelShown() {
		return PanelState{Items: []PanelItem{}, Actions: []PanelAction{}}
	}
	tr := a.tr()
	t := assistant.PanelTexts(tr)
	c := p.ctl
	out := PanelState{
		Shown: true, Title: assistant.Texts(tr).Assistant, Subtitle: c.Subtitle(), Show: t.Show, Hide: t.Hide,
		New: t.NewConversation,
		NewEnabled: !c.Closed() && (len(c.Items()) > 0 || c.Running() ||
			c.Pending().Kind != assistantpanel.PendingNone || c.IsPinned()),
		Placeholder: c.Placeholder(), Footer: a.panelFooter(), Running: c.Running(), Waiting: c.Waiting(),
		Send: a.plainLabel("_Send"), Stop: t.Stop,
		CanSend:     !c.Closed() && !c.Running(),
		SendsEmpty:  c.Pending() == assistantpanel.Pending{Kind: assistantpanel.PendingAction, Action: assistant.DraftReply},
		StopEnabled: c.Running() && !c.Closed(),
		Pending:     PanelPending{Label: c.PendingLabel(), Cancel: a.plainLabel("_Cancel")},
		Bar: PanelBar{Shown: c.AnotherSelected(), Label: t.AnotherSelected, New: t.NewConversation,
			Add: t.AddToConversation},
	}

	// The chip (updateState, contextIcon).
	out.Chip = PanelChip{Label: c.ContextLabel(), Remove: a.host.T("Remove")}
	if c.IsPinned() {
		out.Chip.Icon = "several"
		if pinned := c.Pinned(); len(pinned) == 1 {
			out.Chip.Icon = contextIcon(pinned[0].Context)
		}
	} else {
		out.Chip.Icon = contextIcon(c.EffectiveContext())
		out.Chip.Removable = c.EffectiveContext() != nil
	}

	// The quick actions (syncQuickActions, canRunQuick): the calendar's
	// while the Calendar is ready.
	calendarShown := a.calendarActionsShown()
	for _, act := range panelActions {
		enabled := c.CanRunActions()
		switch {
		case assistant.IsCalendarAction(act):
			if !calendarShown {
				continue
			}
			enabled = c.CanRunCalendarActions()
		case act == assistant.Unread:
			enabled = c.CanSummarizeUnread(p.folderOK)
		}
		out.Actions = append(out.Actions, PanelAction{ID: string(act), Label: a.quickActionLabel(act), Enabled: enabled})
	}

	// The profile's button (updateProfileButton).
	if s := a.cfg.Profile; s != nil && s.Supported() {
		out.Profile = PanelProfile{Shown: true, Tip: assistant.ProfileProposalCount(tr, len(s.Proposals()))}
	}

	out.Items = a.panelItems()
	return out
}

// contextIcon is the chip's icon of one context: all mail, a
// conversation, a message.
func contextIcon(c *assistantpanel.Context) string {
	switch {
	case c == nil:
		return "all"
	case c.Conversation():
		return "conversation"
	}
	return "message"
}

// panelItems are the transcript's items as the window draws them; an
// answer is read again only when its text changed.
func (a *AssistantBridge) panelItems() []PanelItem {
	p := a.panel
	tr := a.tr()
	items := p.ctl.Items()
	out := make([]PanelItem, 0, len(items))
	seen := map[int]bool{}
	for _, it := range items {
		c := it.Content
		row := PanelItem{Key: strconv.Itoa(it.ID), ID: it.ID, Label: c.Label, Text: c.Text}
		switch c.Kind {
		case assistantpanel.ContentUser:
			row.Kind = "user"
		case assistantpanel.ContentAssistant:
			row.Kind, row.Text, row.Streaming = "answer", "", c.Streaming
			seen[it.ID] = true
			ans, ok := p.answers[it.ID]
			if !ok || ans.text != c.Text {
				ans = readAnswer(c.Text)
				p.answers[it.ID] = ans
			}
			row.Blocks = ans.blocks
		case assistantpanel.ContentActivity:
			row.Kind, row.Done = "activity", c.Done
		case assistantpanel.ContentDraft:
			t := assistant.PanelTexts(tr)
			row.Kind, row.Label, row.Action = "draft", t.DraftReady, t.OpenDraft
		case assistantpanel.ContentError:
			row.Kind, row.Retry, row.RetryLabel = "error", c.Retry, a.host.T("Try Again")
			switch c.Offer {
			case assistantpanel.OfferSignIn:
				row.Offer, row.OfferLabel = "signIn", assistant.SignInTexts(tr).SignIn
			case assistantpanel.OfferInstall:
				row.Offer, row.OfferLabel = "install", assistant.SignInTexts(tr).GetClaudeCode
			case assistantpanel.OfferReconnect:
				row.Offer, row.OfferLabel = "reconnect", assistant.ChatGPTText(tr).Reconnect
			}
		case assistantpanel.ContentNote:
			row.Kind = "note"
		case assistantpanel.ContentProposal:
			row.Kind, row.Text = "proposal", ""
			row.Proposal = a.proposalCard(c.Proposal)
		case assistantpanel.ContentCalendar:
			// The event an answer named (calendarCardRow).
			row.Kind, row.Text = "calendar", ""
			row.Label, row.Action = a.calendarCardDay(c.Calendar), calendar.ShowInCalendar(translator{a.host})
		case assistantpanel.ContentEventProposal:
			card := a.eventCard(c.Proposal)
			if card == nil {
				continue
			}
			row.Kind, row.Text, row.Event = "event", "", card
		case assistantpanel.ContentTaskProposal:
			card := a.taskCard(c.Proposal)
			if card == nil {
				continue
			}
			row.Kind, row.Text, row.Task = "task", "", card
		default:
			continue
		}
		out = append(out, row)
	}
	for id := range p.answers {
		if !seen[id] {
			delete(p.answers, id)
		}
	}
	return out
}

// proposalCard is a proposal card now (proposalRow's refresh,
// proposalCardFor).
func (a *AssistantBridge) proposalCard(id string) *PanelProposal {
	p := a.panel
	tr := a.tr()
	t := assistant.ProfileTexts(tr)
	st := p.proposals[id]
	if st == nil {
		st = &panelProposal{}
		p.proposals[id] = st
	}
	card := &PanelProposal{ID: id, Title: t.ProposalTitle, Save: t.Save, Edit: t.Edit, Dismiss: t.Dismiss,
		Cancel: a.plainLabel("_Cancel"), Limit: api.MaxProfileProposal, Busy: st.busy}
	store := a.cfg.Profile
	var q api.ProfileProposal
	found := false
	if store != nil {
		q, found = store.Proposal(id)
		if l := store.Limits().Proposal; l > 0 {
			card.Limit = l
		}
	}
	switch {
	case st.dismissed:
		card.Hidden = true
	case st.saved:
		card.Detail = t.ProposalOK
	case found:
		st.text = q.Text
		card.Detail = proposalAccountLine(t, q, store.Accounts())
		card.Buttons = true
	}
	card.Text = st.text
	return card
}

// proposalAccountLine is "For the account <name>" for a note of an account
// (its name, else its address, else its id), "" for the global text.
func proposalAccountLine(t assistant.ProfileStrings, q api.ProfileProposal, accounts []api.Account) string {
	if q.AccountID == "" {
		return ""
	}
	name := string(q.AccountID)
	for _, acc := range accounts {
		if acc.ID != q.AccountID {
			continue
		}
		switch {
		case acc.Config.Name != "":
			name = acc.Config.Name
		case acc.Config.Email != "":
			name = acc.Config.Email
		}
		break
	}
	return fmt.Sprintf(t.AccountProposal, name)
}

// --- reading an answer --------------------------------------------------------

// wordPattern is a word with the spaces after it, or spaces alone.
// (A word is drawn without them: a text item's width leaves trailing
// spaces out.)
var wordPattern = regexp.MustCompile(`\S+\s*|\s+`)

// readAnswer reads an answer's Markdown into the blocks the window draws
// (answerView.renderBlocks): plain text with its styles, every link's
// destination kept for the check of a click.
func readAnswer(markdown string) panelAnswer {
	out := panelAnswer{text: markdown, blocks: []PanelBlock{}, links: map[string]bool{}}
	for _, b := range assistant.Markdown(markdown) {
		block := PanelBlock{Level: b.Level, Runs: []PanelRun{}}
		switch b.Kind {
		case assistant.BlockHeading:
			block.Kind, block.Level = "heading", min(max(b.Level, 1), 3)
		case assistant.BlockBullet:
			block.Kind, block.Prefix = "bullet", "•"
		case assistant.BlockNumbered:
			block.Kind, block.Prefix = "numbered", fmt.Sprintf("%d.", b.Number)
		case assistant.BlockCode:
			block.Kind = "code"
		case assistant.BlockQuote:
			block.Kind = "quote"
		default:
			block.Kind = "paragraph"
		}
		block.Runs = answerRuns(b)
		for _, s := range b.Spans {
			if s.Link != "" {
				out.links[s.Link] = true
			}
		}
		out.blocks = append(out.blocks, block)
	}
	return out
}

// answerRuns are a block's runs: a code block, a quote and a block of one
// style without links are one run that wraps by itself; any other block
// is its words, each in its span's style, and a line break of a span is a
// Break of its own.
func answerRuns(b assistant.Block) []PanelRun {
	if len(b.Spans) == 0 {
		return []PanelRun{}
	}
	first := b.Spans[0]
	uniform := b.Kind == assistant.BlockCode || b.Kind == assistant.BlockQuote
	if !uniform {
		uniform = true
		for _, s := range b.Spans {
			if s.Link != "" || s.Bold != first.Bold || s.Italic != first.Italic || s.Code != first.Code {
				uniform = false
				break
			}
		}
	}
	if uniform {
		var text strings.Builder
		for _, s := range b.Spans {
			text.WriteString(s.Text)
		}
		code := first.Code || b.Kind == assistant.BlockCode
		return []PanelRun{{Text: text.String(), Bold: first.Bold, Italic: first.Italic, Code: code, Whole: true}}
	}
	var out []PanelRun
	for _, s := range b.Spans {
		for i, line := range strings.Split(s.Text, "\n") {
			if i > 0 {
				out = append(out, PanelRun{Break: true})
			}
			for _, w := range wordPattern.FindAllString(line, -1) {
				word := strings.TrimRightFunc(w, unicode.IsSpace)
				if word == "" {
					// Spaces before a word: after the one before it.
					if n := len(out); n > 0 && !out[n-1].Break {
						out[n-1].Space = true
					}
					continue
				}
				out = append(out, PanelRun{Text: word, Bold: s.Bold, Italic: s.Italic, Code: s.Code, Link: s.Link,
					Space: word != w})
			}
		}
	}
	if out == nil {
		out = []PanelRun{}
	}
	return out
}

// --- the actions ---------------------------------------------------------------

// panelAction runs an action of the panel; handled says whether name is
// one, ok whether it was taken.
func (a *AssistantBridge) panelAction(name string, args AssistantArgs) (ok, handled bool) {
	switch name {
	case "panelContext", "panelQuick", "panelRemove", "panelAdd", "panelNew", "panelCancelPending", "panelSubmit",
		"panelStop", "panelRetry", "panelOffer", "panelDraft", "panelLink", "panelProposal", "panelProfile",
		"panelResolved", "consent", "panelCalendar", "panelEventAdd", "panelEventDismiss", "panelEventEdit",
		"panelEventCalendar", "panelEventShow", "panelTaskAdd", "panelTaskDismiss", "panelTaskEdit", "panelTaskList",
		"panelTaskShow":
	default:
		return false, false
	}
	p := a.panel
	if p == nil || !a.attached {
		return false, true
	}
	c := p.ctl
	switch name {
	case "panelContext":
		// The list's selection (followSelection) and the folder in the
		// sidebar; taken whether the panel shows or not.
		p.folderAccount, p.folderID, p.folderOK = args.FolderAccount, args.Folder, args.FolderOK
		c.SetContext(contextOf(args))
		a.panelChanged()
		return true, true
	case "consent":
		done := p.consent
		if done == nil {
			return false, true
		}
		p.consent = nil
		done(args.Allowed)
		return true, true
	case "panelResolved":
		r, found := p.resolves[args.Token]
		if !found {
			return false, true
		}
		delete(p.resolves, args.Token)
		if args.Account != r.ctx.Selection.AccountID || len(args.IDs) == 0 {
			r.done(r.ctx.Selection)
		} else {
			r.done(assistant.Selection{AccountID: args.Account, MessageIDs: args.IDs})
		}
		return true, true
	}
	if !a.panelShown() {
		return false, true
	}
	if ok, handled := a.panelCalendarAction(name, args); handled {
		return ok, true
	}
	if ok, handled := a.panelTaskAction(name, args); handled {
		return ok, true
	}
	switch name {
	case "panelQuick":
		return a.runQuick(assistant.Action(args.Item)), true
	case "panelRemove":
		c.RemoveContext()
	case "panelAdd":
		c.AddSelection()
	case "panelNew":
		c.NewConversation()
	case "panelCancelPending":
		if c.Pending().Kind == assistantpanel.PendingNone {
			return false, true
		}
		c.CancelPending()
	case "panelSubmit":
		return c.Submit(args.Text), true
	case "panelStop":
		if !c.Running() {
			return false, true
		}
		c.Stop()
	case "panelRetry":
		c.Retry(args.ItemID)
	case "panelOffer":
		return a.offered(args.ItemID), true
	case "panelDraft":
		c.OpenDraftItem(args.ItemID)
	case "panelLink":
		return a.answerLink(args.ItemID, args.URL), true
	case "panelProposal":
		return a.resolveProposal(args.ID, args.Accept, args.Edited, args.Text), true
	case "panelProfile":
		// Preferences → AI, where About You is.
		a.emit(eventAssistantSetUp, struct{}{})
	}
	return true, true
}

// contextOf is the window's selection as the panel's context (nil for
// none, or an Outbox message, which the window never sends).
func contextOf(args AssistantArgs) *assistantpanel.Context {
	if args.Account == "" || len(args.IDs) == 0 {
		return nil
	}
	c := assistantpanel.NewContext(assistant.Selection{AccountID: args.Account, MessageIDs: args.IDs},
		args.Count, args.Partial, args.Subject, args.Thread)
	return &c
}

// runQuick is a quick action (assistant_panel's runQuick): Summarize Unread
// in This Folder on the folder in the sidebar, the others on the panel's
// context.
func (a *AssistantBridge) runQuick(act assistant.Action) bool {
	p := a.panel
	if act == assistant.Unread {
		if !p.ctl.CanSummarizeUnread(p.folderOK) {
			return false
		}
		p.ctl.SummarizeUnread(p.folderAccount, p.folderID)
		return true
	}
	if assistant.IsCalendarAction(act) {
		// What's on Today and Find a Free Slot, while they show.
		if !a.calendarActionsShown() || !p.ctl.CanRunCalendarActions() {
			return false
		}
		p.ctl.RunCalendar(act)
		return true
	}
	known := false
	for _, x := range panelActions {
		known = known || x == act
	}
	if !known || !p.ctl.CanRunActions() {
		return false
	}
	p.ctl.Run(act)
	return true
}

// offered is an error line's other button: Sign In… runs Claude Code's
// own sign-in and sends the question again; Get Claude Code… opens
// Anthropic's page with the installers.
func (a *AssistantBridge) offered(itemID int) bool {
	for _, it := range a.panel.ctl.Items() {
		if it.ID != itemID || it.Content.Kind != assistantpanel.ContentError {
			continue
		}
		switch it.Content.Offer {
		case assistantpanel.OfferSignIn, assistantpanel.OfferReconnect:
			// Reconnect to ChatGPT runs ReconnectProvider (offered).
			a.panel.ctl.SignIn(itemID)
			return true
		case assistantpanel.OfferInstall:
			a.openLink(assistant.InstallURL)
			return true
		}
	}
	return false
}

// answerLink is a click on a link of an answer: the window asks "Open
// This Link?" with its destination, and only for a link that answer has.
func (a *AssistantBridge) answerLink(itemID int, url string) bool {
	ans, ok := a.panel.answers[itemID]
	if !ok || url == "" || !ans.links[url] {
		return false
	}
	a.emit(eventAssistantAnswerLink, linkEvent{URL: url})
	return true
}

// resolveProposal saves (accept; with text when edited) or dismisses a
// proposal card's note (proposalRow's resolve).
func (a *AssistantBridge) resolveProposal(id string, accept, edited bool, text string) bool {
	p := a.panel
	store := a.cfg.Profile
	st := p.proposals[id]
	if store == nil || st == nil || st.busy || st.saved || st.dismissed {
		return false
	}
	if _, ok := store.Proposal(id); !ok {
		return false
	}
	var edit *string
	if accept && edited {
		limit := store.Limits().Proposal
		if limit <= 0 {
			limit = api.MaxProfileProposal
		}
		t := capRunes(text, limit)
		edit = &t
	}
	st.busy = true
	a.panelChanged()
	store.Resolve(id, accept, edit, func(err error) {
		st.busy = false
		if err == nil {
			st.saved, st.dismissed = accept, !accept
			if edit != nil {
				st.text = *edit
			}
		} else {
			a.cfg.Log.Info("assistant profile: resolve", "err", err)
		}
		a.panelChanged()
	})
	return true
}

// askAttachment is an attachment's "Ask the Assistant…" with In App
// chosen (askAboutAttachment): the panel waits for the user's question,
// and Claude Code reads the part through the bridge; nothing is written
// or downloaded. False when another target is chosen (the window then
// writes the file for Claude Code in a terminal).
func (a *AssistantBridge) askAttachment(args AssistantArgs) bool {
	if !a.panelShown() {
		return false
	}
	if !a.canAskFile(args.ContentType) {
		// Not for this part, or not now: nothing happens, as GTK's item
		// is off then.
		return true
	}
	a.reveal()
	a.panel.ctl.AskAttachment(args.Account, args.Message, args.Part, args.Subject, args.Thread)
	return true
}

// canAskFile says whether an attachment's "Ask the Assistant…" can run for
// a part of contentType (Assistant.canAskFile): for In App the panel can
// run and offers the type (text and images, never documents); otherwise
// the chosen Claude app is installed.
func (a *AssistantBridge) canAskFile(contentType string) bool {
	if !a.shown() {
		return false
	}
	if a.target() == assistant.App {
		_, ok := a.pick(true)
		return a.panel != nil && ok && assistant.AttachmentReadable(contentType)
	}
	_, ok := a.pick(false)
	return ok
}
