// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package compose

import (
	"strings"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/editor"
	"github.com/schotek/malachi/ui/internal/i18n"
)

// writeUI is the assistant's row of the compose window's action card
// (compose_extras.blp assistant_row, ui/internal/assistant
// compose_write.go; macOS ComposeAssistantBar and ComposeWindowController
// wireAssistant and writeWithAssistant): shown while the rewrite's
// one-shot requests can run (the In App target), never for a comment. One
// field for an instruction stands between the Assistant button (the
// ready-made rewrites, rewrite.go; with nothing written it leads to the
// field) and the arrow that sends it.
//
// What the field asks for follows the message (assistant.WriteStrings
// Placeholder, NeedsInstruction): with nothing written it writes the
// message, and the instruction is needed for a new message and optional
// for a reply or a forward, which have the original to work from; with
// text written it changes that text, and the instruction is needed. An
// instruction that is needed and missing is said under the field rather
// than by a dead button.
//
// The instruction, the subject, the user's own text and the prepared
// original (quoted.go) go to the user's assistant (assistantpanel.Writer).
// While it works the row says so where the user was looking: the field
// reads "The assistant is writing…", the Assistant button shows a spinner,
// the arrow is Stop, and the preview is open from the start (a note until
// the first text arrives, then the text as it comes, plain text and never
// markup). Replace, Try Again and Discard come with the finished text, and
// only Replace puts it into the editor, in place of the user's own text
// (everything above the attribution line when the original is in the
// editor, the whole editor when it is apart), one step the editor's undo
// takes back. After Stop or a failure the instruction is back in the
// field. The first request ever asks for consent on this window; a change
// of provider and closing the window end a running request.
type writeUI struct {
	w   *Window
	bar *barWidgets

	texts assistant.WriteStrings
	// writer is made on first use.
	writer *assistantpanel.Writer
	remove func()

	// hasText is whether the message has text of the user's own.
	hasText bool
	// lastInstruction is the instruction of the request that runs or ran
	// last (Try Again, and what comes back into the field).
	lastInstruction string
	// wasRunning is whether the row last showed a request under way; need
	// the line about a missing instruction ("" for none); setting marks
	// the row's own changes of the field.
	wasRunning bool
	need       string
	setting    bool
}

// wireWrite wires the card's assistant row (window layout only).
func (w *Window) wireWrite() {
	bar := w.pane.bar
	if bar == nil {
		return
	}
	tr := i18n.Catalog{}
	u := &writeUI{w: w, bar: bar, texts: assistant.WriteTexts(tr, w.params.Kind.writeMode()), hasText: w.pane.HasOwnText()}
	w.write = u
	label := assistant.Texts(tr).Assistant
	bar.assistantIcon.SetFromIconName(assistantIcon)
	bar.assistant.SetTooltipText(label)
	bar.waitLabel.SetText(u.texts.Writing)
	bar.replace.SetLabel(assistant.ComposeTexts(tr).Replace)
	bar.retry.SetLabel(i18n.T("Try Again"))
	bar.discard.SetLabel(i18n.T("_Discard"))
	bar.assistant.ConnectClicked(u.quick)
	bar.goButton.ConnectClicked(u.goClicked)
	bar.instruction.ConnectActivate(u.start)
	bar.instruction.ConnectChanged(func() {
		if u.setting {
			return
		}
		// Typing takes the line under the field away: the instruction
		// that was missing, or what went wrong last time.
		if u.writer != nil && u.writer.State().Kind == assistantpanel.RewriteFailed {
			u.writer.Cancel()
		}
		u.hideNeed()
	})
	bar.replace.ConnectClicked(u.apply)
	bar.retry.ConnectClicked(u.tryAgain)
	bar.discard.ConnectClicked(u.cancel)
	w.pane.OnOwnText = u.setHasText

	if a := w.m.Assistant; a != nil {
		generation := a.RuntimeGeneration()
		u.remove = a.OnChange(func() {
			if now := a.RuntimeGeneration(); now != generation {
				generation = now
				u.cancel()
			}
			u.sync()
		})
	}
	u.sync()
	u.render()
}

