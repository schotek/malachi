// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"encoding/json"
	"io"
	"os"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/signature"
)

// Signed mail (phase 1 of docs/plans/signatures.md) for the Qt window: the
// GTK client's ui/internal/window/signature.go, signature_details.go and
// preferences_security.go without their widgets. The texts, icons and
// rules are the pure reference ui/internal/signature, used as it is:
//
//   - the badge of a message's header (omsigBadge, synchronous: Badge),
//     which the reading pane, the message window, a conversation card and
//     a board card draw from the verdict message.get or board.get carries;
//   - the Signature Details dialog (open, close, checkRevocation,
//     importKey, confirmKey): its state "signature.details", the dialog's
//     window made on "signature.detailsShow";
//   - Preferences → Security's OpenPGP keys (keysEnter, keysLeave,
//     keyAction, importPasted, importFile): its state "signature.keys".
//
// Confirm Key… and Remove Key… ask first ("signature.question", owner
// "details" or "prefs", answered with answerQuestion). The toasts are the
// main window's ("signature.toast": the dialog's, as GTK's w.Toast) and
// the Preferences window's ("signature.prefsToast").
// notify.signaturesChanged asks message.signature and pgp.keyList again.
// Every string of a certificate or key is plain text in the window.

// The kinds of the events (gohost.cpp routes the prefix to
// signaturebridge.h).
const (
	eventSigDetails        = "signature.details"
	eventSigDetailsShow    = "signature.detailsShow"
	eventSigKeys           = "signature.keys"
	eventSigToast          = "signature.toast"
	eventSigPrefsToast     = "signature.prefsToast"
	eventSigQuestion       = "signature.question"
	eventSigQuestionClosed = "signature.questionClosed"
)

// The owners of a question: the details' window, or Preferences.
const (
	sigOwnerDetails = "details"
	sigOwnerPrefs   = "prefs"
)

// The window's names of the reference's actions (actionID).
const (
	sigActionCheckRevoke  = "checkRevocation"
	sigActionImportKey    = "importKey"
	sigActionConfirmKey   = "confirmKey"
	sigActionUnconfirmKey = "unconfirmKey"
	sigActionRemoveKey    = "removeKey"
)

// A badge's colour (signature.StyleOf) and the glyph of a key found and
// not confirmed (signature.IconGoodSeen's half shield).
const (
	sigSeverityGood    = "good"
	sigSeverityWarning = "warning"
	sigSeverityBad     = "bad"
	sigSeverityNeutral = "neutral"
	sigIconGoodSeen    = "goodSeen"
)

// sigRPCTimeout is the GTK window's rpcTimeout; sigRevocationTimeout
// message.signatureRevocation's (signatureRevocationTimeout, plan §11.1).
const (
	sigRPCTimeout        = 5 * time.Second
	sigRevocationTimeout = 20 * time.Second
)

// SignatureBridge is the signed mail of the window.
type SignatureBridge struct {
	host Host
	loop *Loop
	call board.Caller
	loc  *time.Location
	now  func() time.Time
	// readFile reads a key file (readKeyFile; a test's own).
	readFile func(path string) ([]byte, error)
	stopped  bool

	// details is the open dialog (nil none); keys the Security page while
	// it shows (nil otherwise).
	details    *sigDetails
	detailsOut channel
	keys       *sigKeys
	keysOut    channel

	questions    map[int]sigPending
	nextQuestion int
}

// sigDetails is the open details dialog (signature_details.go
// signatureDialog).
type sigDetails struct {
	id   api.MessageID
	from string
	// details is message.signature's answer, or until then (and when it
	// fails) the summary the badge showed.
	details *api.SignatureDetails
	busy    signature.Action
	problem string
	loading bool
	gen     int
	closed  bool
}

// sigKeys is Preferences → Security while it shows (securityPage).
type sigKeys struct {
	gen    int
	loaded bool
	failed bool
	list   []api.PGPKey
}

// sigPending is a question asked and not answered yet.
type sigPending struct {
	owner  string
	accept func()
}

