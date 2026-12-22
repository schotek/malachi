// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Package main is the Go archive of the Qt application, built with
// -buildmode=c-archive into libomarchygo.a and libomarchygo.h: the
// Calendar (bridge.go) and the Board (board.go) of the GTK client in one Go
// runtime, since a process holds only one. The application
// (omarchy/src/app/gohost.cpp) installs its callbacks (bridge.h), then
// calls the functions exported here: the shared ones (omgo*) serve both,
// the Calendar's are omcal*, the Board's omboard*. This file is the only
// one with cgo, the rest is plain Go with tests.
package main

/*
#include <stdlib.h>
#include "bridge.h"
*/
import "C"

import (
	"encoding/json"
	"time"
	"unsafe"

	"github.com/schotek/malachi/ui/internal/calendar"
)

// The Go runtime is the process's: one loop, one caller and one host for
// both bridges (dispatch.go), each made again by its init (a test makes
// several in turn).
var (
	host   = cHost{}
	loop   = NewLoop(host.Wake)
	caller = NewCaller(host)
)

func main() {}

// sharedAI is the provider choice of the process (ai_provider.go), made on
// first use over the shared caller (a stopped one is made anew): the
// Board's assistant and the Assistant run on the same provider.
func sharedAI() *aiProviders {
	if aiShared == nil || aiShared.stopped {
		aiShared = newAIProviders(host, loop, caller, nil)
	}
	return aiShared
}

// --- shared: the loop, the daemon, the settings, the end ---------------------

// omgoDrain runs what the loop holds; the application calls it on the
// main thread after wake.
//
//export omgoDrain
func omgoDrain() { loop.Drain() }

// omgoReply answers call id: the result's JSON, or (failure not NULL nor
// empty) the failure's: {"kind": "notConnected"|"disconnected"|"timeout"|
// "daemon"|"protocol", "error": {code, message, data}}.
//
//export omgoReply
func omgoReply(id C.int64_t, result *C.char, failure *C.char) {
	caller.Reply(int64(id), cBytes(result), cBytes(failure))
}

// omgoNotify is a notification of the daemon with its params' JSON; each
// bridge takes the ones that are its own.
//
//export omgoNotify
func omgoNotify(method *C.char, params *C.char) {
	notifyAll(C.GoString(method), json.RawMessage(cBytes(params)))
}

// omgoAccountsChanged is notify.accountsChanged.
//
//export omgoAccountsChanged
func omgoAccountsChanged() {
	accountsChangedAll()
}

// omgoConnection is the daemon connection coming (not 0) or going.
//
//export omgoConnection
func omgoConnection(connected C.int) {
	connectionAll(connected != 0)
}

// omgoSettingsChanged: the key of the settings (the gschema's name)
// changed elsewhere; each bridge takes the keys it reads.
//
//export omgoSettingsChanged
func omgoSettingsChanged(key *C.char) {
	settingsChangedAll(C.GoString(key))
}

// omgoShutdown stops both bridges and fails the calls still waiting; the
// application uninstalls its callbacks after it.
//
//export omgoShutdown
func omgoShutdown() {
	stopAll()
	caller.Close()
}

// --- the Calendar --------------------------------------------------------------

// omcalInit makes the calendar's bridge: the sample calendar when samples
// is not 0, else the daemon's through the call callback; firstDay is the
// locale's first day of the week (0 Sunday … 6 Saturday). A calendar made
// before is stopped first. The callbacks are installed before.
//
//export omcalInit
func omcalInit(samples C.int, firstDay C.int) {
	if bridge != nil {
		bridge.Stop()
	}
	caller.Open()
	bridge = NewBridge(host, loop, caller, samples != 0, time.Weekday((int(firstDay)%7+7)%7))
	if assistantBridge != nil {
		// The panel's calendar parts follow the new Calendar.
		assistantBridge.calendarChanged()
	}
	if boardBridge != nil {
		// The Board's Add to Tasks… needs the Calendar's task editor.
		boardBridge.changed()
	}
}

// omcalStop stops the calendar alone (its application object goes while
// the Board stays): its calls still waiting are answered to nobody, the
// caller stays open for the Board.
//
//export omcalStop
func omcalStop() {
	if bridge != nil {
		bridge.Stop()
		bridge = nil
	}
	if assistantBridge != nil {
		assistantBridge.calendarChanged()
	}
	if boardBridge != nil {
		boardBridge.changed()
	}
}

