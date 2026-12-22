// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The Board (the window's second mode) behind the window: the GTK client's
// own Go code (ui/internal/board: its controller, sources and layout
// rules) in the Go archive omarchy/gobridge (libomarchygo.a, board*.go),
// and this object, its glue. Nothing of the board is ported: what the GTK
// page draws (board.go, board_list.go, board_columns.go, board_today.go,
// board_detail.go, board_conversation.go, board_panel.go) arrives as two
// JSON states, and Qt only draws them. MailApp makes the one bridge and
// names it `board` in QML.
//
// The archive's host (gohost.h), shared with the Calendar's bridge, makes
// the daemon's calls through the Connection's RpcClient, hands the
// daemon's notify.boardChanged, notify.messagesChanged,
// notify.signaturesChanged and notify.accountsChanged and the connection's
// ready and lost to the board's source, takes its texts from the shared
// catalogs (the GTK msgids, po/) and its dates from listformat::strftime
// in the user's language. The board reads board-default-style and
// board-last-style and writes board-last-style and board-account-filter
// (Settings); it reads and writes Mail's conversation-chat-layout and reads
// conversation-chat-truncate-mine and -others, following their changes.
// In the same archive it reaches the Calendar's bridge: the Today page's
// calendar is the Calendar's source, a deadline's New Event its editor
// (calendar.editor), Show in Calendar its showInCalendar. With MALACHI_OMARCHY_SAMPLES=1 (Options::samples),
// MALACHI_BOARD_SAMPLES=1 or without a connection it is the invented
// sample board (board.SampleSnapshot), never the daemon's.
//
// ============================================================================
// The contract of the QML page (BoardPage.qml)
// ============================================================================
//
// Nothing happens before action("enter"): the board's source is made, and
// the daemon asked, when the Board shows first (as in the GTK client);
// until then `state` and `detail` are empty maps. Every string is plain
// text (never markup), already translated; a title the assistant wrote
// starts with the assistant's mark ("✦ ").
//
// Nicks: a state is "hot", "you", "them" or "info"; a filter "all", a
// state, "snoozed" or "done"; a style "list", "columns" or "today".
//
// state:
//   started       false until the first enter (nothing else is set)
//   phase         "ready", "loading", "preparing", "unavailable", "failed",
//                 "unsupported" or "off"
//   page          what the page's stack shows: "empty", "list", "columns"
//                 or "today"
//   style, styles [{nick, title}] the style switch, in order
//   filter, account (an account id; "" every account), selection (a
//                 case's id; "" none)
//   revealsWhy    the detail's "Why is this here?" box is open
//   inlineDetail  the List has its detail beside it (not narrow)
//   showsPanel    the controller's: a selection outside the List's column
//   panelOpen     the sliding panel of the Columns and Today is in
//                 (board_panel.go: a selection, not the List, not empty)
//   title         "Board"; subtitle the line under it ("" none);
//                 accountTitle the account filter's button
//   empty         {title, body} of the empty page (page "empty")
//   notice        a line above the lists ("" none): a failed refresh …
//   statusLine    the GTK status bar's board text ("" none; not drawn in
//                 part 1, the window keeps its own line)
//   texts         {board, accounts, close, fromAssistant, deadlines,
//                 markPromiseDone, addToCalendar, inCalendar,
//                 showInCalendar}
//   nav           [{filter, title, dot (a state's nick, "" none), count,
//                 countText ("" for 0), selected}] Overview, the four
//                 states, Snoozed, Done
//   accounts      [{id ("" All Accounts), title, badge, label, count,
//                 countText, selected}]
//   sections      the List: [{kind ("state", "snoozed", "done"), state,
//                 title, rows: [row]}]; sectionsEmpty the line of an
//                 empty section
//   columns       the Columns: [{state, title, count, countText, items:
//                 [{kind: "case" + row | "placeholder" + text |
//                 "commitmentsHeading" + text | "commitment" +
//                 commitment}]}] (the Hot column carries the promises)
//   today         the Today page: {title, phrase, calendar, tiles: [{kind,
//                 state, count, title, toolTip, hot}], items: [{kind:
//                 "section" (state, title, count) | "case" + row | "empty"
//                 + text | "more" (count, text: showWaitingForYou) |
//                 "commitmentsHeading" + text | "commitment" +
//                 commitment}], dueGroups: [{kind, title, overdue, items:
//                 [{caseId, label, title, quote, person, offered (Add to
//                 Calendar… beside it: addToCalendar), inCalendar (In
//                 Calendar: showDeadlineEvent)}]}], dueEmpty}
//   today.calendar  "Today in Calendar" under the greeting
//                 (board_today_calendar.go): {shown (some account has a
//                 calendar), heading, open ("Open Calendar ›":
//                 openCalendar), empty (no event today), rows: [{key,
//                 time, title, color ("" the accent), unanswered (a hollow
//                 dot), tookPlace (dimmed), trailing ("took place" or the
//                 place, "" none), respond (Respond's text, "" none:
//                 respondToday)}]}; a row's click is openCalendar {key}
//   row           {id, state, person, time, title, snippet, assistant (the
//                 title is the assistant's), account, issueKey,
//                 issueStatus, issueStyle, due, dueOverdue, remind, badges
//                 [string], attachments, countText, unread, spoken}
//   commitment    {id, caseId, text, quote, due, from, spoken}
//
// detail (the selected case, beside the List or in the panel):
//   shown         false: nothing selected (noSelection {title, body} is
//                 the List's empty detail)
//   id, account, state, stateTitle, stateLabel ("State"), issue {key,
//   status, style} or null, badges [string], title, spokenTitle, subject,
//   byline, remind, isDone, isSnoozed, canUnstar
//   why           {link ("Why is this here?"), revealed, text, source,
//                 notes [string], stale}
//   due, dueQuote the deadline ("" none)
//   deadline      the line after it: {offered (Add to Calendar…: add,
//                 addToCalendar), inCalendar (inCalendarText with Show in
//                 Calendar: show, showDeadlineEvent), add, inCalendarText,
//                 show}
//   summary       {heading, text, tasksHeading, tasks [string]}
//   suggested     the samples' suggested reply, between the summary and the
//                 conversation: {shown, heading, text, note, discard (its
//                 button: discardDraft)}
//   commitments   {heading, items: [commitment]}
//   conversation  {title, loading, note ("" none), retry (Try Again is
//                 offered: retryMessages), cards: [{from, sender, when,
//                 text, mine, folded, foldable, signature: {shown, text,
//                 toolTip, severity ("good", "warning", "bad",
//                 "neutral")}}] oldest first, as text, chat}
//   conversation.chat  the chat layout (board_conversation_chat.go): {on
//                 (the bubbles show instead of the cards), label, toolTip
//                 (the toggle's: toggleChat), showMore, bubbles: [{index,
//                 right (the user's own), sender, when, date, text,
//                 shortened (its first lines: expandBubble {index})}]}
//                 The cards and the bubbles show the text board.get
//                 carries (the quoted history and the signature cut), as
//                 the GTK client's chat does and its cards do until a
//                 body arrives: the board does not fetch the bodies' HTML
//                 for Mail's locked view (four live views per detail of
//                 the GTK client's budget, the body cache and the
//                 sanitiser are the mail pane's; a later step).
//   texts         {tryAgain, expand, collapse, done, notDone, remind,
//                 archive, delete, showInMail, more, unstar, moveTo,
//                 markPromiseDone, reply (Reply or Comment),
//                 replyIsComment}
//   actions       what the case allows (the GTK win.board-* actions'
//                 enabled states): {markDone, reopen, archive, trash,
//                 unstar, showInMail, moveTo, remind, discardDraft, reply}
//
// Actions (action(name, args); true when taken):
//   enter / leave            the Board shows / another mode does
//   setNarrow {on}           the List has no room for its detail beside it
//                            (the GTK split collapsed below 640sp)
//   select {id}              a row (a commitment's row: its caseId)
//   closePanel               the panel's close and Escape: nothing selected
//   move {delta: -1|1}       Up and Down among the style's cases
//   sideways {delta: -1|1}   Left and Right in the Columns (same position
//                            in the neighbouring column)
//   setStyle {style}         the style switch (board-last-style written)
//   setFilter {filter}       the navigation column
//   stepFilter {delta}       the navigation column's previous / next
//   setAccount {account}     the account filter (board-account-filter)
//   toggleWhy                the detail's Why link (a selection only)
//   showWaitingForYou        the Today page's "and N more"
//   retryMessages            the conversation's Try Again
//   fold {index, folded}     a card's arrow (the newest never folds)
//   tick                     the texts again (a new language)
// What the user decides about a case (board_decisions.go; {id} is the
// case, selected first when it is not the selection; without id the
// selection; refused when the case does not allow it, detail.actions):
//   setState {id, state}     Move To a state
//   markDone / reopen {id}   Mark as Done / Move Back to Board
//   toggleDone {id}          D: either of the two
//   remind {id, at}          Remind… at unix seconds (in the future);
//          {id, none: true}  Remind No More (a snoozed case)
//   archive {id}             Archive (E); its outcome is `archived`
//   trash {id}               Delete (the Delete key): `question` first
//                            while Confirm Before Deleting is on;
//          {id, confirmed: true} the question's yes
//   undoArchive {id, account, trash, moved}  Undo of an `archived`
//   unflag {id}              Unstar
//   discardDraft {id}        the samples' suggested reply away
//   setCommitmentDone {commitment, done}  a promise's tick
//   showInMail {id}          Show in Mail: `showInMail`, or a toast
//   reply {id}               Reply (or Comment): `reply`
//   addToCalendar {id}       Add to Calendar… of the case's deadline (not
//                            selected first; without id the selection):
//                            the Calendar's New Event filled from it
//                            (calendar.editor); once saved the case
//                            links the event. The samples: a toast.
//   showDeadlineEvent {id}   Show in Calendar of that event
//   menu {id}                the case's context menu (`menu`, kind
//                            "case": … Reply, Show in Mail, then Add
//                            Deadline to Calendar… or Show in Calendar);
//                            stateMenu {id} the states (kind "state"),
//                            remindMenu {id} the times (kind "remind")
// The conversation and the Today page's calendar:
//   toggleChat               the chat's toggle and c: Mail's
//                            conversation-chat-layout switched (a case
//                            selected)
//   expandBubble {index}     a shortened bubble opened (until another case)
//   openCalendar {key}       the Calendar on today ("" key) or on a row's
//                            event: the Calendar's showInCalendar
//   respondToday {key}       Respond: the invitation's message in Mail
//                            (`showInMail`); the calendar's samples: a
//                            toast
// Every action but enter, leave and setNarrow waits for the first enter.
//
// Signals besides the two states: toast(text) (a source's failure, or a
// decision's: Show in Mail of a message gone); archived(outcome)
// ({case, account, moved: [{messageId, fromFolderId}], text, undoLabel,
// trash}: the window's undo stack and toast take it); reply(account,
// message, draft, comment, person) (the window opens the draft, or a reply
// or comment to the message, in the compose window); question(id,
// heading, body, confirm) (Delete's, confirm with its mnemonic);
// menu(menu) ({kind, id, title, items: [{id, label, detail, enabled,
// section, checked}]}: a case menu's item id is the action to run with
// {id}, a state menu's a state's nick (setState), a remind menu's
// "at:<unix>" or "none" (remind)); showInMail(account, message, folder,
// thread) (the window goes to Mail and reveals it).
//
// Reply is the GTK client's: a compose window (Window.openReply), except
// for a suggested reply's linked draft, which the detail's inline editor
// edits (below).
//
// ----------------------------------------------------------------------------
// Part 4: the triage, Suggest Reply, the inline editor, the preferences
// ----------------------------------------------------------------------------
//
// The user's assistant (Claude Code on this computer, as the GTK client
// runs it: board_assistant.go) exists only once attachAssistant ran:
// MailApp calls it in a real run (MailApp::Options::boardAssistant, set by
// main.cpp over a live daemon), never the tests nor the samples, so that
// nothing of a test ever looks for or starts an assistant. It reads
// assistant-menu, -target, -model, -claude-path, -consent, -provider,
// board-triage-consent and board-triage-model (Settings), and writes the
// two consents.
//
// state.triage  the header's Triage control (board_triage_button.go):
//               {shown, control ("triage" a run, "stop" it, "install"
//               Claude Code's page, "signIn" its sign-in, "unavailable"),
//               title, enabled, toolTip, running, progress}; its click is
//               the action triage. The samples show an inert Triage (a
//               toast) while their assistant is on.
// detail.reply  the suggested reply's slot (board_reply_editor.go):
//               {kind ("none", "loading", "failed", "pane"), pane (the
//               pane's id, boardReplies.pane(id)), retry (Try Again:
//               retryReply), unsaved, heading, loading, failed, tryAgain,
//               note, notSaved}
// detail.suggest  Suggest Reply while the slot is "none"
//               (board_suggest_reply.go): {shown, enabled, running, note,
//               noteIsFailure, title, placeholder, progress, stop}; its
//               button is suggestReply {id, instruction}, Stop
//               stopSuggestReply
//
// More actions (these need no enter first):
//   consent {allowed}        the answer to `consent`
//   paneState {pane, unsaved, sending, lost}   what a pane holds
//   paneSettled {pane, ok}   the answer to a pane's "settle"
//   paneEnded {pane, kind ("sent", "discarded", "closed", "lost"), text}
//   paneSendFailed {pane}    its Send failed (it said why)
//   paneDiscard {pane}       its Discard confirmed: the board drops the
//                            link and deletes the draft ("discarded" or
//                            "discardFailed" back)
//   prefsEnter / prefsLeave  Preferences shows the board's rows / closes
//                            (what is typed in About You is saved)
//   aiEnter                  Preferences → AI came up: the board and the
//                            accounts of Triage These Accounts listed again
//   prefsSet {row, on | value}  a row changed: "show", "window:<state>"
//                            (1..365 days, written 600 ms after the last
//                            step), "triageConsent", "triageModel" (the
//                            position in the choices), "triageAccount:<id>",
//                            "autoTriage", "triageInterval", "triageDaily";
//                            About You's "gender" (the position), "share"
//   profileType {row, text}  what About You's field ("text",
//                            "note:<accountId>") holds; saved after a
//                            second of quiet, only when it differs
//   profileFlush {row}       that field left: saved now
//   profileResolve {id, accept, edited, text}  a proposal saved (with the
//                            user's text when edited) or dismissed
// and after enter: triage, suggestReply {id, instruction},
// stopSuggestReply, retryReply; tick carries {language} for the
// assistant's prompts.
//
// More signals: consent(heading, body, allow) (the question before mail
// goes to the assistant: Allow / Cancel, answered with consent);
// alert(heading, body) (a manual triage whose request did not fit the
// model's context window: the window's sheet with Close); openUrl
// (Get Claude Code…); editAccount(accountId, replaceKey) (Set Up in
// Integrations… while the assistant runs on an AI provider account: its
// dialog, on its key field when the provider refused it); pane(op) (boardreplies.h: {op ("open" with case,
// account, draft | "settle" | "close" | "abandon" | "discarded" |
// "discardFailed" with failure), pane}); replyFocus(pane) (Reply on a
// case whose draft opens inline: that pane takes the keyboard); prefs, a
// property: {shown, show {title, subtitle, on, enabled}, windows {title,
// description, enabled, rows: [{state, title, subtitle, value, min,
// max}]}, triage {shown, title, description, statusTitle, status,
// consent, auto (switches), model, interval, daily ({title, options,
// values, index, enabled; model also hidden), accounts {title, subtitle, enabled, rows:
// [{id, title, on}]}, usage {shown, title, value, detail, toolTip}},
// about {shown, enabled, title, description, gender (a choice), text,
// notes: [{field, title, subtitle, text, placeholder, counter, limit}],
// share (a switch), edit, pending {title, rows: [{id, text, subtitle,
// limit}], save, edit, dismiss, proposalTitle, cancel}}} (the profile:
// gobridge/board_profile.go; none for the samples).
#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QVariantMap>