// NewSignatureBridge is the signed mail over host, its calls through call.
func NewSignatureBridge(host Host, loop *Loop, call board.Caller) *SignatureBridge {
	return &SignatureBridge{host: host, loop: loop, call: call, loc: time.Local, now: time.Now,
		readFile: readKeyFile, questions: map[int]sigPending{}}
}

func (s *SignatureBridge) tr() signature.Translator { return translator{s.host} }

// dateTime formats like the message headers (widget.FormatDateTime).
func (s *SignatureBridge) dateTime(t time.Time) string {
	return boardDates{host: s.host, loc: s.loc}.DateTime(t)
}

// --- the badge -----------------------------------------------------------------

// SignatureBadge is the header's badge (signature.BadgeFor): Shown false
// without a verdict; Severity the colour (signature.StyleOf: good,
// warning, bad, neutral), Icon the glyph (good, goodSeen, warning, bad,
// neutral: IconOf's full and half shield); Text the sentence, ToolTip
// the details' hint. A board card's carries what opens its details too
// (MessageID, From, Summary).
type SignatureBadge struct {
	Shown     bool                  `json:"shown"`
	Text      string                `json:"text"`
	ToolTip   string                `json:"toolTip"`
	Severity  string                `json:"severity"`
	Icon      string                `json:"icon"`
	MessageID string                `json:"messageId,omitempty"`
	From      string                `json:"from,omitempty"`
	Summary   *api.SignatureSummary `json:"summary,omitempty"`
}

// BoardBadge is a board card's badge (board_chat.go).
type BoardBadge = SignatureBadge

// badgeFor is the badge of s (nil: none), in tr's language.
func badgeFor(s *api.SignatureSummary, tr signature.Translator) SignatureBadge {
	b := signature.BadgeFor(s, tr)
	if !b.Visible {
		return SignatureBadge{}
	}
	out := SignatureBadge{Shown: true, Text: b.Text, ToolTip: b.Tooltip, Severity: sigSeverityNeutral}
	switch b.Style {
	case signature.StyleGood:
		out.Severity = sigSeverityGood
	case signature.StyleWarning:
		out.Severity = sigSeverityWarning
	case signature.StyleBad:
		out.Severity = sigSeverityBad
	}
	out.Icon = out.Severity
	if b.Severity == signature.SeverityGoodSeen {
		out.Icon = sigIconGoodSeen
	}
	return out
}

// BadgeOf is the badge of raw, message.get's signature as JSON (empty,
// null or unreadable: none).
func BadgeOf(raw []byte, tr signature.Translator) SignatureBadge {
	sum, ok := summaryOf(raw)
	if !ok {
		return SignatureBadge{}
	}
	return badgeFor(sum, tr)
}

// summaryOf reads a SignatureSummary; false for none.
func summaryOf(raw []byte) (*api.SignatureSummary, bool) {
	if len(raw) == 0 {
		return nil, false
	}
	var sum *api.SignatureSummary
	if err := json.Unmarshal(raw, &sum); err != nil || sum == nil || sum.Kind == "" && sum.Status == "" {
		return nil, false
	}
	return sum, true
}

// PastedOK reports that Import of the import dialog can run for text
// (signature.PastedParams).
func PastedOK(text string) bool {
	_, ok := signature.PastedParams(text)
	return ok
}

// --- actions -------------------------------------------------------------------

// sigOpenArgs are open's arguments: the message, its From address (a
// mismatch's explanation) and the verdict its badge showed.
type sigOpenArgs struct {
	MessageID string          `json:"messageId"`
	From      string          `json:"from"`
	Summary   json.RawMessage `json:"summary"`
}

type sigKeyArgs struct {
	Action      string `json:"action"`
	Fingerprint string `json:"fingerprint"`
}

type sigTextArgs struct {
	Text string `json:"text"`
	Path string `json:"path"`
}

type sigAnswerArgs struct {
	ID     int    `json:"id"`
	Choice string `json:"choice"`
}