// omcalAction runs an action (actions.go) with its arguments' JSON; 1
// when it was one.
//
//export omcalAction
func omcalAction(name *C.char, args *C.char) C.int {
	if bridge == nil || !bridge.Action(C.GoString(name), cBytes(args)) {
		return 0
	}
	return 1
}

// omcalListInvitation is what a row of the message list shows of an
// invitation (listinvitation.go ListInvitation): summary is the JSON of
// api.InvitationSummary (NULL, empty or null: none), snippet the row's own
// preview (NULL: ""). The answer is ListLook's JSON, {"pill", "title",
// "strike", "preview"}, allocated with malloc (the application frees it).
// Synchronous on the main thread, with the translate and strftime
// callbacks and the local zone: it needs neither omcalInit nor the loop
// (without callbacks the texts are English, the dates the C locale's).
//
//export omcalListInvitation
func omcalListInvitation(summary *C.char, snippet *C.char) *C.char {
	env := calendar.Env{Tr: translator{host}, Format: host.Strftime, Loc: time.Local}
	out, _ := json.Marshal(ListInvitation(cBytes(summary), string(cBytes(snippet)), env))
	return C.CString(string(out))
}

// omcalInvitationNotification is how the desktop notification of a new
// message reads when the message carries an invitation or a cancellation
// (alerts.go InvitationNoteOf, the GTK window's withInvitation): summary
// is the JSON of api.InvitationSummary (NULL, empty or null: none). The
// answer is InvitationNote's JSON, {"retitled", "title", "body",
// "actions": [{"id", "label"}]}, allocated with malloc (the application
// frees it). Synchronous on the main thread like omcalListInvitation: it
// needs neither omcalInit nor the loop.
//
//export omcalInvitationNotification
func omcalInvitationNotification(summary *C.char) *C.char {
	env := calendar.Env{Tr: translator{host}, Format: host.Strftime, Loc: time.Local}
	out, _ := json.Marshal(InvitationNoteOf(cBytes(summary), env))
	return C.CString(string(out))
}

// --- the Board -----------------------------------------------------------------

// omboardInit makes the board's bridge: the invented sample board when
// samples is not 0 (MALACHI_BOARD_SAMPLES of the GTK client), else the
// daemon's through the call callback. Nothing of the board runs before its
// first enter. A board made before is stopped first.
//
//export omboardInit
func omboardInit(samples C.int) {
	if boardBridge != nil {
		boardBridge.Stop()
	}
	caller.Open()
	boardBridge = NewBoardBridge(host, loop, caller, samples != 0)
}

// omboardStop stops the board alone (its application object goes while
// the Calendar stays).
//
//export omboardStop
func omboardStop() {
	if boardBridge != nil {
		boardBridge.Stop()
		boardBridge = nil
	}
}

// omboardAction runs a board action (board_actions.go) with its
// arguments' JSON; 1 when it was one.
//
//export omboardAction
func omboardAction(name *C.char, args *C.char) C.int {
	if boardBridge == nil || !boardBridge.Action(C.GoString(name), cBytes(args)) {
		return 0
	}
	return 1
}

// omboardAssistant attaches the user's assistant to the board
// (board_assistant.go AttachAssistant) with config's JSON
// (BoardAssistantConfig: bridge, the malachi-mcp executable; language);
// 1 when it was attached. Only the application calls it, in a real run:
// before it nothing of the board looks for or starts an assistant.
//
//export omboardAssistant
func omboardAssistant(config *C.char) C.int {
	var cfg BoardAssistantConfig
	if raw := cBytes(config); len(raw) > 0 && json.Unmarshal(raw, &cfg) != nil {
		return 0
	}
	if boardBridge != nil && !boardBridge.samples {
		cfg.AI = sharedAI()
	}
	if boardBridge == nil || !boardBridge.AttachAssistant(cfg) {
		return 0
	}
	return 1
}

// --- the Assistant menu ----------------------------------------------------------

// omassistantInit makes the Assistant menu's bridge (assistant.go); samples
// not 0: the samples, where it never shows. An Assistant made before is
// stopped first.
//
//export omassistantInit
func omassistantInit(samples C.int) {
	if assistantBridge != nil {
		assistantBridge.Stop()
	}
	assistantBridge = NewAssistantBridge(host, loop, samples != 0)
}

