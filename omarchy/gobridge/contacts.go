// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/base64"
	"encoding/json"
	"fmt"
	"slices"
	"strconv"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/accountservices"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/contacts"
	"github.com/schotek/malachi/ui/internal/contactsctl"
)

// The Contacts window (docs/plans/address-book.md W1, W4–W6) for the Qt
// window: the GTK client's ui/internal/window/contacts_window.go,
// contacts_detail.go, contacts_form.go, contacts_photos.go,
// contacts_consent.go, contacts_sync_offer.go, contacts_quit.go and
// contacts_entry.go without their widgets, over ui/internal/contactsctl's
// controllers and ui/internal/contacts' texts as they are:
//
//   - the window's controller (contactsctl.WindowController: the sidebar
//     of books, the paged list, the search, the consent banners, the sync
//     offers, the status line) and the contact's (ContactController: the
//     detail, the form, Done, Delete Contact…, the conflict's Reload),
//     made as the window opens ("open") and stopped as it closes;
//   - one state, "contacts.state" (ContactsState), every change; the
//     photos of the contacts on show as "contacts.photos" (a data: URL by
//     contact id, contactsctl.Photos as contact_photos.go feeds it);
//   - the questions ("contacts.question", owner "window" or "quit"; in the
//     Calendar's shape, questions.go), answered with answerQuestion; those
//     of a window that went are withdrawn ("contacts.questionClosed");
//   - what leaves the window: Write Email ("contacts.compose"), Show Mail
//     ("contacts.showMail"), Copy ("contacts.copy"), a website after Open
//     This Link? ("contacts.openLink"), Allow… of a consent banner
//     ("contacts.signIn": account.oauthStart with contacts, which the
//     application runs as it does every browser sign-in), Open
//     Preferences… ("contacts.openPreferences"), the window raised
//     ("contacts.show") or gone ("contacts.closed"), Quit's answer
//     ("contacts.quit").
//
// notify.contactsChanged and notify.accountsChanged reload the window
// (contacts_notify.go). MALACHI_CONTACTS_SAMPLES' in-memory daemon
// (contactsctl.SampleCaller) stands in for the daemon over the samples.
//
// The ways in from elsewhere (contacts_entry.go: an address chip's Show
// Contact and Add to Contacts' More Details…) are the actions showContact
// {id} and newContactFrom {name, address, bookId}: each opens the window.
// The address chips' item itself is contacts_chips.go's, Preferences →
// Contacts contacts_prefs.go's.

// The kinds of the events (contactsbridge.h).
const (
	eventContactsState           = "contacts.state"
	eventContactsPhotos          = "contacts.photos"
	eventContactsToast           = "contacts.toast"
	eventContactsQuestion        = "contacts.question"
	eventContactsQuestionClosed  = "contacts.questionClosed"
	eventContactsShow            = "contacts.show"
	eventContactsClosed          = "contacts.closed"
	eventContactsSignIn          = "contacts.signIn"
	eventContactsCopy            = "contacts.copy"
	eventContactsCompose         = "contacts.compose"
	eventContactsShowMail        = "contacts.showMail"
	eventContactsOpenLink        = "contacts.openLink"
	eventContactsOpenPreferences = "contacts.openPreferences"
	eventContactsQuit            = "contacts.quit"
)

// The owners of a question: the window (Delete Contact…, the conflict,
// Discard Changes?, Open This Link?) and Quit's Discard Changes?
// (contacts_quit.go).
const (
	contactsOwnerWindow = "window"
	contactsOwnerQuit   = "quit"
)

// The photo hub's names of the window's two views (contacts_photos.go).
const (
	contactsListPhotos   = "contacts-list"
	contactsDetailPhotos = "contacts-detail"
)

// ContactsBridge is the Contacts window of the application, one at a
// time (contactsWin).
type ContactsBridge struct {
	host    Host
	loop    *Loop
	call    board.Caller
	samples bool
	stopped bool

	// win and contact are the open window's controllers (nil while it is
	// closed); photos the window's photo cache, made with them.
	win     *contactsctl.WindowController
	contact *contactsctl.ContactController
	photos  *contactsctl.Photos

	// lastErr and lastContactErr are the failures shown already as a
	// toast (render, renderDetail).
	lastErr, lastContactErr string
	// form, card and formKey name what the form's fields were built from
	// (contacts_form.go renderForm): a new key builds them anew.
	form    *contacts.Form
	card    *api.ContactCard
	formKey int
	// detailRef is the detail's photo (contacts_photos.go detailRef).
	detailRef contactsctl.ContactRef
	// quitAsking: Quit's question is up (ConfirmContactsQuit).
	quitAsking bool

	stateOut, photosOut channel

	// chips are the address chips' lookup and Add to Contacts…
	// (contacts_chips.go), made on first use; prefs Preferences →
	// Contacts while it shows (contacts_prefs.go).
	chips    *chipContacts
	prefs    *contactsPrefs
	prefsOut channel

	questions    map[int]contactsPending
	nextQuestion int
}

// contactsPending is a question asked and not answered yet.
type contactsPending struct {
	owner  string
	answer func(ok bool)
}

// NewContactsBridge is the Contacts window over host, its calls through
// call; with samples, MALACHI_CONTACTS_SAMPLES' in-memory daemon, whose
// writes notify the window as the daemon would. Nothing runs before the
// window opens.
func NewContactsBridge(host Host, loop *Loop, call board.Caller, samples bool) *ContactsBridge {
	c := &ContactsBridge{host: host, loop: loop, call: call, samples: samples, questions: map[int]contactsPending{}}
	if samples {
		s := contactsctl.NewSampleCaller(time.Now())
		s.Notify = func(method string, params json.RawMessage) {
			loop.Post(func() { c.Notify(method, params) })
		}
		c.call = s
	}
	return c
}

func (c *ContactsBridge) tr() translator { return translator{c.host} }

// opts are what every controller runs with (Window.contactsOptions): the
// loop, the catalogs, the birthdays' dates in the user's language and the
// usual sentence of a failed call.
func (c *ContactsBridge) opts() contactsctl.Options {
	return contactsctl.Options{
		Caller:  c.call,
		Loop:    c.loop,
		Tr:      c.tr(),
		Format:  c.host.Strftime,
		RPCText: func(what string, err error) string { return c.host.RPCText(what, FailureJSON(err)) },
		// A failed call says its method and code on stderr (no names or
		// addresses), as the app's other output.
		Log: appLog,
	}
}

// Opened reports an open window.
func (c *ContactsBridge) Opened() bool { return c.win != nil }

// --- the window ------------------------------------------------------------------

