// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/bulkmail"
	"github.com/schotek/malachi/ui/internal/toolbar"
)

// Bulk mail for the Qt window: the GTK client's
// ui/internal/window/bulk.go without its widgets. The strip above a
// newsletter, mailing-list or automated message, the confirmation before
// anything happens, what message.unsubscribe's answer leads to (the offer
// as remembered, the queued toast, the dialog after an unverified
// request, the page to open) and the action of the error toast are the
// pure reference ui/internal/bulkmail, used as it is. Every function here
// is synchronous on the main thread (the translate and strftime
// callbacks): the application (app/bulkbridge.cpp) calls the daemon
// itself through its own client, with bulk.go's unsubscribeTimeout (30 s:
// the daemon may verify the message and talk to the sender's server
// first), and asks these for every text and decision.
//
// What they read is a message's view as the application writes it:
// {"role": the api.FolderRole of the folder it is shown from, "busy": a
// request of it is on its way, "message": {"bulk": api.BulkInfo,
// "unsubscribe": api.UnsubscribeOffer} as message.get (or the summary)
// sent them}. Every string of a message is plain text in the window.

// The kinds of a strip (bulkmail.StripKind), which pick its icon.
const (
	bulkKindNewsletter   = "newsletter"
	bulkKindList         = "list"
	bulkKindAutomated    = "automated"
	bulkKindJunk         = "junk"
	bulkKindUnsubscribed = "unsubscribed"
)

// bulkView is what the window shows a strip for.
type bulkView struct {
	Role    api.FolderRole `json:"role"`
	Busy    bool           `json:"busy"`
	Message *api.Message   `json:"message"`
}

// BulkStrip is the bar above a message (bulkmail.Strip): Shown false for
// personal mail; Kind newsletter, list, automated, junk or unsubscribed;
// Text plain text; Action the button's label without its mnemonic ("" no
// button); Warning the warning's style; Busy a request is on its way and
// the button waits for it.
type BulkStrip struct {
	Shown   bool   `json:"shown"`
	Kind    string `json:"kind"`
	Text    string `json:"text"`
	Action  string `json:"action"`
	Warning bool   `json:"warning"`
	Busy    bool   `json:"busy"`
}

// BulkQuestion is a dialog of bulk mail in the shape the window's
// questions take (CalendarQuestion.qml): Confirm is the suggested and
// default answer, with its mnemonic ("" for a dialog that only informs,
// whose single button is Cancel, then bulkmail.Close); Page says that
// Confirm opens the sender's page, OpenURL (empty when the page may not
// be opened: bulkmail.OpenableURL) instead of calling the daemon; Mailto
// that it asks message.unsubscribe again with method mailto.
type BulkQuestion struct {
	Shown   bool   `json:"shown"`
	Heading string `json:"heading"`
	Body    string `json:"body"`
	Confirm string `json:"confirm"`
	Cancel  string `json:"cancel"`
	Page    bool   `json:"page"`
	OpenURL string `json:"openUrl"`
	Mailto  bool   `json:"mailto"`
}

// BulkOutcome is what an answer of message.unsubscribe leads to
// (callUnsubscribe): Offer the message's offer as it is now (with the time
// of unsubscribing for unsubscribed and queued; nil for a message without
// one), Toast the queued toast, Unverified the dialog after an unverified
// request, OpenURL a page to open (openUrl, only for a confirmed web-page
// offer; empty when it may not be opened).
type BulkOutcome struct {
	Offer      *api.UnsubscribeOffer `json:"offer"`
	Toast      string                `json:"toast"`
	Unverified *BulkQuestion         `json:"unverified,omitempty"`
	OpenURL    string                `json:"openUrl"`
}

// bulkViewOf reads a view; a missing or unreadable message is none.
func bulkViewOf(raw []byte) bulkView {
	var v bulkView
	if len(raw) == 0 || json.Unmarshal(raw, &v) != nil {
		return bulkView{}
	}
	return v
}