// omassistantStop stops the Assistant alone.
//
//export omassistantStop
func omassistantStop() {
	if assistantBridge != nil {
		assistantBridge.Stop()
		assistantBridge = nil
	}
}

// omassistantAttach attaches the bridge and the desktop to the Assistant
// (AttachAssistant) with config's JSON (AssistantConfig: bridge, the
// malachi-mcp executable; socket, the daemon's; language; chatgpt, ChatGPT's
// connection made, MailApp's real run only); 1 when it was
// attached. Only the application calls it, in a real run: before it
// nothing of the Assistant is looked up or run. The panel of In App
// reaches the daemon through the call callback, and shares the Board's
// Locator and profile when the Board has them (attached before).
//
//export omassistantAttach
func omassistantAttach(config *C.char) C.int {
	var cfg AssistantConfig
	if raw := cBytes(config); len(raw) > 0 && json.Unmarshal(raw, &cfg) != nil {
		return 0
	}
	if caller != nil {
		caller.Open()
		cfg.Caller = caller
	}
	if assistantBridge != nil && !assistantBridge.samples {
		// What fails (a proposal's Add, a turn) is told on stderr, as the
		// GTK client's log: errors, states and costs, never the chat.
		if cfg.Log == nil {
			cfg.Log = appLog
		}
		cfg.AI = sharedAI()
		// ChatGPT's connection: a real run alone asks for it (the
		// keyring, the browser, Codex); the C++ tests never do.
		if cfg.EnableChatGPT {
			if deps, ok := realChatGPTDeps(host, loop, cfg.Bridge, cfg.Socket); ok {
				cfg.ChatGPT = &deps
			}
		}
	}
	if b := boardBridge; b != nil && !b.stopped {
		if b.assistant != nil {
			cfg.Locator = b.assistant.locator
		}
		if b.profile != nil {
			cfg.Profile = b.profile
			cfg.WatchProfile = b.watchProfile
		}
	}
	if assistantBridge == nil || !assistantBridge.AttachAssistant(cfg) {
		return 0
	}
	return 1
}

// omassistantAttachSamples attaches the sample assistant over the samples
// (assistant_samples.go AttachSampleAssistant) with config's JSON
// ({"language"}); 1 when it was attached. Only main.cpp's run over the
// samples calls it (MailApp::Options::assistantSamples), never a test that
// did not ask.
//
//export omassistantAttachSamples
func omassistantAttachSamples(config *C.char) C.int {
	var cfg struct {
		Language string `json:"language"`
	}
	if raw := cBytes(config); len(raw) > 0 && json.Unmarshal(raw, &cfg) != nil {
		return 0
	}
	if assistantBridge == nil || !assistantBridge.AttachSampleAssistant(cfg.Language) {
		return 0
	}
	return 1
}

// omassistantAction runs an action of the Assistant (assistant.go Action)
// with its arguments' JSON; 1 when it was taken.
//
//export omassistantAction
func omassistantAction(name *C.char, args *C.char) C.int {
	if assistantBridge == nil || !assistantBridge.Action(C.GoString(name), cBytes(args)) {
		return 0
	}
	return 1
}

// omassistantMenu is the ✦ menu for args' JSON (MenuArgs): AssistantMenu's
// JSON, {"title", "items": [{"id", "label", "enabled", "section",
// "depth"}]}, allocated with malloc (the application frees it). Synchronous
// on the main thread: the menu opens at once with what is known.
//
//export omassistantMenu
func omassistantMenu(args *C.char) *C.char {
	var a MenuArgs
	menu := AssistantMenu{Items: []MenuItem{}}
	if raw := cBytes(args); len(raw) == 0 || json.Unmarshal(raw, &a) == nil {
		if assistantBridge != nil {
			menu = assistantBridge.Menu(a)
		}
	}
	out, _ := json.Marshal(menu)
	return C.CString(string(out))
}

// --- signed mail -------------------------------------------------------------------

