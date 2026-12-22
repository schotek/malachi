// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import "encoding/json"

// The process's bridges: the Calendar's (bridge.go), the Board's
// (board.go), the Assistant menu's (assistant.go), signed mail's
// (signatures.go), the mail rules' (rules.go), the Contacts
// window's (contacts.go), the printing's (printing.go), the web
// storage assistant's (storage.go, which takes nothing shared) and the
// sync group's (syncgroup.go), made and
// stopped by
// their exports (cgo.go). The shared exports, omgoNotify,
// omgoAccountsChanged, omgoConnection, omgoSettingsChanged and
// omgoShutdown, go to whichever exists, through these functions (the
// Assistant takes only the settings and the end). aiShared is the provider
// choice the Board's assistant and the Assistant share (ai_provider.go,
// cgo.go sharedAI): it takes the daemon's assistant events, the accounts' changes
// and the connection.
var (
	bridge          *Bridge
	boardBridge     *BoardBridge
	assistantBridge *AssistantBridge
	sigBridge       *SignatureBridge
	rulesBridge     *RulesBridge
	contactsBridge  *ContactsBridge
	printBridge     *PrintBridge
	storageBridge   *StorageBridge
	syncBridge      *SyncBridge
	aiShared        *aiProviders
)

// notifyAll hands a daemon notification to every bridge; each takes its
// own (the Assistant notify.eventProposalChanged and
// notify.taskProposalChanged).
func notifyAll(method string, params json.RawMessage) {
	// An event of the daemon's assistant over an AI provider account goes
	// to its session alone.
	if aiShared != nil && aiShared.handle(method, params) {
		return
	}
	if bridge != nil {
		bridge.Notify(method, params)
	}
	if boardBridge != nil {
		boardBridge.Notify(method, params)
	}
	if assistantBridge != nil {
		assistantBridge.Notify(method, params)
	}
	if sigBridge != nil {
		sigBridge.Notify(method, params)
	}
	if rulesBridge != nil {
		rulesBridge.Notify(method, params)
	}
	if contactsBridge != nil {
		contactsBridge.Notify(method, params)
	}
	if syncBridge != nil {
		syncBridge.Notify(method, params)
	}
}

// accountsChangedAll is notify.accountsChanged for both.
func accountsChangedAll() {
	if aiShared != nil {
		aiShared.refresh()
	}
	if bridge != nil {
		bridge.AccountsChanged()
	}
	if boardBridge != nil {
		boardBridge.AccountsChanged()
	}
	if rulesBridge != nil {
		rulesBridge.AccountsChanged()
	}
	if contactsBridge != nil {
		contactsBridge.AccountsChanged()
	}
	if syncBridge != nil {
		syncBridge.AccountsChanged()
	}
}

// connectionAll is the daemon connection coming or going, for both.
func connectionAll(connected bool) {
	if aiShared != nil {
		aiShared.connectionChanged(connected)
	}
	if bridge != nil {
		bridge.ConnectionChanged(connected)
	}
	if boardBridge != nil {
		boardBridge.ConnectionChanged(connected)
	}
	if rulesBridge != nil {
		rulesBridge.ConnectionChanged(connected)
	}
	if contactsBridge != nil {
		contactsBridge.ConnectionChanged(connected)
	}
	if syncBridge != nil {
		syncBridge.ConnectionChanged(connected)
	}
}

// settingsChangedAll is a key of the settings changed elsewhere: the
// calendar follows account-services-dismissed; the board reads its own
// keys only as it shows, and follows Mail's chat keys (boardChatKey) and
// the assistant's; the Assistant menu follows the assistant's.
func settingsChangedAll(key string) {
	if bridge != nil && settingsKeyOfCalendar(key) {
		bridge.SettingsChanged()
	}
	if boardBridge != nil {
		boardBridge.SettingsChanged(key)
	}
	if assistantBridge != nil {
		assistantBridge.SettingsChanged(key)
	}
	// Every key: the shared ones go to the sync group's settings.
	if syncBridge != nil {
		syncBridge.SettingChanged(key)
	}
}

// stopAll stops every bridge and forgets them.
func stopAll() {
	if aiShared != nil {
		aiShared.stop()
		aiShared = nil
	}
	if assistantBridge != nil {
		assistantBridge.Stop()
		assistantBridge = nil
	}
	if sigBridge != nil {
		sigBridge.Stop()
		sigBridge = nil
	}
	if rulesBridge != nil {
		rulesBridge.Stop()
		rulesBridge = nil
	}
	if contactsBridge != nil {
		contactsBridge.Stop()
		contactsBridge = nil
	}
	if printBridge != nil {
		printBridge.Stop()
		printBridge = nil
	}
	if storageBridge != nil {
		storageBridge.Stop()
		storageBridge = nil
	}
	if syncBridge != nil {
		syncBridge.Stop()
		syncBridge = nil
	}
	if bridge != nil {
		bridge.Stop()
		bridge = nil
	}
	if boardBridge != nil {
		boardBridge.Stop()
		boardBridge = nil
	}
}
