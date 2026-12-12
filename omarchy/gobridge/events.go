// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

package main

// What the bridge hands the window besides its state (Host.Emit): the
// states of the detail and the editor, the questions, and the hand-offs
// out of the calendar, each a kind and its JSON. calendarbridge.h lists
// them for the QML side.
const (
	eventState          = "state"
	eventDetailState    = "detailState"
	eventEditorState    = "editorState"
	eventEditorRaise    = "editorRaise"
	eventTimeZones      = "timeZones"
	eventClosePopover   = "closePopover"
	eventToast          = "toast"
	eventSignIn         = "signIn"
	eventQuestion       = "question"
	eventQuestionClosed = "questionClosed"
	eventOpenLink       = "openLink"
	eventShowInvitation = "showInvitation"

	// Preferences → Calendar (prefs.go) and the Add CalDAV Calendar
	// sheet (caldav.go).
	eventPrefsState    = "prefsState"
	eventPrefsToast    = "prefsToast"
	eventPrefsPassword = "prefsPassword"
	eventCalDAVState   = "caldavState"
	eventCalDAVRaise   = "caldavRaise"

	// The invitation cards in Mail (invitation.go): a card's state, a
	// card gone, and Show in Calendar's turn to the Calendar.
	eventInvitationState  = "invitationState"
	eventInvitationClosed = "invitationClosed"
	eventShowInCalendar   = "showInCalendar"

	// The calendar's desktop notifications (alerts.go): an alert's
	// notification to send or replace, one to take back, and the main
	// window to present (a Join, an unreadable activation).
	eventAlertShow     = "alertShow"
	eventAlertWithdraw = "alertWithdraw"
	eventPresent       = "present"
)

// textEvent is a toast's sentence.
type textEvent struct {
	Text string `json:"text"`
}

// accountEvent names an account (Sign In…).
type accountEvent struct {
	Account string `json:"account"`
}

// linkEvent is a link to open (Join Video Call, a link of the notes).
type linkEvent struct {
	URL string `json:"url"`
}

// invitationEvent is Show Invitation in Mail: the message to reveal.
type invitationEvent struct {
	Account string `json:"account"`
	Message string `json:"message"`
}

// zonesEvent is the time zones the editor offers.
type zonesEvent struct {
	Zones []string `json:"zones"`
}