// Action runs an action with its arguments' JSON; false when it was none
// or did nothing.
func (s *SignatureBridge) Action(name string, raw []byte) bool {
	if s.stopped {
		return false
	}
	switch name {
	case "open":
		var a sigOpenArgs
		if json.Unmarshal(raw, &a) != nil {
			return false
		}
		return s.open(api.MessageID(a.MessageID), a.From, a.Summary)
	case "close":
		return s.closeDetails()
	case sigActionCheckRevoke:
		return s.checkRevocation()
	case sigActionImportKey:
		return s.importOffered()
	case sigActionConfirmKey:
		return s.askConfirm()
	case "keysEnter":
		s.keysEnter()
		return true
	case "keysLeave":
		s.keysLeave()
		return true
	case "keyAction":
		var a sigKeyArgs
		if json.Unmarshal(raw, &a) != nil {
			return false
		}
		return s.keyAction(a.Action, a.Fingerprint)
	case "importPasted":
		var a sigTextArgs
		if json.Unmarshal(raw, &a) != nil {
			return false
		}
		params, ok := signature.PastedParams(a.Text)
		if !ok || s.keys == nil {
			return false
		}
		s.importKey(params)
		return true
	case "importFile":
		var a sigTextArgs
		if json.Unmarshal(raw, &a) != nil || a.Path == "" || s.keys == nil {
			return false
		}
		s.importFile(a.Path)
		return true
	case "answerQuestion":
		var a sigAnswerArgs
		if json.Unmarshal(raw, &a) != nil {
			return false
		}
		return s.answer(a.ID, a.Choice)
	case "retranslate":
		s.publishDetails()
		s.publishKeys()
		return true
	}
	return false
}

// Notify: notify.signaturesChanged asks the open dialog's details and the
// keys again (signature.go signaturesChanged; the Security page listens
// itself). The cached messages are the readers' (readercontroller.cpp).
func (s *SignatureBridge) Notify(method string, _ json.RawMessage) {
	if s.stopped || method != api.NotifySignaturesChanged {
		return
	}
	s.loadDetails()
	s.loadKeys()
}

// Stop ends it: no answer is taken any more.
func (s *SignatureBridge) Stop() {
	s.stopped = true
	if s.details != nil {
		s.details.closed = true
	}
	s.details, s.keys = nil, nil
	s.questions = map[int]sigPending{}
}

// --- the details dialog ----------------------------------------------------------

// open opens the details of message id over sum (openSignatureDetails):
// nothing without a verdict; a dialog open makes way for it. A sample's
// card (id "") shows only sum: nothing is asked and the buttons do
// nothing.
func (s *SignatureBridge) open(id api.MessageID, from string, raw json.RawMessage) bool {
	sum, ok := summaryOf(raw)
	if !ok {
		return false
	}
	if s.details != nil {
		s.details.closed = true
		s.withdraw(sigOwnerDetails)
	}
	s.details = &sigDetails{id: id, from: from, details: &api.SignatureDetails{SignatureSummary: *sum, MessageID: id}}
	s.publishDetails()
	// After the state: the window draws it as it is made.
	s.loop.Post(func() { s.emit(eventSigDetailsShow, struct{}{}) })
	s.loadDetails()
	return true
}

// closeDetails is the dialog closed: what runs comes to nothing.
func (s *SignatureBridge) closeDetails() bool {
	if s.details == nil {
		return false
	}
	s.details.closed = true
	s.details = nil
	s.withdraw(sigOwnerDetails)
	s.publishDetails()
	return true
}

// loadDetails asks message.signature (again after
// notify.signaturesChanged). A failure or no verdict any more keeps what
// the dialog shows.
func (s *SignatureBridge) loadDetails() {
	d := s.details
	if d == nil || d.closed || d.id == "" {
		return
	}
	d.gen++
	gen := d.gen
	d.loading = true
	s.publishDetails()
	id := d.id
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), sigRPCTimeout)
		defer cancel()
		var res api.MessageSignatureResult
		err := s.call.Call(ctx, api.MethodMessageSignature, api.MessageSignatureParams{MessageID: id}, &res)
		s.loop.Post(func() {
			if s.stopped || d.closed || gen != d.gen {
				return
			}
			d.loading = false
			if err == nil && res.Signature != nil {
				d.details = res.Signature
			}
			s.publishDetails()
		})
	}()
}

