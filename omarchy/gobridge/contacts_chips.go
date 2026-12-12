// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"slices"
	"strconv"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/contacts"
	"github.com/schotek/malachi/ui/internal/contactsctl"
)

// The address chips' contacts item (W2, docs/plans/address-book.md A12)
// for the Qt windows: the GTK client's ui/internal/window/
// contacts_chips.go without its widgets, over contactsctl.Lookup and
// ui/internal/contacts' texts as they are. Show Contact for an address a
// visible book has exactly (contact.lookup, never by name), else Add to
// Contacts… when some book can take a new contact: a small sheet over
// the window with the header's name prefilled and selected (contacts.
// AddFromChip); nothing is saved before Add, More Details… opens the
// whole form in the Contacts window.
//
// One state for the application (chipContacts): the reading pane and the
// message windows ask through it (chipsWatch {key, addresses}: key is the
// message's id), capped at chipContactsHeaders; "contacts.chips" carries
// each watched header's items, "contacts.adder" the open sheet (one at a
// time, owned by the window that opened it: "main" or "window:…"), and
// "contacts.chipToast" its Contact added. With MALACHI_CONTACTS_SAMPLES
// it talks to the sample daemon the Contacts window shares.

// The kinds of the chips' events (contactsbridge.h).
const (
	eventContactsChips     = "contacts.chips"
	eventContactsAdder     = "contacts.adder"
	eventContactsChipToast = "contacts.chipToast"
)

// chipContactsHeaders caps the headers whose chips follow the lookup's
// answers (contacts_chips.go): the shown message and a few message
// windows; an older header asks again when it shows.
const chipContactsHeaders = 64

// chipContacts is the lookup with the books and accounts it decides by
// (contacts_chips.go chipContacts).
type chipContacts struct {
	lookup   *contactsctl.Lookup
	books    []api.AddressBook
	accounts []api.Account
	loaded   bool
	gen      int
	// headers are the watched headers, the most recent last.
	headers []*chipHeader
	// asked counts the lookup's keys: a header whose addresses grew (a
	// row unfolded, Cc arrived with the message) asks under a new one,
	// as contactsctl.Lookup asks a key once.
	asked int

	out, adderOut channel
	adder         *chipAdder
	adders        int
}

// chipHeader is a header of the windows: its key (the message's id), the
// lookup's key it asked under and the addresses it shows.
type chipHeader struct {
	key     string
	lookup  string
	account api.AccountID
	addrs   []string
}

// chipAdder is the open Add to Contacts… sheet.
type chipAdder struct {
	st      contacts.AddFromChip
	owner   string
	key     int
	saving  bool
	problem string
}

// chipsState makes the chips' state and lists the books, on first use
// (Window.chipState).
func (c *ContactsBridge) chipsState() *chipContacts {
	if c.chips != nil {
		return c.chips
	}
	ch := &chipContacts{}
	c.chips = ch
	ch.lookup = contactsctl.NewLookup(c.opts())
	ch.lookup.OnChange = func(string) { c.publishChips() }
	c.chipsRefresh()
	return ch
}

// contactsCall runs a method off the loop and hands done its error on it
// (chipContacts.call).
func (c *ContactsBridge) contactsCall(method string, params, result any, timeout time.Duration, done func(*api.Error)) {
	caller := c.call
	go func() {
		ctx, cancel := context.WithTimeout(context.Background(), timeout)
		defer cancel()
		e := contactsctl.AsError(caller.Call(ctx, method, params, result))
		c.loop.Post(func() {
			if !c.stopped {
				done(e)
			}
		})
	}()
}

