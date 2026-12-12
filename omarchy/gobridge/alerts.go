// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"context"
	"encoding/json"
	"strconv"
	"time"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/calendarctl"
	"github.com/schotek/malachi/ui/internal/calendardata"
)

// The calendar's desktop notifications (ui/internal/window/
// calendar_alerts.go, calendar_notify.go) without GNotification: the
// application-wide calendarctl.CalendarAlertsController, fed with every
// notify.eventAlert the application hands the bridge (Notify) whether or
// not the Calendar ever showed, and the invitation part of a new
// message's notification (InvitationNote, omcalInvitationNotification).
//
// An alert due is handed to the window as "alertShow" (alertEvent: its
// notification key "alert-<id>", title, body, buttons and the target the
// window gives back), dismissed from any client as "alertWithdraw"; the
// window sends what the user did as the action "alertActivated" {key,
// action, target}: "default" (the click: dismissed, the Calendar's Day of
// the event with its detail, as Window.showInCalendar), "join" (dismissed,
// the video call's link from event.get through the window's link
// confirmation) or "snooze" (event.snoozeAlert, 5 minutes). GNotification
// reports no close, so a notification closed by the user dismisses
// nothing (the daemon's alert stays due for the other clients); the
// window sends nothing for it. Preferences → Notifications'
// desktop-notifications is read here (Enabled), the sound by the window.
//
// The new message's notification is the window's (the mail Notifier);
// its Accept and Remove from Calendar come back as "notifAcceptInvitation"
// and "notifRemoveCancelled" {accountId, messageId} and run here over the
// message's card (message.get) with an InvitationController
// (Window.CalendarInvitationAction, answerNotified); its Show opens the
// message on the window's side.

// The settings the alerts read (the gschema's names).
const keyDesktopNotifications = "desktop-notifications"

// alertNotificationPrefix is the start of an alert's notification key
// (calendarAlertNotificationPrefix).
const alertNotificationPrefix = "alert-"

// The actions of an alert's notification: the click and its buttons.
const (
	alertActionDefault = "default"
	alertActionJoin    = "join"
	alertActionSnooze  = "snooze"
)

// The buttons of a new message's notification with an invitation or a
// cancellation; each is also the bridge action it runs (notifShow is the
// window's own: it opens the message).
const (
	notifAcceptInvitation = "notifAcceptInvitation"
	notifShow             = "notifShow"
	notifRemoveCancelled  = "notifRemoveCancelled"
)

// notifRPCTimeout bounds message.get of a notification's answer
// (window/actions.go rpcTimeout).
const notifRPCTimeout = 5 * time.Second

// noteAction is a button of a notification: the id the window hands back
// and its label.
type noteAction struct {
	ID    string `json:"id"`
	Label string `json:"label"`
}

// alertEvent is "alertShow": a notification to send, or to replace the one
// of the same key.
type alertEvent struct {
	Key     string       `json:"key"`
	AlertID string       `json:"alertId"`
	Title   string       `json:"title"`
	Body    string       `json:"body"`
	Actions []noteAction `json:"actions"`
	// Target is what the window hands back with the activation
	// (CalendarAlertTarget.Variant): alert, account, event, recurrence id
	// ("" none) and the day in Unix seconds ("0" none).
	Target []string `json:"target"`
}

// keyEvent is "alertWithdraw": the notification of the key goes.
type keyEvent struct {
	Key string `json:"key"`
}

// alertTarget is the parameter of an alert's actions
// (window.CalendarAlertTarget).
type alertTarget struct {
	AlertID      api.AlertID
	AccountID    api.AccountID
	EventID      api.EventID
	RecurrenceID api.DateOrTime
	Day          time.Time
}

// alertKey is the notification key of an alert (alertNotificationID).
func alertKey(id api.AlertID) string { return alertNotificationPrefix + string(id) }

// targetOf is the target of an alert's notification as the window
// carries it.
func targetOf(r calendarctl.AlertRequest) []string {
	var day int64
	if !r.Day.IsZero() {
		day = r.Day.Unix()
	}
	return []string{string(r.AlertID), string(r.AccountID), string(r.EventID), string(r.RecurrenceID),
		strconv.FormatInt(day, 10)}
}