// start marks action as running (the buttons wait, the problem line
// goes); false while another runs or for a sample's card.
func (s *SignatureBridge) start(action signature.Action) bool {
	d := s.details
	if d == nil || d.closed || d.busy != signature.ActionNone || d.id == "" {
		return false
	}
	d.busy, d.problem = action, ""
	s.publishDetails()
	return true
}

// checkRevocation is Check Revocation: message.signatureRevocation with
// its 20 s; the answer is the new details, a failure the sentence of its
// class.
func (s *SignatureBridge) checkRevocation() bool {
	d := s.details
	if d == nil || !signature.CanCheckRevocation(d.details) || !s.start(signature.ActionCheckRevocation) {
		return false
	}
	id := d.id
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), sigRevocationTimeout)
		defer cancel()
		var res api.MessageSignatureResult
		err := s.call.Call(ctx, api.MethodMessageSignatureRevocation, api.MessageSignatureRevocationParams{MessageID: id}, &res)
		s.loop.Post(func() {
			if s.stopped || d.closed {
				return
			}
			d.busy = signature.ActionNone
			switch {
			case err != nil:
				d.problem = signature.RevocationFailedText(signature.RevocationFailureOf(err), s.tr())
			case res.Signature != nil:
				d.gen++ // a message.signature in flight is older
				d.loading = false
				d.details = res.Signature
			}
			s.publishDetails()
		})
	}()
	return true
}

// importOffered is Import Key: the key the message offers; the toast says
// what was imported, the details are asked again.
func (s *SignatureBridge) importOffered() bool {
	d := s.details
	if d == nil {
		return false
	}
	params, ok := signature.ImportParams(d.details)
	if !ok || !s.start(signature.ActionImportKey) {
		return false
	}
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), sigRPCTimeout)
		defer cancel()
		var res api.PGPKeyImportResult
		err := s.call.Call(ctx, api.MethodPGPKeyImport, params, &res)
		s.loop.Post(func() {
			if s.stopped || d.closed {
				return
			}
			d.busy = signature.ActionNone
			if err != nil {
				d.problem = signature.ImportFailedText(signature.ImportFailureOf(err), s.tr())
				s.publishDetails()
				return
			}
			s.emit(eventSigToast, textEvent{Text: signature.ImportedText(res, s.tr())})
			s.loadDetails()
		})
	}()
	return true
}

// askConfirm is Confirm Key…: ConfirmKeyQuestion with the fingerprint,
// then pgp.keyVerify {verified: true}.
func (s *SignatureBridge) askConfirm() bool {
	d := s.details
	if d == nil || d.closed || d.busy != signature.ActionNone || d.id == "" {
		return false
	}
	params, ok := signature.ConfirmParams(d.details)
	if !ok {
		return false
	}
	s.ask(sigOwnerDetails, signature.ConfirmKeyQuestion(s.tr()), signature.FormatFingerprint(params.Fingerprint), func() {
		if s.details != d || !s.start(signature.ActionConfirmKey) {
			return
		}
		go func() {
			ctx, cancel := context.WithTimeout(context.Background(), sigRPCTimeout)
			defer cancel()
			err := s.call.Call(ctx, api.MethodPGPKeyVerify, params, nil)
			s.loop.Post(func() {
				if s.stopped || d.closed {
					return
				}
				d.busy = signature.ActionNone
				if err != nil {
					d.problem = signature.KeyVerifyFailedText(true, s.tr())
					s.publishDetails()
					return
				}
				s.emit(eventSigToast, textEvent{Text: signature.KeyConfirmedText(s.tr())})
				s.loadDetails()
			})
		}()
	})
	return true
}

