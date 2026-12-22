// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"encoding/json"
	"fmt"
	"slices"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendarctl"
	"github.com/schotek/malachi/ui/internal/certtrust"
	"github.com/schotek/malachi/ui/internal/contacts"
)

// The Add Calendar and Contacts (CalDAV/CardDAV) sheet
// (ui/internal/window/calendar_caldav.go, ui/data/ui/caldav_sheet.blp)
// without its widgets: one calendarctl.CalDAVWizardController at a time,
// opened from the sidebar's Add CalDAV Calendar… or Preferences →
// Calendar, raised when asked for again (the event "caldavRaise"), closed
// by caldavClose or once the account was added. Its state is the event
// "caldavState" (CalDAVState): what the sheet's render shows, which fields
// and buttons are enabled, the error under its field, the certificate
// row with Trust Certificate…, the found calendars and address books,
// the mail account popup. The certificate confirmation (the account
// assistant's "Trust This Certificate?", confirmCalDAVTrust) is the
// state's trust, answered with caldavTrustConfirm / caldavTrustCancel.
// The password is never published nor logged: the state says only
// whether one is typed. In the samples every call answers the preview's
// error, which the sheet says (PreviewRefused).

// caldavSession is the sheet open.
type caldavSession struct {
	ctl *calendarctl.CalDAVWizardController
	// trust is the confirmation up (nil none).
	trust *caldavTrust
	// hasPassword: the last caldavEdit carried a password.
	hasPassword bool
}

// caldavTrust is a certificate confirmation waiting for its answer.
type caldavTrust struct {
	req    calendarctl.TrustRequest
	answer func(bool)
}

// CalDAVState is the sheet. Open false: none (nothing else is set).
type CalDAVState struct {
	Open bool `json:"open"`
	// Phase is "entering", "discovering", "listed", "adding" or "added".
	Phase string            `json:"phase"`
	Texts map[string]string `json:"texts"`
	// The fields as the wizard holds them (Name filled from the server's
	// display name when empty); HasPassword instead of the password.
	Name        string `json:"name"`
	Server      string `json:"server"`
	Username    string `json:"username"`
	HasPassword bool   `json:"hasPassword"`
	// FieldsEnabled: the four fields and the mail popup are editable.
	FieldsEnabled bool `json:"fieldsEnabled"`
	// ErrorField is the field in the error look: "server", "password"
	// or "" none.
	ErrorField  string `json:"errorField"`
	CanDiscover bool   `json:"canDiscover"`
	// Progress is the line beside the spinner ("" no spinner).
	Progress string `json:"progress"`
	// Error is the error card's sentence ("" no card).
	Error string `json:"error"`
	// ServerChanged is "The calendars are at …" ("" none).
	ServerChanged string `json:"serverChanged"`
	// Certificate is the Certificate row's value; OffersTrust shows
	// Trust Certificate…; ShowCertificate the row's list (either).
	Certificate     string `json:"certificate"`
	OffersTrust     bool   `json:"offersTrust"`
	ShowCertificate bool   `json:"showCertificate"`
	// Listed: the calendars' box (Found line, lists); Found the line;
	// ShowCalendars the calendars' heading and list (a server with only
	// address books has none).
	Listed        bool                `json:"listed"`
	Found         string              `json:"found"`
	ShowCalendars bool                `json:"showCalendars"`
	Calendars     []CalDAVCalendarRow `json:"calendars"`
	AddressBooks  []CalDAVBookRow     `json:"addressBooks"`
	// ShowMailAccount: the server leaves the invitations to the client;
	// MailAccount the choice ("" None), MailAccounts the popup's choices
	// (None first).
	ShowMailAccount bool          `json:"showMailAccount"`
	MailAccount     string        `json:"mailAccount"`
	MailAccounts    []PrefsOption `json:"mailAccounts"`
	CanAdd          bool          `json:"canAdd"`
	// Trust is the certificate confirmation up; nil none.
	Trust *TrustState `json:"trust"`
}

// CalDAVCalendarRow is a found calendar: check box, name, note.
type CalDAVCalendarRow struct {
	Href     string `json:"href"`
	Name     string `json:"name"`
	Note     string `json:"note"`
	Selected bool   `json:"selected"`
	Enabled  bool   `json:"enabled"`
}

// CalDAVBookRow is a found address book (a plain row).
type CalDAVBookRow struct {
	Name     string `json:"name"`
	ReadOnly string `json:"readOnly"`
}

