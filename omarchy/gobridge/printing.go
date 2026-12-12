// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"encoding/json"
	"fmt"
	"sort"
	"strconv"
	"strings"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/printing"
)

// Printing (docs/plans/toolbar-customization.md §8, P1–P8) for the Qt
// window: the GTK client's ui/internal/window/print.go without its
// widgets. The document is ui/internal/printing's Fragment, used as it
// is; what the GTK glue decides around it is here, mirrored function by
// function (printLayout, printOrder, ownRole, printHeader, printBody,
// printEvent, printDay, refreshPrint, printMessages, printSection,
// printCalendar):
//
//   - Messages (omprintMessages): the messages of a selection, a
//     conversation row's folder members or a message window's one
//     message, each with its folder's role; its header from message.get,
//     its whole body from message.body without trimQuoted, asked
//     directly (never through the reader's variant of the cache);
//   - Calendar (omprintCalendar): the Calendar's selected event, else
//     the day its view stands on (P8);
//   - Enabled (omprintEnabled): whether win.print acts in a mode.
//
// Each print ends in "print.document" ({token, html, title}: the
// fragment, which the application loads through the locked view's
// document and policy and hands to the desktop's Print portal), or in
// "print.failed" ({token}) when the event could not be read (GTK drops
// that print with a warning in the log). The texts of the fields are the
// GTK reader's (widget.FormatParticipants, FormatDateTime, FormatSize,
// chipAttachments, chipName, subjectText), mirrored below over the host's
// catalogs and strftime, as the widget package needs GLib.

// The kinds of the events (gohost.cpp routes the prefix to
// printbridge.h).
const (
	eventPrintDocument = "print.document"
	eventPrintFailed   = "print.failed"
)

// The window's modes as Enabled names them (board.ModeMail,
// board.ModeBoard, board.ModeCalendar of the GTK window).
const (
	printModeMail     = "mail"
	printModeBoard    = "board"
	printModeCalendar = "calendar"
)

// printGetTimeout is message.get's (the GTK window's rpcTimeout, through
// its cache), printBodyTimeout message.body's (remote.go remoteTimeout).
const (
	printGetTimeout  = 5 * time.Second
	printBodyTimeout = 30 * time.Second
)

// PrintBridge is the window's printing.
type PrintBridge struct {
	host Host
	loop *Loop
	call board.Caller
	loc  *time.Location
	// calendar is the Calendar's bridge (nil: none).
	calendar func() *Bridge
	stopped  bool
}

// NewPrintBridge is the printing over host, its calls through call; the
// Calendar's bridge is asked of calendar when a day or an event prints.
func NewPrintBridge(host Host, loop *Loop, call board.Caller, calendar func() *Bridge) *PrintBridge {
	return &PrintBridge{host: host, loop: loop, call: call, loc: time.Local, calendar: calendar}
}

// Stop ends the printing: an answer still on its way prints nothing.
func (p *PrintBridge) Stop() { p.stopped = true }

func (p *PrintBridge) tr() printing.Translator { return translator{p.host} }

// PrintDocument is "print.document": the fragment of one print and the
// job's title (the first message's subject, the event's title, the
// day's heading).
type PrintDocument struct {
	Token int    `json:"token"`
	HTML  string `json:"html"`
	Title string `json:"title"`
}

// PrintFailed is "print.failed".
type PrintFailed struct {
	Token int `json:"token"`
}

// PrintMessagesArgs are omprintMessages' arguments: the token the
// application knows the print by, how many rows were selected (a message
// window: 1) and the messages they stand for, each with its folder's role
// (the summary as the list holds it, api.MessageSummary's JSON).
type PrintMessagesArgs struct {
	Token    int            `json:"token"`
	Rows     int            `json:"rows"`
	Messages []PrintMessage `json:"messages"`
}

// PrintMessage is a message of a print.
type PrintMessage struct {
	Summary api.MessageSummary `json:"summary"`
	Role    api.FolderRole     `json:"role"`
}

// printLayout is how the rows print: several rows page by page (P5), a
// row that stands for several messages (a conversation) as one
// conversation, else one message (print.go printLayout).
func printLayout(rows, messages int) printing.Layout {
	switch {
	case rows > 1:
		return printing.Pages
	case messages > 1:
		return printing.Conversation
	}
	return printing.Single
}