// SigDetailsState is the dialog as the window draws it
// (signature.DetailsFor): Open false once it closed; Title the window's,
// Heading the verdict's with Severity and Icon as the badge's;
// Rows and the Sections' rows are label and plain value (Mono: a
// fingerprint); Buttons in their order (id checkRevocation, importKey,
// confirmKey), Enabled false while one runs; Checking: the revocation
// check runs (its spinner); Problem why the last action failed.
type SigDetailsState struct {
	Open              bool         `json:"open"`
	Title             string       `json:"title"`
	Heading           string       `json:"heading"`
	Severity          string       `json:"severity"`
	Icon              string       `json:"icon"`
	Explanation       string       `json:"explanation"`
	Loading           bool         `json:"loading"`
	Rows              []SigRow     `json:"rows"`
	Notes             []string     `json:"notes"`
	Sections          []SigSection `json:"sections"`
	Caveat            string       `json:"caveat"`
	Buttons           []SigButton  `json:"buttons"`
	Checking          bool         `json:"checking"`
	RevocationCaption string       `json:"revocationCaption"`
	Problem           string       `json:"problem"`
	Close             string       `json:"close"`
}

// SigRow is a row of the details.
type SigRow struct {
	Label string `json:"label"`
	Value string `json:"value"`
	Mono  bool   `json:"mono"`
}

// SigSection is a titled group of rows (the S/MIME chain, the signed
// headers).
type SigSection struct {
	Title string   `json:"title"`
	Rows  []SigRow `json:"rows"`
}

// SigButton is a button of the details or of a key row.
type SigButton struct {
	ID      string `json:"id"`
	Label   string `json:"label"`
	Enabled bool   `json:"enabled"`
}

// actionID is the window's name of a reference action.
func actionID(a signature.Action) string {
	switch a {
	case signature.ActionCheckRevocation:
		return sigActionCheckRevoke
	case signature.ActionImportKey:
		return sigActionImportKey
	case signature.ActionConfirmKey:
		return sigActionConfirmKey
	case signature.ActionUnconfirmKey:
		return sigActionUnconfirmKey
	case signature.ActionRemoveKey:
		return sigActionRemoveKey
	}
	return ""
}

func sigRows(rows []signature.Row) []SigRow {
	out := make([]SigRow, 0, len(rows))
	for _, r := range rows {
		out = append(out, SigRow{Label: r.Label, Value: r.Value, Mono: r.Monospace})
	}
	return out
}

// DetailsState is the open dialog's state ({open: false} none).
func (s *SignatureBridge) DetailsState() SigDetailsState {
	tr := s.tr()
	out := SigDetailsState{Rows: []SigRow{}, Notes: []string{}, Sections: []SigSection{}, Buttons: []SigButton{},
		Title: signature.DialogTitle(tr), Close: signature.CloseLabel(tr)}
	d := s.details
	if d == nil || d.closed {
		return out
	}
	m := signature.DetailsFor(d.details, d.from, d.busy, s.dateTime, tr)
	badge := badgeFor(&d.details.SignatureSummary, tr)
	out.Open = true
	out.Heading, out.Explanation = m.Title, m.Explanation
	out.Severity, out.Icon = badge.Severity, badge.Icon
	out.Loading = d.loading
	out.Rows = sigRows(m.Rows)
	if m.Notes != nil {
		out.Notes = m.Notes
	}
	for _, sec := range m.Sections {
		out.Sections = append(out.Sections, SigSection{Title: sec.Title, Rows: sigRows(sec.Rows)})
	}
	out.Caveat = m.Caveat
	for _, b := range m.Buttons {
		out.Buttons = append(out.Buttons, SigButton{ID: actionID(b.Action), Label: b.Label,
			Enabled: b.Enabled && d.busy == signature.ActionNone})
	}
	out.Checking = d.busy == signature.ActionCheckRevocation
	out.RevocationCaption = m.RevocationCaption
	out.Problem = d.problem
	return out
}

func (s *SignatureBridge) publishDetails() {
	s.schedule(&s.detailsOut, eventSigDetails, func() any { return s.DetailsState() })
}

// --- Preferences → Security --------------------------------------------------------

