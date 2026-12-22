// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package pendingdraft

import (
	"fmt"
	"strings"
	"unicode"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/jira"
)

// The drafts an assistant left for the user (draft.list with assistant,
// docs/api.md §4.5: saved by the MCP bridge, not opened since) are a hint
// at the end of the main window's status bar, in every mode: one names
// its subject and a click opens it in the compose window, several are
// counted and a click shows the Drafts folder of the newest one's
// account. The daemon takes a draft off the list when it is opened,
// edited, sent or deleted, and notify.draftsChanged says when to ask
// again.

// Translator is the catalogue (i18n.Tr in the GTK client).
type Translator = jira.Translator

// WaitingSubjectRunes caps the subject the hint names.
const WaitingSubjectRunes = 60

// WaitingText is the hint for the drafts (newest first, as the daemon
// lists them); "" when there are none.
func WaitingText(drafts []api.Draft, tr Translator) string {
	switch n := len(drafts); n {
	case 0:
		return ""
	case 1:
		if subject := waitingSubject(drafts[0].Subject); subject != "" {
			// TRANSLATORS: at the end of the status bar: an assistant (an AI
			// agent) wrote a draft that the user has not opened yet; %s is
			// its subject.
			return fmt.Sprintf(tr.T("A draft from the assistant is waiting: %s"), subject)
		}
		// TRANSLATORS: at the end of the status bar: an assistant (an AI
		// agent) wrote a draft, one without a subject, that the user has
		// not opened yet.
		return tr.T("A draft from the assistant is waiting")
	default:
		// TRANSLATORS: at the end of the status bar: how many drafts an
		// assistant (an AI agent) wrote that the user has not opened yet;
		// always two or more.
		return fmt.Sprintf(tr.N("%d draft from the assistant is waiting", "%d drafts from the assistant are waiting", n), n)
	}
}

// WaitingTooltip says what a click on the hint does.
func WaitingTooltip(drafts []api.Draft, tr Translator) string {
	if len(drafts) == 1 {
		return tr.T("Open Draft")
	}
	// TRANSLATORS: tooltip of the status bar's hint that several drafts
	// wait: a click shows the Drafts folder.
	return tr.T("Show the Drafts Folder")
}

// WaitingOpens is what a click on the hint does: open is the one draft to
// open in the compose window; otherwise the Drafts folder of account is
// shown (the newest draft's). ok is false when there are none.
func WaitingOpens(drafts []api.Draft) (open api.Draft, account api.AccountID, single, ok bool) {
	switch len(drafts) {
	case 0:
		return api.Draft{}, "", false, false
	case 1:
		return drafts[0], drafts[0].AccountID, true, true
	}
	return api.Draft{}, drafts[0].AccountID, false, true
}

// waitingSubject is a draft's subject for the hint: one line without
// control and direction characters, at most WaitingSubjectRunes runes
// (an ellipsis says that it was cut).
func waitingSubject(subject string) string {
	var b strings.Builder
	n, space := 0, false
	for _, r := range subject {
		switch {
		case unicode.IsSpace(r):
			space = b.Len() > 0
			continue
		case unicode.IsControl(r), unicode.Is(unicode.Bidi_Control, r), unicode.Is(unicode.Cf, r):
			continue
		}
		if n >= WaitingSubjectRunes {
			return strings.TrimRight(b.String(), " ") + "…"
		}
		if space {
			b.WriteByte(' ')
			n++
			space = false
		}
		b.WriteRune(r)
		n++
	}
	return b.String()
}