// open makes the window's controllers, or raises the open window
// (Window.OpenContacts, newContactsWindow).
func (c *ContactsBridge) open() {
	if c.win != nil {
		c.loop.Post(func() { c.emit(eventContactsShow, struct{}{}) })
		return
	}
	opts := c.opts()
	win := contactsctl.NewWindowController(opts)
	contact := contactsctl.NewContactController(opts, win.Book)
	c.win, c.contact = win, contact
	c.lastErr, c.lastContactErr = "", ""
	c.form, c.card, c.detailRef = nil, nil, contactsctl.ContactRef{}
	win.OnChange = func() {
		if c.win == win {
			c.publish()
		}
	}
	win.OnSelect = func(id api.ContactID) { contact.Open(id) }
	win.OnSignIn = c.signIn
	// The samples' accounts are invented: their Not Now stays in the
	// window (wireSyncOffers).
	if !c.samples {
		win.Dismissed = c.dismissed
		win.SetDismissed = func(list []string) {
			if raw, err := json.Marshal(list); err == nil {
				c.host.Setting(keyAccountServicesDismissed, raw)
			}
		}
	}
	contact.OnChange = func() {
		if c.contact == contact {
			c.publish()
		}
	}
	contact.OnQuestion = func(q contacts.Question, answer func(bool)) { c.ask(contactsOwnerWindow, q, answer) }
	contact.OnCreated = func(api.ContactID) { win.Reload() }
	contact.OnDeleted = func(api.ContactID) {
		win.Select("")
		win.Reload()
	}
	if c.photos == nil {
		c.photos = contactsctl.NewPhotos(contactsctl.Options{Caller: c.call, Loop: c.loop})
		c.photos.OnPhoto = func(string) { c.publishPhotos() }
	}
	win.Start()
	c.publish()
	// After the state: the window draws it as it is made.
	c.loop.Post(func() { c.emit(eventContactsShow, struct{}{}) })
}

// requestClose is the window's close (onClose): a form with changes asks
// Discard Changes? first.
func (c *ContactsBridge) requestClose() bool {
	if c.win == nil {
		return false
	}
	if c.contact.Dirty() {
		// Asked already: the question stays.
		if c.pending(contactsOwnerWindow) || c.pending(contactsOwnerQuit) {
			return true
		}
		contact := c.contact
		c.askDiscard(contactsOwnerWindow, func() {
			if c.contact == contact {
				c.closeNow()
			}
		})
		return true
	}
	c.closeNow()
	return true
}

// closeNow ends the controllers and lets the window go.
func (c *ContactsBridge) closeNow() {
	if c.win == nil {
		return
	}
	c.win.Stop()
	c.contact.Stop()
	c.win, c.contact = nil, nil
	c.form, c.card = nil, nil
	c.quitAsking = false
	if c.photos != nil {
		c.photos.Show(contactsListPhotos, nil, nil)
		c.photos.Show(contactsDetailPhotos, nil, nil)
	}
	c.withdraw(contactsOwnerWindow)
	c.withdraw(contactsOwnerQuit)
	c.publish()
	c.publishPhotos()
	c.emit(eventContactsClosed, struct{}{})
}

// dismissed is account-services-dismissed.
func (c *ContactsBridge) dismissed() []string {
	var list []string
	if raw := c.host.Setting(keyAccountServicesDismissed, nil); raw != nil {
		_ = json.Unmarshal(raw, &list)
	}
	return list
}

// signIn is Allow… of a consent banner (ContactsWindow.signIn): the
// application starts the browser sign-in with the contacts; the samples
// cannot sign in and say where the permission is given.
func (c *ContactsBridge) signIn(id api.AccountID) {
	if c.samples {
		c.emit(eventContactsToast, textEvent{Text: contacts.ConsentOnline(c.tr())})
		return
	}
	c.emit(eventContactsSignIn, accountEvent{Account: string(id)})
}

// Notify: notify.contactsChanged reloads the window and its contact, and
// asks the changed photos again (ContactsWindow.handle, photoHub.handle).
func (c *ContactsBridge) Notify(method string, params json.RawMessage) {
	if c.stopped || method != api.NotifyContactsChanged {
		return
	}
	n, ok := contactsctl.ContactsChanged(method, params)
	if c.photos != nil && ok {
		c.photos.Changed(n)
	}
	c.chipsChanged()
	if c.prefs != nil {
		c.prefs.ctl.Handle(method, params)
	}
	if c.win == nil {
		return
	}
	c.win.Handle(method, params)
	if ok {
		c.contact.ContactsChanged(n)
	}
}

// AccountsChanged is notify.accountsChanged: the window reloads.
func (c *ContactsBridge) AccountsChanged() {
	if c.stopped {
		return
	}
	// The chips' books and accounts (contactsAccountsChanged) and the
	// page's sections.
	if c.chips != nil {
		c.chipsRefresh()
	}
	if c.prefs != nil {
		c.prefs.ctl.Handle(api.NotifyAccountsChanged, nil)
	}
	if c.win == nil {
		return
	}
	c.win.Handle(api.NotifyAccountsChanged, nil)
}

// ConnectionChanged: after connecting, the window loads again and the
// photos are asked anew (Photos.Reset: the daemon restarted).
func (c *ContactsBridge) ConnectionChanged(connected bool) {
	if c.stopped || !connected {
		return
	}
	if c.photos != nil {
		c.photos.Reset()
	}
	c.chipsChanged()
	if c.prefs != nil {
		c.prefs.ctl.Handle(api.NotifyAccountsChanged, nil)
	}
	if c.win != nil {
		c.win.Reload()
		c.publish()
	}
}

// Stop ends it: no answer is taken any more.
func (c *ContactsBridge) Stop() {
	if c.stopped {
		return
	}
	if c.win != nil {
		c.win.Stop()
		c.contact.Stop()
		c.win, c.contact = nil, nil
	}
	if c.prefs != nil {
		c.prefs.ctl.Stop()
		c.prefs = nil
	}
	if c.chips != nil {
		c.chips.lookup.Invalidate()
		c.chips.adder = nil
	}
	c.stopped = true
	c.questions = map[int]contactsPending{}
}

// --- actions -------------------------------------------------------------------

// contactsArgs are the actions' arguments; each reads its own.
type contactsArgs struct {
	ID        string `json:"id"`
	AccountID string `json:"accountId"`
	Text      string `json:"text"`
	Kind      string `json:"kind"`
	Field     string `json:"field"`
	Part      string `json:"part"`
	Index     int    `json:"index"`
	Choice    int    `json:"choice"`
	First     int    `json:"first"`
	Last      int    `json:"last"`
	Name      string `json:"name"`
	Address   string `json:"address"`
	BookID    string `json:"bookId"`
	On        bool   `json:"on"`
}

