// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"github.com/schotek/malachi/ui/internal/assistant"
)

// The Assistant group of Preferences → AI (the GTK client's
// preferences.go bindAssistant, bindAssistantSource, assistantGroupFor;
// preferences.ui assistant_group), before the Board's group: Assistant
// Uses (bindAssistantSource: Claude Code, ChatGPT and every AI provider
// account of the daemon, ai_provider.go; ChatGPT once connected with
// Codex found, chatgpt.go), Show the Assistant Menu, Open In, and Model
// while In App is chosen (bindProviderModel's modelPanel: Claude Code's
// fixed models, assistant.Models, or Codex's catalogue with the
// provider's default first; an AI provider account chooses its models on
// its dialog in Integrations, so the row hides). With nothing to
// run on (assistant.NothingSetUp) the rows are dimmed and the group offers
// Set Up in Integrations…, which the window turns into the Integrations
// page.
//
// The rows go to the window as the event "assistant.prefs"
// (AssistantPrefs) while the page shows (the action prefsEnter, until
// prefsLeave). A row changed comes back as prefsSet {row, on | value}:
// "source" (the position in source.options), "menu", "target" (the
// position in assistant.Targets), "model" (the position in
// assistant.Models, over ChatGPT in model.options). The group also
// carries ChatGPT's row of Preferences → Integrations (chatgpt: its row
// of Connected Services or its entry of Available Services), which is why
// Integrations enters it too.

// AssistantPrefSwitch is a switch row.
type AssistantPrefSwitch struct {
	Title    string `json:"title"`
	Subtitle string `json:"subtitle"`
	On       bool   `json:"on"`
	Enabled  bool   `json:"enabled"`
}

// AssistantPrefChoice is a choice row: Options the entries' texts,
// Usable whether each can be chosen, Problems why one cannot (Assistant
// Uses: assistant.ProviderChoice.Problem, the tooltip GTK's
// choiceListFactory gives an insensitive entry; "" for one that can, and
// none on the other rows), Index the chosen one.
type AssistantPrefChoice struct {
	Shown    bool     `json:"shown"`
	Title    string   `json:"title"`
	Subtitle string   `json:"subtitle"`
	Options  []string `json:"options"`
	Usable   []bool   `json:"usable"`
	Problems []string `json:"problems,omitempty"`
	Index    int      `json:"index"`
	Enabled  bool     `json:"enabled"`
}

// AssistantPrefSetUp is the group's Set Up in Integrations… while nothing
// can run.
type AssistantPrefSetUp struct {
	Shown bool   `json:"shown"`
	Label string `json:"label"`
}

// AssistantPrefs is the Assistant group; Shown false: no assistant
// attached (the samples, a test), the group hides.
type AssistantPrefs struct {
	Shown       bool                `json:"shown"`
	Title       string              `json:"title"`
	Description string              `json:"description"`
	SetUp       AssistantPrefSetUp  `json:"setUp"`
	Source      AssistantPrefChoice `json:"source"`
	Menu        AssistantPrefSwitch `json:"menu"`
	Target      AssistantPrefChoice `json:"target"`
	Model       AssistantPrefChoice `json:"model"`
	// ChatGPT is ChatGPT on Preferences → Integrations (chatgpt.go).
	ChatGPT AssistantPrefChatGPT `json:"chatgpt"`
}

// assistantGroupState is how the group shows (assistantGroupFor): whether
// its rows can be changed, what the switch shows, whether it says to
// register first and what Open In says.
type assistantGroupState struct {
	sensitive, on, registerFirst bool
	targetSubtitle               string
}

// assistantGroupFor is the group for the assistant-menu key, the bridge's
// state (registered in a client; known: any status answered) and problem,
// why the chosen target cannot run the message actions. Registered, the
// switch shows the key and Open In the problem; known not to be
// registered, both rows are insensitive and the switch is off and says
// why; not known yet, both rows are insensitive and the switch shows the
// key without a reason. (The GTK function lives in a package of widgets;
// these few lines are its copy.)
func assistantGroupFor(menu, registered, known bool, problem string) assistantGroupState {
	st := assistantGroupState{sensitive: registered}
	switch {
	case registered:
		st.on = assistant.Shown(menu, true)
		st.targetSubtitle = problem
	case known:
		st.registerFirst = true
	default:
		st.on = menu
	}
	return st
}