// parseAlertTarget reads a target back (ParseCalendarAlertTarget): false
// for another shape, without the alert and the event, or for an alert not
// of key; it came back over the session bus, no more trusted than a
// click.
func parseAlertTarget(key string, v []string, loc *time.Location) (alertTarget, bool) {
	if len(v) != 5 {
		return alertTarget{}, false
	}
	t := alertTarget{AlertID: api.AlertID(v[0]), AccountID: api.AccountID(v[1]), EventID: api.EventID(v[2]),
		RecurrenceID: api.DateOrTime(v[3])}
	if s, err := strconv.ParseInt(v[4], 10, 64); err != nil {
		return alertTarget{}, false
	} else if s > 0 {
		t.Day = time.Unix(s, 0).In(loc)
	}
	if t.AlertID == "" || t.EventID == "" || key != alertKey(t.AlertID) {
		return alertTarget{}, false
	}
	return t, true
}

// alertsCtl is the application's alerts controller (Window.calendarAlerts),
// made on the first alert or action: it needs no Calendar shown. Its
// writes go to the calendar source, made then (calendarSource).
func (b *Bridge) alertsCtl() *calendarctl.CalendarAlertsController {
	if b.alerts != nil {
		return b.alerts
	}
	a := calendarctl.NewCalendarAlertsController(b.Source(), b.options())
	a.Enabled = b.desktopNotifications
	a.OnPresent = b.presentAlert
	a.OnWithdraw = func(id api.AlertID) { b.emit(eventAlertWithdraw, keyEvent{Key: alertKey(id)}) }
	// A snooze or a dismissal that failed is a log line in GTK, not a
	// toast: nothing is shown.
	a.OnError = func(string) {}
	b.alerts = a
	return a
}

// desktopNotifications is Preferences → Notifications' switch
// (desktop-notifications): on unless it reads false.
func (b *Bridge) desktopNotifications() bool {
	var on bool
	if raw := b.host.Setting(keyDesktopNotifications, nil); raw != nil && json.Unmarshal(raw, &on) == nil {
		return on
	}
	return true
}

// presentAlert hands the window an alert's notification (presentAlert,
// alertNote): Join only with a video call, then Snooze.
func (b *Bridge) presentAlert(r calendarctl.AlertRequest) {
	tr := translator{b.host}
	ev := alertEvent{Key: alertKey(r.AlertID), AlertID: string(r.AlertID), Title: r.Title, Body: r.Body,
		Actions: []noteAction{}, Target: targetOf(r)}
	if r.Category() == calendarctl.CategoryEventAlertJoin {
		ev.Actions = append(ev.Actions, noteAction{ID: alertActionJoin, Label: calendar.Join(tr)})
	}
	ev.Actions = append(ev.Actions, noteAction{ID: alertActionSnooze, Label: calendar.Snooze(tr)})
	b.emit(eventAlertShow, ev)
}

// alertActivated answers an alert's notification (CalendarAlertAction).
func (b *Bridge) alertActivated(a Args) bool {
	t, ok := parseAlertTarget(a.Key, a.Target, b.loc)
	if !ok {
		// A target it cannot read presents the main window, as
		// app.open-message does.
		b.emit(eventPresent, struct{}{})
		return false
	}
	alerts := b.alertsCtl()
	switch a.Action {
	case alertActionDefault:
		alerts.Dismiss(t.AlertID)
		var day *time.Time
		if !t.Day.IsZero() {
			day = &t.Day
		}
		b.revealInCalendar(t.EventID, t.RecurrenceID, day)
	case alertActionJoin:
		alerts.Dismiss(t.AlertID)
		b.joinAlertCall(t)
	case alertActionSnooze:
		alerts.Snooze(t.AlertID)
	default:
		return false
	}
	return true
}

// joinAlertCall opens the alerted event's video call: its link from
// event.get (never the notification's), through the window's link
// confirmation; a failure is a toast on the main window.
func (b *Bridge) joinAlertCall(t alertTarget) {
	opts := b.options()
	b.Source().Event(t.EventID, t.RecurrenceID, false, func(e *api.Event, err *api.Error) {
		if err != nil {
			b.emit(eventPresent, struct{}{})
			b.emit(eventToast, textEvent{Text: opts.ErrorMessage(err, "")})
			return
		}
		if e == nil || e.VideoCallLink == nil || e.VideoCallLink.URL == "" {
			return
		}
		b.emit(eventPresent, struct{}{})
		b.emit(eventOpenLink, linkEvent{URL: e.VideoCallLink.URL})
	})
}

