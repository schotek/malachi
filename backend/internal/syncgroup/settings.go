// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: AGPL-3.0-only

package syncgroup

import (
	"bytes"
	"encoding/json"
	"slices"
	"sort"
	"strconv"
	"strings"
	"unicode"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/pkg/api"
)

// The settings of the clients shared by a group (phase 2,
// docs/plans/instance-sync.md §4): the table of the keys of the gschema
// io.github.schotek.Malachi that travel, what values they take, and how
// the ids in them become the group's words and back.
//
// A client's value (its "client form") is what the client stores: a
// bool, an int, an enum's nick, a string, an account id, or a list of
// account ids or "<account id>/<folder id>" entries. Ids are this
// instance's own, so the value an op carries (its "wire form") names an
// account by its tag (Key.AccountTag) and a folder by its role or path.
// An item that names an account or a folder this instance does not have
// is "foreign": the caller keeps it beside the value and puts it back in
// when it publishes, so this instance never drops what another one
// keeps.

// KindSettings is the kind of a setting's ops: the entity is the key's
// name, the group SettingGroup, and an op has no case.
const (
	KindSettings = "settings"
	SettingGroup = "value"
	// BoardPrefsKey is the daemon's own board.prefs (api.BoardPreferences),
	// shared like a key but kept by the daemon (board.setPreferences).
	BoardPrefsKey = "board.prefs"
	// FavouritesEntry is the entry of collapsed-accounts that folds the
	// Favourites section.
	FavouritesEntry = "@favourites"
	// FolderEntrySep joins an account id and a folder id in a folder
	// list's entry.
	FolderEntrySep = "/"
)

// Limits of a setting's value.
const (
	MaxSettingItems       = api.MaxSyncGroupSettingItems // a list's entries
	MaxSettingStringBytes = 64                           // a string (a model's name)
	MaxSettingPathBytes   = 1024                         // a folder's path in the wire form
	MaxSettingIDBytes     = 128                          // an account's or a folder's id in the client form
	maxBoardTriageTags    = 1000                         // board.prefs triageAccounts (as board.setPreferences allows)
)

// SettingKind is the type of a setting's value.
type SettingKind int

const (
	SettingBool SettingKind = iota + 1
	SettingInt
	SettingEnum
	SettingString // printable, at most MaxSettingStringBytes
	// SettingProvider: "claude", "chatgpt" or an account id (an AI
	// account); the id travels as its tag.
	SettingProvider
	// SettingAccount: an account id or "" (none).
	SettingAccount
	// SettingAccountList: account ids and FavouritesEntry.
	SettingAccountList
	// SettingFolderList: "<account id>/<folder id>" entries.
	SettingFolderList
	// SettingBoardPrefs: api.BoardPreferences, triageAccounts by tag.
	SettingBoardPrefs
)

// SettingSpec is what a key takes.
type SettingSpec struct {
	Kind     SettingKind
	Min, Max int64    // SettingInt
	Enum     []string // SettingEnum: the nicks
}

var (
	enumColorScheme  = []string{"system", "light", "dark"}
	enumDensity      = []string{"comfortable", "compact"}
	enumSearchScope  = []string{"folder", "account", "all"}
	enumTarget       = []string{"desktop", "code", "app"}
	enumModel        = []string{"sonnet", "haiku", "opus"}
	enumDefaultStyle = []string{"last", "list", "columns", "today"}
	enumStartMode    = []string{"mail", "board", "last", "calendar"}
	enumCalendarView = []string{"day", "week", "month", "agenda"}
	enumSuggestScope = []string{"account", "all"}
)

func boolKey() SettingSpec               { return SettingSpec{Kind: SettingBool} }
func intKey(lo, hi int64) SettingSpec    { return SettingSpec{Kind: SettingInt, Min: lo, Max: hi} }
func enumKey(nicks []string) SettingSpec { return SettingSpec{Kind: SettingEnum, Enum: nicks} }
func kindKey(k SettingKind) SettingSpec  { return SettingSpec{Kind: k} }

