// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package syncctl

import (
	"encoding/json"
	"fmt"
	"slices"
	"strings"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/contacts"
	"github.com/schotek/malachi/ui/internal/tasks"
)

// boardPrefsKey is the conflict key of the board's preferences, which the
// daemon shares itself (board.preferences).
const boardPrefsKey = "board.prefs"

// SettingName names a shared setting of a conflict: the title of its row in
// Preferences, else the gschema's summary of the key; a key this client
// does not know as "Setting: key".
func SettingName(key string, tr Translator) string {
	switch key {
	case boardPrefsKey:
		return board.BoardName(tr)
	case "unified-inbox":
		return tr.T("Show All Inboxes")
	case "confirm-delete":
		return tr.T("Confirm Before Deleting")
	case "desktop-notifications":
		return tr.T("Show Desktop Notifications")
	case "notification-sound":
		return tr.T("Play Sound")
	case "show-preview-line":
		return tr.T("Show Preview Line")
	case "group-by-conversation":
		return tr.T("Group by Conversation")
	case "conversation-chat-layout":
		return tr.T("Show as Chat")
	case "conversation-chat-html":
		return tr.T("Render HTML in Chat")
	case "conversation-chat-truncate-mine":
		return tr.T("Shorten My Messages in Chat")
	case "conversation-chat-truncate-others":
		return tr.T("Shorten Others' Messages in Chat")
	case "show-avatars":
		return tr.T("Show Avatars")
	case "monochrome-avatars":
		return tr.T("Monochrome Avatars")
	case "monospace-plain-text":
		return tr.T("Use Monospace Font for Plain Text")
	case "assistant-menu":
		return tr.T("Show the Assistant Menu")
	case "assistant-consent":
		return tr.T("The assistant panel may send mail to Claude")
	case "board-triage-consent":
		return tr.T("The Board's triage may send mail to Claude")
	case "tasks-in-calendar":
		return tasks.TasksInCalendarTitle(tr)
	case "tasks-hide-done-days":
		return tasks.HideDoneTitle(tr)
	case "mark-read-delay":
		return tr.T("Mark as Read After")
	case "text-zoom":
		return tr.T("Text Zoom")
	case "assistant-chatgpt-consent-version":
		return tr.T("The accepted ChatGPT mail consent version")
	case "board-triage-chatgpt-consent-version":
		return tr.T("The accepted OpenAI board consent version")
	case "color-scheme":
		return tr.T("Color Scheme")
	case "message-list-density":
		return tr.T("Density")
	case "search-scope":
		return tr.T("Where a search looks")
	case "assistant-target":
		return tr.T("Open In")
	case "assistant-model":
		return tr.T("Model")
	case "board-default-style":
		return board.DefaultStyleSetting(tr)
	case "board-start-mode":
		return board.StartModeSetting(tr)
	case "board-triage-model":
		return tr.T("The model the Board's triage uses")
	case "calendar-view":
		return tr.T("The view the Calendar was shown in last")
	case "contacts-suggest-scope":
		return contacts.SuggestionsGroup(tr)
	case "assistant-chatgpt-model":
		return tr.T("The model the ChatGPT provider uses")
	case "board-triage-chatgpt-model":
		return tr.T("The model ChatGPT uses for the board")
	case "assistant-provider":
		return tr.T("Assistant Uses")
	case "board-account-filter":
		return tr.T("The account the Board is filtered to")
	case "collapsed-accounts":
		return tr.T("Accounts whose folders are hidden in the sidebar")
	case "favourite-folders":
		return tr.T("Folders pinned to the Favourites section of the sidebar")
	case "collapsed-folders":
		return tr.T("Folders whose subfolders are hidden in the sidebar")
	}
	// TRANSLATORS: a sync conflict about a setting this version does not
	// name; %s is its technical key, such as "text-zoom".
	return fmt.Sprintf(tr.T("Setting: %s"), cleanName(key))
}