// omsigInit makes signed mail's bridge (signatures.go): the details dialog
// and Preferences → Security through the call callback. One made before
// is stopped first.
//
//export omsigInit
func omsigInit() {
	if sigBridge != nil {
		sigBridge.Stop()
	}
	caller.Open()
	sigBridge = NewSignatureBridge(host, loop, caller)
}

// omsigStop stops signed mail alone.
//
//export omsigStop
func omsigStop() {
	if sigBridge != nil {
		sigBridge.Stop()
		sigBridge = nil
	}
}

// omsigAction runs an action of signed mail (signatures.go Action) with
// its arguments' JSON; 1 when it was taken.
//
//export omsigAction
func omsigAction(name *C.char, args *C.char) C.int {
	if sigBridge == nil || !sigBridge.Action(C.GoString(name), cBytes(args)) {
		return 0
	}
	return 1
}

// omsigBadge is the header's badge of summary, message.get's signature as
// JSON (NULL, empty or null: none): SignatureBadge's JSON, {"shown",
// "text", "toolTip", "severity", "icon"}, allocated with malloc (the
// application frees it). Synchronous on the main thread, with the
// translate callback: it needs neither omsigInit nor the loop.
//
//export omsigBadge
func omsigBadge(summary *C.char) *C.char {
	out, _ := json.Marshal(BadgeOf(cBytes(summary), translator{host}))
	return C.CString(string(out))
}

// omsigPasted is 1 when the import dialog's text can be imported
// (signature.PastedParams), 0 otherwise.
//
//export omsigPasted
func omsigPasted(text *C.char) C.int {
	if PastedOK(string(cBytes(text))) {
		return 1
	}
	return 0
}

// --- bulk mail -----------------------------------------------------------------------

// Bulk mail (bulk.go): synchronous on the main thread with the translate
// and strftime callbacks, like omsigBadge; none needs an init or the
// loop. view is a message's view as JSON ({role, busy, message: {bulk,
// unsubscribe}}); each answer is allocated with malloc (the application
// frees it).

// ombulkStrip is the strip above the message of view: BulkStrip's JSON.
//
//export ombulkStrip
func ombulkStrip(view *C.char) *C.char {
	out, _ := json.Marshal(BulkStripOf(cBytes(view), host))
	return C.CString(string(out))
}

// ombulkConfirm is the confirmation of the strip's button: BulkQuestion's
// JSON, {"shown": false} when the button does nothing now.
//
//export ombulkConfirm
func ombulkConfirm(view *C.char) *C.char {
	out, _ := json.Marshal(BulkConfirmOf(cBytes(view), host))
	return C.CString(string(out))
}

// ombulkOutcome is what message.unsubscribe's result (its JSON) means for
// the message of view: BulkOutcome's JSON.
//
//export ombulkOutcome
func ombulkOutcome(view *C.char, result *C.char) *C.char {
	out, _ := json.Marshal(BulkOutcomeOf(cBytes(view), cBytes(result), host))
	return C.CString(string(out))
}

// ombulkErrorWhat is the action of the error toast ("Unsubscribing").
//
//export ombulkErrorWhat
func ombulkErrorWhat() *C.char {
	return C.CString(BulkErrorWhat(host))
}

// --- the mail rules ----------------------------------------------------------------

// omrulesInit makes the mail rules' bridge (rules.go): the menus' offers,
// Preferences → Rules and the editor, through the call callback. One made
// before is stopped first.
//
//export omrulesInit
func omrulesInit() {
	if rulesBridge != nil {
		rulesBridge.Stop()
	}
	caller.Open()
	rulesBridge = NewRulesBridge(host, loop, caller)
}

// omrulesStop stops the mail rules alone.
//
//export omrulesStop
func omrulesStop() {
	if rulesBridge != nil {
		rulesBridge.Stop()
		rulesBridge = nil
	}
}

// omrulesAction runs an action of the mail rules (rules.go Action) with
// its arguments' JSON; 1 when it was taken.
//
//export omrulesAction
func omrulesAction(name *C.char, args *C.char) C.int {
	if rulesBridge == nil || !rulesBridge.Action(C.GoString(name), cBytes(args)) {
		return 0
	}
	return 1
}

