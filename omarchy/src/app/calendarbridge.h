// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The Calendar (the window's third mode) behind the window: the GTK
// client's own Go code (ui/internal/calendar, calendarctl, calendardata)
// in the Go archive omarchy/gobridge (libomarchygo.a), and this object,
// its glue. The calendar's logic is not ported: the controller, the source
// and the layout of every view are the GTK client's, and Qt only draws.
// MailApp makes the one bridge and names it `calendar` in QML.
//
// This object wires the archive to the application: the daemon's calls go
// through the Connection's RpcClient, its notifications and the
// connection's ready and lost reach the calendar's source, its texts come
// from the shared catalogs (the GTK msgids, po/) and its dates from
// listformat::strftime in the user's language, the view it shows last is
// the key calendar-view of the settings and the Not Now of a sync offer
// account-services-dismissed. With MALACHI_OMARCHY_SAMPLES=1 (Options::
// samples), MALACHI_CALENDAR_SAMPLES=1 or without a connection it is the
// invented sample calendar, never the daemon's.
//
// The message list's rows ask the archive too (omcalListInvitation, at
// once on the main thread, without the Calendar shown): the bridge installs
// itself as the provider of their invitation pills and preview lines
// (listrows.h invitationLook) while it is the current one.
//
// The calendar's desktop notifications (gobridge/alerts.go, the GTK
// window's calendar_alerts.go) go through the NotificationSink of the
// mail's (setNotifications): an event's alert due ("alertShow") is sent
// under the key "alert-<id>" with Join (a video call only) and Snooze,
// dismissed from any client ("alertWithdraw") taken back; the sink's
// activations of those keys go back to the archive (alertActivated). A
// click turns the main window to the Calendar's Day of the event with its
// detail (showInCalendar), Join opens the event's link from event.get
// through the link confirmation (openLink, after presentRequested), and
// Snooze puts the alert off 5 minutes. A notification the user closes
// dismisses nothing, as GNotification reports no close: the alert stays
// due for the other clients. The alerts follow Preferences →
// Notifications as the mail's do: none with desktop-notifications off (the
// archive reads it too), the sound under notification-sound. A new
// message's notification with an invitation is the mail Notifier's, which
// asks invitationNote (omcalInvitationNotification) for its title and
// buttons and hands Accept and Remove from Calendar back as the actions
// notifAcceptInvitation and notifRemoveCancelled.
//
// The Go runtime is the process's: there is one calendar bridge at a time
// (a second one takes the calendar over and the first does nothing any
// more). The archive's callbacks, the daemon's calls and its
// notifications go through the host it shares with the Board's bridge
// (gohost.h); every call into this object is queued onto the main thread,
// so the archive is never re-entered.
//
// ============================================================================
// The contract of the QML pages (part 2 draws them)
// ============================================================================
//
// Nothing happens before action("enter"): the Calendar's source is made,
// and the daemon asked, when the Calendar shows first (as in the GTK
// client); until then `state` is an empty map. Every string in `state` is
// plain text (never markup), already translated. Dates are "YYYY-MM-DD" of
// the local zone. Colours are "#rrggbb" (the calendar's own, else the GNOME
// palette by its index, as the GTK stylesheet does); "" means the accent.
// An occurrence is named by its key (calendar.OccurrenceKey), which actions
// take back. The px metrics are the GTK views' (state.metrics); the pages
// lay out with them so that what Go decided fits (a block's lines, a
// month cell's pills) fits.
//
// --- state (QVariantMap, NOTIFY stateChanged) -------------------------------
//
// Item: what every drawn occurrence has (blocks, bars, pills, list rows):
//   key       string  the occurrence's key
//   title     string  as the view writes it ("Untitled Event"/"Untitled")
//   state     string  "normal" | "tentative" (diagonal stripes) |
//                     "unanswered" (dashed outline, "?" badge on a block,
//                     no colour bar) | "declined" (struck through) |
//                     "cancelled" (struck through, faded)
//   color     string  the calendar's colour ("" in a list: an invitation in
//                     no calendar, drawn with the accent)
//   label     string  accessible name and tooltip (calendar.BlockLabel)
//   selected  bool    the controller's selection (keyboard focus goes there)
//   canOpen   bool    a click opens the detail (action "open" does both:
//                     an invitation in no calendar is only selected)
//
// started    bool    false until the first "enter" (then nothing else is set)
// view       string  "day" | "week" | "month" | "agenda": the view switch's
//                     choice (calendar_view_switch / calendar_view_menu)
// page       string  what the content stack shows (calendar_stack):
//                     "empty" | "search" | "day" | "week" | "month" |
//                     "agenda" (also the Unanswered filter)
// title      string  header title (calendar_title)
// subtitle   string  header subtitle (week number etc.)
// loading    bool    a range is being loaded
// idle       bool    nothing loads and no search waits
// selection  string  key of the selected occurrence, "" none
// filter     string  "none" | "unanswered" (sidebar's Invitations ▸ Unanswered)
// views      list    [{nick, title}] the four views in the switch's order
// texts      map     today, previous, next (tooltips of ‹ ›), newEvent ("+"
//                    tooltip), searchEvents (search toggle tooltip and the
//                    entry's placeholder), allDay, signIn, turnOn, notNow,
//                    openPreferences
// metrics    map     hourHeight 60 (px per hour: 1 px per minute),
//                    axisWidth 60 (hour axis and "All Day" caption),
//                    dayHeaderHeight 40, scrollAbove 10 (first scroll stops
//                    this far above scrollMinute), labelAbove 10 (an hour
//                    label is 2× this high, centred on its line),
//                    allDayMaxLanes 5, monthNumberLine 22, monthPillHeight
//                    17, monthPillLine 18, monthWeekWidth 28,
//                    monthPopoverWidth 240, agendaPagingMargin 200
// search     map     text (the controller's; when it turns "" while the
//                    entry is not empty, empty the entry: Escape or a view
//                    ended the search), active (≥ 2 characters: results
//                    page), pending (debounce or call running), total
// banner     map     shown, text: calendar_banner ("Calendars cannot be
//                    reached…") over the content
// empty      map     calendar_empty (Adw.StatusPage): shown, kind
//                    ("noAccounts" | "syncOff" | "loading" | "noBackend"),
//                    title, body, button ("" = no button), action
//                    ("turnOnSync": action("turnOnSync", {account}) |
//                    "openPreferences": mail.openPreferences() | ""),
//                    account
// status     map     the status bar while the Calendar shows: line (left,
//                    "Synced 2 minutes ago"), unanswered (right, "" none)
//
// sidebar    map     calendar_sidebar.go:
//   miniMonth          {title ("March 2026"), headers [7], weekNumbers [6],
//                       days [42]: {date, number, label (long date, a11y),
//                       inMonth, today, weekend, shown (in the shown range:
//                       band), bandStart, bandEnd (round the band's ends)}}
//                       ‹ › step it: action("stepMiniMonth", {dir}); a day:
//                       action("goTo", {date})
//   invitationsTitle   section heading "Invitations"
//   unansweredTitle    the row "Unanswered"; unanswered: its count badge
//                      (0 no badge); unansweredLabel: a11y with the count;
//                      unansweredSelected: the row is selected (filter)
//   accounts           [{id, name, badge ("CALDAV", "GOOGLE", "M365",
//                       "IMAP", "JIRA", "EWAY", "": a capsule, never
//                       translated), source, calendars: [{id, name, color,
//                       visible (check box), note ("default", "read only",
//                       …), tooltip}], stateLine ("" none: the warning row),
//                       offersSignIn (Sign In… under it), syncOffer ("" none:
//                       the offer row with Turn On and Not Now)}]
//   addCalendar        "Add Calendar…" menu button; addCalDAV and
//                      syncMicrosoft its items (the window's own: the CalDAV
//                      sheet, Preferences → Accounts)
//
// week, day  map | null  the Week's / Day's grid (calendar_week.go,
//                    calendar_allday.go); null unless that view is shown:
//   days         [{date, weekday ("Mon"), number ("18"), today (number in a
//                 filled circle, column tinted), weekend (grey, shaded)}]
//   hours        [23] labels of the hours 1…23 (y = h*hourHeight)
//   scrollMinute the minute the grid scrolls to (minus scrollAbove) on its
//                first show for these days and while the viewport's height
//                changes, until the user scrolls; again for other days
//   now          {shown, day (column), minute}: the red line with its dot
//   allDay       {caption ("All Day"), lanes (rows drawn, ≤ 5), totalLanes,
//                 bars: [Item + first, last (day columns, inclusive), lane,
//                 continuesBefore, continuesAfter (square those ends)]}
//                 (a double click on its empty part:
//                 action("newEventAt", {date, origin: "allDay"}))
//   blocks       [Item + day (column), top, bottom (minutes of the day:
//                 y = top*hourHeight/60 + 1, height (bottom-top)*
//                 hourHeight/60 - 2), column, columns (x = axisWidth +
//                 day*cw + 1 + column*w, w = (cw-4)/columns, width w-2;
//                 cw = (width-axisWidth)/days), continuesBefore,
//                 continuesAfter, time ("10:00–10:30"), place (Day view
//                 only), recurring, videoCall (Day view only), attendees
//                 (count), showTime, showPlace, showSymbols (what fits the
//                 block's height, title always)]
//                (a double click on empty time: action("newEventAt", {date,
//                 minute: y*60/hourHeight, origin: "slot"}))
//
// month      map | null  the Month (calendar_month.go); null unless shown:
//   title, headers [7], rowHeight (as reported; 0 not yet)
//   rows [6]: {week (number, left column), weekLabel (its tooltip), lanes
//              (bar lanes under the numbers), capacity, filled (false until
//              action("monthRowHeight", {height}) reported a row's height:
//              then pills are chosen for it), cells [7]: {date, number,
//              label (a11y), heading (the "+N more" popover's), today
//              (ringed), inMonth (others grey), weekend, pills [Item + time
//              ("" for all-day or continued), allDay, filled (all-day or
//              unanswered: the colour's fill; else a dot)], more (count
//              hidden, 0 none), moreText ("+2 more", the last line),
//              all (every pill of the day when more > 0: the popover)},
//              bars [Item + startCol, endCol, lane (row lane+1 under the
//              numbers), continuesBefore, continuesAfter, visible (the
//              row has room for its lane)]}
//   (a double click on a cell's empty space: action("newEventAt", {date,
//    origin: "monthCell"}))
//
// agenda     map     the Agenda and the Unanswered filter (always set;
//                    shown on page "agenda"); results: the search results
//                    (page "search"), same shape:
//   heading   "Results" / "Invitations" above the list, "" none
//   empty     the empty text; showEmpty: show it instead of the list
//   paging    as the list scrolls within agendaPagingMargin of its end,
//             action("loadMoreAgenda") (once per new entries)
//   entries   [{heading} (a day's row, not selectable) | Item + time (the
//              time column; in the results "Tomorrow · 10:00–10:30"),
//              place (dim, the results add the calendar's name), badge
//              (response or "Cancelled" or "Day 2 of 3", "" none),
//              badgeFilled (unanswered: filled with the colour)}]
//
// --- actions: action(name, args) -> bool (true: taken) ----------------------
//
// enter                          the Calendar shows (first: made, started)
// leave                          another mode shows (the detail closes,
//                                closePopover follows; the editor stays)
// tick                           a minute passed (now line, "synced … ago");
//                                this object ticks by itself while entered
// today | previous | next        the header's buttons (Ctrl+T, Ctrl+←/→)
// setView {view}                 "day" | "week" | "month" | "agenda"
//                                (stored in calendar-view; Ctrl+Shift+1–4
//                                are the window's keys for these)
// goTo {date}                    a day of the mini month
// stepMiniMonth {dir}            the mini month's ‹ (-1) and › (1)
// show {date?, key?}             Show in Calendar: the day in the Day view,
//                                the occurrence selected and its detail
//                                opened once loaded
// setVisible {calendar, visible} a calendar's check box
// search {text}                  the search entry's every change
// clearSearch                    its clear button / stop-search
// showUnanswered | clearFilter   Invitations ▸ Unanswered, and back
// select {key}                   selects without opening ("" clears); a
//                                list row's keyboard focus
// moveSelection {delta}          -1 / 1
// open {key}                     A SINGLE CLICK on a block, bar, pill or
//                                row (as in GTK; part 1 sent "select" on a
//                                click and "open" on a double click: send
//                                "open" on the single click now, nothing
//                                on the double click). Selects it and
//                                opens its detail (`detail` below); an
//                                invitation in no calendar (canOpen false)
//                                is only selected.
// newEvent                       the "+" button: the editor opens
// newEventAt {date, origin, minute?}  a double click (see above): the
//                                editor opens with that time
// loadMoreAgenda                 the Agenda's next page
// monthRowHeight {height}        a Month row's height in px (on resize)
// signIn {account}               a state row's Sign In… (signInRequested;
//                                the samples toast that they are a preview)
// turnOnSync {account}           a sync offer's Turn On (may ask a question)
// dismissSyncOffer {account}     its Not Now
// answerQuestion {id, choice}    a question's answer: one of its choices'
//                                ids; "cancel" for Escape or closing the
//                                dialog. False: no such question (answered
//                                or withdrawn). (answer {id, answer} is the
//                                same, kept from part 1.) checked: the
//                                question's check box as left (only a
//                                question with check; omitted: unchanged)
// key {char | special, ctrl, shift, inText, popoverOpen}
//                                a key in Calendar mode (calendar.KeyFor):
//                                char the unshifted key, special "left" |
//                                "right" | "up" | "down" | "return" |
//                                "delete" | "escape"; never a key with Alt
//                                or Super. True: the calendar's, accept it.
//                                popoverOpen: the detail (detail.open) or
//                                another popup is up; Escape then closes
//                                the detail. Return on the selection opens
//                                its detail, Delete removes it (with the
//                                detail's questions, owner "remove", when
//                                no detail of it is open).
//
// The detail's (all false while detail.open is false):
// closeDetail                    Escape, a click outside, the popover gone
// detailEdit                     Edit (and Return in the popover): with a
//                                series the scope question first, then
//                                the detail closes and the editor opens
// detailFindAnotherTime          ✦ Find Another Time: as detailEdit, and
//                                the editor runs Next Free Slot at once
// detailRemove                   Remove from Calendar / Delete (and Delete
//                                or Backspace in the popover): its
//                                questions, then event.delete; the detail
//                                closes when it went through
// detailRespond {response, withoutReply}  the "You: …" menu: response
//                                "accepted" | "tentative" | "declined";
//                                withoutReply true is Decline Without
//                                Reply (response then ignored). A series
//                                asks this/all first.
// detailJoinVideoCall            Join Video Call (openLink follows)
// detailOpenLink {url}           a link of the notes (only detail.links'
//                                urls; openLink follows)
// detailShowAllAttendees         Show All N Attendees
// detailShowInvitation           Show Invitation in Mail (showInvitation,
//                                or in the samples a toast)
// detailAsk                      ✦ Ask about This Event (while canAsk): the
//                                detail closes, the Assistant's
//                                panelAskRequested follows
//
// The editor's (all false while editor.open is false). Text fields send
// every change; the controls send their new value.
// editorSetTitle {text} | editorSetLocation {text} | editorSetNotes {text}
// editorSetCalendar {calendar}   a calendar of editor.calendars
// editorSetAllDay {on}
// editorSetStartDate {date} | editorSetEndDate {date}  a day picked in a
//                                date popover ("YYYY-MM-DD"; the end of an
//                                all-day event is its last day); the start
//                                moves the end with it
// editorSetStartTime {hour, minute} | editorSetEndTime {hour, minute}
//                                the hour (0–23) and minute (0–59) fields
// editorSetZone {zone}           a zone of timeZones (the zone link's
//                                popover)
// editorSetRepeat {repeat}       an id of editor.repeats; "custom" opens
//                                the Custom… popover (editor.customRepeat)
//                                and changes nothing yet
// editorSetCustomRepeat {frequency, interval, days}  every change of the
//                                popover: frequency an id of its
//                                frequencies, interval 1…maxInterval, days
//                                the day codes checked ("MO", …)
// editorApplyCustomRepeat        its Done: the rule is set, it closes
// editorCloseCustomRepeat        it closed without Done: nothing changes
// editorRemoveExcludedDate {date}  the × of a day of the row Except
// editorSetAlert {minutes}       an Alert choice's minutes (-1 None)
// editorAttendeeText {text}      the attendee field's whole typed text
//                                after each keystroke: what a separator
//                                (comma, semicolon) or a space after a
//                                bare address completed becomes a badge;
//                                set the field to editor.attendeePending
//                                whenever that differs from what it shows
// editorPasteAttendees {text}    a paste into it (several at once)
// editorCommitAttendees          Return, Tab or focus out: the typed text
//                                becomes badges, valid or not
// editorAddAttendee {name, address}  a suggestion picked
// editorRemoveAttendee {index}   a badge's × (or Backspace on it)
// editorSetVideoCall {mode, provider?, url?}  Add Video Call ▾: mode
//                                "create" with a provider id, "link" with
//                                an https url (Paste Link…'s dialog), or
//                                "none" (Remove). False: refused (not an
//                                https link with a host, a provider not
//                                offered): ring the bell, keep the dialog
// editorAttach {path}            a file picked to attach (local path)
// editorRemoveAttachment {attachment}  an attachment tile's × (its id)
// editorNextFreeSlot             Next Free Slot (and ✦ Find Free Slot)
// editorReload                   Reload Event after a conflict
// editorSave                     the primary button and Ctrl+Return: the
//                                typed attendee committed, validated (the
//                                problems inline), then event.create /
//                                event.update; the editor closes when
//                                stored
// editorSaveKey                  Ctrl+S: saves only when saveKeyAllowed
// editorDelete                   the footer's Delete / Remove from
//                                Calendar: its questions, then
//                                event.delete; closes when deleted
// editorClose                    Cancel, the window's close button, Escape
//                                (unless the attendee suggestions are up):
//                                with changes the Save / Discard / Cancel
//                                question first; closes when allowed
//
// --- detail (QVariantMap, NOTIFY detailChanged) ------------------------------
//
// The event detail popover (calendar_detail.go). One at a time: opening
// another replaces it. Empty or open false: none (hide the popover).
//   open          bool    shown
//   key           string  the occurrence it points at (the block, bar, pill
//                         or row with this key; else the content's upper
//                         third, as GTK)
//   eventId       string
//   loaded        bool    the event arrived: until then only the header,
//                         title and time are set
//   loading       bool    the spinner
//   busy          bool    a write runs: the buttons and "You: …" disabled
//   asking        bool    a question of the detail's is up: take the
//                         popover down meanwhile, up again after (unless
//                         open turned false)
//   error         string  the inline error under the footer ("" none)
//   color         string  the calendar's swatch ("" no swatch)
//   calendarLine  string  "Work · Calendar"
//   badge         string  the account's kind capsule ("CALDAV", "M365",
//                         "GOOGLE", "IMAP", …; "" none; never translated)
//   title         string  bold
//   time, time2   string  the time row: a timed event within a day as its
//                         date and "10:00–11:30 · 1 h 30 min" (time2), else
//                         one line (time2 "")
//   recurrence    string  "" no row
//   location      string  "" no row
//   videoCall     string  the call's url ("" no row: Join Video Call
//                         button, texts.joinVideoCall), videoHost its host
//                         (dim, "" none)
//   peopleLine    string  "Organiser Jana Nováková · 4 attendees" ("" none;
//                         the people row shows when it or canRespond does)
//   attendees     list    [{name (the address when nameless), address
//                         (tooltip), response ("accepted" ✓ green,
//                         "declined" ✕ red, "tentative" ? orange,
//                         "delegated" → grey, else ? grey), responseText
//                         (the icon's tooltip), organizer, optional, me,
//                         extra ("organiser", "optional", both joined:
//                         dim caption after the name, "" none)}]
//   showAll       string  "Show All 9 Attendees" button ("" none):
//                         detailShowAllAttendees
//   canRespond    bool    the "You: …" menu button: responseTitle its
//                         label ("You: Accepted"), myResponse the checked
//                         one, responses [{response, title}] its items
//                         (Accept, Tentative, Decline), then a separate
//                         section texts.declineWithoutReply
//   alerts        string  the alert row ("5 minutes before · …", "" none)
//   notes         string  plain text, selectable, "" no row
//   links         list    [{start, end, url}]: the daemon's links in notes,
//                         as QML string indices (UTF-16, end exclusive):
//                         draw them as links, a click is
//                         detailOpenLink {url}
//   showInvitation bool   the Show Invitation in Mail row
//                         (texts.showInvitation)
//   canEdit       bool    Edit (texts.edit); also ✦ ▾ with Find Another
//                         Time (texts.findAnotherTime). Keyboard focus to
//                         Edit, else Remove, when it opens.
//   canRemove     bool    the destructive button, texts.remove ("Delete" or
//                         "Remove from Calendar")
//   canAsk        bool    ✦ Ask about This Event (texts.askAboutEvent):
//                         the Assistant's panel exists
//   texts         map     edit, remove, joinVideoCall, showInvitation,
//                         findAnotherTime, askAboutEvent, declineWithoutReply
//
// --- editor (QVariantMap, NOTIFY editorChanged) ------------------------------
//
// The New Event / Edit Event window (event_editor.go, 760×800, not modal).
// One at a time: asking for another closes this one first (with its
// close question when it has changes; Cancel keeps it); an edit of the
// event already edited raises it (editorRaised). Empty or open false: none.
//   open          bool
//   serial        int     new for every editor opened: write title,
//                         location and notes into the fields only when it
//                         changes (what is typed comes back as actions)
//   windowTitle   string  "New Event" | "Edit Event"
//   editing       bool    Edit Event; scope "this" | "thisAndFuture" |
//                         "all" ("" new)
//   labels        map     the form's labels by row: calendar, allDay, start,
//                         end, repeat, location, attendees, availability,
//                         alert, notes (right-aligned, metrics.labelWidth;
//                         allDay's beside the switch)
//   texts         map     titlePlaceholder, cancel, attach (toolbar
//                         tooltip), nextFreeSlot, reload, zoneSearch (the
//                         zone popover's search placeholder), addVideoCall,
//                         pasteLink, remove (× tooltips, the video menu's
//                         Remove), done, excludedLabel (the row Except),
//                         unknown (an availability row without free/busy)
//   metrics       map     labelWidth 110, availabilityNameWidth 120,
//                         availabilityRowHeight 20, availabilityAxisHeight
//                         16, hourStep 1, minuteStep 5, minutePage 15
//                         (the spin fields wrap; minutes shown "05")
//   title         string  the Title entry (focused when it opens; Return
//                         is the primary)
//   calendar      string  the chosen calendar's id; calendars [{id, title
//                         ("Work · Calendar"), color (swatch)}];
//                         calendarEnabled: the popup is enabled (> 1)
//   allDay        bool    the All Day switch
//   start, end    map     {date ("YYYY-MM-DD", the date popover's day),
//                         dateText (the date button's label), hour, minute}
//                         end.date of an all-day event is its last day
//   showTimes     bool    the hour:minute fields and the zone link
//   zone          string  the event's IANA zone; zoneLink the link's text
//   repeat        string  the Repeat popup's id; repeats [{id ("never",
//                         "daily", "weekly", "biweekly", "monthly",
//                         "yearly", "custom"), title}]
//   customRepeat  map | null  the Custom… popover open under Repeat:
//                         every ("Every"), interval, maxInterval,
//                         frequency (the unit's id), frequencies [{id
//                         ("daily", "weekly", "monthly", "yearly"), title
//                         (the unit in interval's number)}], days [{code,
//                         title (short weekday), on}] from Monday, shown
//                         only when showDays (weekly), done (the button)
//   excluded      list    [{date, title}]: the row Except (shown only when
//                         not empty), each a pill with ×
//   location      string  the Location entry
//   video         map     Add Video Call ▾ beside it: title (the button:
//                         "Add Video Call", the provider, the link's host),
//                         tooltip (the link), mode ("none" | "create" |
//                         "link"), url (Paste Link…'s prefill), providers
//                         [{id, title}] (a first menu section; then Paste
//                         Link…; then Remove when mode is not "none")
//   attendees     list    [{index, label, tooltip ("Name <addr>"), valid
//                         (false: the error look)}] the badges;
//                         attendeePending the text after them
//   availability  map     the Availability row, only when shown: label,
//                         pending (being asked), hours [{at, text}] (a
//                         vertical line at each, text every other hour,
//                         "" between), from, to (the event's span: green
//                         band with edges), rows [{label, address, known,
//                         busy [{from, to, tentative (lighter)}]}] (a
//                         row's name in availabilityNameWidth, then its
//                         bar; unknown: texts.unknown on it), summary
//                         [lines under it]. Every x (at, from, to, busy) is
//                         a fraction 0–1 of the bar's width (the axis runs
//                         8:00–18:00).
//   findFreeSlot  bool    Next Free Slot enabled (timed, a calendar);
//                         freeSlot the line beside it ("" none)
//   alert         int     the Alert popup's minutes; alerts [{minutes,
//                         title}] its choices
//   notes         string  the Notes text view
//   attachments   list    [{id, filename, contentType, size}] the tiles
//                         with ×; canAttach: the toolbar's Attach enabled
//   problems      list    [{kind ("noCalendar", "endBeforeStart",
//                         "titleTooLong", "locationTooLong",
//                         "notesTooLong", "tooManyAttendees",
//                         "invalidAttendee", "tooManyAlerts"), text}] of
//                         the last Save (cleared by the next change)
//   errors        list    the inline error row's lines (the problems'
//                         texts, then the write's error); empty: no row
//   conflict      bool    the error is a conflict; showReload: show
//                         texts.reload beside it (editorReload)
//   footer        list    the footer's lines (who sends the invitations,
//                         the attachments)
//   primaryLabel  string  "Save" | "Save and Send Invitations"
//   saving        bool    a write runs; canSave = !saving (the primary and
//                         Delete disabled)
//   dirty         bool    changed since it opened
//   saveKeyAllowed bool   Ctrl+S saves (no attendees)
//   deleteTitle   string  the footer's left button ("" none: canDelete
//                         false, New Event)
//   asking        bool    one of its questions is up (editorClose waits)
//
// timeZones (QStringList, NOTIFY timeZonesChanged): the zone popover's
// list (sorted IANA names, filtered by its search entry; Return picks the
// first shown), sent when the first editor opens.
//
// --- questions ----------------------------------------------------------------
//
// question({id, owner, heading, body, choices, default, confirm,
//           alternative, cancel, check?})
//   ask with a dialog (Adw.AlertDialog): heading, body ("" none; both
//   plain text), the choices as buttons in their order: [{id, title,
//   style ("default" | "suggested" | "destructive")}]; default is the id
//   Return picks; Escape and closing are always "cancel". Answer with
//   action("answerQuestion", {id, choice}): it runs the waiting
//   continuation (a write, the next question, the editor, …). owner is
//   where to show it: "calendar" (the page: Turn On's consent), "detail"
//   (over the window; the popover is down meanwhile, detail.asking),
//   "remove" (Delete on the selection, no popover), "editor" (over the
//   editor), "prefs" (over the Preferences window). check {title,
//   checked}: a check box under the body (the dialog's extra child), its
//   state sent back as answerQuestion's checked. confirm, alternative and cancel are the titles of those
//   choices when there are ("" none), as part 1 had them.
//   The questions asked:
//   - Turn On's consent: cancel, confirm (suggested, default)
//   - the detail's remove: "Also tell the organiser…?" cancel, confirm
//     (Remove and Decline, destructive), alternative (Remove Only);
//     "Delete the Event?" or "Remove “…”?" cancel, confirm (destructive);
//     default cancel
//   - a series ("Delete a Repeating Event?", "Change a Repeating Event?",
//     "Answer for the Whole Series?"): cancel, then "this",
//     "thisAndFuture", "all" (only the ones offered); default the first
//     scope
//   - the editor's close: cancel, alternative (Discard, destructive),
//     confirm (Save, suggested, default)
//   - the editor's Delete: cancel (default), alternative (Remove Only,
//     when offered), confirm (destructive)
// questionClosed(id)  a question not answered is withdrawn (its detail or
//                     editor closed): close its dialog
//
// --- Preferences → Calendar: prefs (QVariantMap, NOTIFY prefsChanged) -------
//
// ui/internal/window/preferences_calendar.go over the GTK controllers
// (gobridge/prefs.go). Lazy: action("prefsEnter") as the Preferences
// window opens (the calendar source is made then if the Calendar never
// showed; the samples too), action("prefsLeave") as it closes. Until the
// first prefsEnter `prefs` is empty; after prefsLeave open is false. Every
// text is translated plain text without mnemonics.
//   open      bool
//   title     string  the tab's ("Calendar")
//   saving    bool    a write runs (any section)
//   sections  list    top to bottom (calendar.PreferencesLayout):
//     {kind      "display" | "account" | "empty" | "add",
//      accountId the account ("" but for "account"),
//      title, badge  an account's heading and kind capsule ("CALDAV",
//                "M365", "GOOGLE", "IMAP", …; never translated); "" else
//      saving    a write of this section runs
//      groups    [{id ("display" | "account" | "invitations" | "empty" |
//                 "add"), title (an account's group: its name, the
//                 Invitations group: "Invitations", Display: "Display",
//                 "" none), badge (as the section's, on the account
//                 group), enabled (the whole group's sensitivity: Display
//                 while the source loads), rows}]}
//   A row: {id, kind, title, subtitle ("" none), enabled, value, options,
//   on, key, color, note, buttonLabel, buttonStyle, destructive, icon, dim,
//   selectable, days}; (accountId, id, key) names it. By kind:
//     "choice"   a popup (Adw.ComboRow): options [{value, title}] in order,
//                value the selected one's ("" none selected) →
//                prefsSet {accountId, row: id, value}
//     "toggle"   a switch: on → prefsSet {accountId, row: id, on}
//     "info"     a property row: title, subtitle (selectable: may be
//                selected/copied); buttonLabel a suffix button ("" none;
//                buttonStyle "" | "suggested") → prefsActivate {accountId,
//                row: id}; dim: the empty state's look
//     "action"   a whole-row button (Adw.ButtonRow): title, icon (an icon
//                name, "" none), destructive → prefsActivate {accountId,
//                row: id}
//     "calendar" a calendar: check box (on; enabled false: insensitive),
//                colour square (color "#rrggbb"), title, note after it
//                (dim, "" none), key its remote id → prefsSet {accountId,
//                row: "calendar", key, on}
//     "days"     the working days: title, subtitle, then days [{key (day
//                code "MO"…), title (short weekday), on, enabled (the
//                last working day stays on)}] as linked toggle buttons →
//                prefsSet {row: "workDays", key, on}
//   The rows by section:
//     display:  weekStart, duration, alert (choice), declined (toggle),
//               workDays (days), workStart, workEnd (choice, "HH:MM")
//     account:  a CalDAV account: server, username (info, selectable),
//               password (info, "Replace Password…"), mailAccount (choice,
//               "" None first), certificate (info; "Forget" when pinned);
//               a Graph account: sync (toggle), consent (info, "Sign In…"
//               suggested; only while the grant lacks the calendar scopes);
//               then, while sync is on, the calendars (calendar),
//               defaultCalendar (choice, only with a writable enabled
//               calendar), keep (choice, days); a CalDAV account last
//               remove (action, destructive); a mail account's second
//               group "invitations": card, tentative (toggle),
//               afterAnswer (choice "keep" | "archive")
//     empty:    empty (info, dim): no account has a calendar
//     add:      addCalDAV (action, list-add-symbolic)
//   prefsSet is always published again (a refused change, the last working
//   day or an end before the start, shows the stored value once more).
//   A failed write is prefsToast(text), once.
//
// prefsEnter | prefsLeave           the Preferences window opened / closed
// prefsSet {accountId, row, value | on, key?}  accountId "" is Display;
//                                value is an option's value (a number is
//                                read as its text). False: no such row or
//                                not one of its options
// prefsActivate {accountId, row} a row's button:
//   addCalDAV (accountId "")     as caldavOpen
//   password                     Replace Password…: passwordRequested
//                                follows; answer prefsReplacePassword
//   certificate                  Forget (the pin dropped)
//   consent                      Sign In…: signInRequested(accountId) (the
//                                samples: prefsToast that it is a preview)
//   remove                       Remove Account: question (owner "prefs",
//                                "Remove this account?", the account's
//                                remove sentence, cancel (default) and
//                                confirm "_Remove" destructive, and
//                                check {title "Also delete drafts and
//                                downloaded data", checked true}); answer
//                                answerQuestion {id, choice, checked}; then
//                                account.remove (the samples: prefsToast)
// prefsReplacePassword {accountId, password}  the new password (to the
//                                daemon's keyring; never kept nor
//                                published); empty: false
// Switching sync on may ask the consent question (owner "prefs": cancel,
// confirm "Sign In…" suggested and default; confirm → signInRequested).
// Questions of owner "prefs" are withdrawn by prefsLeave.
//
// --- Add CalDAV Calendar: caldav (QVariantMap, NOTIFY caldavChanged) --------
//
// ui/internal/window/calendar_caldav.go, caldav_sheet.blp (560×560 dialog)
// over calendarctl.CalDAVWizardController (gobridge/caldav.go). One at a
// time: caldavOpen while one is open raises it (caldavRaised). Empty or
// open false: none. The password is never in it.
//   open           bool
//   phase          "entering" | "discovering" | "listed" | "adding" | "added"
//   texts          {title, subtitle, name, server, serverPlaceholder (the
//                  server field's tooltip), username, password,
//                  passwordNote (under the password), discover, certificate
//                  (the row's title), trust ("Trust Certificate…"),
//                  calendars, addressBooks (headings), mailAccount, footer,
//                  cancel (header start), add (header end, suggested)}
//   name, server, username  the fields as held; name is filled from the
//                  server's display name after listing: write it into an
//                  EMPTY Account Name field only
//   hasPassword    a password was typed
//   fieldsEnabled  the four fields and the mail popup are editable
//   errorField     "server" | "password" | "": that field in the error look
//   canDiscover    Discover Calendars enabled
//   progress       the spinner's line ("" no spinner)
//   error          the error card under the fields ("" none)
//   serverChanged  "The calendars are at …" ("" hidden)
//   certificate    the Certificate row's value; offersTrust: its Trust
//                  Certificate… button; showCertificate: the row's list
//   listed         the calendars' box; found its line ("Found through …")
//   showCalendars  the calendars' heading and list
//   calendars      [{href, name, note ("default", "read only", "" none),
//                   selected (check box), enabled}]
//   addressBooks   [{name, readOnly ("Read Only" dim suffix, "" none)}]
//                  (heading and list only when not empty)
//   showMailAccount  the mail popup's list; mailAccounts [{value (account
//                  id, "" None first), title}], mailAccount the selected
//   canAdd         Add enabled
//   trust          null, or "Trust This Certificate?" up (an
//                  Adw.AlertDialog over the sheet): heading, body, cancel,
//                  confirm (destructive), default "cancel", details
//                  [{label, value, monospace}] (a two-column grid,
//                  selectable values; the fingerprint first), selfSigned
//                  (a line under it, "" none), and the problem: reason,
//                  changed, servers, fingerprint, previous, subject,
//                  issuer, notBefore, notAfter (ISO, "" unknown)
//
// caldavOpen                     open (or raise) the sheet; the samples too
//                                (every call then answers "The preview
//                                cannot do that.")
// caldavEdit {name, server, username, password}  every change of any field,
//                                all four each time (ignored while a call
//                                runs: false)
// caldavDiscover                 Discover Calendars
// caldavReturn                   Enter in a field: Discover until listed,
//                                then Add
// caldavToggle {href, on}        a found calendar's check box
// caldavMailAccount {id}         the mail popup ("" None)
// caldavTrust                    Trust Certificate…: caldav.trust follows
// caldavTrustConfirm | caldavTrustCancel  its answer (confirm: discovery
//                                again with the certificate pinned)
// caldavAdd                      Add: once added the sheet closes (open
//                                false, no toast) and prefs follows
// caldavClose                    Cancel, Escape, the dialog closed
//
// --- Invitation cards in Mail: invitation(handle) ----------------------------
//
// ui/internal/window/invitation_card.go, invitation_card.blp over
// calendarctl.InvitationController (gobridge/invitation.go). Several cards
// show at once (the reading pane, message windows, every message of a
// conversation): each is named by a handle the QML chooses (any string,
// unique while the card is on screen). Q_INVOKABLE invitation(handle) is
// its state, invitationChanged(handle) says it changed; empty: no such
// card (never opened, or closed). Every text is translated plain text
// without mnemonics.
//
// cardOpen {handle, accountId, messageId, card, partId?}
//                                the message on display: card is
//                                message.get's api.InvitationCard exactly
//                                as sent (reading::Message::invitationCard;
//                                an empty one: do not open, cardClose);
//                                partId defaults to the card's. The
//                                calendar source is made if need be (the
//                                samples too). The same handle with the same
//                                message keeps its controller (no flicker;
//                                a different card replaces the shown one);
//                                another message replaces it. False: no
//                                handle, message or readable card
// cardClose {handle}             the card went away (its display closed or
//                                shows another message without a card):
//                                stopped, invitation(handle) empty
// cardTarget {handle, value}     "Add to:"'s popup: a target.choices value
// cardRespond {handle, response, withoutReply}  Accept / Tentative /
//                                Decline ("accepted" | "tentative" |
//                                "declined"), the Change Response menu's
//                                items too; withoutReply: Decline Without
//                                Reply (response then ignored)
// cardProposeDraft {handle, start, end}  every change of the Propose New
//                                Time… popover's fields ("YYYY-MM-DDTHH:MM"
//                                local; ‹ › step the day, hour 0–23 and
//                                minute 0–59 wrap, step 5); start or end
//                                "" resets the draft to the invitation's
//                                times: send that as the popover opens
//                                (GTK fills it afresh each time)
// cardPropose {handle, start, end}  Propose: the answer Tentative with that
//                                time. False when end is not after start
// cardApplyCancel {handle}       a cancellation's Remove from Calendar
// cardShowInCalendar {handle}    Show in Calendar: showInCalendar() follows
//                                (turn the window to Calendar mode, raising
//                                the main window; send enter), the Day view
//                                of the event's day with its detail opened
//                                once loaded and the Calendar shows
// cardJoinVideo {handle}         Join Video Call: openLink(url) follows
// All but cardOpen are false for a handle not open.
//
// The state (QVariantMap); what the GTK render shows, else empty / false:
//   mode       "none" (hide the whole card: no invitation, an unreadable
//              one, kind other, or the account's "Show the Invitation
//              Card" off; it follows that switch, also when changed in
//              Preferences → Calendar) | "full" | "reply" | "cancelled".
//              With "none" only partId, busy, error, cancelApplied and
//              movedTo are set
//   partId     the calendar part's
//   pill       {kind ("invitation" | "update" | "cancelled" | "reply" |
//              "none"), title} the coloured pill before the title
//   title      the title (a reply: its one line); heading: bold (the
//              "heading" class; false for a reply); struck: struck through
//              (a cancellation)
//   dateTile   null | {weekday, day, month, kind (the pill whose colours
//              it takes; "invitation" when none)}: the tile at the left
//   clock      the clock line with the repetition ("" none); time the
//              clock line alone
//   previous   [lines] an update's former values (dim captions)
//   location   "" none; video {shown, host (its tooltip), label (Join
//              Video Call)}: the button on the location's row (the row
//              shows when either does)
//   people     "Organiser … · 4 attendees" ("" none)
//   conflict   {shown, text, warning (dialog-warning icon and the
//              conflict colour; else object-select, dim)}
//   dayStrip   null | {ticks [{label, pos}], busy [{start, end}] (grey),
//              proposed null | {start, end} (dashed blue), proposedLabel
//              (above it)}: every position a fraction 0–1 of the axis; draw
//              a tick label only when it does not overlap the previous one
//   stateLine  the line of an invitation that cannot be answered ("" no
//              row); stateShowsInCalendar: Show in Calendar on its row
//   showsResponses  the answers' row: target, then responses [{response,
//              title}] (Accept, Tentative, Decline: Decline is a split
//              button whose menu is texts.declineWithoutReply), a spinner
//              while busy, all disabled while busy
//   target     {shown (label, "Add to:", then a popup or a label), popup (a popup of
//              choices [{value, title, color}] with value selected; else
//              title as a label), value, title, enabled}
//   showsState the strip after answering: stateStrip ("Accepted · in
//              calendar Work · Calendar"), showsChangeResponse (the menu
//              button texts.changeResponse: changeChoices [{response,
//              title, checked}], a separator, texts.declineWithoutReply),
//              showsInCalendar (button texts.showInCalendar)
//   showsRemove  a cancellation's texts.removeFromCalendar button (gone
//              once cancelApplied)
//   replyNote  [lines] under the answers (dim captions); replyNoteWarning:
//              the last one is the organiser warning (warning colour)
//   reply      a reply's one line ("" else)
//   showsPropose  texts.proposeNewTime (a menu button with the popover):
//              proposeInStrip: at the end of the state strip's buttons,
//              else flat on its own row under the answers. propose
//              {heading, startLabel, endLabel ("Starts:", "Ends:"), cancel,
//              confirm ("Propose", suggested, default), start, end (the
//              draft, "YYYY-MM-DDTHH:MM"), startDay, endDay (the days'
//              labels between ‹ ›), canPropose (confirm enabled)}
//   cancelApplied, busy (disable the buttons), error (inline, "" none)
//   movedTo    the folder invitation.respond moved the message to (After
//              Answering: archive), "" none. GTK does nothing with it (the
//              list follows the daemon's notifications); the QML may
//   texts      {joinVideoCall, addTo, declineWithoutReply, changeResponse,
//              showInCalendar, removeFromCalendar, proposeNewTime}
//
// --- signals ---------------------------------------------------------------
//
// detailChanged(), editorChanged(), timeZonesChanged()  as above
// editorRaised()                 bring the editor up (an edit of the event
//                                it already edits)
// closePopover()                 Escape with a popover open, or leave: close
//                                the Month's "+N more" popover (the detail
//                                closes through detail.open)
// toast(text)                    a short sentence (MailApp shows it)
// signInRequested(accountId)     re-sign-in with calendar access (also
//                                Preferences → Calendar's Sign In…)
// prefsChanged(), caldavChanged()  as above
// prefsToast(text)               a toast on the Preferences window
// passwordRequested({accountId, title, body, label, cancel, confirm})
//                                Replace Password…: an alert with one
//                                password entry (label its title), confirm
//                                ("Replace", suggested, default) enabled
//                                only with text; answer with
//                                prefsReplacePassword {accountId, password}
// caldavRaised()                 bring the CalDAV sheet up
// openLink(url)                  Join Video Call or a link of the notes:
//                                a mailto: as a new message, anything else
//                                only after "Open This Link?" (the event's
//                                text is the organiser's)
// showInvitation(accountId, messageId)  Show Invitation in Mail: Mail
//                                mode with that message revealed
// invitationChanged(handle)     invitation(handle) changed (or emptied)
// showInCalendar()               an invitation card's Show in Calendar,
//                                or a click on an alert's notification:
//                                the main window up in Calendar mode
//                                (then action("enter") as usual)
// presentRequested()             show the main window (an alert's Join
//                                before its link, an activation the
//                                archive could not read)
//
// --- the Tasks view (gobridge/tasks.go, tasks_detail.go, tasks_prefs.go) ----
//
// tasks        the view: {shown, title, scope, sidebar {heading, groups
//              [{scope, title, count, overdue, selected}], listsHeading,
//              lists [{scope, id, title, capsule, color, visible, count,
//              selected…}]}, sections [{kind, title, rows [{id, title,
//              checked, cancelled, canToggle, toggleNote, chips [text],
//              due, overdue, important, color, listName, subtasks}]}],
//              selected, empty {kind (-1: the search found nothing), title,
//              body} | null, failed, consents [{account, text, button,
//              signIn, advice}], quickAdd {placeholder, enabled, busy,
//              serial}, keys [{key, text}], search, searching, texts}.
//              While it shows, state.page is "tasks".
// taskDetail   {open, id, title, checked, rows [{label, value, warn,
//              color}], notes, links, message, case, canEdit, canDelete,
//              canShowInMail, texts…}
// taskEditor   {open, serial, windowTitle, ready, focus, title, list,
//              lists, dueDate, dueTime, dueText, reminder, reminders,
//              importance, importances, repeat, repeatNote, notes,
//              message, problems, conflict, canSave, saving, texts…}
// Every string is plain text. Actions: tasksShow {scope?}, tasksSelect,
// taskToggle, taskOpen, taskOpenFromCalendar {task}, tasksQuickAdd {text},
// tasksNew, tasksSignIn {account}, tasksSetVisible {list, visible},
// taskDetail* and taskEditor* (gobridge/tasks_detail.go); Preferences →
// Calendar's rows tasks… and taskList go through prefsSet/prefsActivate.
// taskEditorRaised() brings the editor up; showTaskMessage(accountId,
// messageId) is a task's Show in Mail. A reminder's notification is an
// alertShow with the key task-alert-…, activated as taskAlertActivated.
//
// --- the calendar's notifications (this object and MailApp wire them) ------
//
// events (handled here, not QML's):
//   alertShow {key, alertId, title, body, actions [{id, label}], target}
//                                send through the sink (key "alert-<id>",
//                                target handed back with the activation)
//   alertWithdraw {key}          take it back
//   present {}                   presentRequested()
// actions:
//   alertActivated {key, action, target}  the sink's activation of an
//                                alert: action "default" (the click),
//                                "join" or "snooze"
//   notifAcceptInvitation {accountId, messageId}  a new message's Accept
//                                (the card's default calendar), over
//                                message.get's card; a failure is a toast
//   notifRemoveCancelled {accountId, messageId}   its Remove from Calendar
// (the Show of an invitation's notification is the Notifier's own click)
#pragma once