// keysEnter is the page shown (bindSecurity): the keys listed.
func (s *SignatureBridge) keysEnter() {
	if s.keys == nil {
		s.keys = &sigKeys{}
	}
	s.publishKeys()
	s.loadKeys()
}

// keysLeave is the window closed: its questions go, late answers come to
// nothing.
func (s *SignatureBridge) keysLeave() {
	if s.keys == nil {
		return
	}
	s.keys = nil
	s.withdraw(sigOwnerPrefs)
	s.publishKeys()
}

// loadKeys asks pgp.keyList; only the last answer counts.
func (s *SignatureBridge) loadKeys() {
	k := s.keys
	if k == nil {
		return
	}
	k.gen++
	gen := k.gen
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), sigRPCTimeout)
		defer cancel()
		var res api.PGPKeyListResult
		err := s.call.Call(ctx, api.MethodPGPKeyList, api.PGPKeyListParams{}, &res)
		s.loop.Post(func() {
			if s.stopped || s.keys != k || gen != k.gen {
				return
			}
			k.loaded, k.failed = true, err != nil
			k.list = nil
			if err == nil {
				k.list = res.Keys
			}
			s.publishKeys()
		})
	}()
}

// keyRows are the rows of the stored keys (signature.KeyRows).
func (s *SignatureBridge) keyRows() []signature.KeyRow {
	if s.keys == nil || s.keys.failed {
		return nil
	}
	return signature.KeyRows(s.keys.list, s.now(), s.dateTime, s.tr())
}

// keyAction is a key row's action (securityPage.act): Confirm Key… and
// Remove Key… ask first. Only an action the row offers runs.
func (s *SignatureBridge) keyAction(action, fingerprint string) bool {
	if s.keys == nil || fingerprint == "" {
		return false
	}
	offered := false
	for _, r := range s.keyRows() {
		if r.Fingerprint != fingerprint {
			continue
		}
		for _, b := range r.Actions {
			if actionID(b.Action) == action && b.Enabled {
				offered = true
			}
		}
	}
	if !offered {
		return false
	}
	tr := s.tr()
	switch action {
	case sigActionConfirmKey:
		s.ask(sigOwnerPrefs, signature.ConfirmKeyQuestion(tr), signature.FormatFingerprint(fingerprint), func() {
			s.keyCall(signature.ActionConfirmKey, api.MethodPGPKeyVerify,
				api.PGPKeyVerifyParams{Fingerprint: fingerprint, Verified: true}, signature.KeyConfirmedText(tr))
		})
	case sigActionUnconfirmKey:
		s.keyCall(signature.ActionUnconfirmKey, api.MethodPGPKeyVerify,
			api.PGPKeyVerifyParams{Fingerprint: fingerprint, Verified: false}, signature.ConfirmationRemovedText(tr))
	case sigActionRemoveKey:
		s.ask(sigOwnerPrefs, signature.RemoveKeyQuestion(tr), "", func() {
			s.keyCall(signature.ActionRemoveKey, api.MethodPGPKeyRemove,
				api.PGPKeyRemoveParams{Fingerprint: fingerprint}, signature.KeyRemovedText(tr))
		})
	default:
		return false
	}
	return true
}

// keyFailedText is the sentence of a failed pgp.keyVerify or pgp.keyRemove
// (signature_details.go keyActionFailedText).
func keyFailedText(a signature.Action, tr signature.Translator) string {
	switch a {
	case signature.ActionUnconfirmKey:
		return signature.KeyVerifyFailedText(false, tr)
	case signature.ActionRemoveKey:
		return signature.KeyRemoveFailedText(tr)
	}
	return signature.KeyVerifyFailedText(true, tr)
}

// keyCall runs one key method; done is the toast after it. The list is
// asked again either way.
func (s *SignatureBridge) keyCall(action signature.Action, method string, params any, done string) {
	k := s.keys
	if k == nil {
		return
	}
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), sigRPCTimeout)
		defer cancel()
		err := s.call.Call(ctx, method, params, nil)
		s.loop.Post(func() {
			if s.stopped || s.keys != k {
				return
			}
			text := done
			if err != nil {
				text = keyFailedText(action, s.tr())
			}
			s.emit(eventSigPrefsToast, textEvent{Text: text})
			s.loadKeys()
		})
	}()
}