// Action runs an action with its arguments' JSON; false when it was none
// or did nothing. confirmQuit is true when Quit may go on at once.
func (c *ContactsBridge) Action(name string, raw []byte) bool {
	if c.stopped {
		// Nothing left to ask before Quit.
		return name == "confirmQuit"
	}
	if name == "answerQuestion" {
		var a sigAnswerArgs
		if json.Unmarshal(raw, &a) != nil {
			return false
		}
		return c.answer(a.ID, a.Choice)
	}
	var a contactsArgs
	if len(raw) > 0 && json.Unmarshal(raw, &a) != nil {
		return false
	}
	switch name {
	case "open":
		c.open()
		return true
	case "close":
		return c.requestClose()
	case "confirmQuit":
		return c.confirmQuit()
	case "retranslate":
		c.publish()
		if c.chips != nil {
			c.publishChips()
			c.publishAdder()
		}
		c.publishPrefs()
		return true
	case "chipsWatch":
		var w chipsArgs
		if json.Unmarshal(raw, &w) != nil {
			return false
		}
		return c.chipsWatch(w.ID, w.AccountID, w.Addresses)
	case "chipShow":
		return c.chipShow(a.ID, a.Address)
	case "chipAdd":
		return c.chipAdd(a)
	case "prefsEnter":
		c.prefsEnter()
		return true
	case "prefsLeave":
		return c.prefsLeave()
	case "prefsSync", "prefsVisible", "prefsAllow":
		return c.prefsAction(name, a)
	case "showContact":
		return c.showContact(api.ContactID(a.ID))
	case "newContactFrom":
		return c.newContactFrom(a)
	}
	if strings.HasPrefix(name, "adder") {
		return c.adderAction(name, a)
	}
	if c.win == nil {
		return false
	}
	if strings.HasPrefix(name, "form") {
		return c.formAction(name, a)
	}
	win, contact := c.win, c.contact
	switch name {
	case "selectBook":
		book := api.AddressBookID(a.ID)
		if it, ok := contacts.Find(win.Items(), book); !ok || !it.Selectable() {
			return false
		}
		c.leaveForm(func() { win.SelectBook(book) })
	case "search":
		win.SetQuery(a.Text)
	case "select":
		id := api.ContactID(a.ID)
		if !slices.ContainsFunc(win.Contacts(), func(s api.ContactSummary) bool { return s.ID == id }) {
			return false
		}
		c.leaveForm(func() {
			win.Select(id)
			if contact.ID() != id {
				// Selected again after Show Contact showed it without a row.
				contact.Open(id)
			}
		})
	case "loadMore":
		if !win.HasMore() {
			return false
		}
		win.LoadMore()
	case "photosNear":
		c.showListPhotos(a.First, a.Last)
	case "newContact":
		book := win.NewContactBook()
		if book == "" {
			return false
		}
		c.leaveForm(func() { c.beginNew(book, nil) })
	case "edit":
		if !contact.CanEdit() {
			return false
		}
		contact.BeginEdit()
	case "cancelEdit":
		if !contact.Editing() {
			return false
		}
		c.cancelEdit()
	case "save":
		if !contact.Editing() || contact.Saving() {
			return false
		}
		contact.Save()
		c.publish()
	case "delete":
		if !contact.CanDelete() {
			return false
		}
		contact.Delete()
	case "allow":
		if !slices.ContainsFunc(win.Consent(), func(n contactsctl.ConsentNeed) bool { return string(n.AccountID) == a.AccountID && n.SignIn }) {
			return false
		}
		win.AllowConsent(api.AccountID(a.AccountID))
	case "turnOn":
		if !c.offered(a.AccountID) {
			return false
		}
		win.TurnOnSync(api.AccountID(a.AccountID))
	case "notNow":
		if !c.offered(a.AccountID) {
			return false
		}
		win.DismissSyncOffer(api.AccountID(a.AccountID))
	case "writeEmail":
		return c.writeEmail(a.Address)
	case "showMail":
		d, ok := contact.Detail()
		if !ok || d.Actions.ShowMail == "" {
			return false
		}
		c.emit(eventContactsShowMail, textEvent{Text: d.Actions.ShowMail})
	case "copy":
		text := contact.CopyText()
		if text == "" || contact.Editing() {
			return false
		}
		c.copyText(text)
	case "activateRow":
		return c.activateRow(a.Index)
	case "openPreferences":
		c.emit(eventContactsOpenPreferences, struct{}{})
	default:
		return false
	}
	return true
}

// offered reports a sync offer of the account on show.
func (c *ContactsBridge) offered(id string) bool {
	return slices.ContainsFunc(c.win.SyncOffers(), func(o contactsctl.SyncOffer) bool { return string(o.AccountID) == id })
}

// leaveForm runs next, asking first when a form with changes would be
// dropped (ContactsWindow.leaveForm); Cancel keeps the form as it is.
func (c *ContactsBridge) leaveForm(next func()) {
	contact := c.contact
	if !contact.Dirty() {
		contact.CancelEdit()
		next()
		c.publish()
		return
	}
	c.askDiscard(contactsOwnerWindow, func() {
		if c.contact != contact {
			return
		}
		contact.CancelEdit()
		next()
		c.publish()
	})
}

// askDiscard asks DiscardQuestion; yes runs on Discard.
func (c *ContactsBridge) askDiscard(owner string, yes func()) {
	c.ask(owner, contacts.DiscardQuestion(c.tr()), func(ok bool) {
		if ok {
			yes()
		}
	})
}

// cancelEdit is Cancel: asks first when the form has changes.
func (c *ContactsBridge) cancelEdit() {
	contact := c.contact
	if !contact.Dirty() {
		contact.CancelEdit()
		return
	}
	c.askDiscard(contactsOwnerWindow, func() {
		if c.contact == contact {
			contact.CancelEdit()
		}
	})
}

// beginNew opens the form of a new contact (prefilled when f is not nil).
func (c *ContactsBridge) beginNew(book api.AddressBookID, f *contacts.Form) {
	c.win.Select("")
	c.contact.BeginNew(book, f)
}

// showContact is Show Contact of an address chip (ShowContact): the
// window on the contact, whichever book is listed.
func (c *ContactsBridge) showContact(id api.ContactID) bool {
	if id == "" {
		return false
	}
	c.open()
	c.leaveForm(func() {
		c.win.Select("")
		c.contact.Open(id)
	})
	return true
}

// newContactFrom is More Details… of Add to Contacts (NewContactFrom):
// the form of a new contact prefilled with the name (split as
// contacts.AddFromChip does) and the address; an empty book is New
// Contact's.
func (c *ContactsBridge) newContactFrom(a contactsArgs) bool {
	c.open()
	c.leaveForm(func() {
		book := api.AddressBookID(a.BookID)
		if book == "" {
			book = c.win.NewContactBook()
		}
		chip := contacts.AddFromChip{Name: contacts.Clean(a.Name, api.MaxContactNameBytes),
			Address: contacts.Clean(a.Address, api.MaxContactFieldBytes), Book: book}
		if strings.EqualFold(chip.Name, chip.Address) {
			chip.Name = ""
		}
		c.beginNew(book, chip.Form())
	})
	return true
}

// writeEmail opens New Message to an address of the card, from the
// card's account when it writes mail (ContactsWindow.writeEmail); "" is
// the first address.
func (c *ContactsBridge) writeEmail(address string) bool {
	d, ok := c.contact.Detail()
	if !ok || !d.Actions.WriteEmail {
		return false
	}
	found := ""
	for _, r := range d.Rows {
		if r.Kind == contacts.RowEmail && (address == "" || r.Address == address) {
			found = r.Address
			break
		}
	}
	if found == "" {
		return false
	}
	ev := contactsComposeEvent{Name: d.Title, Address: found}
	if d.Title == contacts.NoName(c.tr()) {
		ev.Name = ""
	}
	if card := c.contact.Card(); card != nil {
		if _, acc, ok := c.win.Book(card.BookID); ok && acc != nil && acc.Can(api.CapabilityCompose) {
			ev.AccountID = string(acc.ID)
		}
	}
	c.emit(eventContactsCompose, ev)
	return true
}