// settingSpecs are the shared keys, as data/io.github.schotek.Malachi.gschema.xml
// types them (an int's range is the schema's <range>). A key not here is
// this computer's only: window and pane sizes, launch-at-login,
// run-in-background, the paths to Claude Code and Codex, the last mode
// and style, the calendar's tasks view, the toolbar's, and the dismissed
// account services.
var settingSpecs = map[string]SettingSpec{
	"unified-inbox":                        boolKey(),
	"mark-read-delay":                      intKey(0, 60),
	"confirm-delete":                       boolKey(),
	"desktop-notifications":                boolKey(),
	"notification-sound":                   boolKey(),
	"color-scheme":                         enumKey(enumColorScheme),
	"message-list-density":                 enumKey(enumDensity),
	"show-preview-line":                    boolKey(),
	"group-by-conversation":                boolKey(),
	"conversation-chat-layout":             boolKey(),
	"conversation-chat-html":               boolKey(),
	"conversation-chat-truncate-mine":      boolKey(),
	"conversation-chat-truncate-others":    boolKey(),
	"search-scope":                         enumKey(enumSearchScope),
	"show-avatars":                         boolKey(),
	"monochrome-avatars":                   boolKey(),
	"monospace-plain-text":                 boolKey(),
	"text-zoom":                            intKey(50, 200),
	"assistant-menu":                       boolKey(),
	"assistant-target":                     enumKey(enumTarget),
	"assistant-model":                      enumKey(enumModel),
	"assistant-provider":                   kindKey(SettingProvider),
	"assistant-chatgpt-model":              kindKey(SettingString),
	"assistant-consent":                    boolKey(),
	"assistant-chatgpt-consent-version":    intKey(0, 2147483647),
	"board-triage-chatgpt-model":           kindKey(SettingString),
	"board-triage-chatgpt-consent-version": intKey(0, 2147483647),
	"board-default-style":                  enumKey(enumDefaultStyle),
	"board-start-mode":                     enumKey(enumStartMode),
	"board-account-filter":                 kindKey(SettingAccount),
	"board-triage-consent":                 boolKey(),
	"board-triage-model":                   enumKey(enumModel),
	"calendar-view":                        enumKey(enumCalendarView),
	"contacts-suggest-scope":               enumKey(enumSuggestScope),
	"tasks-in-calendar":                    boolKey(),
	"tasks-hide-done-days":                 intKey(0, 365),
	"favourite-folders":                    kindKey(SettingFolderList),
	"collapsed-folders":                    kindKey(SettingFolderList),
	"collapsed-accounts":                   kindKey(SettingAccountList),
	BoardPrefsKey:                          kindKey(SettingBoardPrefs),
}

// Setting is the spec of a shared key; false for a key that is not
// shared (or unknown).
func Setting(key string) (SettingSpec, bool) {
	s, ok := settingSpecs[key]
	return s, ok
}

// IsClientSetting reports a shared key a client keeps (every one but
// BoardPrefsKey).
func IsClientSetting(key string) bool {
	_, ok := settingSpecs[key]
	return ok && key != BoardPrefsKey
}

// ClientSettings lists the shared keys a client keeps, sorted.
func ClientSettings() []string {
	out := make([]string, 0, len(settingSpecs))
	for k := range settingSpecs {
		if k != BoardPrefsKey {
			out = append(out, k)
		}
	}
	sort.Strings(out)
	return out
}

// SettingMapper translates this instance's ids. Each answers "" (or
// false) when this instance has no such account or folder.
type SettingMapper interface {
	// AccountTag is the tag of a local account.
	AccountTag(accountID string) string
	// AccountOf is the local account with the tag.
	AccountOf(tag string) string
	// FolderRef is a local folder's role ("" none) and path.
	FolderRef(accountID, folderID string) (role, path string, ok bool)
	// FolderOf is the local folder of the account with the role (when
	// exactly one has it) or else the path.
	FolderOf(accountID, role, path string) string
}

// accountRef names an account in the wire form.
type accountRef struct {
	Account string `json:"acct"`
}

