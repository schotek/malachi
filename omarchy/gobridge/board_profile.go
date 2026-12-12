// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"log/slog"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/assistantpanel"
	"github.com/schotek/malachi/ui/internal/calendar"
)

// Preferences → AI → About You (the GTK client's preferences_profile.go
// bindProfile, profileGroup, profileField) without its widgets: the
// grammatical gender the user writes in, what they wrote about
// themselves, a note for each mail and Jira account, the switch that
// shares the profile with apps over MCP, and the notes an assistant
// proposed (Suggested by the Assistant). Everything goes through the GTK
// client's own assistantpanel.ProfileStore; the texts are
// assistant.ProfileTexts. The store lives with the board's preferences
// (nil for the samples and without a daemon) and is read again as the
// Preferences come up (prefsEnter, the dialog's Refresh), and while they
// show on notify.assistantProfileChanged, notify.accountsChanged and the
// connection coming (the Assistant's profileState).
//
// The rows go to the window inside the board's preferences
// (BoardPrefs.About, the event "board.prefs"). A text field is the
// window's own; what it holds comes back as profileType {row, text}
// ("text", or "note:<accountId>") on every change, and is saved after a
// second of quiet, when the field is left (profileFlush {row}) and when
// the page goes (prefsLeave), and only when it differs from what the
// daemon has; a row shows what was typed until the daemon has it, so a
// change of the store never overwrites typing. prefsSet takes "gender"
// {value: the position in the choices} and "share" {on};
// profileResolve {id, accept, edited, text} saves (accept, with the
// user's text when edited) or dismisses a proposal.

// profileSaveDelay is the quiet after typing before the text is saved
// (preferences_profile.go).
const profileSaveDelay = time.Second

// profileNotePreviewRunes caps the note an account's row shows as its
// subtitle (preferences_profile.go).
const profileNotePreviewRunes = 40

// The profile's text fields: the user's text, and "note:" with an
// account's id.
const (
	profileFieldText  = "text"
	profileNotePrefix = "note:"
)

// profileGenders are the choices of I Write As, in this order
// (preferences_profile.go).
var profileGenders = []api.ProfileGender{api.GenderUnset, api.GenderMasculine, api.GenderFeminine, api.GenderNeutral}

// AboutYouField is a text field of About You: Field its name for
// profileType and profileFlush, Text what it holds (typing not saved yet,
// else the daemon's), Subtitle an account note's first characters (No
// Note for none), Counter the characters of Limit.
type AboutYouField struct {
	Field       string `json:"field"`
	Title       string `json:"title"`
	Subtitle    string `json:"subtitle"`
	Text        string `json:"text"`
	Placeholder string `json:"placeholder"`
	Counter     string `json:"counter"`
	Limit       int    `json:"limit"`
}

// AboutYouProposal is a note an assistant proposed: Subtitle where it came
// from (and its account), Limit the most characters an edit may have.
type AboutYouProposal struct {
	ID       string `json:"id"`
	Text     string `json:"text"`
	Subtitle string `json:"subtitle"`
	Limit    int    `json:"limit"`
}

// AboutYouProposals is the group Suggested by the Assistant (shown with
// rows only): Save, Edit and Dismiss are a proposal's buttons;
// ProposalTitle and Cancel its Edit… question's heading and other button.
type AboutYouProposals struct {
	Title         string             `json:"title"`
	Rows          []AboutYouProposal `json:"rows"`
	Save          string             `json:"save"`
	Edit          string             `json:"edit"`
	Dismiss       string             `json:"dismiss"`
	ProposalTitle string             `json:"proposalTitle"`
	Cancel        string             `json:"cancel"`
}