// contactsComposeEvent is Write Email: New Message to the address, from
// the account ("" the usual one).
type contactsComposeEvent struct {
	Name      string `json:"name"`
	Address   string `json:"address"`
	AccountID string `json:"accountId"`
}

// copyText puts text on the clipboard and says so.
func (c *ContactsBridge) copyText(text string) {
	c.emit(eventContactsCopy, textEvent{Text: text})
	c.emit(eventContactsToast, textEvent{Text: contacts.Copied(c.tr())})
}

// activateRow is a click (or o's pick) on a row of the detail
// (detailRow): an address writes to it, a phone number is copied, a
// website opens after "Open This Link?" has shown where it leads.
func (c *ContactsBridge) activateRow(i int) bool {
	d, ok := c.contact.Detail()
	if !ok || c.contact.Editing() || i < 0 || i >= len(d.Rows) {
		return false
	}
	r := d.Rows[i]
	switch r.Kind {
	case contacts.RowEmail:
		return c.writeEmail(r.Address)
	case contacts.RowPhone:
		c.copyText(r.Value)
		return true
	case contacts.RowURL:
		if r.URL == "" {
			return false
		}
		c.openURL(r.URL)
		return true
	}
	return false
}

// openURL asks "Open This Link?" with where it leads
// (ContactsWindow.openURL; contacts.OpenURL allowed only http and https).
func (c *ContactsBridge) openURL(uri string) {
	tr := c.tr()
	q := contacts.Question{Heading: tr.T("Open This Link?"),
		// TRANSLATORS: %s is the link's real destination.
		Body: fmt.Sprintf(tr.T("This link leads to %s."), uri), Confirm: tr.T("_Open Link")}
	// Open Link suggested, Cancel the default (SetDefaultResponse).
	c.askWith(contactsOwnerWindow, q, choiceCancel, func(ok bool) {
		if ok {
			c.emit(eventContactsOpenLink, linkEvent{URL: uri})
		}
	})
}

// confirmQuit asks before Quit throws a changed form away
// (ConfirmContactsQuit): true when nothing is to be asked; else the
// window comes forward with Discard Changes?, and "contacts.quit" {ok}
// tells the answer (Discard drops the changes, so the next Quit goes on).
func (c *ContactsBridge) confirmQuit() bool {
	if c.win == nil || !c.contact.Dirty() {
		return true
	}
	if c.quitAsking {
		return false
	}
	c.quitAsking = true
	contact := c.contact
	c.emit(eventContactsShow, struct{}{})
	c.ask(contactsOwnerQuit, contacts.DiscardQuestion(c.tr()), func(ok bool) {
		c.quitAsking = false
		if ok && c.contact == contact {
			contact.CancelEdit()
		}
		c.emit(eventContactsQuit, contactsQuitEvent{OK: ok})
	})
	return false
}

// contactsQuitEvent is Quit's answer.
type contactsQuitEvent struct {
	OK bool `json:"ok"`
}

// --- the form ------------------------------------------------------------------

// contactsFieldKeys are the form's fields by their names in the actions
// and the state.
var contactsFieldKeys = map[string]contacts.FieldKey{
	"given": contacts.KeyGiven, "family": contacts.KeyFamily, "middle": contacts.KeyMiddle,
	"prefix": contacts.KeyPrefix, "suffix": contacts.KeySuffix, "nickname": contacts.KeyNickname,
	"org": contacts.KeyOrg, "title": contacts.KeyTitle, "emails": contacts.KeyEmails, "phones": contacts.KeyPhones,
	"addresses": contacts.KeyAddresses, "urls": contacts.KeyURLs, "birthday": contacts.KeyBirthday, "note": contacts.KeyNote,
}

// contactsFieldName is a field's name ("" none).
func contactsFieldName(k contacts.FieldKey) string {
	for n, key := range contactsFieldKeys {
		if key == k {
			return n
		}
	}
	return ""
}

// contactsKinds are the labelled rows' kinds by their names.
var contactsKinds = map[string]contacts.FieldKind{
	"email": contacts.FieldEmail, "phone": contacts.FieldPhone, "address": contacts.FieldAddress, "url": contacts.FieldURL,
}

// formText is a text field of the form (the name parts, company, job
// title, the note).
func formText(f *contacts.Form, field string) *string {
	switch field {
	case "given":
		return &f.Given
	case "family":
		return &f.Family
	case "middle":
		return &f.Middle
	case "prefix":
		return &f.Prefix
	case "suffix":
		return &f.Suffix
	case "nickname":
		return &f.Nickname
	case "org":
		return &f.Org
	case "title":
		return &f.Title
	case "note":
		return &f.Note
	}
	return nil
}

// formRows are the labelled rows of a kind but the postal addresses.
func formRows(f *contacts.Form, k contacts.FieldKind) *[]contacts.LabelledValue {
	switch k {
	case contacts.FieldEmail:
		return &f.Emails
	case contacts.FieldPhone:
		return &f.Phones
	case contacts.FieldURL:
		return &f.URLs
	}
	return nil
}

// formAction is an edit of the form (contacts_form.go: the widgets write
// into the contacts.Form as the user types; a row added or removed builds
// the form anew).
func (c *ContactsBridge) formAction(name string, a contactsArgs) bool {
	f := c.contact.Form()
	if f == nil || c.contact.Saving() || c.contact.Deleting() {
		return false
	}
	kind, isKind := contactsKinds[a.Kind]
	switch name {
	case "formText":
		p := formText(f, a.Field)
		if p == nil {
			return false
		}
		*p = a.Text
	case "formBook":
		choices := contacts.BookChoices(c.win.Books(), c.win.Accounts(), c.tr())
		if !f.IsNew || a.Choice < 0 || a.Choice >= len(choices) {
			return false
		}
		f.Book = choices[a.Choice].Book
	case "formAddRow":
		if !isKind || f.AddRow(kind) < 0 {
			return false
		}
		c.formKey++
	case "formRemoveRow":
		if !isKind || a.Index < 0 || a.Index >= f.Count(kind) {
			return false
		}
		f.RemoveRow(kind, a.Index)
		c.formKey++
	case "formRowLabel":
		if !isKind || a.Index < 0 || a.Index >= f.Count(kind) {
			return false
		}
		var label *api.ContactLabel
		if kind == contacts.FieldAddress {
			label = &f.Addresses[a.Index].Label
		} else {
			label = &(*formRows(f, kind))[a.Index].Label
		}
		choices := contacts.LabelChoices(kind, *label)
		if a.Choice < 0 || a.Choice >= len(choices) {
			return false
		}
		*label = choices[a.Choice]
	case "formRowValue":
		if !isKind || kind == contacts.FieldAddress || a.Index < 0 || a.Index >= f.Count(kind) {
			return false
		}
		(*formRows(f, kind))[a.Index].Value = a.Text
	case "formAddress":
		if a.Index < 0 || a.Index >= len(f.Addresses) {
			return false
		}
		ad := &f.Addresses[a.Index]
		switch a.Part {
		case "street":
			ad.Street = a.Text
		case "postcode":
			ad.Postcode = a.Text
		case "city":
			ad.City = a.Text
		case "region":
			ad.Region = a.Text
		case "country":
			ad.Country = a.Text
		default:
			return false
		}
	case "formAddBirthday":
		if f.Birthday != nil {
			return false
		}
		f.Birthday = &api.ContactBirthday{Month: 1, Day: 1}
		c.formKey++
	case "formRemoveBirthday":
		if f.Birthday == nil {
			return false
		}
		f.Birthday = nil
		c.formKey++
	case "formBirthdayDay":
		if f.Birthday == nil || a.Choice < 0 || a.Choice > 30 {
			return false
		}
		f.Birthday.Day = a.Choice + 1
	case "formBirthdayMonth":
		if f.Birthday == nil || a.Choice < 0 || a.Choice > 11 {
			return false
		}
		f.Birthday.Month = a.Choice + 1
	case "formBirthdayYear":
		if f.Birthday == nil {
			return false
		}
		n, err := strconv.Atoi(strings.TrimSpace(a.Text))
		if err != nil {
			n = 0
		}
		f.Birthday.Year = n
	default:
		return false
	}
	c.publish()
	return true
}