// chipsRefresh lists the accounts and the books; the chips follow
// (chipContacts.refresh).
func (c *ContactsBridge) chipsRefresh() {
	ch := c.chips
	ch.gen++
	gen := ch.gen
	var accounts api.AccountListResult
	c.contactsCall(api.MethodAccountList, api.AccountListParams{}, &accounts, contactsctl.DefaultCallTimeout, func(e *api.Error) {
		if c.chips != ch || gen != ch.gen {
			return
		}
		if e == nil {
			ch.accounts = accounts.Accounts
		}
		var books api.AddressBookListResult
		c.contactsCall(api.MethodAddressBookList, api.AddressBookListParams{}, &books, contactsctl.DefaultCallTimeout, func(e *api.Error) {
			if c.chips != ch || gen != ch.gen {
				return
			}
			if e != nil {
				// No book is a safe answer: Add to Contacts… is not
				// offered, Show Contact still is.
				ch.books, ch.loaded = nil, false
			} else {
				ch.books, ch.loaded = books.Books, true
			}
			c.publishChips()
		})
	})
}

// chipsWatch follows a header's chips and asks for its addresses
// (chipContacts.watch).
func (c *ContactsBridge) chipsWatch(key, account string, addresses []string) bool {
	if key == "" {
		return false
	}
	ch := c.chipsState()
	if !ch.loaded && ch.gen > 0 {
		// The last listing failed (no daemon yet): try again.
		c.chipsRefresh()
	}
	var addrs []string
	for _, a := range addresses {
		if n := contactsctl.NormalAddress(a); n != "" && !slices.Contains(addrs, n) {
			addrs = append(addrs, n)
		}
	}
	i := slices.IndexFunc(ch.headers, func(h *chipHeader) bool { return h.key == key })
	var h *chipHeader
	if i >= 0 {
		h = ch.headers[i]
		ch.headers = slices.Delete(ch.headers, i, i+1)
	} else {
		h = &chipHeader{key: key}
	}
	h.account = api.AccountID(account)
	grown := h.lookup == ""
	for _, a := range addrs {
		if !slices.Contains(h.addrs, a) {
			h.addrs = append(h.addrs, a)
			grown = true
		}
	}
	if grown {
		ch.asked++
		h.lookup = key + "#" + strconv.Itoa(ch.asked)
	}
	ch.headers = append(ch.headers, h)
	if len(ch.headers) > chipContactsHeaders {
		ch.headers = ch.headers[len(ch.headers)-chipContactsHeaders:]
	}
	ch.lookup.Ask(h.lookup, h.addrs)
	c.publishChips()
	return true
}

// chipsAskAll asks again for every watched header (after Invalidate).
func (c *ContactsBridge) chipsAskAll() {
	for _, h := range c.chips.headers {
		c.chips.lookup.Ask(h.lookup, h.addrs)
	}
}

// chipsChanged is notify.contactsChanged: every answer is forgotten, the
// books listed again and the chips on show ask again (contactsChanged).
func (c *ContactsBridge) chipsChanged() {
	if c.chips == nil {
		return
	}
	c.chips.lookup.Invalidate()
	c.chipsRefresh()
	c.chipsAskAll()
	c.publishChips()
}

// chipHeaderOf is the watched header of key (nil none).
func (c *ContactsBridge) chipHeaderOf(key string) *chipHeader {
	if c.chips == nil {
		return nil
	}
	i := slices.IndexFunc(c.chips.headers, func(h *chipHeader) bool { return h.key == key })
	if i < 0 {
		return nil
	}
	return c.chips.headers[i]
}

// chipItem is the contacts item of an address of key's header
// (chipContacts.item).
func (c *ContactsBridge) chipItem(key, address string) (contacts.ChipItem, api.ContactID) {
	h := c.chipHeaderOf(key)
	if h == nil {
		return contacts.ChipNone, ""
	}
	return c.chips.lookup.Item(h.lookup, address, c.chips.books)
}

// ChipItemState is an address's contacts item: "show" (Show Contact) or
// "add" (Add to Contacts…), with its text.
type ChipItemState struct {
	Item string `json:"item"`
	Text string `json:"text"`
}

// ChipsState is every watched header's items by its key, each by the
// address as contact.lookup's keys are (contactsctl.NormalAddress); an
// address without an item (no answer yet, no book) is not listed.
type ChipsState struct {
	Headers map[string]map[string]ChipItemState `json:"headers"`
}