// bulkKind is the name of a strip's kind.
func bulkKind(k bulkmail.StripKind) string {
	switch k {
	case bulkmail.StripNewsletter:
		return bulkKindNewsletter
	case bulkmail.StripList:
		return bulkKindList
	case bulkmail.StripAutomated:
		return bulkKindAutomated
	case bulkmail.StripJunk:
		return bulkKindJunk
	case bulkmail.StripUnsubscribed:
		return bulkKindUnsubscribed
	}
	return ""
}

// bulkStrip is bulkmail.StripFor of v with the dates of the message
// headers (widget.FormatDateTime).
func bulkStrip(v bulkView, h Host) bulkmail.Strip {
	dates := boardDates{host: h, loc: time.Local}
	return bulkmail.StripFor(v.Message, v.Role, dates.DateTime, translator{h})
}

// BulkStripOf is the strip of the view raw.
func BulkStripOf(raw []byte, h Host) BulkStrip {
	v := bulkViewOf(raw)
	st := bulkStrip(v, h)
	if !st.Visible() {
		return BulkStrip{}
	}
	return BulkStrip{Shown: true, Kind: bulkKind(st.Kind), Text: st.Text,
		Action: toolbar.StripMnemonic(st.Action), Warning: st.Warning, Busy: v.Busy && st.Action != ""}
}

// BulkConfirmOf is the confirmation of the strip's button of the view raw
// (unsubscribe): none while a request is on its way, for a message
// without an offer or one already unsubscribed, and for a strip without
// the button (bulk mail in the junk folder).
func BulkConfirmOf(raw []byte, h Host) BulkQuestion {
	v := bulkViewOf(raw)
	m := v.Message
	if v.Busy || m == nil || m.Unsubscribe == nil || m.Unsubscribe.UnsubscribedAt != nil || bulkStrip(v, h).Action == "" {
		return BulkQuestion{}
	}
	tr := translator{h}
	conf, ok := bulkmail.Confirm(m, tr)
	if !ok {
		return BulkQuestion{}
	}
	q := BulkQuestion{Shown: true, Heading: conf.Heading, Body: conf.Body, Confirm: conf.Confirm, Cancel: tr.T("_Cancel")}
	if m.Unsubscribe.Method == api.UnsubscribeURL {
		q.Page = true
		q.OpenURL, _ = bulkmail.OpenableURL(m.Unsubscribe.URL)
	}
	return q
}

// BulkOutcomeOf is what message.unsubscribe's answer result means for the
// message of the view raw.
func BulkOutcomeOf(raw, result []byte, h Host) BulkOutcome {
	v := bulkViewOf(raw)
	var res api.MessageUnsubscribeResult
	if len(result) > 0 {
		_ = json.Unmarshal(result, &res)
	}
	tr := translator{h}
	var out BulkOutcome
	if v.Message != nil {
		out.Offer = bulkmail.Applied(v.Message.Unsubscribe, res)
	}
	switch res.Outcome {
	case api.UnsubscribeQueued:
		out.Toast = bulkmail.Queued(tr)
	case api.UnsubscribeUnverified:
		conf := bulkmail.Unverified(v.Message, res, tr)
		q := &BulkQuestion{Shown: true, Heading: conf.Heading, Body: conf.Body, Confirm: conf.Confirm}
		if conf.Confirm != "" {
			q.Cancel = tr.T("_Cancel")
			q.Mailto = true
		} else {
			q.Cancel = bulkmail.Close(tr)
		}
		out.Unverified = q
	case api.UnsubscribeOpenURL:
		out.OpenURL, _ = bulkmail.OpenableURL(res.URL)
	}
	return out
}

// BulkErrorWhat is the action of the error toast (bulkmail.ErrorWhat), in
// the progressive form reading::rpcErrorText takes; it says
// bulkmail.Refused for error 1505 by itself.
func BulkErrorWhat(h Host) string { return bulkmail.ErrorWhat(translator{h}) }