// --- the photos ------------------------------------------------------------------

// showListPhotos tells the photos the list's rows near its viewport:
// first and last are the visible rows (contacts.NearRows takes a screen
// more each way), as listPhotos does.
func (c *ContactsBridge) showListPhotos(first, last int) {
	if c.photos == nil || c.win == nil {
		return
	}
	rows := c.win.Rows()
	from, to := contacts.NearRows(first, last, len(rows))
	var refs []contactsctl.ContactRef
	for _, r := range rows[from:to] {
		if r.IsHeading() {
			continue
		}
		refs = append(refs, contactsctl.ContactRef{ID: r.Contact.ID, Book: r.Contact.BookID, State: contacts.PhotoState(r.Contact.Photo)})
	}
	c.photos.Show(contactsListPhotos, refs, nil)
	c.publishPhotos()
}

// showDetailPhoto tells the photos the detail's contact (detailPhotos):
// its card while it shows, nothing else.
func (c *ContactsBridge) showDetailPhoto() {
	if c.photos == nil {
		return
	}
	var ref contactsctl.ContactRef
	if c.win != nil && !c.contact.Editing() {
		if card := c.contact.Card(); card != nil {
			ref = contactsctl.ContactRef{ID: card.ID, Book: card.BookID, State: contacts.PhotoState(card.Photo)}
		}
	}
	if ref == c.detailRef {
		return
	}
	c.detailRef = ref
	if ref.ID == "" {
		c.photos.Show(contactsDetailPhotos, nil, nil)
	} else {
		c.photos.Show(contactsDetailPhotos, []contactsctl.ContactRef{ref}, nil)
	}
	c.publishPhotos()
}

// ContactsPhotos are the photos the window draws for the avatars, by
// contact id: data: URLs of the daemon's re-encoded JPEG or PNG. A
// contact without one shows its initials.
type ContactsPhotos struct {
	Photos map[string]string `json:"photos"`
}

// PhotosState is the photos of the contacts the window shows.
func (c *ContactsBridge) PhotosState() ContactsPhotos {
	out := ContactsPhotos{Photos: map[string]string{}}
	if c.photos == nil || c.win == nil {
		return out
	}
	add := func(id api.ContactID) {
		if id == "" {
			return
		}
		p, ok := c.photos.ForContact(id)
		if !ok || len(p.Data) == 0 || (p.MIME != "image/jpeg" && p.MIME != "image/png") {
			return
		}
		out.Photos[string(id)] = "data:" + p.MIME + ";base64," + base64.StdEncoding.EncodeToString(p.Data)
	}
	for _, s := range c.win.Contacts() {
		if contacts.PhotoState(s.Photo).MayHave() {
			add(s.ID)
		}
	}
	add(c.detailRef.ID)
	return out
}

func (c *ContactsBridge) publishPhotos() {
	c.schedule(&c.photosOut, eventContactsPhotos, func() any { return c.PhotosState() })
}

// --- the state -------------------------------------------------------------------

// ContactsState is the window (contacts_window.blp): Open while it is;
// the sidebar's rows, the list's rows and empty state, the search, the
// banners, the status line, the detail and the form while one is open.
// Every name, address and note is plain text; every text is
// ui/internal/contacts'.
type ContactsState struct {
	Open        bool                `json:"open"`
	Loaded      bool                `json:"loaded"`
	Title       string              `json:"title"`
	Texts       ContactsTexts       `json:"texts"`
	CanCreate   bool                `json:"canCreate"`
	Books       []ContactsBookRow   `json:"books"`
	Book        string              `json:"book"`
	ListTitle   string              `json:"listTitle"`
	Subtitle    string              `json:"subtitle"`
	Query       string              `json:"query"`
	Rows        []ContactsListRow   `json:"rows"`
	HasMore     bool                `json:"hasMore"`
	ListLoading bool                `json:"listLoading"`
	EmptyTitle  string              `json:"emptyTitle"`
	EmptyBody   string              `json:"emptyBody"`
	Status      string              `json:"status"`
	Selected    string              `json:"selected"`
	Banners     []ContactsBanner    `json:"banners"`
	Detail      ContactsDetailState `json:"detail"`
	Form        *ContactsFormState  `json:"form"`
}

// ContactsTexts are the window's labels.
type ContactsTexts struct {
	NewContact      string `json:"newContact"`
	Search          string `json:"search"`
	Edit            string `json:"edit"`
	Done            string `json:"done"`
	Cancel          string `json:"cancel"`
	DeleteContact   string `json:"deleteContact"`
	WriteEmail      string `json:"writeEmail"`
	ShowMail        string `json:"showMail"`
	Copy            string `json:"copy"`
	ReadOnly        string `json:"readOnly"`
	OpenPreferences string `json:"openPreferences"`
	Allow           string `json:"allow"`
	NotNow          string `json:"notNow"`
	TurnOn          string `json:"turnOn"`
}

// ContactsBookRow is a row of the sidebar: a book (Book, selectable) or
// an account's heading (Heading, with its kind's Badge).
type ContactsBookRow struct {
	Book     string `json:"book"`
	Heading  bool   `json:"heading"`
	Title    string `json:"title"`
	Badge    string `json:"badge"`
	Count    int    `json:"count"`
	ReadOnly bool   `json:"readOnly"`
}

// ContactsListRow is a row of the list: an index heading (Heading) or a
// contact with its name, company or address and initials; Photo when its
// photo may replace the initials.
type ContactsListRow struct {
	ID       string `json:"id"`
	Heading  string `json:"heading"`
	Title    string `json:"title"`
	Detail   string `json:"detail"`
	Initials string `json:"initials"`
	Photo    bool   `json:"photo"`
}