// printOrder is what a print takes of list: at most printing.MaxMessages,
// a conversation oldest first (by date, then id) (print.go printOrder).
func printOrder(list []api.MessageSummary, layout printing.Layout) []api.MessageSummary {
	out := append([]api.MessageSummary(nil), list...)
	if len(out) > printing.MaxMessages {
		out = out[:printing.MaxMessages]
	}
	if layout == printing.Conversation {
		sort.SliceStable(out, func(i, j int) bool {
			if !out[i].Date.Equal(out[j].Date) {
				return out[i].Date.Before(out[j].Date)
			}
			return out[i].ID < out[j].ID
		})
	}
	return out
}

// ownRole reports whether a message in a folder of role r is the user's
// own, whose Bcc the print shows (P6; print.go ownRole).
func ownRole(r api.FolderRole) bool {
	return r == api.RoleSent || r == api.RoleDrafts || r == api.RoleOutbox
}

// printEnabled is whether win.print acts (print.go refreshPrint): in
// Mail while 1 to MaxMessages rows are selected, always in the Calendar,
// never on the Board.
func printEnabled(mode string, rows int) bool {
	switch mode {
	case printModeCalendar:
		return true
	case printModeMail:
		return rows > 0 && rows <= printing.MaxMessages
	}
	return false
}

// --- the reader's texts (ui/internal/widget/format.go, window/attachments.go,
// window/message_view.go) -----------------------------------------------------

// printFormat writes a header's fields as the GTK reader does, over the
// host's catalogs and strftime in the zone loc.
type printFormat struct {
	host Host
	loc  *time.Location
}

// subjectText is the subject to display; an empty one gets a placeholder
// (message_view.go subjectText).
func (f printFormat) subjectText(subject string) string {
	if s := strings.TrimSpace(subject); s != "" {
		return s
	}
	return f.host.T("(No subject)")
}

// displayName is the short form of an address (widget.DisplayName).
func displayName(a api.Address) string {
	if name := strings.TrimSpace(a.Name); name != "" {
		return name
	}
	return strings.TrimSpace(a.Address)
}

// participants joins the display names of a list, each address once
// (widget.FormatParticipants).
func (f printFormat) participants(list []api.Address) string {
	seen := make(map[string]bool, len(list))
	names := make([]string, 0, len(list))
	for _, a := range list {
		key := strings.ToLower(strings.TrimSpace(a.Address))
		if key == "" {
			key = "name:" + strings.ToLower(strings.TrimSpace(a.Name))
		}
		if key == "name:" || seen[key] {
			continue
		}
		seen[key] = true
		names = append(names, displayName(a))
	}
	return strings.Join(names, f.host.C("participant list separator", ", "))
}

// dateTime is a full date with time in the local zone
// (widget.FormatDateTime).
func (f printFormat) dateTime(t time.Time) string {
	return f.host.Strftime(t.In(f.loc), f.host.T("%a, %-d %b %Y at %H:%M"))
}

// size is a byte count in decimal units (widget.FormatSize).
func (f printFormat) size(n int64) string {
	if n < 1000 {
		return fmt.Sprintf(f.host.T("%d B"), n)
	}
	v := float64(n)
	switch {
	case n >= 999_500_000:
		return fmt.Sprintf(f.host.T("%s GB"), f.sizeNumber(v/1e9))
	case n >= 999_500:
		return fmt.Sprintf(f.host.T("%s MB"), f.sizeNumber(v/1e6))
	default:
		return fmt.Sprintf(f.host.T("%s kB"), f.sizeNumber(v/1e3))
	}
}

// sizeNumber writes v with one decimal below 100 and none from there, with
// the translated decimal separator (widget's sizeNumber).
func (f printFormat) sizeNumber(v float64) string {
	prec := 1
	if v >= 99.95 {
		prec = 0
	}
	s := strconv.FormatFloat(v, 'f', prec, 64)
	return strings.Replace(s, ".", f.host.C("decimal separator", "."), 1)
}

// chipName is an attachment's label (attachments.go chipName).
func (f printFormat) chipName(a api.Attachment) string {
	if n := strings.TrimSpace(a.Filename); n != "" {
		return n
	}
	return f.host.T("Attachment")
}