#include <memory>

class GoHost;
class Translator;

namespace malachi {
class Connection;
class Settings;
}

class BoardBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap detail READ detail NOTIFY detailChanged)
    Q_PROPERTY(bool samples READ samples CONSTANT)
    Q_PROPERTY(QVariantMap prefs READ prefs NOTIFY prefsChanged)

public:
    struct Options {
        // The invented sample board instead of the daemon's
        // (MALACHI_OMARCHY_SAMPLES=1).
        bool samples = false;
    };

    // connection may be null (the samples then); translator and settings
    // are not owned and outlive the bridge.
    BoardBridge(malachi::Connection *connection, Translator *translator, malachi::Settings *settings,
                const Options &options, QObject *parent = nullptr);
    ~BoardBridge() override;

    // Whether this one is the board the archive talks to (a newer bridge
    // took it over).
    bool isCurrent() const;
    bool samples() const { return m_samples; }

    QVariantMap state() const { return m_state; }
    QVariantMap detail() const { return m_detail; }
    QVariantMap prefs() const { return m_prefs; }
    Q_INVOKABLE bool action(const QString &name, const QVariantMap &args = {});

    // Attaches the user's assistant (board_assistant.go AttachAssistant):
    // bridge is malachi-mcp, socket the daemon's ("" the bridge's
    // default). Only a real run calls it; false for the samples or a
    // second time.
    bool attachAssistant(const QString &bridge, const QString &socket);