// providerChoices are the entries of Assistant Uses (providerChoices):
// Claude Code, which can run once Claude Code and the bridge are found,
// ChatGPT, once connected with Codex found, and every AI provider account with why it
// cannot be chosen (assistant.ProviderChoices); a chosen account the
// daemon no longer has is listed as such (bindAssistantSource).
func (a *AssistantBridge) providerChoices() []assistant.ProviderChoice {
	tr := a.tr()
	x := assistant.APIText(tr)
	claude := assistant.ProviderChoiceState{Available: true}
	switch {
	case a.cfg.Bridge == "":
		claude = assistant.ProviderChoiceState{Problem: assistant.PanelTexts(tr).ToolsMissing}
	case a.cfg.Locate == nil || a.cfg.Locate() == "":
		claude = assistant.ProviderChoiceState{Problem: assistant.Problem(tr, assistant.App, assistant.Availability{})}
	}
	out := a.ai.choices(tr, claude, a.cfg.Bridge)
	current := assistant.NormalizeProvider(a.readString(keyAssistantProvider))
	known := false
	for _, c := range out {
		known = known || c.ID == current
	}
	if !known {
		out = append(out, assistant.ProviderChoice{ID: current, Name: x.AccountMissing})
	}
	return out
}

// choosable says whether an entry of Assistant Uses can be chosen: one
// that can run now (choiceListFactory makes the others insensitive, with
// why as their tooltip).
func choosable(c assistant.ProviderChoice) bool { return c.Available }

// Prefs is the group now (bindAssistant's update).
func (a *AssistantBridge) Prefs() AssistantPrefs {
	if !a.attached {
		return AssistantPrefs{}
	}
	tr := a.tr()
	texts := assistant.Texts(tr)
	x := assistant.APIText(tr)
	target := a.target()
	source := a.source()
	local := source == assistant.SourceClaude
	app := target == assistant.App
	st := assistantGroupFor(a.readBool(keyAssistantMenu, true), a.registered(), a.known(), a.problem(target))
	if !local && app {
		st.sensitive, st.on, st.registerFirst = true, a.readBool(keyAssistantMenu, true), false
	}
	out := AssistantPrefs{Shown: true, Title: texts.Assistant, Description: texts.Description,
		SetUp: AssistantPrefSetUp{Label: x.SetUpInIntegrations}}
	if source == assistant.SourceChatGPT {
		out.Description = assistant.ChatGPTText(tr).Description
	}

	// Assistant Uses (bindAssistantSource).
	choices := a.providerChoices()
	current := assistant.NormalizeProvider(a.readString(keyAssistantProvider))
	nothing := assistant.NothingSetUp(choices, a.registered(), a.known())
	out.Source = AssistantPrefChoice{Shown: true, Title: x.UsesRow, Subtitle: x.UsesSubtitle, Enabled: !nothing}
	for i, c := range choices {
		out.Source.Options = append(out.Source.Options, c.Name)
		out.Source.Usable = append(out.Source.Usable, choosable(c))
		// Why an entry cannot run (Claude Code or Codex not found, an
		// account switched off or its key refused, ChatGPT not
		// connected): choiceListFactory's tooltip.
		problem := ""
		if !c.Available {
			problem = c.Problem
		}
		out.Source.Problems = append(out.Source.Problems, problem)
		if c.ID == current {
			out.Source.Index = i
			if !c.Available && c.Problem != "" && !nothing {
				out.Source.Subtitle = c.Problem
			}
		}
	}

	// Show the Assistant Menu.
	out.Menu = AssistantPrefSwitch{Title: texts.ShowMenu, On: st.on, Enabled: st.sensitive}
	if st.registerFirst {
		out.Menu.Subtitle = x.RegisterInIntegrations
	}

	// Open In: every target, the ones this client does not open
	// insensitive (targetListFactory).
	out.Target = AssistantPrefChoice{Shown: true, Title: texts.OpenIn, Subtitle: st.targetSubtitle,
		Enabled: st.sensitive || !local}
	for i, t := range assistant.Targets {
		out.Target.Options = append(out.Target.Options, assistant.TargetName(tr, t))
		out.Target.Usable = append(out.Target.Usable, supportedTarget(t))
		if t == target {
			out.Target.Index = i
		}
	}

	// Model, only while In App is chosen (bindProviderModel's
	// modelPanel): Claude Code's models, or Codex's catalogue with the
	// provider's default first; an AI provider account chooses its models
	// on its dialog in Integrations (the row hides, as in GTK).
	out.Model = AssistantPrefChoice{Shown: app && source != assistant.SourceAccount,
		Title: assistant.PanelTexts(tr).Model, Enabled: st.sensitive || !local}
	if source == assistant.SourceChatGPT {
		ids, labels, index, subtitle := a.ai.chatGPTModelChoice(tr, a.ai.keys().model)
		out.Model.Options, out.Model.Index, out.Model.Subtitle = labels, index, subtitle
		for range ids {
			out.Model.Usable = append(out.Model.Usable, true)
		}
	} else {
		model := assistant.ParseModel(a.readString(keyAssistantModel))
		for i, m := range assistant.Models {
			out.Model.Options = append(out.Model.Options, assistant.ModelName(tr, m))
			out.Model.Usable = append(out.Model.Usable, true)
			if m == model {
				out.Model.Index = i
			}
		}
	}
	out.ChatGPT = a.chatGPTPrefs()

	if nothing {
		out.Menu.Enabled, out.Target.Enabled, out.Model.Enabled = false, false, false
		out.Menu.Subtitle, out.Target.Subtitle = "", ""
		out.SetUp.Shown = true
	}
	return out
}