#include "core/catalog.h"
#include "core/notifier.h"

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QLocale>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

#include <memory>
#include <optional>

class GoHost;
class Translator;

namespace malachi {
class Connection;
class NotificationSink;
class Settings;
}

class CalendarBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap detail READ detail NOTIFY detailChanged)
    Q_PROPERTY(QVariantMap editor READ editor NOTIFY editorChanged)
    Q_PROPERTY(QStringList timeZones READ timeZones NOTIFY timeZonesChanged)
    Q_PROPERTY(QVariantMap prefs READ prefs NOTIFY prefsChanged)
    Q_PROPERTY(QVariantMap caldav READ caldav NOTIFY caldavChanged)
    // The Tasks view (gobridge/tasks.go): its state, the task detail and
    // the task editor (Preferences → Calendar's tasks are rows of prefs).
    Q_PROPERTY(QVariantMap tasks READ tasks NOTIFY tasksChanged)
    Q_PROPERTY(QVariantMap taskDetail READ taskDetail NOTIFY taskDetailChanged)
    Q_PROPERTY(QVariantMap taskEditor READ taskEditor NOTIFY taskEditorChanged)

public:
    struct Options {
        // The invented sample calendar instead of the daemon's
        // (MALACHI_OMARCHY_SAMPLES=1).
        bool samples = false;
    };

    // connection may be null (the samples then); translator and settings
    // are not owned and outlive the bridge.
    CalendarBridge(malachi::Connection *connection, Translator *translator, malachi::Settings *settings,
                   const Options &options, QObject *parent = nullptr);
    ~CalendarBridge() override;

    // The bridge the archive talks to; null when there is none.
    static CalendarBridge *instance();
    // Whether this one is it (a newer bridge took the archive over).
    bool isCurrent() const;
    bool samples() const { return m_samples; }

    QVariantMap state() const { return m_state; }
    QVariantMap detail() const { return m_detail; }
    QVariantMap editor() const { return m_editor; }
    QStringList timeZones() const { return m_timeZones; }
    QVariantMap prefs() const { return m_prefs; }
    QVariantMap caldav() const { return m_caldav; }
    QVariantMap tasks() const { return m_tasks; }
    QVariantMap taskDetail() const { return m_taskDetail; }
    QVariantMap taskEditor() const { return m_taskEditor; }
    Q_INVOKABLE bool action(const QString &name, const QVariantMap &args = {});
    // The state of the invitation card handle (empty: none).
    Q_INVOKABLE QVariantMap invitation(const QString &handle) const { return m_invitations.value(handle); }

    // Takes the translator's catalog and locale again, at once: MailApp
    // calls it on a language change before it shows its rows again (its
    // slot runs before this object's own), so that the rows' invitation
    // pills (listrows.h invitationLook, through omcalListInvitation) are
    // in the new language. It forgets the looks given so far.
    void updateCatalog();

    // Where the calendar's alerts go (not owned; the mail notifications'
    // sink): null sends none.
    void setNotifications(malachi::NotificationSink *sink);
    // How the notification of a new message with summary reads
    // (omcalInvitationNotification, at once on the main thread): none for
    // no invitation, a reply, or a bridge that is not the current one.
    std::optional<malachi::InvitationNotification> invitationNote(const malachi::InvitationSummary &summary) const;