// ChipsState is the chips' state.
func (c *ContactsBridge) ChipsState() ChipsState {
	out := ChipsState{Headers: map[string]map[string]ChipItemState{}}
	if c.chips == nil {
		return out
	}
	tr := c.tr()
	for _, h := range c.chips.headers {
		items := map[string]ChipItemState{}
		for _, a := range h.addrs {
			item, _ := c.chips.lookup.Item(h.lookup, a, c.chips.books)
			switch item {
			case contacts.ChipShow:
				items[a] = ChipItemState{Item: "show", Text: contacts.ChipItemText(item, tr)}
			case contacts.ChipAdd:
				items[a] = ChipItemState{Item: "add", Text: contacts.ChipItemText(item, tr)}
			}
		}
		out.Headers[h.key] = items
	}
	return out
}

func (c *ContactsBridge) publishChips() {
	c.schedule(&c.chipsState().out, eventContactsChips, func() any { return c.ChipsState() })
}

// --- the chip's item -------------------------------------------------------------

// chipShow is Show Contact: the Contacts window on the address's contact.
func (c *ContactsBridge) chipShow(key, address string) bool {
	item, id := c.chipItem(key, address)
	if item != contacts.ChipShow || id == "" {
		return false
	}
	return c.showContact(id)
}

// chipAdd opens Add to Contacts… for an address of key's header over the
// owner's window, prefilled with the header's name (addToContacts).
func (c *ContactsBridge) chipAdd(a contactsArgs) bool {
	item, _ := c.chipItem(a.ID, a.Address)
	if item != contacts.ChipAdd {
		return false
	}
	ch := c.chips
	account := api.AccountID(a.AccountID)
	if account == "" {
		if h := c.chipHeaderOf(a.ID); h != nil {
			account = h.account
		}
	}
	ch.adders++
	ch.adder = &chipAdder{
		st:    contacts.NewAddFromChip(api.Address{Name: a.Name, Address: a.Address}, account, ch.books, ch.accounts, c.tr()),
		owner: trimmedOwner(a.Text),
		key:   ch.adders,
	}
	c.publishAdder()
	return true
}

// adderAction is an action of the open sheet: adderName {text},
// adderAddress {text}, adderBook {index}, adderSave, adderMore,
// adderClose.
func (c *ContactsBridge) adderAction(name string, a contactsArgs) bool {
	if c.chips == nil || c.chips.adder == nil {
		return false
	}
	ad := c.chips.adder
	switch name {
	case "adderName":
		ad.st.Name = a.Text
	case "adderAddress":
		ad.st.Address = a.Text
	case "adderBook":
		if a.Index < 0 || a.Index >= len(ad.st.Books) {
			return false
		}
		ad.st.Book = ad.st.Books[a.Index].Book
	case "adderSave":
		return c.adderSave()
	case "adderMore":
		// More Details…: the whole form with the same values, in the
		// Contacts window (contacts_entry.go newContactFrom).
		form := ad.st.Form()
		c.chips.adder = nil
		c.publishAdder()
		c.open()
		c.leaveForm(func() {
			if form.Book == "" {
				form.Book = c.win.NewContactBook()
			}
			c.beginNew(form.Book, form)
		})
		return true
	case "adderClose":
		c.chips.adder = nil
	default:
		return false
	}
	c.publishAdder()
	return true
}