// prefsEnter: Preferences → AI shows the group: a Claude app may have been
// installed, or the bridge registered, meanwhile.
func (a *AssistantBridge) prefsEnter() bool {
	// The sample assistant has no settings: the group stays hidden.
	if !a.attached || a.sample != nil {
		return false
	}
	a.prefsShown = true
	a.prefsOut.last = nil
	a.refresh()
	a.changed()
	return true
}

// prefsLeave: the page went.
func (a *AssistantBridge) prefsLeave() bool {
	if !a.prefsShown {
		return false
	}
	a.prefsShown = false
	return true
}

// prefsSet is a row changed by the user; a change refused shows the row as
// it was again.
func (a *AssistantBridge) prefsSet(row string, on bool, value int) bool {
	if !a.attached || a.sample != nil {
		return false
	}
	p := a.Prefs()
	refused := func() bool {
		a.prefsOut.last = nil
		a.changed()
		return false
	}
	switch row {
	case "menu":
		// Insensitive while the bridge is not registered.
		if !p.Menu.Enabled {
			return refused()
		}
		a.write(keyAssistantMenu, on)
	case "target":
		if !p.Target.Enabled || value < 0 || value >= len(assistant.Targets) || !supportedTarget(assistant.Targets[value]) {
			return refused()
		}
		a.write(keyAssistantTarget, string(assistant.Targets[value]))
	case "model":
		if a.source() == assistant.SourceChatGPT {
			if !p.Model.Shown || !p.Model.Enabled || !a.setChatGPTModel(keyAssistantChatGPTModel, value) {
				return refused()
			}
			return true
		}
		if !p.Model.Shown || !p.Model.Enabled || value < 0 || value >= len(assistant.Models) {
			return refused()
		}
		a.write(keyAssistantModel, string(assistant.Models[value]))
	case "source":
		choices := a.providerChoices()
		if !p.Source.Enabled || value < 0 || value >= len(choices) || !choosable(choices[value]) {
			return refused()
		}
		a.write(keyAssistantProvider, choices[value].ID)
		// The host tells the key back later; the provider follows now.
		a.ai.settingChanged()
	default:
		return false
	}
	a.changed()
	return true
}