// folderRef names a folder in the wire form: by its account's tag and its
// role, its path, or both (the role wins where it is unique).
type folderRef struct {
	Account string `json:"acct"`
	Role    string `json:"role,omitempty"`
	Path    string `json:"path,omitempty"`
}

// CleanClientValue checks a client's value of a shared key it keeps
// (syncGroup.settingsPut) and returns it in its canonical form: a list
// sorted and without duplicates. False: not a value of the key (the
// caller ignores it).
func CleanClientValue(key string, raw json.RawMessage) (json.RawMessage, bool) {
	spec, ok := settingSpecs[key]
	if !ok || key == BoardPrefsKey || len(raw) == 0 || len(raw) > MaxValueBytes {
		return nil, false
	}
	switch spec.Kind {
	case SettingBool, SettingInt, SettingEnum, SettingString:
		return cleanScalar(spec, raw)
	case SettingProvider:
		s, ok := decodeString(raw)
		if !ok || (s != "claude" && s != "chatgpt" && !clientAccountID(s)) {
			return nil, false
		}
		return marshal(s)
	case SettingAccount:
		s, ok := decodeString(raw)
		if !ok || (s != "" && !clientAccountID(s)) {
			return nil, false
		}
		return marshal(s)
	case SettingAccountList, SettingFolderList:
		var list []string
		if json.Unmarshal(raw, &list) != nil || len(list) > MaxSettingItems {
			return nil, false
		}
		for _, e := range list {
			if !clientListEntry(spec.Kind, e) {
				return nil, false
			}
		}
		return marshal(sortedSet(list))
	}
	return nil, false
}

// ToWire is the wire form of this instance's value of key (client form;
// for BoardPrefsKey the JSON of api.BoardPreferences) with the foreign
// items kept for it. False: nothing to publish (an id this instance does
// not know as the whole value, or a value over MaxValueBytes).
func ToWire(key string, value json.RawMessage, foreign []json.RawMessage, m SettingMapper) (json.RawMessage, bool) {
	spec, ok := settingSpecs[key]
	if !ok || len(value) == 0 {
		return nil, false
	}
	var out json.RawMessage
	switch spec.Kind {
	case SettingBool, SettingInt, SettingEnum, SettingString:
		out, ok = cleanScalar(spec, value)
	case SettingProvider, SettingAccount:
		s, sok := decodeString(value)
		switch {
		case !sok:
			return nil, false
		case s == "" && spec.Kind == SettingAccount, spec.Kind == SettingProvider && (s == "claude" || s == "chatgpt"):
			out, ok = marshal(s)
		default:
			tag := m.AccountTag(s)
			if tag == "" {
				return nil, false
			}
			out, ok = marshal(accountRef{Account: tag})
		}
	case SettingAccountList, SettingFolderList:
		var list []string
		if json.Unmarshal(value, &list) != nil {
			return nil, false
		}
		items := make([]json.RawMessage, 0, len(list)+len(foreign))
		for _, e := range list {
			if it, iok := wireItem(spec.Kind, e, m); iok {
				items = append(items, it)
			}
		}
		for _, f := range foreign {
			if wireListItem(spec.Kind, f) {
				items = append(items, f)
			}
		}
		items = sortedItems(items)
		if len(items) > MaxSettingItems {
			items = items[:MaxSettingItems]
		}
		out, ok = marshal(items)
	case SettingBoardPrefs:
		var p api.BoardPreferences
		if json.Unmarshal(value, &p) != nil {
			return nil, false
		}
		tags := []string{}
		for _, id := range p.TriageAccounts {
			switch {
			case validID(string(id)):
				tags = append(tags, string(id)) // a tag kept for accounts not here (FromWire)
			default:
				if tag := m.AccountTag(string(id)); tag != "" {
					tags = append(tags, tag)
				}
			}
		}
		for _, f := range foreign {
			if s, sok := decodeString(f); sok && validID(s) {
				tags = append(tags, s)
			}
		}
		w := wirePrefs(p)
		w.TriageAccounts = sortedSet(tags)
		out, ok = marshal(w)
	}
	if !ok || len(out) > MaxValueBytes {
		return nil, false
	}
	return out, true
}