// importFile imports a key file (chooseFile): at most
// api.MaxPGPKeyBytes + 1 bytes are read, more is tooLarge without asking
// the daemon.
func (s *SignatureBridge) importFile(path string) {
	k := s.keys
	read := s.readFile
	go func() {
		data, err := read(path)
		s.loop.Post(func() {
			if s.stopped || s.keys != k {
				return
			}
			tr := s.tr()
			switch {
			case err != nil:
				s.emit(eventSigPrefsToast, textEvent{Text: signature.ImportFailedText("", tr)})
			case len(data) > api.MaxPGPKeyBytes:
				s.emit(eventSigPrefsToast, textEvent{Text: signature.ImportFailedText(api.PGPImportTooLarge, tr)})
			default:
				params, ok := signature.FileParams(data)
				if !ok {
					s.emit(eventSigPrefsToast, textEvent{Text: signature.ImportFailedText(api.PGPImportNoKey, tr)})
					return
				}
				s.importKey(params)
			}
		})
	}()
}

// readKeyFile reads at most api.MaxPGPKeyBytes + 1 bytes of path.
func readKeyFile(path string) ([]byte, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	return io.ReadAll(io.LimitReader(f, api.MaxPGPKeyBytes+1))
}

// importKey runs pgp.keyImport: the toast says what was imported or why
// not; the list is asked again.
func (s *SignatureBridge) importKey(params api.PGPKeyImportParams) {
	k := s.keys
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), sigRPCTimeout)
		defer cancel()
		var res api.PGPKeyImportResult
		err := s.call.Call(ctx, api.MethodPGPKeyImport, params, &res)
		s.loop.Post(func() {
			if s.stopped || s.keys != k {
				return
			}
			tr := s.tr()
			if err != nil {
				s.emit(eventSigPrefsToast, textEvent{Text: signature.ImportFailedText(signature.ImportFailureOf(err), tr)})
			} else {
				s.emit(eventSigPrefsToast, textEvent{Text: signature.ImportedText(res, tr)})
			}
			s.loadKeys()
		})
	}()
}

// SigKeysState is Preferences → Security's group of keys: Shown while the
// page is entered; Status the line in place of the keys once
// pgp.keyList answered (No OpenPGP Keys, Could not load the keys; ""
// with keys or while it loads); Rows the keys; Import the texts of the
// import dialog (its placeholder the armour's first line).
type SigKeysState struct {
	Shown       bool         `json:"shown"`
	Group       string       `json:"group"`
	Description string       `json:"description"`
	ImportLabel string       `json:"importLabel"`
	Status      string       `json:"status"`
	Rows        []SigKeyRow  `json:"rows"`
	Import      SigImportBox `json:"import"`
}

// SigKeyRow is a key (signature.KeyRow): Title, the formatted fingerprint
// (Subtitle, monospace) and Origin; the trust pill (Verified: green) and
// the state pill (red, "" none); Actions its menu in order.
type SigKeyRow struct {
	Fingerprint string      `json:"fingerprint"`
	Title       string      `json:"title"`
	Subtitle    string      `json:"subtitle"`
	Origin      string      `json:"origin"`
	Trust       string      `json:"trust"`
	Verified    bool        `json:"verified"`
	State       string      `json:"state"`
	Actions     []SigButton `json:"actions"`
}

// SigImportBox are the texts of the Import OpenPGP Key dialog.
type SigImportBox struct {
	Title       string `json:"title"`
	Body        string `json:"body"`
	Placeholder string `json:"placeholder"`
	ChooseFile  string `json:"chooseFile"`
	FileFilter  string `json:"fileFilter"`
	Cancel      string `json:"cancel"`
	Import      string `json:"import"`
}