// ContactsBanner is a bar over the list: a consent banner ("consent",
// with Allow… when SignIn), its Online Accounts advice ("online"), a sync
// offer ("offer", Not Now and Turn On).
type ContactsBanner struct {
	Kind      string `json:"kind"`
	AccountID string `json:"accountId"`
	Text      string `json:"text"`
	SignIn    bool   `json:"signIn"`
}

// ContactsDetailState is the detail (contacts_detail.go): a card
// (Shown), its loading, or an empty state (EmptyTitle, with Open
// Preferences… when OpenPrefs).
type ContactsDetailState struct {
	Shown      bool                `json:"shown"`
	Loading    bool                `json:"loading"`
	EmptyTitle string              `json:"emptyTitle"`
	EmptyBody  string              `json:"emptyBody"`
	OpenPrefs  bool                `json:"openPrefs"`
	ID         string              `json:"id"`
	Revision   string              `json:"revision"`
	Title      string              `json:"title"`
	Subtitle   string              `json:"subtitle"`
	Source     string              `json:"source"`
	Initials   string              `json:"initials"`
	Photo      bool                `json:"photo"`
	ReadOnly   bool                `json:"readOnly"`
	CanEdit    bool                `json:"canEdit"`
	CanDelete  bool                `json:"canDelete"`
	WriteEmail bool                `json:"writeEmail"`
	Emails     []ContactsDetailRow `json:"emails"`
	ShowMail   bool                `json:"showMail"`
	Rows       []ContactsDetailRow `json:"rows"`
}

// ContactsDetailRow is a row of the detail: its label and value; Action
// what a click does ("write" an address, "copy" a number, "open" a
// website, "" nothing).
type ContactsDetailRow struct {
	Kind    string `json:"kind"`
	Label   string `json:"label"`
	Value   string `json:"value"`
	Address string `json:"address"`
	Action  string `json:"action"`
	// Text is the choice of Write Email with several addresses
	// ("work: jana@example.com").
	Text string `json:"text"`
}

// ContactsFormState is the form (contacts_form.go): Key what its fields
// are built from (a row added or removed, Reload after a conflict,
// another form), so that a field being typed in keeps the keyboard; the
// problems over the fields and the fields they mark (Marked: "given",
// "emails:1", "emails" for every row); the book of a new contact; the
// name parts in GTK's order, company and job title; the labelled rows;
// the birthday; the note.
type ContactsFormState struct {
	Key         string                `json:"key"`
	IsNew       bool                  `json:"isNew"`
	Title       string                `json:"title"`
	Saving      bool                  `json:"saving"`
	Busy        bool                  `json:"busy"`
	Problems    []string              `json:"problems"`
	Marked      []string              `json:"marked"`
	BookLabel   string                `json:"bookLabel"`
	Books       []string              `json:"books"`
	Book        int                   `json:"book"`
	Names       []ContactsFormField   `json:"names"`
	Work        []ContactsFormField   `json:"work"`
	Emails      ContactsFormRows      `json:"emails"`
	Phones      ContactsFormRows      `json:"phones"`
	URLs        ContactsFormRows      `json:"urls"`
	Addresses   ContactsFormAddresses `json:"addresses"`
	RemoveRow   string                `json:"removeRow"`
	AddBirthday string                `json:"addBirthday"`
	Birthday    *ContactsFormBirthday `json:"birthday"`
	NoteLabel   string                `json:"noteLabel"`
	Note        string                `json:"note"`
	CanDelete   bool                  `json:"canDelete"`
}

// ContactsFormField is a text field: its name, placeholder and value.
type ContactsFormField struct {
	Field       string `json:"field"`
	Placeholder string `json:"placeholder"`
	Value       string `json:"value"`
}

// ContactsFormRows are the rows of a kind with Add under them.
type ContactsFormRows struct {
	Kind        string            `json:"kind"`
	Placeholder string            `json:"placeholder"`
	Add         string            `json:"add"`
	CanAdd      bool              `json:"canAdd"`
	Rows        []ContactsFormRow `json:"rows"`
}

// ContactsFormRow is a labelled row: its label choices and the one
// chosen, its value.
type ContactsFormRow struct {
	Labels []string `json:"labels"`
	Label  int      `json:"label"`
	Value  string   `json:"value"`
}

// ContactsFormAddresses are the postal addresses with their parts'
// placeholders.
type ContactsFormAddresses struct {
	Add      string                `json:"add"`
	CanAdd   bool                  `json:"canAdd"`
	Street   string                `json:"street"`
	Postcode string                `json:"postcode"`
	City     string                `json:"city"`
	Region   string                `json:"region"`
	Country  string                `json:"country"`
	Rows     []ContactsFormAddress `json:"rows"`
}

// ContactsFormAddress is a postal address of the form.
type ContactsFormAddress struct {
	Labels   []string `json:"labels"`
	Label    int      `json:"label"`
	Street   string   `json:"street"`
	Postcode string   `json:"postcode"`
	City     string   `json:"city"`
	Region   string   `json:"region"`
	Country  string   `json:"country"`
}

// ContactsFormBirthday is the birthday: the day (1–31) and the month as
// choices, the year as typed ("" none).
type ContactsFormBirthday struct {
	Label  string   `json:"label"`
	Days   []string `json:"days"`
	Day    int      `json:"day"`
	Months []string `json:"months"`
	Month  int      `json:"month"`
	Year   string   `json:"year"`
}