// AboutYou is Preferences → AI's About You and its proposals: Shown false
// hides both (no store, or a daemon without the profile), Enabled false
// dims About You (not read yet); Edit is the label of a text field's
// Edit….
type AboutYou struct {
	Shown       bool              `json:"shown"`
	Enabled     bool              `json:"enabled"`
	Title       string            `json:"title"`
	Description string            `json:"description"`
	Gender      BoardPrefChoice   `json:"gender"`
	Text        AboutYouField     `json:"text"`
	Notes       []AboutYouField   `json:"notes"`
	Share       BoardPrefSwitch   `json:"share"`
	Edit        string            `json:"edit"`
	Pending     AboutYouProposals `json:"pending"`
}

// profileDraft is what a field holds that the daemon does not have yet:
// seq counts the changes (a write's answer drops only the text it wrote),
// timer the quiet's generation, saving the text on its way.
type profileDraft struct {
	text   string
	seq    int
	timer  int
	saving bool
}

// initProfile makes the profile's store over the daemon; none for the
// samples or without one. It reads nothing before the Preferences show.
func (b *BoardBridge) initProfile() {
	if b.samples || b.rpc == nil || b.profile != nil {
		return
	}
	s := assistantpanel.NewProfileStore(b.rpc, b.loop, slog.New(slog.DiscardHandler))
	s.OnChange = b.profileChanged
	b.profile = s
	b.drafts = map[string]*profileDraft{}
	b.profileWatchers = map[int]func(){}
}

// profileChanged is the store's change: the Preferences' rows, and
// whoever watches it (watchProfile).
func (b *BoardBridge) profileChanged() {
	b.prefsChanged()
	for _, f := range b.profileWatchers {
		f()
	}
}

// watchProfile calls f after every change of the profile until the
// returned function (the Assistant's panel: its proposal cards and the
// button of its header, assistant_panel_profile.go). While anyone
// watches, the profile is read again on the window's notifications as
// while the Preferences show, and it is read once now.
func (b *BoardBridge) watchProfile(f func()) (remove func()) {
	if b.profile == nil || b.stopped {
		return func() {}
	}
	id := b.nextWatcher
	b.nextWatcher++
	b.profileWatchers[id] = f
	b.profile.Refresh()
	return func() { delete(b.profileWatchers, id) }
}

// refreshProfile reads the profile again while the Preferences show or
// the panel watches it (the window's notifications and the connection).
func (b *BoardBridge) refreshProfile() {
	if b.profile != nil && (b.prefsShown || len(b.profileWatchers) > 0) && !b.stopped {
		b.profile.Refresh()
	}
}

// profileNoteKind reports an account that can have a note
// (api.ProfileNoteKinds).
func profileNoteKind(a api.Account) bool {
	k := a.Config.Protocol()
	for _, n := range api.ProfileNoteKinds {
		if k == n {
			return true
		}
	}
	return false
}

// profileNotePreview is an account row's subtitle: the note's first
// characters on one line, noNote for none.
func profileNotePreview(note, noNote string) string {
	line := strings.Join(strings.Fields(note), " ")
	if line == "" {
		return noNote
	}
	if utf8.RuneCountInString(line) <= profileNotePreviewRunes {
		return line
	}
	r := []rune(line)
	return strings.TrimSpace(string(r[:profileNotePreviewRunes])) + "…"
}

// profileNeedsSave says whether a field's text differs from what the
// daemon stored (the daemon trims, so trailing spaces alone do not count).
func profileNeedsSave(text, stored string) bool {
	return strings.TrimSpace(text) != strings.TrimSpace(stored)
}

// capRunes cuts s to at most n characters.
func capRunes(s string, n int) string {
	if n <= 0 || utf8.RuneCountInString(s) <= n {
		return s
	}
	return string([]rune(s)[:n])
}

// profileAccounts are the accounts that can have a note, as the store last
// listed them.
func (b *BoardBridge) profileAccounts() []api.Account {
	var keep []api.Account
	for _, a := range b.profile.Accounts() {
		if profileNoteKind(a) {
			keep = append(keep, a)
		}
	}
	return keep
}