// available says whether the row can write.
func (u *writeUI) available() bool {
	return u.w.m.Assistant != nil && u.w.m.Assistant.CanRunInApp() && !u.w.pane.isComment()
}

// mode is the kind of window the row writes for.
func (u *writeUI) mode() assistant.WriteMode { return u.w.params.Kind.writeMode() }

// sync shows the row, naming the provider in effect, while it can write; a
// request under way ends when it cannot.
func (u *writeUI) sync() {
	if u.w.pane.dc.draft.closed {
		return
	}
	ok := u.available()
	u.bar.root.SetVisible(ok)
	if !ok {
		u.cancel()
		return
	}
	brand := u.w.m.Assistant.ProviderBrand()
	u.bar.brand.SetText(brand)
	u.bar.brand.SetTooltipText(assistant.WriteBarTitleFor(i18n.Catalog{}, brand))
}

// setHasText is the pane's OnOwnText: the field then asks how to change
// the text, or for a message again.
func (u *writeUI) setHasText(on bool) {
	if u.hasText == on {
		return
	}
	u.hasText = on
	u.hideNeed()
	u.render()
}

// hideNeed takes the line about a missing instruction away.
func (u *writeUI) hideNeed() {
	if u.need == "" {
		return
	}
	u.need = ""
	u.render()
}

// setInstruction is the row's own change of the field.
func (u *writeUI) setInstruction(text string) {
	u.setting = true
	u.bar.instruction.SetText(text)
	u.setting = false
}

// quick is the Assistant button: the ready-made rewrites of what is
// written (rewrite.go). With nothing written there is nothing to rewrite:
// the button leads to the field.
func (u *writeUI) quick() {
	if !u.w.pane.HasOwnText() {
		u.bar.instruction.GrabFocus()
		return
	}
	u.w.rewrite.clicked()
}

// writerFor is the writer, made on first use.
func (u *writeUI) writerFor() *assistantpanel.Writer {
	if u.writer != nil {
		return u.writer
	}
	req := u.w.m.Assistant.NewRequest()
	req.Consent = func(done func(bool)) { u.w.m.Assistant.AskAssistantConsent(u.w, done) }
	u.writer = assistantpanel.NewWriter(i18n.Catalog{}, req)
	// The daemon appends the note of the window's account to the prompt.
	u.writer.Account = func() api.AccountID { return u.w.pane.account().ID }
	u.writer.OnState = func(assistantpanel.RewriteState) { u.render() }
	return u.writer
}

// running says whether an answer is awaited.
func (u *writeUI) running() bool { return u.writer != nil && u.writer.Running() }

// goClicked is the arrow, or Stop while the assistant works.
func (u *writeUI) goClicked() {
	if u.running() {
		u.cancel()
		return
	}
	u.start()
}

// start is the arrow or Return in the field: an instruction that is
// needed and missing is asked for under the field; otherwise the request
// goes.
func (u *writeUI) start() {
	if u.running() {
		return
	}
	text := strings.TrimSpace(u.bar.instruction.Text())
	if text == "" && assistant.NeedsInstruction(u.mode(), u.hasText) {
		u.need = u.texts.Need(u.hasText)
		u.render()
		u.bar.instruction.GrabFocus()
		return
	}
	u.request(text)
}

// tryAgain is Try Again: the same instruction once more.
func (u *writeUI) tryAgain() {
	if u.running() {
		return
	}
	u.request(u.lastInstruction)
}

// request sends instruction: the editors are flushed first, so that the
// request has what they show.
func (u *writeUI) request(instruction string) {
	p := u.w.pane
	if !u.available() || p.dc.draft.closed || !p.editor.Ready() || u.running() {
		return
	}
	u.lastInstruction = instruction
	u.need = ""
	p.flushEditor(func() {
		if p.dc.draft.closed || !u.available() || u.running() {
			return
		}
		u.writerFor().Start(u.mode(), instruction, p.subject(), p.editor.Text(), p.quotedText())
	})
}

