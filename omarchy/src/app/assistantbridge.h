// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The Assistant menu (✦) behind the windows: the GTK client's own Go code
// (ui/internal/assistant: its texts, prompts, targets, links and the rules
// of what shows and what can run) in the Go archive omarchy/gobridge
// (libomarchygo.a, assistant*.go), and this object, its glue. Nothing of
// it is ported. MailApp makes the one bridge and names it `assistant` in
// QML. Part 1: the menu hands the selected mail to Claude Code in a
// terminal through a claude-cli:// link (a prepared question, prefilled
// and unsent, with only the API's opaque ids). Part 2: In App, the panel
// on the right of the main window (AssistantPanel.qml), which runs Claude
// Code itself through the GTK client's assistantpanel.Controller
// (gobridge/assistant_panel.go): the questions, the consent, the context
// that follows the selection, the answers, the tool steps and the errors.
// Part 4b: the provider (gobridge/ai_provider.go): with an AI provider
// account under Assistant Uses the panel, the one-shot requests and the
// Board run on the daemon's own assistant over it (no registration in a
// Claude app needed), and the subtitle, the footer, the compose row's
// brand and the consent question name that provider; the QML side is the
// same. Part 4c: ChatGPT (Codex) as the provider (gobridge/chatgpt.go):
// its dialog (qml/ChatGptWindow.qml: the sign-in with ChatGPT in the
// browser, Codex, its model catalogue, Disconnect), its row on
// Preferences → Integrations and its Model rows; the panel offers
// Reconnect to ChatGPT ("reconnect"). Its connection (the keyring, the
// browser, Codex) is made only for attach(…, chatgpt = true), MailApp's
// real run; never in a test.
//
// The archive's host (gohost.h) is the Calendar's and the Board's: the
// texts come from the shared catalogs (the GTK msgids, po/), the settings
// from Settings (it reads assistant-menu, -target, -provider, -model,
// -claude-path and ChatGPT's -codex-path, -chatgpt-model and the consent
// versions, and writes assistant-menu, -target, -provider and ChatGPT's,
// following their changes). Nothing is looked up before attach(): MailApp calls it
// in a real run (MailApp::Options::assistant), never the tests nor the
// samples, whose Assistant never shows.
//
// ============================================================================
// The contract of the QML side
// ============================================================================
//
// state:  {shown (the ✦ action shows: assistant-menu on and the bridge
//         registered in a Claude app, assistant.Shown), title ("Assistant"),
//         askFile (an attachment's "Ask the Assistant…"), canAskFile
//         (whether it can run now: Claude Code's handler is there; with
//         In App the panel can run), opensPanel (In App: the main window's
//         ✦ opens the panel instead of the menu)}
// panel:  the panel (gobridge/assistant_panel.go PanelState): {shown (In
//         App chosen and the Assistant shown; false: no panel at all),
//         title, subtitle ("Claude Code · Sonnet"), show, hide (the
//         toggle's names), newLabel, newEnabled, profile {shown, tip},
//         chip {label, icon ("all", "message", "conversation",
//         "several"), removable, remove}, actions [{id, label, enabled}],
//         bar {shown, label, newLabel, add} ("Another message is
//         selected"), pending {label ("" none), cancel}, placeholder,
//         footer, running, waiting, send, stop, canSend, sendsEmpty (Send
//         runs without words: Draft a Reply…), stopEnabled}
// transcript: a model of the panel's items by their keys, roles {key, id,
//         kind ("user", "answer", "activity", "draft", "error", "note",
//         "proposal"), label, text, streaming, done, retry, retryLabel,
//         offer ("signIn", "install", ""), offerLabel, action, blocks,
//         proposal}. An answer is blocks, never markup: [{kind
//         ("paragraph", "heading", "bullet", "numbered", "code", "quote"),
//         level, prefix, runs: [{text, bold, italic, code, link (its
//         destination), br (a new line), whole (the block's one run)}]}],
//         drawn with plain-text items alone. A proposal is {id, title,
//         text, detail, buttons, busy, hidden, save, edit, dismiss,
//         cancel, limit}. Part 4a: "calendar" (label the event's day,
//         action "Show in Calendar") and "event", the card of events the
//         assistant proposed: event {id, phase ("loading", "ready",
//         "missing"), title, note, calendarLabel, calendar, calendarTitle,
//         calendars [{id, title}], calendarEnabled, items [{index, title,
//         when, repeat, except, location, alerts, dates, dateList, more,
//         state, failed, warning, canEdit}], add, showAdd, canAdd, dismiss,
//         showDismiss, canDismiss, busy, status, showInCalendar, edit}.
// prefs:  Preferences → AI → Assistant (gobridge/assistant_prefs.go):
//         {shown, title, description, setUp {shown, label}, source, target,
//         model ({shown, title, subtitle, options, usable (each entry can
//         be chosen), index, enabled}), menu {title, subtitle, on,
//         enabled}, chatgpt {shown, connected (its row of Connected
//         Services, else its entry of Available Services), title,
//         subtitle, badge, label (Settings or Add…), canRemove,
//         removeLabel (Disconnect), removeHeading, removeBody (its
//         question), removing (that Disconnect runs)}}
// chatgpt: the ChatGPT dialog while it is open (chatgpt.go ChatGPTDialog):
//         {open, title, description, codexTitle, codexSubtitle, choose,
//         install, accountTitle, accountState, signIn, disconnect, usage
//         (buttons: {label, shown, enabled}), usageTitle, model (as
//         prefs' model)}
//
// menu(args) answers at once with the ✦ menu for args {count (the rows
// it acts on), messages (the message actions may run on them), unread
// (Summarize Unread in This Folder is offered), unreadEnabled}: {title,
// items: [{id, label, enabled, section, depth}]}, Picker.qml's rows; the
// item ids are "act:<action>", "unread", "target:<nick>" and "setup" ("" a
// heading or a line that says why the chosen target cannot run). Opening
// it looks the handler and the bridge up again.
//
// Actions (action(name, args); true when taken):
//   pick {item, account, ids (newest first), count, folder}   a menu row
//   askFile {path}           an attachment written for the Assistant
//   refresh                  look the handler and the bridge up again
//   applyStatus {clients: [{id, registered}]}  Integrations → MCP's report
//   prefsEnter / prefsLeave  Preferences → AI shows the group / not
//   prefsSet {row ("source", "menu", "target", "model"), on | value}
//   tick {language}          the texts again (a new language)
//   askAttachment {account, message, part, contentType, subject, thread}
//                            an attachment's Ask with In App: the panel
//                            waits for the words (false: another target)
//   canAskFile {contentType} whether an attachment's Ask can run now
// Part 4c, ChatGPT's dialog:
//   chatgptOpen              Integrations → ChatGPT: chatgptRequested()
//                            asks the window to show the dialog
//   chatgptClose             the dialog's window went
//   chatgptSignIn / chatgptDisconnect / chatgptInstall / chatgptUsage
//   chatgptDisconnect {prefs: true}  the Remove of ChatGPT's row in
//                            Preferences → Integrations (after its
//                            question; the row has no Remove meanwhile)
//   quit                     the application quits (quit())
//   chatgptChoose {path}     Choose…: a native Codex executable
//   chatgptModel {value}     the Model row's entry
// The panel's (taken only while it shows, but panelContext, consent and
// panelResolved):
//   panelContext {account, ids (newest first), count, partial, subject,
//                thread, folderAccount, folder, folderOk}  the selection
//   panelQuick {item}        a quick action
//   panelRemove / panelAdd / panelNew / panelCancelPending / panelStop
//   panelSubmit {text}       a question (false: not taken, the words stay)
//   panelRetry / panelOffer / panelDraft {itemId}  an item's button
//   panelLink {itemId, url}  a link of an answer: answerLink when it is one
//   panelProposal {id, accept, edited, text}  a proposal card's button
//   panelProfile             the header's profile button (setUpRequested)
//   panelResolved {token, account, ids}  a resolve's answer
//   consent {allowed}        the consent's answer
// Part 4a, the panel's calendar parts (gobridge/assistant_calendar.go;
// the quick actions What's on Today and Find a Free Slot are in actions
// while the Calendar is ready):
//   panelCalendar {itemId}   a calendar card's Show in Calendar
//   panelEventAdd / panelEventDismiss / panelEventShow {id}  a card's
//                            Add, Dismiss, Show in Calendar
//   panelEventEdit {id, index}  an event's Edit… (the Calendar's editor)
//   panelEventCalendar {id, calendar}  the card's calendar chosen
//
// Signals: openLink(url), the one way out: MailApp hands it to the
// desktop (MailApp::Options::open in the tests, so that no test starts a
// terminal or Claude); toast(text); setUpRequested() ("Set Up the
// Assistant…": Preferences → AI); chatgptRequested() (the ChatGPT
// dialog to show or raise), chatgptToast(text) (on that dialog),
// prefsToast(text) (on Preferences: ChatGPT's Disconnect from its row in
// Integrations, chatgptDisconnect {prefs}), quitReady() (quit). The
// panel's: consent(heading, body,
// allow) "Send Mail to Claude?", answered by consent; answerLink(url) a
// link of an answer, which MailApp opens only after "Open This Link?"
// with its destination; openDraft(account, draft); panelRevealRequested()
// (the main window forward, in Mail, the panel open); panelFocusRequested()
// (the question field); panelRestoreRequested(text) (the words of a
// question not sent, back in the field); panelResolveRequested(token,
// account, ids) (the members of a folded conversation: panelResolved).
// Part 4a's: panelAskRequested(text) (the event detail's Ask about This
// Event: the panel in the Calendar, text in its field with the keyboard
// there); calendarFollowRequested() (the Calendar opens on an event of
// the panel's: a panel open in Mail goes with it).
//
// ============================================================================
// Part 3: the one-shot requests of In App (gobridge/assistant_oneshot.go)
// ============================================================================
//
// state also has: inApp (the one-shot requests can run: the panel shows
// and Claude Code was found), ownWords ("Search in Your Own Words"),
// converting (the search field's placeholder while searching), searching
// (the search's words are with Claude Code).
//
// A compose window's writing row and rewrite (GTK compose/write.go and
// rewrite.go), by the window's id (ComposeHost's object name): compose(id)
// is its state, {window, shown (false: no row, a comment never has one),
// brand, title ("Assistant · Claude (Anthropic)"), assistant (the
// button's name), placeholder, tip, running, go (Write a Reply…, Stop),
// preview, wait, previewShown, buttons (Replace, Try Again and Discard
// show), replace, retry, discard, note, rewrite {open, title, presets
// [{id, label, enabled}], custom, enabled, running, rewriting, result,
// error, canApply, replace, insertBelow, discard}}. Its actions (all with
// {window}):
//   composeOpen {mode ("new", "reply", "replyAll", "forward", "edit"),
//               comment, account, hasText}   the window shows the row
//   composeClose             the window goes
//   composeSet {account, hasText}           what the row depends on
//   composeQuick             the Assistant button (the rewrite with text,
//                            the field without)
//   writeStart {text, subject, own, quote}  the arrow or Enter in the
//                            field, with what the window flushed (false:
//                            not taken, the line under the field says why)
//   writeRetry {subject, own, quote} / writeStop / writeReplace
//   rewriteTarget {selected, text}          the editor's passage
//   rewriteStart {item (a preset's id, or "custom" with text)}
//   rewriteActivate {text}   Enter in the rewrite's field
//   rewriteApply {below} / rewriteClose
// Signals by window id: composeChanged(window); composeInstruction(window,
// text) the field's text set by the row; composeFocus(window, field)
// ("instruction", "custom"); composeTargetRequested(window) the editor's
// passage is wanted (rewriteTarget answers); composeApply(window, text,
// below, own) the answer into the editor as plain text (own: in place of
// the user's own text).
//
// The search in the user's own words (window/search_ownwords.go):
//   searchConvert {text}     the field's words go to Claude Code (false:
//                            not taken); searchResult(text, search) ends
//                            it: text goes into the field, and with
//                            search it is searched for
//   searchCancel             the words come back at once
// The first one-shot request ever asks on the window that asks:
// oneShotConsent(token, window ("" the main one), heading, body, allow),
// answered by the action oneShotConsent {token, allowed}.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QVariantMap>