// TrustState is "Trust This Certificate?" (confirmCalDAVTrust and
// accountwizard's certificateDetails), every text written.
type TrustState struct {
	Heading string `json:"heading"`
	Body    string `json:"body"`
	Confirm string `json:"confirm"`
	Cancel  string `json:"cancel"`
	// Default is the choice Return picks: "cancel" (the confirmation is
	// destructive).
	Default string `json:"default"`
	// Details are the certificate's rows, fingerprint first; Monospace
	// for the fingerprints. SelfSigned is the line under them ("" none).
	Details    []TrustDetail `json:"details"`
	SelfSigned string        `json:"selfSigned"`
	// The problem itself, cleaned (certtrust.Problem).
	Reason      string   `json:"reason"`
	Changed     bool     `json:"changed"`
	Servers     []string `json:"servers"`
	Fingerprint string   `json:"fingerprint"`
	Previous    string   `json:"previous"`
	Subject     string   `json:"subject"`
	Issuer      string   `json:"issuer"`
	NotBefore   string   `json:"notBefore"`
	NotAfter    string   `json:"notAfter"`
}

// TrustDetail is a row of the certificate's details.
type TrustDetail struct {
	Label     string `json:"label"`
	Value     string `json:"value"`
	Monospace bool   `json:"monospace"`
}

// openCalDAV opens the sheet (showAddCalDAV), or raises the one open.
func (b *Bridge) openCalDAV() {
	if b.wizard != nil {
		b.emit(eventCalDAVRaise, struct{}{})
		return
	}
	ctl := calendarctl.NewCalDAVWizardController(b.Source(), b.options())
	s := &caldavSession{ctl: ctl}
	b.wizard = s
	mine := func() bool { return b.wizard == s }
	ctl.OnChange = func() {
		if mine() {
			b.caldavChanged()
		}
	}
	ctl.OnConfirmTrust = func(req calendarctl.TrustRequest, answer func(bool)) {
		if !mine() || req.Problem.Cert == nil {
			return
		}
		s.trust = &caldavTrust{req: req, answer: answer}
		b.caldavChanged()
	}
	ctl.OnDone = func(api.AccountID) {
		if !mine() {
			return
		}
		// The sheet closes without a toast (as GTK); the source is asked
		// again, and the Preferences' sections follow its snapshot.
		b.closeCalDAV()
		b.Source().Refresh()
	}
	ctl.Start()
	b.caldavChanged()
}

// closeCalDAV closes the sheet (Cancel, the dialog closed: ctl.Cancel);
// a confirmation up goes with it, pinning nothing.
func (b *Bridge) closeCalDAV() {
	s := b.wizard
	if s == nil {
		return
	}
	b.wizard = nil
	if t := s.trust; t != nil {
		s.trust = nil
		t.answer(false)
	}
	s.ctl.Cancel()
	b.caldavChanged()
}

// caldavChanged publishes the sheet in the next drain (nothing before it
// first opened).
func (b *Bridge) caldavChanged() {
	if b.wizard == nil && b.caldavOut.last == nil {
		return
	}
	b.schedule(&b.caldavOut, eventCalDAVState, func() any { return b.CalDAVState() })
}

// caldavMailAccount is the mail popup's choice: {id} ("" None) of the
// popup's accounts.
func (b *Bridge) caldavMailAccount(raw []byte) bool {
	var a struct {
		ID      looseString `json:"id"`
		Account string      `json:"account"`
	}
	if len(raw) > 0 && json.Unmarshal(raw, &a) != nil {
		return false
	}
	s := b.wizard
	if s == nil || !s.ctl.Wizard().FieldsEnabled() {
		return false
	}
	id := string(a.ID)
	if id == "" {
		id = a.Account
	}
	if id != "" && !slices.ContainsFunc(s.ctl.MailAccounts(), func(m calendarctl.MailAccount) bool { return string(m.ID) == id }) {
		return false
	}
	s.ctl.SetMailAccount(api.AccountID(id))
	return true
}