// omrulesOffer is what a context menu offers of the rules for args
// ({accountId, accountKind, folder: {id, role, selectable, virtual},
// count}): RulesOffer's JSON, {"createRule", "applyRules",
// "applyEnabled"}, allocated with malloc (the application frees it).
// Synchronous on the main thread, from what the window's controller holds.
//
//export omrulesOffer
func omrulesOffer(args *C.char) *C.char {
	var offer RulesOffer
	if rulesBridge != nil {
		offer = rulesBridge.Offer(cBytes(args))
	}
	out, _ := json.Marshal(offer)
	return C.CString(string(out))
}

// --- the web storage assistant -----------------------------------------------------

// omstorageInit makes the web storage assistant's bridge (storage.go),
// its calls through the call callback. One made before is stopped first.
//
//export omstorageInit
func omstorageInit() {
	if storageBridge != nil {
		storageBridge.Stop()
	}
	caller.Open()
	storageBridge = NewStorageBridge(host, loop, caller)
}

// omstorageStop stops the web storage assistant alone.
//
//export omstorageStop
func omstorageStop() {
	if storageBridge != nil {
		storageBridge.Stop()
		storageBridge = nil
	}
}

// omstorageAction runs an action of the web storage assistant
// (storage.go Action) with its arguments' JSON; 1 when it was taken.
//
//export omstorageAction
func omstorageAction(name *C.char, args *C.char) C.int {
	if storageBridge == nil || !storageBridge.Action(C.GoString(name), cBytes(args)) {
		return 0
	}
	return 1
}

// --- the sync group ----------------------------------------------------------------

// omsyncInit makes the sync group's bridge (syncgroup.go): Preferences →
// Sync, its sheets and the main window's bar, its calls through the call
// callback; it asks the daemon's status at once. One made before is
// stopped first.
//
//export omsyncInit
func omsyncInit() {
	if syncBridge != nil {
		syncBridge.Stop()
	}
	caller.Open()
	syncBridge = NewSyncBridge(host, loop, caller)
}

// omsyncStop stops the sync group alone.
//
//export omsyncStop
func omsyncStop() {
	if syncBridge != nil {
		syncBridge.Stop()
		syncBridge = nil
	}
}

// omsyncAction runs an action of the sync group (syncgroup.go Action)
// with its arguments' JSON; 1 when it was taken. A password among the
// arguments is passed on to the daemon's call and nowhere else.
//
//export omsyncAction
func omsyncAction(name *C.char, args *C.char) C.int {
	if syncBridge == nil || !syncBridge.Action(C.GoString(name), cBytes(args)) {
		return 0
	}
	return 1
}

// --- the Contacts window ------------------------------------------------------------

// omcontactsInit makes the Contacts window's bridge (contacts.go): the
// window's controllers through the call callback, or over the samples'
// in-memory daemon (MALACHI_CONTACTS_SAMPLES of the GTK client) when
// samples is not 0. Nothing runs before the window opens. One made before
// is stopped first.
//
//export omcontactsInit
func omcontactsInit(samples C.int) {
	if contactsBridge != nil {
		contactsBridge.Stop()
	}
	caller.Open()
	contactsBridge = NewContactsBridge(host, loop, caller, samples != 0)
}

// omcontactsStop stops the Contacts window alone.
//
//export omcontactsStop
func omcontactsStop() {
	if contactsBridge != nil {
		contactsBridge.Stop()
		contactsBridge = nil
	}
}

// omcontactsAction runs an action of the Contacts window (contacts.go
// Action) with its arguments' JSON; 1 when it was taken (confirmQuit: 1
// when Quit may go on at once).
//
//export omcontactsAction
func omcontactsAction(name *C.char, args *C.char) C.int {
	if contactsBridge == nil || !contactsBridge.Action(C.GoString(name), cBytes(args)) {
		return 0
	}
	return 1
}

// --- printing ------------------------------------------------------------------------

// omprintInit makes the printing's bridge (printing.go): its daemon calls
// through the call callback; a day or an event of the Calendar's bridge
// alive at the time. One made before is stopped first.
//
//export omprintInit
func omprintInit() {
	if printBridge != nil {
		printBridge.Stop()
	}
	caller.Open()
	printBridge = NewPrintBridge(host, loop, caller, func() *Bridge { return bridge })
}

// omprintStop stops the printing alone: a print on its way ends in
// nothing.
//
//export omprintStop
func omprintStop() {
	if printBridge != nil {
		printBridge.Stop()
		printBridge = nil
	}
}