// adderSave is Add: contact.create of the form in the chosen book; the
// sheet closes and says Contact added, or shows why it could not.
func (c *ContactsBridge) adderSave() bool {
	ch := c.chips
	ad := ch.adder
	if ad.saving || !ad.st.CanAdd() {
		return false
	}
	ad.saving, ad.problem = true, ""
	c.publishAdder()
	form := ad.st.Form()
	p := api.ContactCreateParams{BookID: form.Book, Card: form.Card()}
	account := c.chipAccountLabel(form.Book)
	var r api.ContactCreateResult
	c.contactsCall(api.MethodContactCreate, p, &r, contactsctl.WriteTimeout, func(e *api.Error) {
		ad.saving = false
		if ch.adder != ad {
			return
		}
		if e != nil {
			ad.problem = c.opts().ErrorMessage(e, account, "")
			c.publishAdder()
			return
		}
		ch.adder = nil
		c.publishAdder()
		c.emit(eventContactsChipToast, chipToastEvent{Owner: ad.owner, Text: contacts.ContactAdded(c.tr())})
		ch.lookup.Invalidate()
		c.chipsAskAll()
		c.publishChips()
	})
	return true
}

// chipAccountLabel is the label of the account of a book ("" unknown).
func (c *ContactsBridge) chipAccountLabel(book api.AddressBookID) string {
	for _, b := range c.chips.books {
		if b.ID != book {
			continue
		}
		for i := range c.chips.accounts {
			if c.chips.accounts[i].ID == b.AccountID {
				return contacts.AccountLabel(&c.chips.accounts[i], c.tr())
			}
		}
	}
	return ""
}

// chipToastEvent is a sentence for the owner's window.
type chipToastEvent struct {
	Owner string `json:"owner"`
	Text  string `json:"text"`
}

// AdderState is Add to Contacts…: Open while a sheet is up, over Owner's
// window; Key a new number for each sheet (its fields are made anew);
// the texts (ui/internal/contacts), the fields as typed, the books a new
// contact can go to with the chosen one, whether Add may save, a save
// running and why the last failed.
type AdderState struct {
	Open       bool     `json:"open"`
	Owner      string   `json:"owner"`
	Key        int      `json:"key"`
	Title      string   `json:"title"`
	NameLabel  string   `json:"nameLabel"`
	Name       string   `json:"name"`
	SelectName bool     `json:"selectName"`
	Warning    string   `json:"warning"`
	EmailLabel string   `json:"emailLabel"`
	Address    string   `json:"address"`
	BookLabel  string   `json:"bookLabel"`
	Books      []string `json:"books"`
	Book       int      `json:"book"`
	MoreLabel  string   `json:"moreLabel"`
	AddLabel   string   `json:"addLabel"`
	CanAdd     bool     `json:"canAdd"`
	Saving     bool     `json:"saving"`
	Problem    string   `json:"problem"`
}

// AdderState is the sheet's state.
func (c *ContactsBridge) AdderState() AdderState {
	if c.chips == nil || c.chips.adder == nil {
		return AdderState{Books: []string{}}
	}
	ad := c.chips.adder
	tr := c.tr()
	out := AdderState{Open: true, Owner: ad.owner, Key: ad.key, Title: contacts.AddTitle(tr),
		NameLabel: contacts.NameLabel(tr), Name: ad.st.Name, SelectName: ad.st.SelectName, Warning: ad.st.Warning,
		EmailLabel: contacts.EmailLabel(tr), Address: ad.st.Address, BookLabel: contacts.BookLabel(tr),
		Books: []string{}, MoreLabel: contacts.MoreDetails(tr), AddLabel: contacts.Add(tr),
		CanAdd: !ad.saving && ad.st.CanAdd(), Saving: ad.saving, Problem: ad.problem}
	for i, b := range ad.st.Books {
		out.Books = append(out.Books, b.Text)
		if b.Book == ad.st.Book {
			out.Book = i
		}
	}
	return out
}

func (c *ContactsBridge) publishAdder() {
	c.schedule(&c.chipsState().adderOut, eventContactsAdder, func() any { return c.AdderState() })
}

// chipsArgs are chipsWatch's arguments: the header's key, its account and
// every address it shows.
type chipsArgs struct {
	ID        string   `json:"id"`
	AccountID string   `json:"accountId"`
	Addresses []string `json:"addresses"`
}

// trimmedOwner is a window's name as the sheet's owner ("main" when none).
func trimmedOwner(s string) string {
	if s = strings.TrimSpace(s); s == "" {
		return "main"
	}
	return s
}