// SettingValues are the two versions of a setting conflict in words:
// on/off, a number, a choice by its name in Preferences, a list by its
// length, an account by its name (accounts), and a value missing on the
// other computer's side (it names only what this computer does not have,
// or the group is locked) as "Only on another computer". The board's
// preferences name only what differs.
func SettingValues(key string, local, remote json.RawMessage, accounts map[api.AccountID]string, tr Translator) (string, string) {
	if key == boardPrefsKey {
		return boardPrefsValues(local, remote, accounts, tr)
	}
	return settingValue(key, local, accounts, tr), settingValue(key, remote, accounts, tr)
}

func settingValue(key string, raw json.RawMessage, accounts map[api.AccountID]string, tr Translator) string {
	if len(raw) == 0 || string(raw) == "null" && key != "favourite-folders" && key != "collapsed-folders" && key != "collapsed-accounts" {
		return onlyElsewhere(tr)
	}
	var v any
	if json.Unmarshal(raw, &v) != nil {
		return onlyElsewhere(tr)
	}
	switch v := v.(type) {
	case bool:
		return onOff(v, tr)
	case float64:
		n := int(v)
		switch key {
		case "mark-read-delay":
			// TRANSLATORS: a version of the setting Mark as Read After.
			return fmt.Sprintf(tr.N("%d second", "%d seconds", n), n)
		case "text-zoom":
			return fmt.Sprintf("%d %%", n)
		case "tasks-hide-done-days":
			return tasks.HideDoneChoice(n, tr)
		}
		return fmt.Sprint(n)
	case string:
		return choiceName(key, v, accounts, tr)
	case []any, nil:
		list, _ := v.([]any)
		return itemCount(len(list), tr)
	}
	return onlyElsewhere(tr)
}

// choiceName is a string setting's value as Preferences names it.
func choiceName(key, v string, accounts map[api.AccountID]string, tr Translator) string {
	switch key {
	case "color-scheme":
		switch v {
		case "light":
			return tr.T("Light")
		case "dark":
			return tr.T("Dark")
		}
		return tr.T("Follow System")
	case "message-list-density":
		if v == "compact" {
			return tr.T("Compact")
		}
		return tr.T("Comfortable")
	case "search-scope":
		switch v {
		case "account":
			return tr.C("search scope", "Account")
		case "all":
			return tr.C("search scope", "All Accounts")
		}
		return tr.C("search scope", "Folder")
	case "assistant-target":
		return assistant.TargetName(tr, assistant.Target(v))
	case "assistant-model", "board-triage-model":
		return assistant.ModelName(tr, assistant.Model(v))
	case "board-default-style":
		return board.DefaultStyleTitle(board.ParseDefaultStyle(v), tr)
	case "board-start-mode":
		return board.StartModeTitle(board.ParseStartChoice(v), tr)
	case "calendar-view":
		switch v {
		case "day":
			return tr.T("Day")
		case "week":
			return tr.T("Week")
		case "month":
			return tr.T("Month")
		case "agenda":
			return tr.T("Agenda")
		}
	case "contacts-suggest-scope":
		return contacts.ScopeText(api.ContactSearchScope(v), tr)
	case "assistant-provider":
		switch {
		case v == assistant.ProviderClaude:
			return assistant.APIText(tr).ClaudeCode
		case v == assistant.ProviderChatGPT:
			return assistant.APIText(tr).ChatGPT
		case assistant.IsAccountProvider(v):
			return accountName(api.AccountID(v), accounts, tr)
		}
	case "board-account-filter":
		if v == "" {
			return tr.C("account filter", "All Accounts")
		}
		return accountName(api.AccountID(v), accounts, tr)
	}
	return cleanName(v)
}

func accountName(id api.AccountID, accounts map[api.AccountID]string, tr Translator) string {
	if n := cleanName(accounts[id]); n != "" {
		return n
	}
	return tr.T("Account")
}