// storedField is what the daemon has of a field; ok false for a field
// that is none (an account that cannot have a note).
func (b *BoardBridge) storedField(field string) (text string, limit int, ok bool) {
	s := b.profile
	if field == profileFieldText {
		return s.Stored().Text, s.Limits().Text, true
	}
	id, isNote := strings.CutPrefix(field, profileNotePrefix)
	if !isNote || id == "" {
		return "", 0, false
	}
	for _, a := range b.profileAccounts() {
		if string(a.ID) == id {
			return b.storedNote(a.ID), s.Limits().AccountNote, true
		}
	}
	return "", 0, false
}

func (b *BoardBridge) storedNote(id api.AccountID) string {
	for _, n := range b.profile.Stored().Accounts {
		if n.AccountID == id {
			return n.Note
		}
	}
	return ""
}

// shownField is a field's text: typing not saved yet, else the daemon's.
func (b *BoardBridge) shownField(field, stored string) string {
	if d := b.drafts[field]; d != nil {
		return d.text
	}
	return stored
}

// aboutYou is the group now (profileGroup.refresh): hidden for an older
// daemon, dimmed until the profile is read.
func (b *BoardBridge) aboutYou() AboutYou {
	s := b.profile
	if s == nil {
		return AboutYou{}
	}
	tr := b.tr()
	t := assistant.ProfileTexts(tr)
	if s.Loaded() && !s.Supported() {
		return AboutYou{}
	}
	enabled := s.Loaded() && s.Supported()
	p := s.Stored()
	out := AboutYou{Shown: true, Enabled: enabled, Title: t.Group, Description: t.GroupDescription, Edit: t.Edit}
	labels := []string{t.GenderUnset, t.GenderMasculine, t.GenderFeminine, t.GenderNeutral}
	gender := BoardPrefChoice{Title: t.GenderRow, Options: labels, Enabled: enabled}
	for i, g := range profileGenders {
		gender.Values = append(gender.Values, i)
		if g == p.Gender {
			gender.Index = i
		}
	}
	out.Gender = gender
	field := func(name, title, subtitle, stored, placeholder string, limit int) AboutYouField {
		text := b.shownField(name, stored)
		return AboutYouField{Field: name, Title: title, Subtitle: subtitle, Text: text, Placeholder: placeholder,
			Counter: assistant.ProfileCounter(tr, utf8.RuneCountInString(text), limit), Limit: limit}
	}
	out.Text = field(profileFieldText, t.Group, "", p.Text, t.TextPlaceholder, s.Limits().Text)
	out.Notes = []AboutYouField{}
	for _, a := range b.profileAccounts() {
		name := profileNotePrefix + string(a.ID)
		note := b.storedNote(a.ID)
		// The row's subtitle follows what the field holds.
		preview := profileNotePreview(b.shownField(name, note), t.NoNote)
		out.Notes = append(out.Notes, field(name, a.Config.Name, preview, note, t.NotePlaceholder, s.Limits().AccountNote))
	}
	out.Share = BoardPrefSwitch{Title: t.ShareRow, Subtitle: t.ShareSubtitle, On: p.ShareWithMCP, Enabled: enabled}
	out.Pending = AboutYouProposals{Title: t.Pending, Rows: []AboutYouProposal{}, Save: t.Save, Edit: t.Edit,
		Dismiss: t.Dismiss, ProposalTitle: t.ProposalTitle, Cancel: calendar.Cancel(tr)}
	for _, q := range s.Proposals() {
		out.Pending.Rows = append(out.Pending.Rows, AboutYouProposal{ID: q.ID, Text: q.Text,
			Subtitle: b.proposalSubtitle(t, q), Limit: s.Limits().Proposal})
	}
	return out
}

// proposalSubtitle is where a proposal came from, and its account.
func (b *BoardBridge) proposalSubtitle(t assistant.ProfileStrings, q api.ProfileProposal) string {
	from := t.FromOtherApp
	if q.Source == api.ProfileFromPanel {
		from = t.FromPanel
	}
	if q.AccountID == "" {
		return from
	}
	name := string(q.AccountID)
	for _, a := range b.profileAccounts() {
		if a.ID == q.AccountID && a.Config.Name != "" {
			name = a.Config.Name
		}
	}
	return from + " · " + strings.Replace(t.AccountProposal, "%s", name, 1)
}

