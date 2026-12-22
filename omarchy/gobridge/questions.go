// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendarctl"
)

// The questions the calendar asks (the GTK client's Adw.AlertDialogs):
// Turn On's consent (calendar_sync_offer.go askSyncConsent), the detail's
// remove questions and its series question (calendar_detail.go
// askEventQuestion, askEventScope), the editor's close and delete
// questions (event_editor.go askClose, askDelete). Each is the event
// "question" with an id and its choices, in the dialog's order, with the
// dialog's default and appearance; the window answers with the action
// "answerQuestion" {id, choice}, which runs the controller's continuation.
// A question whose owner closes before it is answered is withdrawn (the
// event "questionClosed"); an answer to it does nothing.

// The owners of a question: where the window shows it.
const (
	ownerCalendar = "calendar" // the Calendar page (Turn On's consent)
	ownerDetail   = "detail"   // the detail popover (taken down meanwhile)
	ownerRemove   = "remove"   // Delete on the selection, without a popover
	ownerEditor   = "editor"   // the editor
	ownerPrefs    = "prefs"    // the Preferences window (prefs.go)
)

// The appearance of a choice (Adw.ResponseAppearance).
const (
	styleDefault     = "default"
	styleSuggested   = "suggested"
	styleDestructive = "destructive"
)

// The choices of a calendar.Question (the answer's names).
const (
	choiceCancel      = "cancel"
	choiceConfirm     = "confirm"
	choiceAlternative = "alternative"
)

// questionChoice is a button of a question.
type questionChoice struct {
	ID    string `json:"id"`
	Title string `json:"title"`
	Style string `json:"style"`
}

// questionEvent is a question to ask; Confirm, Alternative and Cancel are
// the titles of those choices ("" when the question has none of them),
// Choices all of them in the dialog's order, Default the one Return
// picks; Escape and closing the dialog are always "cancel".
type questionEvent struct {
	ID          int              `json:"id"`
	Owner       string           `json:"owner"`
	Heading     string           `json:"heading"`
	Body        string           `json:"body"`
	Confirm     string           `json:"confirm"`
	Alternative string           `json:"alternative"`
	Cancel      string           `json:"cancel"`
	Choices     []questionChoice `json:"choices"`
	Default     string           `json:"default"`
	// Check is a check box under the body (the dialog's extra child),
	// nil none; its state comes back with the answer.
	Check *questionCheck `json:"check,omitempty"`
}

// questionCheck is a question's check box: its label (without a
// mnemonic) and its state when the dialog opens.
type questionCheck struct {
	Title   string `json:"title"`
	Checked bool   `json:"checked"`
}

// questionClosedEvent withdraws a question not answered.
type questionClosedEvent struct {
	ID int `json:"id"`
}

// pendingQuestion is a question asked and not answered yet.
type pendingQuestion struct {
	owner  string
	answer func(choice string)
	// check takes the check box's state before answer runs (nil: the
	// question has none).
	check func(on bool)
}

// askQuestion asks q; answer runs once with the choice's id ("cancel" for
// anything not among the choices).
func (b *Bridge) askQuestion(q questionEvent, answer func(choice string)) int {
	b.nextQuestion++
	q.ID = b.nextQuestion
	if q.Choices == nil {
		q.Choices = []questionChoice{}
	}
	b.questions[q.ID] = pendingQuestion{owner: q.Owner, answer: answer}
	b.emit(eventQuestion, q)
	return q.ID
}

// askCheckQuestion is askQuestion with q.Check: check gets the box's
// state as answered (unchanged when the answer does not say) before
// answer runs.
func (b *Bridge) askCheckQuestion(q questionEvent, check func(on bool), answer func(choice string)) int {
	id := b.askQuestion(q, answer)
	if p, ok := b.questions[id]; ok {
		p.check = check
		b.questions[id] = p
	}
	return id
}

// AnswerQuestion is the answer to question id; an id answered before,
// withdrawn or never asked does nothing.
func (b *Bridge) AnswerQuestion(id int, choice string) bool {
	return b.answerQuestion(id, choice, nil)
}

// answerQuestion is AnswerQuestion with the check box's state (nil: not
// sent).
func (b *Bridge) answerQuestion(id int, choice string, checked *bool) bool {
	p, ok := b.questions[id]
	if !ok {
		return false
	}
	delete(b.questions, id)
	if p.check != nil && checked != nil {
		p.check(*checked)
	}
	p.answer(choice)
	return true
}

// withdraw drops the questions of owner not answered yet; the window
// closes their dialogs.
func (b *Bridge) withdraw(owner string) {
	for id, p := range b.questions {
		if p.owner != owner {
			continue
		}
		delete(b.questions, id)
		b.emit(eventQuestionClosed, questionClosedEvent{ID: id})
	}
}

// answerOf is a calendar.Question's answer of a choice.
func answerOf(choice string) calendarctl.Answer {
	switch choice {
	case choiceConfirm:
		return calendarctl.AnswerConfirm
	case choiceAlternative:
		return calendarctl.AnswerAlternative
	}
	return calendarctl.AnswerCancel
}