// showsHTML reports whether the reader puts b in the HTML view
// (attachments.go showsHTML).
func showsHTML(b *api.MessageBodyResult) bool {
	return b != nil && b.BodyState == api.BodyFetched && b.HTML != ""
}

// chipAttachments is what gets a chip: every attachment, minus the parts
// the HTML on display shows inline (attachments.go chipAttachments,
// without an invitation card: the print has none).
func chipAttachments(atts []api.Attachment, b *api.MessageBodyResult) []api.Attachment {
	html := showsHTML(b)
	out := make([]api.Attachment, 0, len(atts))
	for _, a := range atts {
		if html && a.ContentID != "" && a.PartID != "" && b.InlineParts[a.ContentID] == a.PartID {
			continue
		}
		out = append(out, a)
	}
	return out
}

// printHeader is a message's header for the print from its summary s, the
// message.get answer m (nil: not known) and its body b (nil: not known),
// formatted as the reader formats them; Bcc only with own (print.go
// printHeader).
func (f printFormat) printHeader(s api.MessageSummary, m *api.Message, b *api.MessageBodyResult, own bool) printing.Header {
	if m != nil {
		s = m.MessageSummary
	}
	h := printing.Header{
		Subject: f.subjectText(s.Subject),
		From:    f.participants(s.From),
		To:      f.participants(s.To),
	}
	if !s.Date.IsZero() {
		h.Date = f.dateTime(s.Date)
	}
	if m != nil {
		h.Cc = f.participants(m.CC)
		if own {
			h.Bcc = f.participants(m.BCC)
		}
		for _, a := range chipAttachments(m.Attachments, b) {
			h.Attachments = append(h.Attachments, f.chipName(a)+" ("+f.size(a.Size)+")")
		}
	}
	return h
}

// printBody is the body the print shows: the sanitiser's HTML when the
// reader would show it (showsHTML, not withheld), else the plain text,
// else the summary's snippet (print.go printBody).
func printBody(s api.MessageSummary, b *api.MessageBodyResult) printing.Body {
	if showsHTML(b) && !b.HTMLWithheld {
		return printing.Body{HTML: b.HTML}
	}
	if b != nil && strings.TrimSpace(b.Text) != "" {
		return printing.Body{Text: b.Text}
	}
	return printing.Body{Text: s.Snippet}
}

// printEvent is an event's print from its detail (print.go printEvent).
func printEvent(d calendar.Detail) printing.Event {
	e := printing.Event{
		Title: d.Title,
		Lines: []string{d.TimeLine, d.Recurrence, d.Location, d.CalendarLine, d.PeopleLine},
		Notes: d.Notes,
	}
	for _, a := range d.Attendees {
		who := a.Name
		if who == "" {
			who = a.Address
		}
		if a.ResponseText != "" {
			who += " — " + a.ResponseText
		}
		e.Attendees = append(e.Attendees, who)
	}
	return e
}

// printDay is a day's print (P7): the day's heading and its events as the
// agenda lists them, all-day first (print.go printDay).
func printDay(occ []api.Occurrence, day, now time.Time, env calendar.Env, showDeclined bool) string {
	var items []printing.DayItem
	if days := calendar.Agenda(occ, day, 1, now, env, showDeclined); len(days) > 0 {
		for _, it := range days[0].Items {
			items = append(items, printing.DayItem{
				Time: calendar.ItemTime(it, env), Title: it.Occurrence.Title, Location: it.Occurrence.Location,
			})
		}
	}
	return printing.DaySection(calendar.DayHeading(day, now, env), items, calendar.AgendaEmpty(env.Tr))
}

// --- the prints -----------------------------------------------------------------

// printFetched is what the daemon answered for a message of a print:
// message.get's message and message.body's body, each nil when its call
// failed.
type printFetched struct {
	msg  *api.Message
	body *api.MessageBodyResult
}