signals:
    void stateChanged();
    void detailChanged();
    void toast(const QString &text);
    void archived(const QVariantMap &outcome);
    void question(const QString &id, const QString &heading, const QString &body, const QString &confirm);
    void menu(const QVariantMap &menu);
    void showInMail(const QString &accountId, const QString &messageId, const QString &folderId,
                    const QString &threadId);
    // Reply (or Comment) on a case: the draft it links (draftId) in the
    // compose window, else a reply to messageId (a comment on its issue
    // when comment); person names the sender in the quote's line.
    void reply(const QString &accountId, const QString &messageId, const QString &draftId, bool comment,
               const QString &person);
    // Part 4 (above).
    void consent(const QString &heading, const QString &body, const QString &allow);
    // A failure the window shows as a sheet with one answer, Close: a
    // manual triage whose request did not fit the model's context window.
    void alert(const QString &heading, const QString &body);
    void openUrl(const QString &url);
    void editAccount(const QString &accountId, bool replaceKey);
    void pane(const QVariantMap &op);
    void replyFocus(int pane);
    void prefsChanged();

private:
    friend class GoHost;

    // On the main thread, queued from the archive's event callback by the
    // host (gohost.h); kind without its "board." prefix.
    void handle(const QString &kind, const QByteArray &json);
    void retranslate();

    bool m_samples = false;
    QVariantMap m_state;
    QVariantMap m_detail;
    QVariantMap m_prefs;
    Translator *m_translator = nullptr;
    // The archive's host, shared with the Calendar's bridge; last, so that
    // it goes after everything above.
    std::shared_ptr<GoHost> m_host;
};