func onOff(on bool, tr Translator) string {
	if on {
		// TRANSLATORS: a version of a switch in the dialog of sync conflicts.
		return tr.C("setting value", "On")
	}
	// TRANSLATORS: a version of a switch in the dialog of sync conflicts.
	return tr.C("setting value", "Off")
}

func itemCount(n int, tr Translator) string {
	// TRANSLATORS: a version of a list setting (favourite folders, folded
	// accounts) in the dialog of sync conflicts.
	return fmt.Sprintf(tr.N("%d item", "%d items", n), n)
}

func onlyElsewhere(tr Translator) string {
	// TRANSLATORS: a version of a setting in the dialog of sync conflicts
	// that names only accounts or folders this computer does not have.
	return tr.T("Only on another computer")
}

// boardPrefsValues names the board preferences that differ, each as
// "row: value", on each side.
func boardPrefsValues(local, remote json.RawMessage, accounts map[api.AccountID]string, tr Translator) (string, string) {
	var l, r api.BoardPreferences
	lok := len(local) > 0 && json.Unmarshal(local, &l) == nil
	rok := len(remote) > 0 && json.Unmarshal(remote, &r) == nil
	if !lok || !rok {
		ls, rs := onlyElsewhere(tr), onlyElsewhere(tr)
		if lok {
			ls = board.BoardName(tr)
		}
		if rok {
			rs = board.BoardName(tr)
		}
		return ls, rs
	}
	var ls, rs []string
	add := func(row, a, b string) {
		if a == b {
			return
		}
		// TRANSLATORS: a difference of the board's settings in the dialog
		// of sync conflicts; %[1]s is the setting's row, %[2]s its value.
		f := tr.T("%[1]s: %[2]s")
		ls = append(ls, fmt.Sprintf(f, row, a))
		rs = append(rs, fmt.Sprintf(f, row, b))
	}
	add(board.ShowBoardSetting(tr), onOff(l.Enabled, tr), onOff(r.Enabled, tr))
	add(board.TriageSettingsConsent(tr), onOff(l.Assistant, tr), onOff(r.Assistant, tr))
	add(board.TriageSettingsAutomatic(tr), onOff(l.AutoTriage, tr), onOff(r.AutoTriage, tr))
	add(board.TriageSettingsInterval(tr), board.TriageInterval(l.AutoTriageMinutes, tr), board.TriageInterval(r.AutoTriageMinutes, tr))
	add(board.TriageSettingsDaily(tr), board.TriageDailyCap(l.AutoTriageDailyCases, tr), board.TriageDailyCap(r.AutoTriageDailyCases, tr))
	for _, w := range []struct {
		s    board.State
		a, b int
	}{{board.StateHot, l.Windows.Hot, r.Windows.Hot}, {board.StateYou, l.Windows.You, r.Windows.You},
		{board.StateThem, l.Windows.Them, r.Windows.Them}, {board.StateInfo, l.Windows.Info, r.Windows.Info}} {
		add(board.StateName(w.s, tr), board.Days(w.a, tr), board.Days(w.b, tr))
	}
	add(board.TriageSettingsAccounts(tr), triageAccounts(l.TriageAccounts, accounts, tr), triageAccounts(r.TriageAccounts, accounts, tr))
	if len(ls) == 0 {
		return board.BoardName(tr), board.BoardName(tr)
	}
	return strings.Join(ls, "\n"), strings.Join(rs, "\n")
}

func triageAccounts(ids []api.AccountID, accounts map[api.AccountID]string, tr Translator) string {
	if len(ids) == 0 {
		return board.TriageSettingsAccountsAll(tr)
	}
	names := make([]string, 0, len(ids))
	for _, id := range ids {
		names = append(names, accountName(id, accounts, tr))
	}
	slices.Sort(names)
	return strings.Join(names, ", ")
}