// caldavAction runs a sheet action; ok false when name is none. Every one
// but caldavOpen is false while no sheet is open.
func (b *Bridge) caldavAction(name string, a Args) (taken, ok bool) {
	if !strings.HasPrefix(name, "caldav") {
		return false, false
	}
	if name == "caldavOpen" {
		b.openCalDAV()
		return true, true
	}
	s := b.wizard
	if s == nil {
		return false, true
	}
	c := s.ctl
	w := c.Wizard()
	switch name {
	case "caldavEdit":
		if !w.FieldsEnabled() {
			return false, true
		}
		s.hasPassword = a.Password != ""
		c.Edit(a.Name, a.Server, a.Username, a.Password)
		// hasPassword is the sheet's, not the controller's: publish it.
		b.caldavChanged()
	case "caldavDiscover":
		if !w.CanDiscover() {
			return false, true
		}
		c.Discover()
	case "caldavReturn":
		// Enter in a field (handleReturn): Discover Calendars until the
		// calendars are listed, then Add.
		switch {
		case w.Phase == calendar.WizardListed && w.CanAdd():
			c.Add()
		case w.CanDiscover():
			c.Discover()
		default:
			return false, true
		}
	case "caldavToggle":
		if w.Phase != calendar.WizardListed {
			return false, true
		}
		c.Toggle(a.Href, a.On)
	case "caldavTrust":
		if _, offer := w.TrustOffer(); !offer || s.trust != nil {
			return false, true
		}
		c.Trust()
	case "caldavTrustConfirm", "caldavTrustCancel":
		t := s.trust
		if t == nil {
			return false, true
		}
		s.trust = nil
		t.answer(name == "caldavTrustConfirm")
		b.caldavChanged()
	case "caldavAdd":
		if !w.CanAdd() {
			return false, true
		}
		c.Add()
	case "caldavClose":
		b.closeCalDAV()
	default:
		return false, true
	}
	return true, true
}

// phaseName is a wizard phase's name in the state.
func phaseName(p calendar.WizardPhase) string {
	switch p {
	case calendar.WizardDiscovering:
		return "discovering"
	case calendar.WizardListed:
		return "listed"
	case calendar.WizardAdding:
		return "adding"
	case calendar.WizardAdded:
		return "added"
	}
	return "entering"
}

// CalDAVState is the sheet as its render shows it.
func (b *Bridge) CalDAVState() any {
	s := b.wizard
	if s == nil {
		return struct {
			Open bool `json:"open"`
		}{}
	}
	tr := translator{b.host}
	c := s.ctl
	w := c.Wizard()
	enabled := w.FieldsEnabled()
	out := CalDAVState{Open: true, Phase: phaseName(w.Phase), Texts: map[string]string{
		"title":             contacts.WizardTitle(tr),
		"subtitle":          calendar.CalDAVSubtitle(tr),
		"name":              calendar.CalDAVField(calendar.CalDAVName, tr),
		"server":            calendar.CalDAVField(calendar.CalDAVServer, tr),
		"serverPlaceholder": calendar.ServerPlaceholder,
		"username":          calendar.CalDAVField(calendar.CalDAVUsername, tr),
		"password":          calendar.CalDAVField(calendar.CalDAVPassword, tr),
		"passwordNote":      calendar.PasswordNote(tr),
		"discover":          calendar.DiscoverButton(tr),
		"certificate":       calendar.CertificateLabel(tr),
		"trust":             calendar.TrustButton(tr),
		"calendars":         contacts.CalendarsHeading(tr),
		"addressBooks":      contacts.AddressBooksHeading(tr),
		"mailAccount":       calendar.MailAccountSetting(tr),
		"footer":            calendar.CalDAVFooter(tr),
		"cancel":            calendar.Cancel(tr),
		"add":               calendar.AddButton(tr),
	},
		Name: w.Name, Server: w.Server, Username: w.Username,
		HasPassword:   s.hasPassword && w.Phase != calendar.WizardAdded,
		FieldsEnabled: enabled, CanDiscover: w.CanDiscover(),
		Progress: calendar.WizardProgress(w, tr), Error: c.ErrorText(),
		ServerChanged: calendar.ServerChanged(w, tr), Certificate: calendar.CertificateText(w, tr),
		Listed: w.Listed != nil, Found: calendar.FoundLine(w, tr),
		ShowCalendars: w.Listed != nil && len(w.Listed.Calendars) > 0,
		Calendars:     []CalDAVCalendarRow{}, AddressBooks: []CalDAVBookRow{},
		ShowMailAccount: w.ShowsMailAccount(), CanAdd: w.CanAdd(),
		MailAccounts: []PrefsOption{{Value: "", Title: calendar.NoMailAccount(tr)}},
	}
	if f, ok := c.ErrorField(); ok {
		switch f {
		case calendar.CalDAVPassword:
			out.ErrorField = "password"
		case calendar.CalDAVServer:
			out.ErrorField = "server"
		}
	}
	_, out.OffersTrust = w.TrustOffer()
	out.ShowCertificate = out.Certificate != "" || out.OffersTrust
	listed := w.Phase == calendar.WizardListed
	for _, k := range c.ListedCalendars() {
		out.Calendars = append(out.Calendars, CalDAVCalendarRow{Href: k.Href, Name: k.Name, Note: k.Note,
			Selected: k.Selected, Enabled: listed})
	}
	if w.Listed != nil {
		for _, bk := range w.Listed.AddressBooks {
			name := contacts.Clean(bk.Name, api.MaxContactFieldBytes)
			if name == "" {
				name = contacts.WindowTitle(tr)
			}
			row := CalDAVBookRow{Name: name}
			if bk.ReadOnly {
				row.ReadOnly = contacts.ReadOnly(tr)
			}
			out.AddressBooks = append(out.AddressBooks, row)
		}
	}
	for _, m := range c.MailAccounts() {
		out.MailAccounts = append(out.MailAccounts, PrefsOption{Value: string(m.ID), Title: m.Name})
		if m.ID == w.MailAccount && w.MailAccount != "" {
			out.MailAccount = string(m.ID)
		}
	}
	if s.trust != nil {
		out.Trust = b.trustState(s.trust.req)
	}
	return out
}