signals:
    void stateChanged();
    void detailChanged();
    void editorChanged();
    void timeZonesChanged();
    void editorRaised();
    void closePopover();
    void toast(const QString &text);
    void signInRequested(const QString &accountId);
    void question(const QVariantMap &question);
    void questionClosed(int id);
    void openLink(const QString &url);
    void showInvitation(const QString &accountId, const QString &messageId);
    void prefsChanged();
    void caldavChanged();
    void caldavRaised();
    void prefsToast(const QString &text);
    void passwordRequested(const QVariantMap &request);
    void invitationChanged(const QString &handle);
    void showInCalendar();
    // Show the main window (a Join of an alert, an activation it could not
    // read).
    void presentRequested();
    void tasksChanged();
    void taskDetailChanged();
    void taskEditorChanged();
    void taskEditorRaised();
    // A task's Show in Mail: the window turns to Mail and opens it.
    void showTaskMessage(const QString &accountId, const QString &messageId);

private:
    friend class GoHost;

    // On the main thread, queued from the archive's event callback by the
    // host (gohost.h).
    void handle(const QString &kind, const QByteArray &json);
    void retranslate();
    // An alert's notification to send, or to take back (handle).
    void showAlert(const QJsonObject &alert);
    void alertActivated(const QString &key, const QString &which, const QStringList &target);

    Translator *m_translator;
    malachi::Settings *m_settings;
    bool m_samples = false;
    QVariantMap m_state;
    QVariantMap m_detail;
    QVariantMap m_editor;
    QStringList m_timeZones;
    QVariantMap m_prefs;
    QVariantMap m_caldav;
    QVariantMap m_tasks;
    QVariantMap m_taskDetail;
    QVariantMap m_taskEditor;
    // The invitation cards' states by handle.
    QHash<QString, QVariantMap> m_invitations;
    QPointer<malachi::NotificationSink> m_sink;
    // A minute's tick while the Calendar shows.
    QTimer m_tick;
    // The archive's host, shared with the Board's bridge; last, so that it
    // goes after everything above.
    std::shared_ptr<GoHost> m_host;
};