// State is the window's state.
func (c *ContactsBridge) State() ContactsState {
	tr := c.tr()
	out := ContactsState{Title: contacts.WindowTitle(tr), Books: []ContactsBookRow{}, Rows: []ContactsListRow{},
		Banners: []ContactsBanner{}, Detail: ContactsDetailState{Emails: []ContactsDetailRow{}, Rows: []ContactsDetailRow{}},
		Texts: ContactsTexts{NewContact: contacts.NewContact(tr), Search: contacts.SearchContacts(tr),
			Edit: contacts.Edit(tr), Done: contacts.Done(tr), Cancel: contacts.Cancel(tr),
			DeleteContact: contacts.DeleteContact(tr), WriteEmail: contacts.WriteEmail(tr), ShowMail: contacts.ShowMail(tr),
			Copy: contacts.Copy(tr), ReadOnly: contacts.ReadOnly(tr), OpenPreferences: contacts.OpenPreferences(tr),
			Allow: contacts.Allow(tr), NotNow: accountservices.NotNow(tr), TurnOn: accountservices.TurnOn(tr)}}
	w := c.win
	if w == nil {
		return out
	}
	out.Open, out.Loaded, out.CanCreate = true, w.Loaded(), w.CanCreate()
	for _, it := range w.Items() {
		if !it.Selectable() {
			out.Books = append(out.Books, ContactsBookRow{Heading: true, Title: it.Title, Badge: it.Badge, Count: -1})
			continue
		}
		out.Books = append(out.Books, ContactsBookRow{Book: string(it.Book), Title: it.Title, Count: it.Count, ReadOnly: it.ReadOnly})
	}
	out.Book = string(w.SelectedBook())
	out.ListTitle = contacts.WindowTitle(tr)
	if it, ok := contacts.Find(w.Items(), w.SelectedBook()); ok {
		out.ListTitle = it.Title
	}
	out.Subtitle, out.Query = w.Subtitle(), w.Query()
	rows := w.Rows()
	for _, r := range rows {
		if r.IsHeading() {
			out.Rows = append(out.Rows, ContactsListRow{Heading: r.Heading})
			continue
		}
		av := contacts.AvatarOfRow(r, contacts.PhotoState(r.Contact.Photo))
		out.Rows = append(out.Rows, ContactsListRow{ID: string(r.Contact.ID), Title: r.Title, Detail: r.Detail,
			Initials: r.Initials, Photo: av.Contact != ""})
	}
	out.HasMore = w.HasMore()
	out.ListLoading = !w.Loaded() || (len(rows) == 0 && w.Loading())
	if e := w.ListEmpty(); e != contacts.EmptyNone {
		out.EmptyTitle, out.EmptyBody = contacts.EmptyText(e, tr)
	}
	out.Status = w.Status()
	out.Selected = string(w.Selected())
	for _, n := range w.Consent() {
		out.Banners = append(out.Banners, ContactsBanner{Kind: "consent", AccountID: string(n.AccountID),
			Text: contacts.ConsentBanner(n.Account, tr), SignIn: n.SignIn})
		if !n.SignIn {
			out.Banners = append(out.Banners, ContactsBanner{Kind: "online", AccountID: string(n.AccountID),
				Text: contacts.ConsentOnline(tr)})
		}
	}
	for _, o := range w.SyncOffers() {
		out.Banners = append(out.Banners, ContactsBanner{Kind: "offer", AccountID: string(o.AccountID), Text: o.Text})
	}
	out.Detail = c.detailState()
	out.Form = c.formState()
	return out
}

// detailKinds name the detail's rows.
var detailKinds = map[contacts.RowKind]string{
	contacts.RowEmail: "email", contacts.RowPhone: "phone", contacts.RowAddress: "address",
	contacts.RowBirthday: "birthday", contacts.RowURL: "url", contacts.RowNickname: "nickname", contacts.RowNote: "note",
}

// detailState is the detail (renderDetail, buildDetail).
func (c *ContactsBridge) detailState() ContactsDetailState {
	tr := c.tr()
	ct := c.contact
	out := ContactsDetailState{Emails: []ContactsDetailRow{}, Rows: []ContactsDetailRow{}}
	card := ct.Card()
	switch {
	case ct.Editing():
		return out
	case card != nil:
	case ct.Loading():
		out.Loading = true
		return out
	default:
		empty := c.win.DetailEmpty()
		if ct.ID() != "" || empty == contacts.EmptyNone {
			empty = contacts.EmptySelection
		}
		out.EmptyTitle, out.EmptyBody = contacts.EmptyText(empty, tr)
		if e := ct.Error(); e != "" && ct.ID() != "" {
			out.EmptyTitle, out.EmptyBody = e, ""
		}
		out.OpenPrefs = empty == contacts.EmptyNoBooks
		return out
	}
	d, _ := ct.Detail()
	av := contacts.AvatarOfDetail(*card, d, contacts.PhotoState(card.Photo))
	out.Shown, out.ID, out.Revision = true, string(card.ID), card.Revision
	out.Title, out.Subtitle, out.Source, out.Initials = d.Title, d.Subtitle, ct.SourceLine(), d.Initials
	out.Photo, out.ReadOnly = av.Contact != "", d.ReadOnly
	out.CanEdit, out.CanDelete = ct.CanEdit(), ct.CanDelete()
	out.WriteEmail, out.ShowMail = d.Actions.WriteEmail, d.Actions.ShowMail != ""
	for _, r := range d.Actions.Emails {
		out.Emails = append(out.Emails, ContactsDetailRow{Kind: "email", Label: r.Label, Value: r.Value, Address: r.Address,
			Action: "write", Text: contacts.TwoParts(r.Label, r.Value, tr)})
	}
	for _, r := range d.Rows {
		row := ContactsDetailRow{Kind: detailKinds[r.Kind], Label: r.Label, Value: r.Value, Address: r.Address,
			Text: contacts.TwoParts(r.Label, r.Value, tr)}
		switch {
		case r.Kind == contacts.RowEmail:
			row.Action = "write"
		case r.Kind == contacts.RowPhone:
			row.Action = "copy"
		case r.Kind == contacts.RowURL && r.URL != "":
			row.Action = "open"
		}
		out.Rows = append(out.Rows, row)
	}
	return out
}

// problemKey is where a problem stands: its field, a row of it
// ("emails:1"), or every row (the field's name alone).
func problemKey(p contacts.Problem) string {
	name := contactsFieldName(p.Key)
	switch p.Key {
	case contacts.KeyEmails, contacts.KeyPhones, contacts.KeyAddresses, contacts.KeyURLs:
		if p.Index >= 0 {
			return fmt.Sprintf("%s:%d", name, p.Index)
		}
	}
	return name
}