// KeysState is the page's state.
func (s *SignatureBridge) KeysState() SigKeysState {
	tr := s.tr()
	t := signature.SecurityPageTexts(tr)
	it := signature.ImportDialogTexts(tr)
	out := SigKeysState{Group: t.Group, Description: t.Description, ImportLabel: t.Import, Rows: []SigKeyRow{},
		Import: SigImportBox{Title: it.Title, Body: it.Body, Placeholder: signature.ArmorPlaceholder,
			ChooseFile: it.ChooseFile, FileFilter: it.FileFilter, Cancel: it.Cancel, Import: it.Import}}
	k := s.keys
	if k == nil {
		return out
	}
	out.Shown = true
	switch {
	case !k.loaded:
	case k.failed:
		out.Status = t.LoadFailed
	case len(k.list) == 0:
		out.Status = t.Empty
	}
	for _, r := range s.keyRows() {
		row := SigKeyRow{Fingerprint: r.Fingerprint, Title: r.Title, Subtitle: r.Subtitle, Origin: r.Origin,
			Trust: r.TrustPill, Verified: r.Verified, State: r.StatePill, Actions: []SigButton{}}
		for _, b := range r.Actions {
			row.Actions = append(row.Actions, SigButton{ID: actionID(b.Action), Label: b.Label, Enabled: b.Enabled})
		}
		out.Rows = append(out.Rows, row)
	}
	return out
}

func (s *SignatureBridge) publishKeys() {
	s.schedule(&s.keysOut, eventSigKeys, func() any { return s.KeysState() })
}

// --- questions -----------------------------------------------------------------

// sigQuestionEvent is a question in the Calendar's shape (questions.go)
// with the fingerprint shown under its body in a monospace face ("" none).
type sigQuestionEvent struct {
	questionEvent
	Fingerprint string `json:"fingerprint,omitempty"`
}

// ask asks q over owner's window (askSignatureQuestion): Cancel is the
// default and Escape's answer, Accept destructive when q says so; accept
// runs only when the user accepts.
func (s *SignatureBridge) ask(owner string, q signature.Question, fingerprint string, accept func()) {
	s.nextQuestion++
	id := s.nextQuestion
	style := styleSuggested
	if q.Destructive {
		style = styleDestructive
	}
	ev := sigQuestionEvent{questionEvent: questionEvent{ID: id, Owner: owner, Heading: q.Heading, Body: q.Body,
		Confirm: q.Accept, Cancel: q.Cancel, Default: choiceCancel,
		Choices: []questionChoice{{ID: choiceCancel, Title: q.Cancel, Style: styleDefault}, {ID: choiceConfirm, Title: q.Accept, Style: style}}},
		Fingerprint: fingerprint}
	s.questions[id] = sigPending{owner: owner, accept: accept}
	s.emit(eventSigQuestion, ev)
}

// answer is the answer to question id; one answered or withdrawn does
// nothing.
func (s *SignatureBridge) answer(id int, choice string) bool {
	p, ok := s.questions[id]
	if !ok {
		return false
	}
	delete(s.questions, id)
	if choice == choiceConfirm && p.accept != nil {
		p.accept()
	}
	return true
}

// withdraw takes back owner's questions not answered.
func (s *SignatureBridge) withdraw(owner string) {
	for id, p := range s.questions {
		if p.owner == owner {
			delete(s.questions, id)
			s.emit(eventSigQuestionClosed, questionClosedEvent{ID: id})
		}
	}
}

// --- publishing ------------------------------------------------------------------

// schedule publishes ch's state as kind in the next drain, once for every
// change before it, only when it differs (Bridge.schedule).
func (s *SignatureBridge) schedule(ch *channel, kind string, state func() any) {
	if ch.queued || s.stopped {
		return
	}
	ch.queued = true
	s.loop.Post(func() {
		ch.queued = false
		if s.stopped {
			return
		}
		raw, err := json.Marshal(state())
		if err == nil && string(raw) != string(ch.last) {
			ch.last = raw
			s.host.Emit(kind, raw)
		}
	})
}

func (s *SignatureBridge) emit(kind string, payload any) {
	if s.stopped {
		return
	}
	raw, err := json.Marshal(payload)
	if err == nil {
		s.host.Emit(kind, raw)
	}
}
