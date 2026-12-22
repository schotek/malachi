// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package tasks

import (
	"github.com/schotek/malachi/ui/internal/calendar"
)

// The Tasks view's keys as data (W1): single keys work only outside text
// fields and never search by typing (type-to-search is off in the view,
// so n, e, d and m stay keys); the view's own key is Primary+Control+5
// beside the calendar's Primary+Control+1–4 (Ctrl+Shift+5 on Linux and
// Windows, ⌘⌃5 on macOS), with the same modifier rules as calendar.Press.
// The week's and the month's task line take Space and Return too (W2).

// TypeToSearch is whether typing in the Tasks view starts a search: no.
const TypeToSearch = false

// KeyAction is what a key of the Tasks view does.
type KeyAction int

// The actions.
const (
	// KeyTasksView shows the Tasks view (Primary+Control+5, Calendar
	// mode); from a day of the week or the month it shows that day's
	// tasks.
	KeyTasksView KeyAction = iota
	// KeyNew opens New Task (n).
	KeyNew
	// KeyToggle checks or unchecks the selected task (Space).
	KeyToggle
	// KeyDetail opens the selected task's detail (Return).
	KeyDetail
	// KeyEdit opens the editor of the selected task (e).
	KeyEdit
	// KeyDue opens the editor at the selected task's Due field (d).
	KeyDue
	// KeyDelete deletes the selected task after its question (Delete).
	KeyDelete
	// KeyShowInMail shows the selected task's message in Mail (m).
	KeyShowInMail
	// KeySelectPrevious and KeySelectNext move among the rows (↑ k, ↓ j).
	KeySelectPrevious
	KeySelectNext
	// KeyEscape closes the detail, else leaves the quick-add field.
	KeyEscape
)

// Key is a shortcut of the Tasks view.
type Key struct {
	Action  KeyAction
	Rune    rune
	Special calendar.Special
	// Primary and Control as calendar.Key's.
	Primary, Control bool
	// OutsideText: not while the keyboard is in a text field.
	OutsideText bool
	// Selection: needs a selected task.
	Selection bool
	// Title is the shortcuts window's text; Hint the key bar's short one
	// (W1: "Space done"), "" when the key has no hint.
	Title, Hint string
}

// Keys are the Tasks view's shortcuts in the shortcuts window's order.
func Keys(tr Translator) []Key {
	// TRANSLATORS: the key bar under the Tasks view (W1) names a key and
	// then what it does in one or two words, e.g. "n new", "Space done".
	return []Key{
		{Action: KeyNew, Rune: 'n', OutsideText: true, Title: NewTask(tr), Hint: tr.C("key hint", "new")},
		{Action: KeyToggle, Rune: ' ', OutsideText: true, Selection: true, Title: tr.T("Mark Task Done or Not Done"), Hint: tr.C("key hint", "done")},
		{Action: KeyDetail, Special: calendar.SpecialReturn, OutsideText: true, Selection: true, Title: tr.T("Show Task Details"), Hint: tr.C("key hint", "detail")},
		{Action: KeyEdit, Rune: 'e', OutsideText: true, Selection: true, Title: EditTask(tr), Hint: tr.C("key hint", "edit")},
		{Action: KeyDue, Rune: 'd', OutsideText: true, Selection: true, Title: tr.T("Change Due Date"), Hint: tr.C("key hint", "due date")},
		{Action: KeyDelete, Special: calendar.SpecialDelete, OutsideText: true, Selection: true, Title: tr.T("Delete Task"), Hint: tr.C("key hint", "delete")},
		{Action: KeyShowInMail, Rune: 'm', OutsideText: true, Selection: true, Title: ShowInMail(tr), Hint: tr.C("key hint", "in Mail")},
		{Action: KeyTasksView, Rune: '5', Primary: true, Control: true, Title: ViewTitle(tr), Hint: tr.C("key hint", "this view")},
		{Action: KeySelectPrevious, Special: calendar.SpecialUp, OutsideText: true, Title: tr.T("Select Previous Task")},
		{Action: KeySelectPrevious, Rune: 'k', OutsideText: true, Title: tr.T("Select Previous Task")},
		{Action: KeySelectNext, Special: calendar.SpecialDown, OutsideText: true, Title: tr.T("Select Next Task")},
		{Action: KeySelectNext, Rune: 'j', OutsideText: true, Title: tr.T("Select Next Task")},
		{Action: KeyEscape, Special: calendar.SpecialEscape},
	}
}

// KeyLabel is the key bar's name of a key: the letter, "Space",
// "Enter", "Delete", "Ctrl+Shift+5" (macOS clients write their own
// symbols).
func KeyLabel(k Key, tr Translator) string {
	switch {
	case k.Rune == ' ':
		// TRANSLATORS: the space bar's name in the Tasks view's key bar.
		return tr.C("key", "Space")
	case k.Special == calendar.SpecialReturn:
		// TRANSLATORS: the Return key's name in the Tasks view's key bar.
		return tr.C("key", "Enter")
	case k.Special == calendar.SpecialDelete:
		// TRANSLATORS: the Delete key's name in the Tasks view's key bar.
		return tr.C("key", "Delete")
	case k.Special == calendar.SpecialEscape:
		return "Esc"
	case k.Primary && k.Control:
		return "Ctrl+Shift+" + string(k.Rune)
	}
	return string(k.Rune)
}

// KeyContext is the state a key acts in.
type KeyContext struct {
	// InTasks: the Tasks view is shown (else only KeyTasksView works, in
	// Calendar mode).
	InTasks bool
	// InCalendar: the main window is in Calendar mode.
	InCalendar bool
	InText     bool
	Selected   bool
}

// KeyFor is the action of a press in ctx; false when the key is not the
// Tasks view's there.
func KeyFor(p calendar.Press, ctx KeyContext, tr Translator) (KeyAction, bool) {
	r := p.Rune
	if r >= 'A' && r <= 'Z' {
		return 0, false
	}
	for _, k := range Keys(tr) {
		if !matches(p, k, r) {
			continue
		}
		if k.Action == KeyTasksView {
			return k.Action, ctx.InCalendar
		}
		if !ctx.InTasks || k.OutsideText && ctx.InText || k.Selection && !ctx.Selected {
			return 0, false
		}
		return k.Action, true
	}
	return 0, false
}

// matches is calendar.Press's rule: on Linux and Windows Shift stands
// for Control; a single key takes no modifier.
func matches(p calendar.Press, k Key, r rune) bool {
	if k.Rune != r || k.Special != p.Special || k.Primary != p.Primary {
		return false
	}
	if p.ShiftModifier {
		return !p.Alt && !p.Control && k.Control == p.Shift
	}
	return !p.Shift && !p.Alt && k.Control == p.Control
}

// KeyHint is one hint of the key bar: "key what".
type KeyHint struct {
	Key, Text string
}

// KeyHints are the key bar's hints.
func KeyHints(tr Translator) []KeyHint {
	var out []KeyHint
	for _, k := range Keys(tr) {
		if k.Hint == "" {
			continue
		}
		out = append(out, KeyHint{Key: KeyLabel(k, tr), Text: k.Hint})
	}
	return out
}