// profileUsable: the store is there, read, and the daemon has the
// profile.
func (b *BoardBridge) profileUsable() bool {
	s := b.profile
	return s != nil && !b.stopped && s.Loaded() && s.Supported()
}

// profileSet is a choice or a switch of About You changed: "gender" (the
// position in profileGenders) or "share".
func (b *BoardBridge) profileSet(row string, on bool, value int) bool {
	if !b.profileUsable() {
		return false
	}
	s := b.profile
	switch row {
	case "gender":
		if value < 0 || value >= len(profileGenders) || profileGenders[value] == s.Stored().Gender {
			return false
		}
		g := profileGenders[value]
		s.Set(api.AssistantProfileSetParams{Gender: &g}, b.profileWritten)
		return true
	case "share":
		if on == s.Stored().ShareWithMCP {
			return false
		}
		s.Set(api.AssistantProfileSetParams{ShareWithMCP: &on}, b.profileWritten)
		return true
	}
	return false
}

// profileType is what a field holds now: kept (cut to its limit) and
// saved after a second of quiet.
func (b *BoardBridge) profileType(field, text string) bool {
	if !b.profileUsable() {
		return false
	}
	_, limit, ok := b.storedField(field)
	if !ok {
		return false
	}
	d := b.drafts[field]
	if d == nil {
		d = &profileDraft{}
		b.drafts[field] = d
	}
	d.text = capRunes(text, limit)
	d.seq++
	d.timer++
	gen := d.timer
	b.loop.After(profileSaveDelay, func() {
		if cur := b.drafts[field]; cur == d && d.timer == gen && !b.stopped {
			b.profileFlush(field)
		}
	})
	b.prefsChanged()
	return true
}

// profileFlush saves what a field holds now when it differs from the
// daemon's (the quiet passed, the field was left, the page went).
func (b *BoardBridge) profileFlush(field string) bool {
	d := b.drafts[field]
	if d == nil || b.profile == nil || b.stopped {
		return false
	}
	d.timer++
	if d.saving {
		// Its write is on its way; what was typed since goes after it.
		return true
	}
	stored, _, ok := b.storedField(field)
	if !ok || !profileNeedsSave(d.text, stored) {
		delete(b.drafts, field)
		b.prefsChanged()
		return true
	}
	text, seq := d.text, d.seq
	d.saving = true
	done := func(err error) {
		d.saving = false
		if b.drafts[field] != d {
			return
		}
		if d.seq != seq {
			// Typed on while it was written: that goes now.
			b.profileFlush(field)
			return
		}
		delete(b.drafts, field)
		b.profileWritten(err)
	}
	p := api.AssistantProfileSetParams{}
	if field == profileFieldText {
		p.Text = &text
	} else {
		id := api.AccountID(strings.TrimPrefix(field, profileNotePrefix))
		p.Accounts = []api.ProfileAccountNote{{AccountID: id, Note: text}}
	}
	b.profile.Set(p, done)
	return true
}

// flushProfile saves every field's typing (the page went).
func (b *BoardBridge) flushProfile() {
	for field := range b.drafts {
		b.profileFlush(field)
	}
}

// profileResolve saves (accept; with text when edited) or dismisses a
// proposal.
func (b *BoardBridge) profileResolve(id string, accept, edited bool, text string) bool {
	if !b.profileUsable() {
		return false
	}
	if _, ok := b.profile.Proposal(id); !ok {
		return false
	}
	var edit *string
	if accept && edited {
		t := capRunes(text, b.profile.Limits().Proposal)
		edit = &t
	}
	b.profile.Resolve(id, accept, edit, b.profileWritten)
	return true
}

// profileWritten follows a write: a refused one shows what is stored
// again (there is no msgid for its reason; GTK beeps).
func (b *BoardBridge) profileWritten(err error) {
	if b.stopped {
		return
	}
	b.prefsChanged()
}