// cancel is Stop or Discard: the request under way ends, the answer goes.
func (u *writeUI) cancel() {
	if u.writer != nil {
		u.writer.Cancel()
	}
	u.render()
}

// render follows the writer's state.
func (u *writeUI) render() {
	var st assistantpanel.RewriteState
	if u.writer != nil {
		st = u.writer.State()
	}
	running := st.Kind == assistantpanel.RewriteRunning
	text, failure := "", ""
	switch st.Kind {
	case assistantpanel.RewriteRunning, assistantpanel.RewriteDone:
		text = st.Text
	case assistantpanel.RewriteFailed:
		failure = st.Text
	}
	bar := u.bar
	switch {
	case running && !u.wasRunning:
		// The field makes room for the note that the assistant works.
		u.setInstruction("")
	case !running && u.wasRunning && text == "":
		// Stopped or failed: the instruction is back to be changed.
		u.setInstruction(u.lastInstruction)
	}
	u.wasRunning = running

	buf := bar.preview.Buffer()
	if buf.Text(buf.StartIter(), buf.EndIter(), false) != text {
		buf.SetText(text)
		if running && text != "" {
			// The text as it comes: its end stays in view.
			end := buf.EndIter()
			bar.preview.ScrollToIter(end, 0, false, 0, 0)
		}
	}
	// The preview is open from the start of a request.
	if text == "" {
		bar.previewStack.SetVisibleChildName("wait")
	} else {
		bar.previewStack.SetVisibleChildName("text")
	}
	bar.previewStack.SetVisible(running || text != "")
	// The buttons come with the finished text; a run is ended by Stop.
	bar.buttons.SetVisible(st.Kind == assistantpanel.RewriteDone)

	placeholder := u.texts.Placeholder(u.mode(), u.hasText)
	goLabel, goIcon := u.texts.Write, "go-up-symbolic"
	if running {
		placeholder = u.texts.Writing
		goLabel, goIcon = assistant.PanelTexts(i18n.Catalog{}).Stop, "media-playback-stop-symbolic"
	}
	bar.instruction.SetPlaceholderText(placeholder)
	bar.instruction.SetSensitive(!running)
	if running && u.lastInstruction != "" {
		bar.instruction.SetTooltipText(u.lastInstruction)
	} else {
		bar.instruction.SetTooltipText("")
	}
	bar.goButton.SetIconName(goIcon)
	bar.goButton.SetTooltipText(goLabel)
	bar.assistantIcon.SetVisible(!running)
	bar.assistantSpinner.SetVisible(running)

	note := failure
	if note == "" && !running {
		note = u.need
	}
	bar.note.SetText(note)
	bar.note.SetVisible(note != "")
}

// apply is Replace: the editor takes the keyboard (so that Ctrl+Z reaches
// its undo) and the answer as plain text in place of the user's own text;
// the row empties.
func (u *writeUI) apply() {
	if u.writer == nil {
		return
	}
	st := u.writer.State()
	if st.Kind != assistantpanel.RewriteDone {
		return
	}
	p := u.w.pane
	attribution := u.w.params.Attribution
	if p.quoted != nil {
		attribution = ""
	}
	text := st.Text
	p.editor.FocusStart()
	p.editor.RewriteTarget(attribution, func(editor.RewriteTarget) {
		if !p.dc.draft.closed {
			p.editor.ApplyRewrite(text, false)
		}
	})
	u.setInstruction("")
	u.cancel()
}

// close ends it all with the window.
func (u *writeUI) close() {
	if u.remove != nil {
		u.remove()
		u.remove = nil
	}
	if u.writer != nil {
		u.writer.Cancel()
	}
}