// ask asks a question of the calendar controller (Turn On's consent,
// askSyncConsent): Cancel, then the confirmation suggested and the
// default.
func (b *Bridge) ask(q calendar.Question, answer func(calendarctl.Answer)) {
	b.askOwned(ownerCalendar, q, answer)
}

// askOwned is ask for owner (also Preferences → Calendar's consent
// question, calendarPrefs.ask, which is worded and ordered the same).
func (b *Bridge) askOwned(owner string, q calendar.Question, answer func(calendarctl.Answer)) {
	cancel := b.host.T("_Cancel")
	choices := []questionChoice{{choiceCancel, cancel, styleDefault}, {choiceConfirm, q.Confirm, styleSuggested}}
	if q.Alternative != "" {
		choices = append(choices, questionChoice{choiceAlternative, q.Alternative, styleDefault})
	}
	b.askQuestion(questionEvent{Owner: owner, Heading: q.Heading, Body: q.Body, Confirm: q.Confirm,
		Alternative: q.Alternative, Cancel: cancel, Choices: choices, Default: choiceConfirm},
		func(c string) { answer(answerOf(c)) })
}

// eventQuestion is a question of the detail's (askEventQuestion): Cancel
// the default, the confirmation destructive, the alternative last.
func (b *Bridge) eventQuestion(owner string, q calendar.Question, answer func(calendarctl.Answer)) {
	cancel := b.host.T("_Cancel")
	choices := []questionChoice{{choiceCancel, cancel, styleDefault}, {choiceConfirm, q.Confirm, styleDestructive}}
	if q.Alternative != "" {
		choices = append(choices, questionChoice{choiceAlternative, q.Alternative, styleDefault})
	}
	b.askQuestion(questionEvent{Owner: owner, Heading: q.Heading, Body: q.Body, Confirm: q.Confirm,
		Alternative: q.Alternative, Cancel: cancel, Choices: choices, Default: choiceCancel},
		func(c string) { answer(answerOf(c)) })
}

// scopeQuestion is the series question (askEventScope): Cancel first,
// then the scopes, the first the default; the choices' ids are the scopes
// ("this", "thisAndFuture", "all"); answer gets nil for Cancel.
func (b *Bridge) scopeQuestion(owner string, q calendar.ScopeQuestion, answer func(*api.EditScope)) {
	cancel := b.host.T("_Cancel")
	choices := []questionChoice{{choiceCancel, cancel, styleDefault}}
	def := choiceCancel
	for i, c := range q.Choices {
		if i == 0 {
			def = string(c.Scope)
		}
		choices = append(choices, questionChoice{string(c.Scope), c.Title, styleDefault})
	}
	b.askQuestion(questionEvent{Owner: owner, Heading: q.Heading, Body: q.Body, Cancel: cancel, Choices: choices,
		Default: def}, func(choice string) {
		for _, c := range q.Choices {
			if string(c.Scope) == choice {
				s := c.Scope
				answer(&s)
				return
			}
		}
		answer(nil)
	})
}

// editorCloseQuestion is the editor's Save / Discard / Cancel (askClose):
// Cancel, Discard destructive, Save suggested and the default.
func (b *Bridge) editorCloseQuestion(q calendar.Question, answer func(calendarctl.Answer)) {
	b.editorCloseQuestionOwned(ownerEditor, q, answer)
}

// editorCloseQuestionOwned is editorCloseQuestion for owner (the task
// editor's, which is worded and ordered the same).
func (b *Bridge) editorCloseQuestionOwned(owner string, q calendar.Question, answer func(calendarctl.Answer)) {
	cancel := calendar.Cancel(translator{b.host})
	choices := []questionChoice{{choiceCancel, cancel, styleDefault}}
	if q.Alternative != "" {
		choices = append(choices, questionChoice{choiceAlternative, q.Alternative, styleDestructive})
	}
	choices = append(choices, questionChoice{choiceConfirm, q.Confirm, styleSuggested})
	b.askQuestion(questionEvent{Owner: owner, Heading: q.Heading, Body: q.Body, Confirm: q.Confirm,
		Alternative: q.Alternative, Cancel: cancel, Choices: choices, Default: choiceConfirm},
		func(c string) { answer(answerOf(c)) })
}

// editorDeleteQuestion is the editor's Delete question (askDelete): Cancel
// the default, the alternative plain, the confirmation destructive.
func (b *Bridge) editorDeleteQuestion(q calendar.Question, answer func(calendarctl.Answer)) {
	cancel := calendar.Cancel(translator{b.host})
	choices := []questionChoice{{choiceCancel, cancel, styleDefault}}
	if q.Alternative != "" {
		choices = append(choices, questionChoice{choiceAlternative, q.Alternative, styleDefault})
	}
	choices = append(choices, questionChoice{choiceConfirm, q.Confirm, styleDestructive})
	b.askQuestion(questionEvent{Owner: ownerEditor, Heading: q.Heading, Body: q.Body, Confirm: q.Confirm,
		Alternative: q.Alternative, Cancel: cancel, Choices: choices, Default: choiceCancel},
		func(c string) { answer(answerOf(c)) })
}