#include "app/keyedmodel.h"

#include <memory>

class GoHost;
class Translator;

namespace malachi {
class Connection;
class Settings;
}

class AssistantBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap prefs READ prefs NOTIFY prefsChanged)
    Q_PROPERTY(QVariantMap panel READ panel NOTIFY panelChanged)
    Q_PROPERTY(QVariantMap chatgpt READ chatgpt NOTIFY chatgptChanged)
    Q_PROPERTY(KeyedModel *transcript READ transcript CONSTANT)
    Q_PROPERTY(bool samples READ samples CONSTANT)

public:
    struct Options {
        // The samples (MALACHI_OMARCHY_SAMPLES=1): never attached to the
        // bridge and the desktop.
        bool samples = false;
        // Over the samples: attachSamples() may attach the sample assistant
        // (assistant_samples.go), which answers inside this process.
        // main.cpp's run over the samples alone, or a test that asks.
        bool sampleAssistant = false;
    };

    // connection may be null (only the archive's host takes it);
    // translator and settings are not owned and outlive the bridge.
    AssistantBridge(malachi::Connection *connection, Translator *translator, malachi::Settings *settings,
                    const Options &options, QObject *parent = nullptr);
    ~AssistantBridge() override;

    // Whether this one is the Assistant the archive talks to.
    bool isCurrent() const;
    bool samples() const { return m_samples; }

    QVariantMap state() const { return m_state; }
    QVariantMap prefs() const { return m_prefs; }
    QVariantMap panel() const { return m_panel; }
    QVariantMap chatgpt() const { return m_chatgpt; }
    KeyedModel *transcript() { return &m_transcript; }
    // Whether the ✦ action shows.
    bool shown() const { return m_state.value(QStringLiteral("shown")).toBool(); }
    // Whether the panel exists (In App chosen and the Assistant shown).
    bool panelShown() const { return m_panel.value(QStringLiteral("shown")).toBool(); }
    // Whether an attachment of contentType can be asked about now.
    Q_INVOKABLE bool canAskFile(const QString &contentType);
    Q_INVOKABLE bool action(const QString &name, const QVariantMap &args = {});
    Q_INVOKABLE QVariantMap menu(const QVariantMap &args) const;
    // A compose window's writing row and rewrite as last published.
    Q_INVOKABLE QVariantMap compose(const QString &window) const { return m_compose.value(window); }
    // Whether the one-shot requests can run (state's inApp).
    bool inApp() const { return m_state.value(QStringLiteral("inApp")).toBool(); }

    // Attaches the desktop and the bridge (assistant.go AttachAssistant):
    // bridge is malachi-mcp ("" none: the Assistant never shows), socket
    // the daemon's for the panel's bridge ("" its default). Only a real
    // run calls it; false for the samples or a second time. withChatGPT makes
    // ChatGPT's connection (the keyring, the browser, Codex): MailApp's
    // real run alone.
    bool attach(const QString &bridge, const QString &socket = {}, bool withChatGPT = false);
    // Attaches the sample assistant over the samples (Options::samples and
    // sampleAssistant): the panel of In App with canned answers and
    // proposal cards, nothing looked up, run or sent. False otherwise or a
    // second time.
    bool attachSamples();
    // The application quits (MailApp::requestClose; GTK main.go's
    // shutdown): the panel, the one-shot requests and the board's triage
    // and replies end while the connection still stands, and the
    // sessionStop of the daemon's assistant (an AI provider account) is
    // waited for off the main loop, at most two seconds
    // (WaitAPISessions). True when Quit may go on at once; false while
    // it waits, quitReady() once it may.
    bool quit();