// InvitationNote is how a new message's notification reads with an
// invitation or a cancellation (calendarctl.InvitationNotificationOf and
// invitationButtons), the JSON of omcalInvitationNotification. Retitled
// false: the mail notification as it is.
type InvitationNote struct {
	Retitled bool         `json:"retitled"`
	Title    string       `json:"title"`
	Body     string       `json:"body"`
	Actions  []noteAction `json:"actions"`
}

// InvitationNoteOf is the notification of a new message whose summary is
// the JSON of api.InvitationSummary (empty, null or unreadable: none):
// Accept and Show while an invitation is unanswered, Remove from Calendar
// until a cancellation is processed. A pure function of its arguments.
func InvitationNoteOf(summary []byte, env calendar.Env) InvitationNote {
	out := InvitationNote{Actions: []noteAction{}}
	var s *api.InvitationSummary
	if len(summary) == 0 || json.Unmarshal(summary, &s) != nil {
		return out
	}
	n, ok := calendarctl.InvitationNotificationOf(s, env)
	if !ok {
		return out
	}
	out.Retitled, out.Title, out.Body = true, n.Title, n.Body
	tr := env.Tr
	switch n.Category {
	case calendarctl.CategoryInvitation:
		out.Actions = append(out.Actions,
			noteAction{ID: notifAcceptInvitation, Label: calendar.ResponseAction(api.ResponseAccepted, tr)},
			noteAction{ID: notifShow, Label: calendar.Show(tr)})
	case calendarctl.CategoryCancellation:
		out.Actions = append(out.Actions, noteAction{ID: notifRemoveCancelled, Label: calendar.RemoveFromCalendar(tr)})
	}
	return out
}

// notifInvitation answers a new message's notification: Accept with the
// card's default calendar, or Remove from Calendar, over the message's
// card as message.get gives it now (CalendarInvitationAction). A failure,
// or a card that cannot do it any more (answered elsewhere), is a toast.
func (b *Bridge) notifInvitation(a Args, cancel bool) bool {
	if a.AccountID == "" || a.MessageID == "" {
		return false
	}
	acc, id := api.AccountID(a.AccountID), api.MessageID(a.MessageID)
	go func() {
		var res api.MessageGetResult
		ctx, cancelCtx := context.WithTimeout(context.Background(), notifRPCTimeout)
		err := b.caller.Call(ctx, api.MethodMessageGet, api.MessageGetParams{AccountID: acc, MessageID: id}, &res)
		cancelCtx()
		b.loop.Post(func() {
			if b.stopped {
				return
			}
			opts := b.options()
			if err != nil {
				b.emit(eventToast, textEvent{Text: opts.ErrorMessage(calendardata.AsError(err), "")})
				return
			}
			if res.Message.Invitation == nil {
				b.emit(eventToast, textEvent{Text: calendar.InvalidLine(opts.Env.Tr)})
				return
			}
			b.answerNotified(opts, acc, id, *res.Message.Invitation, cancel)
		})
	}()
	return true
}

// answerNotified runs Accept or Remove from Calendar of a notification on
// the message's card (answerNotified).
func (b *Bridge) answerNotified(opts calendarctl.Options, acc api.AccountID, id api.MessageID,
	card api.InvitationCard, cancel bool) {
	c := calendarctl.NewInvitationController(b.Source(), opts, acc, id, card, true)
	// ran: the card took the action (it went busy); the answer may come
	// before Respond returns (an in-memory source without a loop).
	ran := false
	c.OnChange = func() {
		if c.Busy() {
			ran = true
			return
		}
		if !ran {
			return
		}
		c.Stop()
		if e := c.Error(); e != "" {
			b.emit(eventToast, textEvent{Text: e})
		}
	}
	if cancel {
		c.ApplyCancel()
	} else {
		c.Respond(api.ResponseAccepted, false)
	}
	if !ran {
		// The card cannot do it (answered elsewhere, not a cancellation
		// any more): its state line says why.
		c.Stop()
		line := c.StateLine()
		if line == "" {
			line = calendar.InvalidLine(opts.Env.Tr)
		}
		b.emit(eventToast, textEvent{Text: line})
	}
}

// notifAction runs the actions of the notifications; ok false when name
// is none of them.
func (b *Bridge) notifAction(name string, a Args) (taken, ok bool) {
	switch name {
	case "alertActivated":
		return b.alertActivated(a), true
	case notifAcceptInvitation:
		return b.notifInvitation(a, false), true
	case notifRemoveCancelled:
		return b.notifInvitation(a, true), true
	}
	return false, false
}