// formState is the form while one is open (renderForm, buildForm).
func (c *ContactsBridge) formState() *ContactsFormState {
	tr := c.tr()
	ct := c.contact
	f := ct.Form()
	if f == nil {
		c.form, c.card = nil, nil
		return nil
	}
	if f != c.form || ct.Card() != c.card {
		c.form, c.card = f, ct.Card()
		c.formKey++
	}
	out := &ContactsFormState{Key: strconv.Itoa(c.formKey), IsNew: f.IsNew, Saving: ct.Saving(),
		Busy: ct.Saving() || ct.Deleting(), Problems: []string{}, Marked: []string{}, Books: []string{},
		RemoveRow: contacts.RemoveRowText(tr), AddBirthday: contacts.AddBirthday(tr),
		NoteLabel: contacts.Placeholder(contacts.KeyNote, tr), Note: f.Note,
		CanDelete: !f.IsNew && ct.CanDelete()}
	if f.IsNew {
		out.Title = contacts.NewContact(tr)
	} else if d, ok := ct.Detail(); ok {
		out.Title = d.Title
	}
	if e := ct.Error(); e != "" {
		out.Problems = append(out.Problems, e)
	}
	for _, p := range ct.Problems() {
		out.Problems = append(out.Problems, p.Text)
		out.Marked = append(out.Marked, problemKey(p))
	}
	if f.IsNew {
		out.BookLabel = contacts.BookLabel(tr)
		for i, ch := range contacts.BookChoices(c.win.Books(), c.win.Accounts(), tr) {
			out.Books = append(out.Books, ch.Text)
			if ch.Book == f.Book {
				out.Book = i
			}
		}
	}
	field := func(name string) ContactsFormField {
		return ContactsFormField{Field: name, Placeholder: contacts.Placeholder(contactsFieldKeys[name], tr), Value: *formText(f, name)}
	}
	for _, n := range []string{"prefix", "given", "middle", "family", "suffix", "nickname"} {
		out.Names = append(out.Names, field(n))
	}
	out.Work = []ContactsFormField{field("org"), field("title")}
	labelled := func(kind string, k contacts.FieldKind, key contacts.FieldKey) ContactsFormRows {
		rs := ContactsFormRows{Kind: kind, Placeholder: contacts.Placeholder(key, tr), Add: contacts.AddRowText(k, tr),
			CanAdd: f.CanAdd(k), Rows: []ContactsFormRow{}}
		for _, r := range *formRows(f, k) {
			labels, at := labelChoices(k, r.Label, tr)
			rs.Rows = append(rs.Rows, ContactsFormRow{Labels: labels, Label: at, Value: r.Value})
		}
		return rs
	}
	out.Emails = labelled("email", contacts.FieldEmail, contacts.KeyEmails)
	out.Phones = labelled("phone", contacts.FieldPhone, contacts.KeyPhones)
	out.URLs = labelled("url", contacts.FieldURL, contacts.KeyURLs)
	out.Addresses = ContactsFormAddresses{Add: contacts.AddRowText(contacts.FieldAddress, tr), CanAdd: f.CanAdd(contacts.FieldAddress),
		Street: contacts.AddressPlaceholder(contacts.PartStreet, tr), Postcode: contacts.AddressPlaceholder(contacts.PartPostcode, tr),
		City: contacts.AddressPlaceholder(contacts.PartCity, tr), Region: contacts.AddressPlaceholder(contacts.PartRegion, tr),
		Country: contacts.AddressPlaceholder(contacts.PartCountry, tr), Rows: []ContactsFormAddress{}}
	for _, a := range f.Addresses {
		labels, at := labelChoices(contacts.FieldAddress, a.Label, tr)
		out.Addresses.Rows = append(out.Addresses.Rows, ContactsFormAddress{Labels: labels, Label: at, Street: a.Street,
			Postcode: a.Postcode, City: a.City, Region: a.Region, Country: a.Country})
	}
	if b := f.Birthday; b != nil {
		bd := &ContactsFormBirthday{Label: contacts.Placeholder(contacts.KeyBirthday, tr), Days: make([]string, 31),
			Months: make([]string, 12), Day: min(max(b.Day, 1), 31) - 1, Month: min(max(b.Month, 1), 12) - 1}
		for d := range bd.Days {
			bd.Days[d] = strconv.Itoa(d + 1)
		}
		for m := range bd.Months {
			bd.Months[m] = c.host.Strftime(time.Date(2000, time.Month(m+1), 1, 12, 0, 0, 0, time.UTC), "%B")
		}
		if b.Year > 0 {
			bd.Year = strconv.Itoa(b.Year)
		}
		out.Birthday = bd
	}
	return out
}

// labelChoices are a row's label picker (labelPicker): the texts and the
// position of label.
func labelChoices(k contacts.FieldKind, label api.ContactLabel, tr translator) ([]string, int) {
	choices := contacts.LabelChoices(k, label)
	names := make([]string, len(choices))
	at := 0
	for i, ch := range choices {
		names[i] = contacts.LabelText(k, ch, tr)
		if ch == label {
			at = i
		}
	}
	return names, at
}

// publish schedules the state (render): the last failures as a toast,
// once each, and the detail's photo.
func (c *ContactsBridge) publish() {
	if c.win != nil {
		if e := c.win.Error(); e != c.lastErr {
			c.lastErr = e
			if e != "" {
				c.emit(eventContactsToast, textEvent{Text: e})
			}
		}
		// A failure of the form stands over its fields, not as a toast.
		if e := c.contact.Error(); e != c.lastContactErr {
			c.lastContactErr = e
			if e != "" && !c.contact.Editing() {
				c.emit(eventContactsToast, textEvent{Text: e})
			}
		}
		c.showDetailPhoto()
	}
	c.schedule(&c.stateOut, eventContactsState, func() any { return c.State() })
}

// --- questions -----------------------------------------------------------------

// ask asks q over the window (ContactsWindow.ask): Cancel, then the
// confirmation, destructive when q says so (Cancel the default), else
// suggested and the default.
func (c *ContactsBridge) ask(owner string, q contacts.Question, answer func(bool)) {
	c.askWith(owner, q, "", answer)
}

// askWith is ask with the default answer def ("" as ask chooses).
func (c *ContactsBridge) askWith(owner string, q contacts.Question, def string, answer func(bool)) {
	if c.stopped {
		return
	}
	c.nextQuestion++
	id := c.nextQuestion
	cancel := contacts.Cancel(c.tr())
	style, chosen := styleSuggested, choiceConfirm
	if q.Destructive {
		style, chosen = styleDestructive, choiceCancel
	}
	if def == "" {
		def = chosen
	}
	ev := questionEvent{ID: id, Owner: owner, Heading: q.Heading, Body: q.Body, Confirm: q.Confirm, Cancel: cancel,
		Default: def,
		Choices: []questionChoice{{ID: choiceCancel, Title: cancel, Style: styleDefault}, {ID: choiceConfirm, Title: q.Confirm, Style: style}}}
	c.questions[id] = contactsPending{owner: owner, answer: answer}
	c.emit(eventContactsQuestion, ev)
}

// answer is the answer to question id; one answered or withdrawn does
// nothing. Anything but confirm is Cancel.
func (c *ContactsBridge) answer(id int, choice string) bool {
	p, ok := c.questions[id]
	if !ok {
		return false
	}
	delete(c.questions, id)
	if p.answer != nil {
		p.answer(choice == choiceConfirm)
	}
	return true
}

// pending reports a question of owner not answered yet.
func (c *ContactsBridge) pending(owner string) bool {
	for _, p := range c.questions {
		if p.owner == owner {
			return true
		}
	}
	return false
}

// withdraw takes back owner's questions not answered.
func (c *ContactsBridge) withdraw(owner string) {
	ids := make([]int, 0, len(c.questions))
	for id, p := range c.questions {
		if p.owner == owner {
			ids = append(ids, id)
		}
	}
	slices.Sort(ids)
	for _, id := range ids {
		delete(c.questions, id)
		c.emit(eventContactsQuestionClosed, questionClosedEvent{ID: id})
	}
}

// --- publishing ------------------------------------------------------------------

// schedule publishes ch's state as kind in the next drain, once for every
// change before it, only when it differs (Bridge.schedule).
func (c *ContactsBridge) schedule(ch *channel, kind string, state func() any) {
	if ch.queued || c.stopped {
		return
	}
	ch.queued = true
	c.loop.Post(func() {
		ch.queued = false
		if c.stopped {
			return
		}
		raw, err := json.Marshal(state())
		if err == nil && string(raw) != string(ch.last) {
			ch.last = raw
			c.host.Emit(kind, raw)
		}
	})
}

func (c *ContactsBridge) emit(kind string, payload any) {
	if c.stopped {
		return
	}
	raw, err := json.Marshal(payload)
	if err == nil {
		c.host.Emit(kind, raw)
	}
}