// wireBoardPrefs is api.BoardPreferences with the triage accounts as tags.
type wireBoardPrefs struct {
	Enabled              bool             `json:"enabled"`
	Assistant            bool             `json:"assistant"`
	Windows              api.BoardWindows `json:"windows"`
	TriageAccounts       []string         `json:"triageAccounts"`
	AutoTriage           bool             `json:"autoTriage"`
	AutoTriageMinutes    int              `json:"autoTriageMinutes"`
	AutoTriageDailyCases int              `json:"autoTriageDailyCases"`
}

func wirePrefs(p api.BoardPreferences) wireBoardPrefs {
	return wireBoardPrefs{Enabled: p.Enabled, Assistant: p.Assistant, Windows: p.Windows, AutoTriage: p.AutoTriage,
		AutoTriageMinutes: p.AutoTriageMinutes, AutoTriageDailyCases: p.AutoTriageDailyCases}
}

// FromWire checks another instance's value of key (hostile input) and
// translates it to this instance's: the client form (for BoardPrefsKey
// the JSON of api.BoardPreferences) and the foreign items to keep with
// it. keep: the value names an account this instance does not have and
// is not a list (an account or a provider); the caller leaves its own
// value as it is. False: not a value of the key (the op is ignored).
func FromWire(key string, wire json.RawMessage, m SettingMapper) (value json.RawMessage, foreign []json.RawMessage, keep, ok bool) {
	spec, known := settingSpecs[key]
	if !known || len(wire) == 0 || len(wire) > MaxValueBytes {
		return nil, nil, false, false
	}
	switch spec.Kind {
	case SettingBool, SettingInt, SettingEnum, SettingString:
		v, vok := cleanScalar(spec, wire)
		return v, nil, false, vok
	case SettingProvider, SettingAccount:
		if s, sok := decodeString(wire); sok {
			if (spec.Kind == SettingAccount && s == "") || (spec.Kind == SettingProvider && (s == "claude" || s == "chatgpt")) {
				v, vok := marshal(s)
				return v, nil, false, vok
			}
			return nil, nil, false, false
		}
		var r accountRef
		if !strictDecode(wire, &r) || !validID(r.Account) {
			return nil, nil, false, false
		}
		id := m.AccountOf(r.Account)
		if id == "" {
			return nil, nil, true, true
		}
		v, vok := marshal(id)
		return v, nil, false, vok
	case SettingAccountList, SettingFolderList:
		var items []json.RawMessage
		if json.Unmarshal(wire, &items) != nil || items == nil || len(items) > MaxSettingItems {
			return nil, nil, false, false
		}
		list := []string{}
		for _, it := range items {
			if !wireListItem(spec.Kind, it) {
				return nil, nil, false, false
			}
			if e, here := clientItem(spec.Kind, it, m); here {
				list = append(list, e)
			} else {
				foreign = append(foreign, compact(it))
			}
		}
		v, vok := marshal(sortedSet(list))
		return v, sortedItems(foreign), false, vok
	case SettingBoardPrefs:
		var w wireBoardPrefs
		// unknown fields pass: a newer instance may share more of them
		if !decodeOne(wire, &w, false) || !validWirePrefs(w) {
			return nil, nil, false, false
		}
		p := api.BoardPreferences{Enabled: w.Enabled, Assistant: w.Assistant, Windows: w.Windows, AutoTriage: w.AutoTriage,
			AutoTriageMinutes: w.AutoTriageMinutes, AutoTriageDailyCases: w.AutoTriageDailyCases, TriageAccounts: []api.AccountID{}}
		var away []string
		for _, tag := range sortedSet(w.TriageAccounts) {
			if id := m.AccountOf(tag); id != "" {
				p.TriageAccounts = append(p.TriageAccounts, api.AccountID(id))
			} else {
				away = append(away, tag)
			}
		}
		if len(p.TriageAccounts) == 0 && len(away) > 0 {
			// Every account the group triages is elsewhere: the tags stand
			// in the list as ids of no account here, so this instance
			// triages none (not every one, which an empty list means).
			for _, tag := range away {
				p.TriageAccounts = append(p.TriageAccounts, api.AccountID(tag))
			}
		}
		for _, tag := range away {
			raw, _ := json.Marshal(tag)
			foreign = append(foreign, raw)
		}
		v, vok := marshal(p)
		return v, foreign, false, vok
	}
	return nil, nil, false, false
}

