// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/contacts"
	"github.com/schotek/malachi/ui/internal/contactsctl"
)

// Preferences → Contacts (docs/plans/address-book.md W3) for the Qt
// window: the GTK client's ui/internal/window/preferences_contacts.go
// without its widgets, over contactsctl.PreferencesController and
// ui/internal/contacts' texts as they are. While the page shows
// (prefsEnter … prefsLeave) its state is "contacts.prefs": a section per
// account with the contacts capability in account order (its name and
// kind capsule, Sync Contacts, the consent row with Allow… or the Online
// Accounts advice, the books with their checkboxes, a CardDAV server's
// note), or the empty state; prefsSync {accountId, on}, prefsVisible {id,
// on} and prefsAllow {accountId} change it, each shown at once and undone
// when the daemon refuses it, the refusal as "contacts.prefsToast".
// Recipient Suggestions (contacts-suggest-scope) is the application's
// own setting (core/preferencesmodel.h), drawn after the accounts as GTK
// does.

// The kinds of the page's events (contactsbridge.h).
const (
	eventContactsPrefs      = "contacts.prefs"
	eventContactsPrefsToast = "contacts.prefsToast"
)

// contactsPrefs is the page while it shows.
type contactsPrefs struct {
	ctl     *contactsctl.PreferencesController
	lastErr string
}

// prefsEnter makes the page's controller as the page shows
// (bindContacts); a page shown already is published again.
func (c *ContactsBridge) prefsEnter() {
	if c.prefs != nil {
		c.publishPrefs()
		return
	}
	p := &contactsPrefs{ctl: contactsctl.NewPreferencesController(c.opts())}
	p.ctl.OnChange = func() {
		if c.prefs != p {
			return
		}
		// The last refusal as a toast, once (contactsPrefs.render).
		if e := p.ctl.Error(); e != p.lastErr {
			p.lastErr = e
			if e != "" {
				c.emit(eventContactsPrefsToast, textEvent{Text: e})
			}
		}
		c.publishPrefs()
	}
	p.ctl.OnSignIn = c.prefsSignIn
	c.prefs = p
	p.ctl.Start()
	c.publishPrefs()
}

// prefsLeave stops the page's controller as the window closes.
func (c *ContactsBridge) prefsLeave() bool {
	if c.prefs == nil {
		return false
	}
	c.prefs.ctl.Stop()
	c.prefs = nil
	c.publishPrefs()
	return true
}

// prefsSignIn is Allow… of a consent row (contactsSignIn): the
// application's browser sign-in with the contacts; the samples cannot
// sign in and say where the permission is given.
func (c *ContactsBridge) prefsSignIn(id api.AccountID) {
	if c.samples {
		c.emit(eventContactsPrefsToast, textEvent{Text: contacts.ConsentOnline(c.tr())})
		return
	}
	c.emit(eventContactsSignIn, accountEvent{Account: string(id)})
}

// prefsAction is an action of the page.
func (c *ContactsBridge) prefsAction(name string, a contactsArgs) bool {
	if c.prefs == nil {
		return false
	}
	ctl := c.prefs.ctl
	account := func() (contactsctl.PrefsAccount, bool) {
		for _, s := range ctl.Accounts() {
			if string(s.Account.ID) == a.AccountID {
				return s, true
			}
		}
		return contactsctl.PrefsAccount{}, false
	}
	switch name {
	case "prefsSync":
		s, ok := account()
		if !ok || s.SyncOn == a.On || ctl.Saving(s.Account.ID) {
			return false
		}
		ctl.SetSync(s.Account.ID, a.On)
	case "prefsVisible":
		for _, s := range ctl.Accounts() {
			for _, b := range s.Books {
				if string(b.ID) == a.ID {
					if b.Visible == a.On {
						return false
					}
					ctl.SetVisible(b.ID, a.On)
					return true
				}
			}
		}
		return false
	case "prefsAllow":
		s, ok := account()
		if !ok || !s.Consent || !s.SignIn {
			return false
		}
		ctl.Allow(s.Account.ID)
	default:
		return false
	}
	return true
}

// ContactsPrefsState is Preferences → Contacts: Shown while the page is
// entered, Loaded after the first answer; the page's texts
// (ui/internal/contacts), its sections, and Empty without an account
// that can have contacts.
type ContactsPrefsState struct {
	Shown      bool                   `json:"shown"`
	Loaded     bool                   `json:"loaded"`
	Title      string                 `json:"title"`
	SyncLabel  string                 `json:"syncLabel"`
	AllowLabel string                 `json:"allowLabel"`
	Empty      bool                   `json:"empty"`
	EmptyTitle string                 `json:"emptyTitle"`
	Accounts   []ContactsPrefsAccount `json:"accounts"`
}

// ContactsPrefsAccount is an account's section: its heading and capsule,
// Sync Contacts (Saving: its account.update runs), the consent row
// (Consent; its line, and SignIn when Allow… can fix it, else the Online
// Accounts advice as Online), the books, a CardDAV server's note.
type ContactsPrefsAccount struct {
	ID          string              `json:"id"`
	Title       string              `json:"title"`
	Badge       string              `json:"badge"`
	SyncOn      bool                `json:"syncOn"`
	Saving      bool                `json:"saving"`
	Consent     bool                `json:"consent"`
	ConsentText string              `json:"consentText"`
	SignIn      bool                `json:"signIn"`
	Online      string              `json:"online"`
	Note        string              `json:"note"`
	Books       []ContactsPrefsBook `json:"books"`
}

// ContactsPrefsBook is a book's row: its name (the server's text), how
// many contacts it has, its checkbox.
type ContactsPrefsBook struct {
	ID       string `json:"id"`
	Name     string `json:"name"`
	Subtitle string `json:"subtitle"`
	Visible  bool   `json:"visible"`
}

// PrefsState is the page's state.
func (c *ContactsBridge) PrefsState() ContactsPrefsState {
	tr := c.tr()
	out := ContactsPrefsState{Title: contacts.WindowTitle(tr), SyncLabel: contacts.SyncContacts(tr),
		AllowLabel: contacts.Allow(tr), EmptyTitle: contacts.NoContactAccounts(tr), Accounts: []ContactsPrefsAccount{}}
	if c.prefs == nil {
		return out
	}
	ctl := c.prefs.ctl
	out.Shown, out.Loaded, out.Empty = true, ctl.Loaded(), ctl.Empty()
	if !ctl.Loaded() {
		return out
	}
	for _, s := range ctl.Accounts() {
		a := ContactsPrefsAccount{ID: string(s.Account.ID), Title: s.Title, Badge: s.Badge, SyncOn: s.SyncOn,
			Saving: ctl.Saving(s.Account.ID), Consent: s.Consent, SignIn: s.SignIn, Books: []ContactsPrefsBook{}}
		if s.Consent {
			a.ConsentText = contacts.ConsentBanner(s.Title, tr)
			if !s.SignIn {
				a.Online = contacts.ConsentOnline(tr)
			}
		}
		if s.CardDAV {
			a.Note = contacts.CardDAVNote(tr)
		}
		for _, b := range s.Books {
			a.Books = append(a.Books, ContactsPrefsBook{ID: string(b.ID), Name: contacts.BookName(b, tr),
				Subtitle: contacts.ContactCount(max(b.Count, 0), tr), Visible: b.Visible})
		}
		out.Accounts = append(out.Accounts, a)
	}
	return out
}

func (c *ContactsBridge) publishPrefs() {
	c.schedule(&c.prefsOut, eventContactsPrefs, func() any { return c.PrefsState() })
}