// trustState writes the confirmation (confirmCalDAVTrust, the account
// assistant's msgids).
func (b *Bridge) trustState(req calendarctl.TrustRequest) *TrustState {
	return trustStateOf(b.host, req, b.now(), b.loc)
}

// trustStateOf writes the confirmation of req with the host's catalogs,
// the certificate's dates in loc relative to now: the CalDAV sheet's and
// the web storage assistant's (storage.go).
func trustStateOf(h Host, req calendarctl.TrustRequest, now time.Time, loc *time.Location) *TrustState {
	c := *req.Problem.Cert
	list := slices.DeleteFunc(slices.Clone(req.Servers), func(s string) bool { return s == "" })
	servers := strings.Join(list, ", ")
	previous := ""
	if req.Changed && req.Previous != "" {
		previous = certtrust.FormatFingerprint(req.Previous)
	}
	out := &TrustState{Confirm: plainLabel(h.T("_Trust")), Cancel: plainLabel(h.T("_Cancel")), Default: choiceCancel,
		Details: []TrustDetail{}, Reason: string(req.Problem.Reason), Changed: req.Changed, Servers: list,
		Fingerprint: certtrust.FormatFingerprint(c.SHA256), Previous: previous, Subject: c.Subject, Issuer: c.Issuer}
	if out.Servers == nil {
		out.Servers = []string{}
	}
	if req.Changed {
		out.Heading = h.T("Trust the New Certificate?")
		out.Body = fmt.Sprintf(h.T("The certificate of %s has changed since you trusted it. If you did not renew it yourself, someone may be intercepting the connection. Trust the new certificate only if you know why it changed."), servers)
	} else {
		out.Heading = h.T("Trust This Certificate?")
		out.Body = fmt.Sprintf(h.T("Only trust a certificate you expect, for example the one of a mail bridge on your own computer. Malachi Mail will then accept exactly this certificate for %s and no other, even if it is self-signed, issued for another name or expired."), servers)
	}
	add := func(label, value string, mono bool) {
		if value != "" {
			out.Details = append(out.Details, TrustDetail{Label: label, Value: value, Monospace: mono})
		}
	}
	add(h.C("certificate", "SHA-256 fingerprint"), out.Fingerprint, true)
	add(h.C("certificate", "Previously trusted"), previous, true)
	add(h.C("certificate", "Issued to"), certtrust.IssuedTo(c), false)
	add(h.C("certificate", "Issued by"), c.Issuer, false)
	if !c.NotBefore.IsZero() && !c.NotAfter.IsZero() {
		period := fmt.Sprintf(h.C("certificate", "%s to %s"), shortDateIn(h, loc, c.NotBefore, now), shortDateIn(h, loc, c.NotAfter, now))
		add(h.C("certificate", "Valid"), period, false)
		out.NotBefore, out.NotAfter = c.NotBefore.UTC().Format(time.RFC3339), c.NotAfter.UTC().Format(time.RFC3339)
	}
	if c.SelfSigned {
		out.SelfSigned = h.C("certificate", "Self-signed")
	}
	return out
}

// shortDateIn is widget.FormatDate: the time for today, "2 Sep" within the
// year, "2025-09-02" otherwise, in loc and the user's language.
func shortDateIn(h Host, loc *time.Location, t, now time.Time) string {
	if t.IsZero() {
		return ""
	}
	t, now = t.In(loc), now.In(loc)
	ty, tm, td := t.Date()
	ny, nm, nd := now.Date()
	switch {
	case ty == ny && tm == nm && td == nd:
		return h.Strftime(t, h.T("%H:%M"))
	case ty == ny:
		return h.Strftime(t, h.T("%-d %b"))
	}
	return h.Strftime(t, h.T("%Y-%m-%d"))
}