func validWirePrefs(w wireBoardPrefs) bool {
	for _, d := range []int{w.Windows.Hot, w.Windows.You, w.Windows.Them, w.Windows.Info} {
		if d < 1 || d > api.MaxBoardWindowDays {
			return false
		}
	}
	if w.AutoTriageMinutes < api.MinBoardAutoTriageMinutes || w.AutoTriageMinutes > api.MaxBoardAutoTriageMinutes ||
		w.AutoTriageDailyCases < 0 || w.AutoTriageDailyCases > api.MaxBoardAutoTriageDailyCases {
		return false
	}
	if w.TriageAccounts == nil || len(w.TriageAccounts) > maxBoardTriageTags {
		return false
	}
	for _, t := range w.TriageAccounts {
		if !validID(t) {
			return false
		}
	}
	return true
}

// --- scalars -------------------------------------------------------------------

func cleanScalar(spec SettingSpec, raw json.RawMessage) (json.RawMessage, bool) {
	switch spec.Kind {
	case SettingBool:
		var b bool
		if !strictDecode(raw, &b) {
			return nil, false
		}
		return marshal(b)
	case SettingInt:
		d := json.NewDecoder(bytes.NewReader(raw))
		d.UseNumber()
		var n any
		if d.Decode(&n) != nil || d.More() {
			return nil, false
		}
		num, isNum := n.(json.Number)
		if !isNum {
			return nil, false
		}
		i, err := strconv.ParseInt(num.String(), 10, 64)
		if err != nil || i < spec.Min || i > spec.Max {
			return nil, false
		}
		return marshal(i)
	case SettingEnum:
		s, ok := decodeString(raw)
		if !ok || !slices.Contains(spec.Enum, s) {
			return nil, false
		}
		return marshal(s)
	case SettingString:
		s, ok := decodeString(raw)
		if !ok || len(s) > MaxSettingStringBytes || !plainText(s) {
			return nil, false
		}
		return marshal(s)
	}
	return nil, false
}

// plainText is valid UTF-8 without control, format (bidi) or separator
// characters but the space.
func plainText(s string) bool {
	if !utf8.ValidString(s) {
		return false
	}
	for _, r := range s {
		if r == ' ' {
			continue
		}
		if unicode.IsControl(r) || unicode.Is(unicode.Cf, r) || unicode.IsSpace(r) || r == utf8.RuneError {
			return false
		}
	}
	return true
}

// --- ids and list entries ------------------------------------------------------------

// clientToken is an id as clients hold them: printable ASCII without
// spaces or "/", 1..MaxSettingIDBytes.
func clientToken(s string) bool {
	if s == "" || len(s) > MaxSettingIDBytes {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] <= ' ' || s[i] > '~' || s[i] == '/' {
			return false
		}
	}
	return true
}

// clientAccountID is a daemon's account id ("acc_…").
func clientAccountID(s string) bool {
	return strings.HasPrefix(s, "acc_") && clientToken(s)
}

func clientListEntry(kind SettingKind, e string) bool {
	if kind == SettingAccountList {
		return e == FavouritesEntry || clientAccountID(e)
	}
	acc, folder, ok := strings.Cut(e, FolderEntrySep)
	return ok && clientAccountID(acc) && clientToken(folder)
}