// omprintMessages prints messages (printing.go Messages) with args' JSON
// (PrintMessagesArgs: {token, rows, messages: [{summary, role}]}); 1 when
// a print started, which ends in "print.document" with the token.
//
//export omprintMessages
func omprintMessages(args *C.char) C.int {
	if printBridge == nil || !printBridge.Messages(cBytes(args)) {
		return 0
	}
	return 1
}

// omprintCalendar prints the Calendar's selected event, else its day
// (printing.go Calendar); 1 when a print started, which ends in
// "print.document" or "print.failed" with the token.
//
//export omprintCalendar
func omprintCalendar(token C.int) C.int {
	if printBridge == nil || !printBridge.Calendar(int(token)) {
		return 0
	}
	return 1
}

// omprintEnabled is 1 when Print acts in mode ("mail", "board",
// "calendar") with rows selected in Mail (printing.go printEnabled, the
// GTK window's refreshPrint). Synchronous, needs no omprintInit.
//
//export omprintEnabled
func omprintEnabled(mode *C.char, rows C.int) C.int {
	if printEnabled(string(cBytes(mode)), int(rows)) {
		return 1
	}
	return 0
}

// cBytes is a C string's bytes; nil for NULL.
func cBytes(s *C.char) []byte {
	if s == nil {
		return nil
	}
	return []byte(C.GoString(s))
}

// taken is a string a callback returned, freed; ok false for NULL.
func taken(s *C.char) (string, bool) {
	if s == nil {
		return "", false
	}
	defer C.free(unsafe.Pointer(s))
	return C.GoString(s), true
}

// cHost is the Host of the application, through the callbacks of
// bridge.h.
type cHost struct{}

func (cHost) Wake() { C.omgo_wake() }

func (cHost) Call(id int64, method string, params []byte, timeout time.Duration) {
	m, p := C.CString(method), C.CString(string(params))
	defer C.free(unsafe.Pointer(m))
	defer C.free(unsafe.Pointer(p))
	C.omgo_call(C.int64_t(id), m, p, C.int64_t(timeout.Milliseconds()))
}

func (cHost) Emit(kind string, payload []byte) {
	k, p := C.CString(kind), C.CString(string(payload))
	defer C.free(unsafe.Pointer(k))
	defer C.free(unsafe.Pointer(p))
	C.omgo_emit(k, p)
}

func (cHost) translate(op C.int, a, b string, n int, fallback string) string {
	ca, cb := C.CString(a), C.CString(b)
	defer C.free(unsafe.Pointer(ca))
	defer C.free(unsafe.Pointer(cb))
	if s, ok := taken(C.omgo_translate(op, ca, cb, C.int64_t(n))); ok {
		return s
	}
	return fallback
}

func (h cHost) T(msgid string) string { return h.translate(C.OMGO_T, msgid, "", 0, msgid) }

func (h cHost) N(msgid, plural string, n int) string {
	fallback := plural
	if n == 1 || n == -1 {
		fallback = msgid
	}
	return h.translate(C.OMGO_N, msgid, plural, n, fallback)
}

func (h cHost) C(context, msgid string) string {
	return h.translate(C.OMGO_C, context, msgid, 0, msgid)
}

func (cHost) Strftime(t time.Time, format string) string {
	_, offset := t.Zone()
	f := C.CString(format)
	defer C.free(unsafe.Pointer(f))
	if s, ok := taken(C.omgo_strftime(C.int64_t(t.Unix()), C.int32_t(offset), f)); ok {
		return s
	}
	return calendar.EnglishStrftime(t, format)
}

func (cHost) RPCText(what string, failure []byte) string {
	w, f := C.CString(what), C.CString(string(failure))
	defer C.free(unsafe.Pointer(w))
	defer C.free(unsafe.Pointer(f))
	if s, ok := taken(C.omgo_rpc_text(w, f)); ok {
		return s
	}
	return what
}

func (cHost) Setting(key string, value []byte) []byte {
	k := C.CString(key)
	defer C.free(unsafe.Pointer(k))
	var v *C.char
	if value != nil {
		v = C.CString(string(value))
		defer C.free(unsafe.Pointer(v))
	}
	if s, ok := taken(C.omgo_setting(k, v)); ok {
		return []byte(s)
	}
	return nil
}