// Messages prints the messages of raw (PrintMessagesArgs) in the layout
// of its rows (print.go printSelection and printMessages; a message
// window's msg.print is one row of one message): each message's section
// in order once its header and body arrived. False when there is nothing
// to print.
func (p *PrintBridge) Messages(raw []byte) bool {
	var a PrintMessagesArgs
	if p.stopped || json.Unmarshal(raw, &a) != nil {
		return false
	}
	list := make([]api.MessageSummary, 0, len(a.Messages))
	roles := make(map[api.MessageID]api.FolderRole, len(a.Messages))
	for _, m := range a.Messages {
		list = append(list, m.Summary)
		roles[m.Summary.ID] = m.Role
	}
	layout := printLayout(a.Rows, len(list))
	list = printOrder(list, layout)
	if len(list) == 0 {
		return false
	}
	token := a.Token
	// The calls off the main thread (Caller), one message after the
	// other; the texts on it, as the host answers there only.
	go func() {
		fetched := make([]printFetched, len(list))
		for i, s := range list {
			fetched[i] = p.fetch(s)
		}
		p.loop.Post(func() {
			if p.stopped {
				return
			}
			f := printFormat{host: p.host, loc: p.loc}
			sections := make([]string, len(list))
			for i, s := range list {
				m, b := fetched[i].msg, fetched[i].body
				sections[i] = printing.Message(printing.HeaderRows(p.tr(), f.printHeader(s, m, b, ownRole(roles[s.ID]))), printBody(s, b))
			}
			p.emit(eventPrintDocument, PrintDocument{Token: token, HTML: printing.Fragment(sections, layout),
				Title: f.subjectText(list[0].Subject)})
		})
	}()
	return true
}

// fetch asks the daemon for a message's header and its whole body
// (print.go printSection): message.get, then message.body without
// trimQuoted. A call that fails leaves its half nil: the summary's
// header, the snippet for a body (the GTK window falls back to its
// cache's body first; this window has none of its own here).
func (p *PrintBridge) fetch(s api.MessageSummary) printFetched {
	var out printFetched
	ctx, cancel := context.WithTimeout(context.Background(), printGetTimeout)
	var got api.MessageGetResult
	if err := p.call.Call(ctx, api.MethodMessageGet, api.MessageGetParams{AccountID: s.AccountID, MessageID: s.ID}, &got); err == nil {
		out.msg = &got.Message
	}
	cancel()
	ctx, cancel = context.WithTimeout(context.Background(), printBodyTimeout)
	defer cancel()
	var body api.MessageBodyResult
	if err := p.call.Call(ctx, api.MethodMessageBody, api.MessageBodyParams{AccountID: s.AccountID, MessageID: s.ID}, &body); err == nil {
		out.body = &body
	}
	return out
}

// Calendar prints the Calendar's selected event, else the day its view
// stands on (P8: in the week and month the anchor's day; print.go
// printCalendar). False without a Calendar that was entered.
func (p *PrintBridge) Calendar(token int) bool {
	if p.stopped || p.calendar == nil {
		return false
	}
	b := p.calendar()
	if b == nil || b.ctl == nil {
		return false
	}
	c := b.ctl
	env := b.env()
	if o, ok := c.SelectedOccurrence(); ok && o.EventID != "" {
		src := c.Source()
		src.Event(o.EventID, o.RecurrenceID, false, func(e *api.Event, err *api.Error) {
			if p.stopped {
				return
			}
			if err != nil || e == nil {
				p.emit(eventPrintFailed, PrintFailed{Token: token})
				return
			}
			snap := src.Snapshot()
			cal := ""
			if e.CalendarID != "" {
				cal = snap.CalendarName(e.CalendarID)
			}
			d := calendar.DetailOf(*e, snap.AccountName(e.AccountID), cal, env)
			frag := printing.Fragment([]string{printing.EventSection(printEvent(d))}, printing.Single)
			p.emit(eventPrintDocument, PrintDocument{Token: token, HTML: frag, Title: d.Title})
		})
		return true
	}
	now := b.now()
	day := c.Anchor()
	frag := printing.Fragment([]string{printDay(c.Occurrences(), day, now, env, c.ShowDeclined())}, printing.Single)
	p.emit(eventPrintDocument, PrintDocument{Token: token, HTML: frag, Title: calendar.DayHeading(day, now, env)})
	return true
}

func (p *PrintBridge) emit(kind string, payload any) {
	if p.stopped {
		return
	}
	raw, err := json.Marshal(payload)
	if err != nil {
		return
	}
	p.host.Emit(kind, raw)
}