// wireItem is a client list entry in the wire form; false when this
// instance cannot name it for the others (an account or folder gone).
func wireItem(kind SettingKind, e string, m SettingMapper) (json.RawMessage, bool) {
	if kind == SettingAccountList {
		if e == FavouritesEntry {
			return marshal(e)
		}
		tag := m.AccountTag(e)
		if tag == "" {
			return nil, false
		}
		return marshal(accountRef{Account: tag})
	}
	acc, folder, ok := strings.Cut(e, FolderEntrySep)
	if !ok {
		return nil, false
	}
	tag := m.AccountTag(acc)
	role, path, fok := m.FolderRef(acc, folder)
	if tag == "" || !fok || (role == "" && path == "") || !wireRole(role) || !wirePath(path) {
		return nil, false
	}
	return marshal(folderRef{Account: tag, Role: role, Path: path})
}

// clientItem is a wire list item as this instance's entry; false when it
// names an account or folder not here (a foreign item).
func clientItem(kind SettingKind, it json.RawMessage, m SettingMapper) (string, bool) {
	if kind == SettingAccountList {
		if s, ok := decodeString(it); ok {
			return s, s == FavouritesEntry
		}
		var r accountRef
		_ = json.Unmarshal(it, &r)
		id := m.AccountOf(r.Account)
		return id, id != ""
	}
	var r folderRef
	_ = json.Unmarshal(it, &r)
	id := m.AccountOf(r.Account)
	if id == "" {
		return "", false
	}
	f := m.FolderOf(id, r.Role, r.Path)
	if f == "" {
		return "", false
	}
	return id + FolderEntrySep + f, true
}

// wireListItem checks a wire list item (another instance's, or a foreign
// one kept here).
func wireListItem(kind SettingKind, it json.RawMessage) bool {
	if kind == SettingAccountList {
		if s, ok := decodeString(it); ok {
			return s == FavouritesEntry
		}
		var r accountRef
		return strictDecode(it, &r) && validID(r.Account)
	}
	var r folderRef
	return strictDecode(it, &r) && validID(r.Account) && (r.Role != "" || r.Path != "") && wireRole(r.Role) && wirePath(r.Path)
}

// wireRole is "" or a role's name (a-z, at most 16).
func wireRole(s string) bool {
	if len(s) > 16 {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < 'a' || s[i] > 'z' {
			return false
		}
	}
	return true
}

func wirePath(s string) bool {
	return len(s) <= MaxSettingPathBytes && plainText(s)
}

// --- JSON helpers ---------------------------------------------------------------

func decodeString(raw json.RawMessage) (string, bool) {
	var s string
	if !strictDecode(raw, &s) {
		return "", false
	}
	return s, true
}

// strictDecode decodes one JSON value without unknown fields or trailing
// data.
func strictDecode(raw json.RawMessage, v any) bool { return decodeOne(raw, v, true) }

func decodeOne(raw json.RawMessage, v any, strict bool) bool {
	d := json.NewDecoder(bytes.NewReader(raw))
	if strict {
		d.DisallowUnknownFields()
	}
	if d.Decode(v) != nil {
		return false
	}
	_, err := d.Token()
	return err != nil // io.EOF: nothing after the value
}

func marshal(v any) (json.RawMessage, bool) {
	raw, err := json.Marshal(v)
	return raw, err == nil
}

func compact(raw json.RawMessage) json.RawMessage {
	var b bytes.Buffer
	if json.Compact(&b, raw) != nil {
		return raw
	}
	return b.Bytes()
}

func sortedSet(list []string) []string {
	out := slices.Clone(list)
	if out == nil {
		out = []string{}
	}
	sort.Strings(out)
	return slices.Compact(out)
}

// sortedItems sorts wire items by their compact JSON, without duplicates.
func sortedItems(items []json.RawMessage) []json.RawMessage {
	keyed := make([]string, 0, len(items))
	for _, it := range items {
		keyed = append(keyed, string(compact(it)))
	}
	keyed = sortedSet(keyed)
	out := make([]json.RawMessage, 0, len(keyed))
	for _, k := range keyed {
		out = append(out, json.RawMessage(k))
	}
	return out
}