signals:
    void stateChanged();
    void prefsChanged();
    void openLink(const QString &url);
    void toast(const QString &text);
    void setUpRequested();
    void panelChanged();
    // Part 4c (ChatGPT's dialog).
    void chatgptChanged();
    void chatgptRequested();
    void chatgptToast(const QString &text);
    // A toast on the Preferences window (ChatGPT's Disconnect on
    // Integrations that was not confirmed).
    void prefsToast(const QString &text);
    // quit() waited, and Quit may go on now.
    void quitReady();
    void consent(const QString &heading, const QString &body, const QString &allow);
    void answerLink(const QString &url);
    void openDraft(const QString &account, const QString &draft);
    void panelRevealRequested();
    void panelFocusRequested();
    void panelRestoreRequested(const QString &text);
    void panelResolveRequested(int token, const QString &account, const QStringList &ids);
    // Part 4a (the panel's calendar parts).
    void panelAskRequested(const QString &text);
    void calendarFollowRequested();
    // Part 3 (the one-shot requests).
    void composeChanged(const QString &window);
    void composeInstruction(const QString &window, const QString &text);
    void composeFocus(const QString &window, const QString &field);
    void composeTargetRequested(const QString &window);
    void composeApply(const QString &window, const QString &text, bool below, bool own);
    void oneShotConsent(int token, const QString &window, const QString &heading, const QString &body,
                        const QString &allow);
    void searchResult(const QString &text, bool search);

private:
    friend class GoHost;

    // On the main thread, queued from the archive's event callback by the
    // host (gohost.h); kind without its "assistant." prefix.
    void handle(const QString &kind, const QByteArray &json);
    void retranslate();

    bool m_samples = false;
    bool m_sampleAssistant = false;
    Translator *m_translator = nullptr;
    QVariantMap m_state;
    QVariantMap m_prefs;
    QVariantMap m_panel;
    QVariantMap m_chatgpt;
    KeyedModel m_transcript;
    // The compose windows' rows, by window id.
    QHash<QString, QVariantMap> m_compose;
    // The archive's host, shared with the Calendar's and the Board's
    // bridges; last, so that it goes after everything above.
    std::shared_ptr<GoHost> m_host;
};
