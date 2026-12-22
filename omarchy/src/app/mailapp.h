// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "core/accountbanner.h"
#include "core/accountwizard.h"
#include "core/actionscontroller.h"
#include "core/attachmentfiles.h"
#include "core/catalog.h"
#include "core/composeeditor.h"
#include "core/listcontroller.h"
#include "core/mcpsetup.h"
#include "core/mailbox.h"
#include "core/notifier.h"
#include "core/messagelistmodel.h"
#include "core/quickreplybar.h"
#include "core/readercontroller.h"
#include "core/settings.h"
#include "core/sidebarmodel.h"
#include "core/waitingdrafts.h"

#include "app/actionicons.h"
#include "app/issuecards.h"
#include "app/printbridge.h"
#include "app/webgate.h"

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include <functional>
#include <memory>
#include <optional>

class QQmlContext;
class QQuickItem;
class QQuickWindow;
class Translator;
class ComposeManager;
class ConversationPane;
class MessageWindows;
class QQmlEngine;
class AiAccountHost;
class ChatGptHost;
class AssistantBridge;
class BoardBridge;
class BoardReplies;
class BulkBridge;
class CalendarBridge;
class ContactsBridge;
class ContactsWindowHost;
class JiraAccountHost;
class JiraWizardHost;
class PreferencesHost;
class RuleEditorHost;
class RulesBridge;
class SignatureBridge;
class SignatureDetailsHost;
class StorageBridge;
class SyncBridge;
class WizardHost;

namespace malachi {
class Connection;
class NotificationSink;
class SoundPlayer;
}

// The Mail screen behind the window: the objects of the core that make it
// (the sidebar's rows, the message list, the reading pane, the actions),
// wired to one another and to the connection as the GTK window wires its
// own (ui/internal/window: window.go New, notify.go, actions.go), and what
// the window needs on top of them that is no rule about mail: one toast,
// one question, the menus as lists a keyboard picker shows, the row the
// keyboard is on.
//
// Nothing of it is drawn here. The window (qml/) binds to this object
// (`mail`) and to the core's (`sidebar`, `mailbox`, `list`, `messages`,
// `actions`, `reader`, `quickReply`, `settings`), and every string it gets
// is plain text.
//
// Writing (stage Q2): the compose windows are the ComposeManager's
// (composemanager.h), which answers every composeRequested of the actions;
// the quick-reply bar follows the message the reading pane shows; and the
// outbox's views follow the daemon (outbox.go refreshOutboxViews, the
// outbox half of status.go applySyncState).
class MailApp : public QObject {
    Q_OBJECT
    // The status line under the window (status.go statusLineFor).
    Q_PROPERTY(QString statusText READ statusText NOTIFY statusChanged)
    Q_PROPERTY(bool statusBusy READ statusBusy NOTIFY statusChanged)
    // The one toast: a short sentence, and the button of an undo toast
    // ("Undo (Ctrl+Z)"), empty for a plain one.
    Q_PROPERTY(QString toastText READ toastText NOTIFY toastChanged)
    Q_PROPERTY(QString toastButton READ toastButton NOTIFY toastChanged)
    // The one question: an action's (Move to Trash?) or a link's (Open this
    // link?). Cancel is the answer of Escape and the default of both.
    Q_PROPERTY(bool questionOpen READ questionOpen NOTIFY questionChanged)
    Q_PROPERTY(QString questionHeading READ questionHeading NOTIFY questionChanged)
    Q_PROPERTY(QString questionBody READ questionBody NOTIFY questionChanged)
    // A link's question: where it leads, encoded (ASCII), and the host of
    // that by itself. Empty for every other question.
    Q_PROPERTY(QString questionAddress READ questionAddress NOTIFY questionChanged)
    Q_PROPERTY(QString questionHost READ questionHost NOTIFY questionChanged)
    Q_PROPERTY(QString questionConfirm READ questionConfirm NOTIFY questionChanged)
    Q_PROPERTY(QString questionCancel READ questionCancel NOTIFY questionChanged)
    // The main window's questions have two answers (qml/Question.qml).
    Q_PROPERTY(QString questionAlt READ noText CONSTANT)
    Q_PROPERTY(QString questionAltKey READ noText CONSTANT)
    // Each of them is a ConfirmDestructive of the GTK client or a dialog
    // whose default answer is Cancel (the link's): Enter cancels it and
    // its yes is a key of its own, keytable "questionConfirm" (Ctrl+Enter).
    Q_PROPERTY(bool questionDestructive READ questionOpen NOTIFY questionChanged)
    // A notice (showNotice): no yes, its one answer Close, the body
    // wrapped at words.
    Q_PROPERTY(bool questionNotice READ questionNotice NOTIFY questionChanged)
    Q_PROPERTY(QString questionConfirmKey READ questionConfirmKey CONSTANT)
    // The banner over a message of the Outbox (outbox::bannerText): its
    // sentence and the label of Retry, "" when there is none.
    Q_PROPERTY(QString outboxBanner READ outboxBanner NOTIFY bannersChanged)
    Q_PROPERTY(QString outboxButton READ outboxButton NOTIFY bannersChanged)
    // The banner over a message of a Drafts folder ("This message is a
    // draft", Edit).
    Q_PROPERTY(bool draftBanner READ draftBanner NOTIFY bannersChanged)
    // The compose windows that are open.
    Q_PROPERTY(int composeCount READ composeCount NOTIFY composeCountChanged)
    // The item of the message list the keyboard is on, -1 for none.
    Q_PROPERTY(int cursor READ cursor NOTIFY cursorChanged)
    // Whether the reading pane is on show; a message is fetched, and counts
    // as read after the delay, only while it is. The window says.
    Q_PROPERTY(bool readerVisible READ readerVisible WRITE setReaderVisible NOTIFY readerVisibleChanged)
    // What the reading pane shows: "none", "message" or "several".
    Q_PROPERTY(QString readerPage READ readerPage NOTIFY readerPageChanged)
    // What the pictures of the shown message's HTML are addressed under
    // (malachi-cid:<account>/<message>/).
    Q_PROPERTY(QString partPrefix READ partPrefix NOTIFY partPrefixChanged)
    // The main window is the active window (the desktop says): new mail
    // in the folder it lists is not notified.
    Q_PROPERTY(bool windowActive READ windowActive WRITE setWindowActive NOTIFY windowActiveChanged)
    // The rows Print takes in Mail (print.go printRows: the selection's
    // count while it allows actions, else 0); printEnabled says whether
    // it acts.
    Q_PROPERTY(int printRows READ printRows NOTIFY actionKeysChanged)

public:
    struct Options {
        // The directory of settings.ini; Settings::configDir() when empty.
        QString configDirectory;
        // Where files are written for opening; when empty, a directory of
        // this process's own under the client's in the runtime directory.
        QString openDirectory;
        // Hands a file or a URL to the desktop; QDesktopServices when null.
        std::function<bool(const QUrl &)> open;
        // Shows a file of an attachment in a quick-look window; Folio's
        // preview (folio preview FILE) when null. False: no quick look,
        // and the file goes to `open` instead (never a program).
        std::function<bool(const QString &path)> preview;
        std::function<QDateTime()> clock;
        // Tests: the editor of a compose window (quoted: its read-only
        // panel), in place of the window's own browser view.
        std::function<malachi::ComposeEditor *(QObject *parent, bool quoted)> composeEditors;
        // Where desktop notifications go (not owned); none are sent when
        // null. main.cpp gives the session bus's (core/notifdbus.h), tests
        // a fake.
        malachi::NotificationSink *notifications = nullptr;
        // Plays the sound of new mail while notifications are off (not
        // owned); main.cpp gives core/soundplayer.h's, tests none.
        malachi::SoundPlayer *sound = nullptr;
        // Opens GNOME Online Accounts; when null, gnome-control-center
        // when it is installed.
        std::function<bool()> onlineAccounts;
        // Tests: the budgets of the account assistant's calls.
        std::optional<malachi::AccountWizard::Timeouts> wizardTimeouts;
        // The question of the first start (actions as text or as icons)
        // may be asked: main.cpp's run, not a test's or a picture's.
        bool askActionDisplay = false;
        // A development build (version "dev"): the question is asked at
        // every start and its answer holds until the client quits, never
        // saved (an owner's decision).
        bool devBuild = false;
        // Tests: the font of the actions' icons (none: "").
        std::optional<QString> actionIconFamily;
        // The malachi-mcp bridge of Preferences → Integrations → MCP
        // (core/mcpsetup.h): its path (when unset, beside this program,
        // else on PATH) and what runs it (null: a QProcess, as GTK runs
        // it). Tests give a runner that runs nothing.
        std::optional<QString> mcpBridge;
        malachi::McpSetup::Runner mcpRunner;
        // The Calendar is the invented sample calendar, never the
        // daemon's (MALACHI_OMARCHY_SAMPLES=1).
        bool calendarSamples = false;
        // The Board is the invented sample board, never the daemon's
        // (MALACHI_OMARCHY_SAMPLES=1).
        bool boardSamples = false;
        // The Contacts window lists the invented address books of
        // MALACHI_CONTACTS_SAMPLES, never the daemon's
        // (MALACHI_OMARCHY_SAMPLES=1).
        bool contactsSamples = false;
        // The Board's triage and Suggest Reply over the user's assistant
        // (Claude Code on this computer, boardbridge.h attachAssistant):
        // main.cpp's run over a live daemon, never a test's, a picture's
        // or the samples'.
        bool boardAssistant = false;
        // The Assistant menu (✦) attached to the malachi-mcp bridge and
        // the desktop's handler of claude-cli links (assistantbridge.h
        // attach): main.cpp's run, never a test's, a picture's or the
        // samples'. Its links go out through `open` above.
        bool assistant = false;
        // Over the samples (boardSamples): the sample assistant, the panel
        // of In App answering inside this process (assistantbridge.h
        // attachSamples). main.cpp's run over the samples alone; a test
        // over samples keeps the Assistant unattached unless it asks.
        bool assistantSamples = false;
        // The print dialog (app/printportal.h); the desktop's Print portal
        // on the session bus when null. Tests give a fake: never the bus.
        std::shared_ptr<PrintPortal> printPortal;
        // The print's PDF step (PrintBridge::PdfMaker); a hidden locked
        // view when null. Tests give a fake: no browser engine.
        PrintBridge::PdfMaker printPdf;
    };

    MailApp(malachi::Connection *connection, Translator *translator, const Options &options, QObject *parent = nullptr);
    ~MailApp() override;

    // The compose window opened last, or null: what a picture taken by
    // `omarchy agent look app` shows once one is open (main.cpp).
    QQuickWindow *composeWindow() const;
    // The message window opened last (nullptr: none).
    QQuickWindow *messageWindow() const;
    // For a picture (OMARCHY_LOOK_KEYS "conversation", "chat", "window"):
    // the first conversation of the list selected in the layout asked for
    // (false: the list is not grouped or loaded yet, ask again), and the
    // message window of the selected message or of the newest member of
    // the conversation shown.
    bool lookConversation(bool chat);
    bool lookMessageWindow();
    ComposeManager *composeManager() const { return m_compose.get(); }
    // The account assistant's and Preferences' windows (stage Q3), and
    // what main.cpp shows of them.
    WizardHost *wizardHost() const { return m_wizard.get(); }
    PreferencesHost *preferencesHost() const { return m_prefs.get(); }
    // The Jira account assistant's and a Jira account's settings' windows
    // (stage Q4b).
    JiraWizardHost *jiraWizardHost() const { return m_jiraWizard.get(); }
    JiraAccountHost *jiraAccountHost() const { return m_jiraAccount.get(); }
    // The dialog of an AI provider account (stage Q4c).
    AiAccountHost *aiAccountHost() const { return m_aiAccount.get(); }
    // The ChatGPT dialog (Assistant part 4c).
    ChatGptHost *chatGptHost() const { return m_chatgpt.get(); }
    malachi::AccountBanners *banners() { return &m_banners; }
    malachi::NewMailNotifier *notifier() const { return m_notifier.get(); }
    // The Calendar (`calendar` in QML).
    CalendarBridge *calendar() const { return m_calendar.get(); }
    // The Board (`board` in QML).
    BoardBridge *board() const { return m_board.get(); }
    // The Assistant menu (`assistant` in QML).
    AssistantBridge *assistant() const { return m_assistant.get(); }
    BoardReplies *boardReplies() const { return m_boardReplies.get(); }
    // Signed mail (`signatures` in QML) and its Signature Details window.
    SignatureBridge *signatures() const { return m_signatures.get(); }
    SignatureDetailsHost *signatureHost() const { return m_signatureWindow.get(); }
    // Bulk mail (`bulkmail` in QML): the strip above a newsletter, a
    // mailing list's or an automated message and its Unsubscribe.
    BulkBridge *bulk() const { return m_bulk.get(); }
    // The mail rules (`rules` in QML) and the rule editor's window.
    RulesBridge *rules() const { return m_rules.get(); }
    RuleEditorHost *ruleHost() const { return m_ruleWindow.get(); }
    // The web storage assistant (`webStorage` in QML).
    StorageBridge *storage() const { return m_storage.get(); }
    // The sync group (`syncGroup` in QML): Preferences → Sync, its
    // sheets and the bar of the main window.
    SyncBridge *syncGroup() const { return m_sync.get(); }
    // The Contacts window (`contacts` in QML) and its window.
    ContactsBridge *contacts() const { return m_contacts.get(); }
    ContactsWindowHost *contactsHost() const { return m_contactsWindow.get(); }
    // Contacts (GTK app.contacts: the main menu's and the header's
    // Contacts button): the window, or the open one raised.
    Q_INVOKABLE void openContacts();
    // An address chip's menu (GTK addresses.go chip, contacts_chips.go)
    // as a picker's rows: Copy Address, New Message, and the contacts
    // item of the address on key's header (Show Contact or Add to
    // Contacts…, contactsbridge.h chipItem) once the lookup answered.
    Q_INVOKABLE QVariantList addressMenu(const QString &key, const QString &address) const;
    // A row of that menu picked for the address of key's header, a
    // message of accountId: "copy", "write" or "contact"; Add to
    // Contacts… opens over owner's window ("main" or "window:<prefix>").
    // The sentence to say on that window ("" none).
    Q_INVOKABLE QString runAddressItem(const QString &id, const QString &accountId, const QString &key,
                                       const QString &name, const QString &address, const QString &owner);
    // Create Rule from Message… of the selected message: the rule editor
    // prefilled from it (GTK rules_menus.go createRuleFromSelection).
    Q_INVOKABLE bool createRuleFromMessage();
    Q_INVOKABLE bool createTaskFromMessage();
    // Print (print.go win.print, Ctrl+P, Print… of the message's menu):
    // in mode "mail" the selection (one message; a conversation row as
    // its folder members, oldest first; several rows each on a new page;
    // at most printing.MaxMessages), in "calendar" the selected event or
    // the day; never on the "board". printEnabled is refreshPrint's
    // answer for the mode and printRows. False when nothing started.
    Q_INVOKABLE bool printEnabled(const QString &mode, int rows) const;
    Q_INVOKABLE bool print(const QString &mode);
    int printRows() const;
    // The printing (printbridge.h).
    PrintBridge *printing() const { return m_print.get(); }

    // Names every object the window binds to in the context.
    void expose(QQmlContext *context);
    // The end of a run: the files written for opening go.
    void shutdown();
    // The application is told to end (a signal, the end of a look): the
    // compose windows go without asking, as the GTK client's go with its
    // application, and then the event loop ends. What was typed since the
    // last save of a draft is not kept.
    void quitNow();

    malachi::Settings *settings() { return &m_settings; }
    ActionStyle *actionStyle() { return &m_actionStyle; }
    malachi::SidebarModel *sidebar() { return &m_sidebar; }
    malachi::Mailbox *mailbox() { return &m_mailbox; }
    malachi::ListController *list() { return &m_list; }
    malachi::MessageListModel *messages() { return &m_messages; }
    malachi::ActionsController *actions() { return &m_actions; }
    malachi::WaitingDrafts *waitingDrafts() { return &m_waiting; }
    malachi::ReaderController *reader() { return m_reader.get(); }
    malachi::QuickReplyBar *quickReply() { return &m_quick; }
    ComposeManager *compose() { return m_compose.get(); }
    ConversationPane *conversation() { return m_conv.get(); }
    MessageWindows *messageWindows() { return m_windows.get(); }
    // The one schedule of the browser views (webgate.h).
    WebGate *webGate() { return &m_webGate; }
    // message_view_fit.go fitsBody: an HTML document px tall fits room.
    Q_INVOKABLE bool fitsBody(int px, int room) const;
    // The issue cards and their Change Status menu (issuecards.h), and the
    // card of the message the reading pane shows.
    IssueCards *issues() { return m_issues.get(); }
    IssueCardView *issueCard() { return m_issueCard.get(); }

    QString statusText() const { return m_statusText; }
    bool statusBusy() const { return m_statusBusy; }
    QString toastText() const { return m_toastText; }
    QString toastButton() const { return m_toastButton; }
    bool questionOpen() const;
    QString questionHeading() const;
    QString questionBody() const;
    QString questionAddress() const;
    QString questionHost() const;
    QString questionConfirm() const;
    QString questionCancel() const;
    QString questionConfirmKey() const;
    bool questionNotice() const { return m_noticeOpen; }
    // A failure in the question's sheet with one answer, Close; a toast of
    // the heading when another question is open.
    void showNotice(const QString &heading, const QString &body);
    QString noText() const { return QString(); }
    QString outboxBanner() const { return m_outboxBanner; }
    QString outboxButton() const { return m_outboxButton; }
    bool draftBanner() const { return m_draftBanner; }
    int composeCount() const;
    int cursor() const { return m_cursor; }
    bool readerVisible() const { return m_readerVisible; }
    void setReaderVisible(bool visible);
    QString readerPage() const { return m_readerPage; }
    QString partPrefix() const;
    bool windowActive() const { return m_windowActive; }
    void setWindowActive(bool active);

    // --- accounts and preferences (stage Q3)
    // "Add Account": the assistant, or the one open raised.
    Q_INVOKABLE void addAccount();
    // "Add Jira Account…": the Jira assistant, or the one open raised.
    Q_INVOKABLE void addJiraAccount();
    // What edits an account (reason < 0: its settings; authRequired,
    // authFailed: the sign-in it needs), by accountwizard::accountEditor.
    void editAccount(const QString &accountId, int reason);
    // Preferences on a page ("general", "messageList", "accounts",
    // "security", "ai"); empty keeps its page.
    Q_INVOKABLE void openPreferences(const QString &page = QString());
    // The accounts and their state (the status line's popover) as picker
    // rows: {id (the account), label, enabled}; a row without an action is
    // listed and cannot be picked.
    Q_INVOKABLE QVariantList accountStateItems() const;
    Q_INVOKABLE void runAccountState(const QString &accountId);
    // The banner's action (Sign In, Edit Account…).
    Q_INVOKABLE void bannerAction();
    // A click on a message's notification: its folder and the message are
    // selected, it is marked read and the window comes forward.
    void showNotifiedMessage(const QString &accountId, const QString &messageId);

    // --- the sidebar
    // A click or Enter on a row: a folder is opened, a heading folds.
    Q_INVOKABLE void activateSidebarRow(int row);
    // Left and Right on the selected folder's row (GTK: the folder rows).
    Q_INVOKABLE void foldCurrentFolder(bool collapsed);
    // The sheet of shortcuts: [{title, keys: [{keys, action}]}], made of
    // the table of keys (keytable.h).
    Q_INVOKABLE QVariantList helpSections() const;
    // The key of a hint beside an action, by the table's id.
    Q_INVOKABLE QString keyOf(const QString &id) const;
    // The menu of a row as the picker shows it: {id, label, enabled,
    // section} with `section` set on the first item of a group after the
    // first. Only what this build does is listed.
    Q_INVOKABLE QVariantList sidebarMenu(int row) const;
    Q_INVOKABLE QString sidebarMenuTitle(int row) const;
    Q_INVOKABLE void runSidebarItem(int row, const QString &id);

    // --- the message list
    Q_INVOKABLE void activateRow(int index);        // a click
    Q_INVOKABLE void toggleRow(int index);          // Ctrl+click
    Q_INVOKABLE void extendTo(int index);           // Shift+click
    // A click on a row's star: that row's messages lose the star, the
    // selection stays as it is.
    Q_INVOKABLE void unstarRow(int index);
    Q_INVOKABLE void moveCursor(int delta);         // j / k
    Q_INVOKABLE void extendCursor(int delta);       // Shift+Down / Shift+Up
    Q_INVOKABLE void toggleCursor();                // x
    // Right and Left: a conversation unfolds and folds; Left on a member
    // goes to its conversation's row.
    Q_INVOKABLE void expandCursor();
    Q_INVOKABLE void collapseCursor();
    // The next filter: all, unread, flagged.
    Q_INVOKABLE void cycleFilter();
    Q_INVOKABLE void cycleSearchScope();
    Q_INVOKABLE void toggleGrouping();
    // Enter in the search field, and leaving the search.
    Q_INVOKABLE void closeSearch();

    // --- menus of the selection
    Q_INVOKABLE QVariantList messageMenu() const;
    // Runs an item of messageMenu; "moveTo" is the window's (it opens the
    // folder picker) and does nothing here.
    Q_INVOKABLE void runMessageItem(const QString &id);
    Q_INVOKABLE QVariantList moveTargets() const;
    // The attachments as picker rows: {id (the index), label, enabled}.
    Q_INVOKABLE QVariantList attachmentItems() const;
    // The ✦ menu on the selection (assistantbridge.h menu): the message
    // actions for its rows (none of the Outbox), Summarize Unread in This
    // Folder for the folder in the sidebar; and a row of it picked, with
    // the messages the rows stand for (newest first) or the folder.
    Q_INVOKABLE QVariantMap assistantMenu() const;
    Q_INVOKABLE void runAssistant(const QString &item);
    // An attachment's "Ask the Assistant…" (assistant.go askAboutAttachment)
    // on the reader's part: with In App the panel waits for the user's
    // words about it, else it is written and handed to Claude Code in a
    // terminal. canAskAssistant: whether that can run now for the part.
    Q_INVOKABLE void askAssistantAttachment(const QString &handle);
    Q_INVOKABLE bool canAskAssistant(const QString &handle) const;
    // An attached message of the reader's (a tile of the reading pane, a
    // chip of a conversation card; its click, View in its menu, o): in a
    // window of its own (embedded.go openEmbeddedWindow,
    // MessageWindows::viewAttached); a failure is a toast here.
    Q_INVOKABLE void viewAttachedMessage(const QString &handle);

    // The key row under a message: [{keys, label}] of what works on the
    // selection right now, in the order of the GTK toolbar.
    Q_INVOKABLE QVariantList actionKeys() const;

    // --- writing
    // Enter or a double click on the selection: a message of a Drafts
    // folder opens in the compose window (true). Anything else is the
    // window's to go on with (false): no message has a window of its own
    // in this build.
    Q_INVOKABLE bool openSelection(bool open = true);
    // The word of an Outbox row for the state the daemon sent ("queued",
    // "sending", "failed"); "" for any other.
    Q_INVOKABLE QString outboxRowText(const QString &state) const;
    // The modes of the quick-reply bar as picker rows, and Forward… after
    // them while the message can be forwarded (id "forward").
    Q_INVOKABLE QVariantList quickModeItems() const;
    // The main window is asked to close: every compose window is asked
    // first, and one that asks back keeps the application.
    Q_INVOKABLE bool requestClose();
    // How long closing waits for a quick reply on its way (milliseconds).
    void setCloseWait(int ms) { m_closeWaitMs = ms; }
    Q_INVOKABLE void altQuestion() {}
    // outbox.go refreshOutboxViews: the outbox of the account changed, so
    // its list (when on show) and the message on show (when of it) are
    // read again.
    void refreshOutboxViews(const QString &accountId);

    // --- an issue of a Jira account (issue_card.go)
    // Change Status: the menu of the issue on show, the conversation's or
    // the single message's (window.go change-status). False, and no menu,
    // when what is shown has no issue whose status can change here.
    Q_INVOKABLE bool openTransitions();
    // A click on the key of an issue card ("message": the reading pane's,
    // "conversation": the conversation's): the issue on its site, asked
    // first as every link is.
    Q_INVOKABLE void openIssue(const QString &where);

    // --- the toast and the question
    Q_INVOKABLE void toastAction();
    Q_INVOKABLE void dismissToast();
    Q_INVOKABLE void confirmQuestion();
    Q_INVOKABLE void cancelQuestion();
    Q_INVOKABLE void showToast(const QString &text);

    // The typing gate (typing_gate.go focusTakesTyping): whether a letter
    // typed with the keyboard on `item` is text input, so that the
    // single-key shortcuts must stay out of its way. An editable text
    // field; a read-only one (a message's body) is not.
    Q_INVOKABLE bool takesTyping(QQuickItem *item) const;
    static bool takesTypingObject(const QObject *item);
    // The title of a sidebar row's folder as the list's heading shows it.
    Q_INVOKABLE QString folderTitle(const QString &accountId, const QString &folderId) const;
    // Where Save As starts: the folder of the last save, or the user's
    // downloads; and the report of where a save went.
    Q_INVOKABLE QUrl saveFolder() const;
    // The file Save As proposes for an attachment, and the saves
    // themselves, from what the dialog answered.
    // An attachment is named by a handle of the reader: it stands for one
    // part of one message, and for nothing once another message is on show.
    Q_INVOKABLE QString attachmentHandle(int index) const;
    Q_INVOKABLE QString saveAllHandle() const;
    Q_INVOKABLE QUrl saveFile(const QString &handle) const;
    // A handle of a picture shown inline (ReaderController::imageHandle).
    Q_INVOKABLE QString imageHandle(const QString &cidUrl) const;
    // A right click on such a picture in this window: imageMenuShown,
    // for the window's menu.
    Q_INVOKABLE void showImageMenu(const QString &cidUrl) { emit imageMenuShown(cidUrl); }
    Q_INVOKABLE void saveAttachmentTo(const QString &handle, const QUrl &file);
    Q_INVOKABLE void saveAllTo(const QString &handle, const QUrl &folder);

signals:
    void imageMenuShown(const QString &cidUrl);
    void statusChanged();
    void toastChanged();
    void questionChanged();
    void cursorChanged();
    void readerVisibleChanged();
    void readerPageChanged();
    void partPrefixChanged();
    void actionKeysChanged();
    void bannersChanged();
    void composeCountChanged();
    // The main window may close now: what closing waited for is over.
    void closeWanted();
    void windowActiveChanged();
    // The main window is to come forward (a click on a notification).
    void presentWanted();
    // Show Mail of the Contacts window (GTK showMailSearch): the window
    // turns to Mail with the search of query over every account, already
    // set on the list (Main.qml puts it in the field).
    void mailSearchWanted(const QString &query);
    // The status bar's hint of drafts an assistant left showed a Drafts
    // folder: the window turns to Mail with the list.
    void draftsFolderShown();

private:
    // The Assistant's panel (gobridge/assistant_panel.go): the list's
    // selection as its context (assistant_panel.go selectionContext), sent
    // whenever it changes; the members of a folded conversation asked for
    // (resolve); the messages rows stand for, newest first.
    QVariantMap assistantContext() const;
    void followAssistantSelection();
    void resolveAssistantContext(int token, const QString &account, const QStringList &ids);
    QStringList newestFirst(const QList<malachi::ListRow> &rows, const QStringList &ids) const;
    // The roles of the messages' folders (api.FolderRole) for a print.
    QStringList printRoles(const QList<malachi::MessageSummary> &messages) const;
    // The context last sent (followAssistantSelection).
    QVariantMap m_assistantContext;

    class Pictures;

    // The Contacts window's wiring (constructor) and its Show Mail.
    void wireContacts(malachi::Connection *connection, Translator *translator);
    void showMailSearch(const QString &query);
    // The Contacts window goes with the main window.
    void closeContacts();

    void retranslate();
    void updateStatus();
    void syncList();
    void showDraftsFolder(const QString &accountId);
    void sidebarMoved();
    void selectionMoved();
    void feedConversationReply();
    void setCursor(int index);
    int cursorIndex() const;
    int stepFrom(int from, int delta) const;
    void setToast(const QString &text, const QString &button, int entry, int seconds);
    void askLink(const QString &uri, const QString &heading, const QString &body, const QString &cancel,
                 const QString &open);
    // The message's folder and the message selected in the list (a
    // notification's click, the Calendar's Show Invitation in Mail);
    // markSeen marks it read at once.
    void revealMessage(const QString &accountId, const QString &messageId, bool markSeen);
    void updateBanners();
    void outboxWatch();
    void refetchMessage(const QString &id);
    bool open(const QUrl &url);
    bool preview(const QString &path);
    QString sidebarTitle(const malachi::FolderEntry &entry) const;

    malachi::Connection *m_connection;
    Translator *m_translator;
    Options m_options;
    malachi::Catalog m_catalog;

    malachi::Settings m_settings;
    ActionStyle m_actionStyle{&m_settings, m_options.askActionDisplay,
                              m_options.actionIconFamily ? *m_options.actionIconFamily : actionicons::systemFamily(),
                              m_options.devBuild};
    malachi::SidebarModel m_sidebar;
    malachi::Mailbox m_mailbox;
    malachi::ListController m_list;
    malachi::MessageListModel m_messages;
    malachi::ActionsController m_actions;
    // The status bar's hint of drafts an assistant left (waitingdrafts.h).
    malachi::WaitingDrafts m_waiting;
    // Before the reader: it outlives what the reader still writes.
    std::unique_ptr<malachi::reading::OpenRun> m_openRun;
    std::unique_ptr<malachi::ReaderController> m_reader;
    std::unique_ptr<Pictures> m_pictures;
    malachi::QuickReplyBar m_quick;
    std::unique_ptr<ComposeManager> m_compose;
    // Before the views' owners: they ask it until they go.
    WebGate m_webGate;
    QPointer<QQmlEngine> m_engine;
    std::unique_ptr<IssueCards> m_issues;
    std::unique_ptr<IssueCardView> m_issueCard;
    std::unique_ptr<ConversationPane> m_conv;
    std::unique_ptr<MessageWindows> m_windows;
    malachi::AccountBanners m_banners;
    std::unique_ptr<malachi::NewMailNotifier> m_notifier;
    std::unique_ptr<WizardHost> m_wizard;
    std::unique_ptr<PreferencesHost> m_prefs;
    std::unique_ptr<JiraWizardHost> m_jiraWizard;
    std::unique_ptr<JiraAccountHost> m_jiraAccount;
    std::unique_ptr<AiAccountHost> m_aiAccount;
    // After the settings, which it writes until it goes.
    std::unique_ptr<CalendarBridge> m_calendar;
    // After the settings too; it shares the Go archive's host with the
    // Calendar (gohost.h).
    std::unique_ptr<BoardBridge> m_board;
    // The suggested reply's inline editor of the board's detail
    // (boardreplies.h); after the board, whose events it takes.
    std::unique_ptr<BoardReplies> m_boardReplies;
    // The Assistant menu; it shares the Go archive's host too.
    std::unique_ptr<AssistantBridge> m_assistant;
    // The ChatGPT dialog (part 4c); after the Assistant, whose `chatgpt`
    // its window shows, so it goes first.
    std::unique_ptr<ChatGptHost> m_chatgpt;
    // Signed mail; it shares the Go archive's host too. Its details'
    // window after it, so it goes first.
    std::unique_ptr<SignatureBridge> m_signatures;
    std::unique_ptr<SignatureDetailsHost> m_signatureWindow;
    // Bulk mail; it shares the Go archive's host too.
    std::unique_ptr<BulkBridge> m_bulk;
    // The mail rules; they share the Go archive's host too. The editor's
    // window after them, so it goes first.
    std::unique_ptr<RulesBridge> m_rules;
    std::unique_ptr<RuleEditorHost> m_ruleWindow;
    // The web storage assistant; it shares the Go archive's host too.
    std::unique_ptr<StorageBridge> m_storage;
    // The sync group; it shares the Go archive's host too.
    std::unique_ptr<SyncBridge> m_sync;
    // The Contacts window; it shares the Go archive's host too. Its
    // window after it, so it goes first.
    std::unique_ptr<ContactsBridge> m_contacts;
    std::unique_ptr<ContactsWindowHost> m_contactsWindow;
    // The printing; it shares the Go archive's host too.
    std::unique_ptr<PrintBridge> m_print;
    bool m_windowActive = false;
    void wireAccounts();
    void wireJira(malachi::RpcClient *client);
    const malachi::Account *accountById(const QString &id) const;

    QString m_outboxBanner, m_outboxButton;
    bool m_draftBanner = false;
    // The outbox counts of each account's last sync state (applySyncState).
    QHash<QString, QPair<int, int>> m_outboxSeen;

    QString m_statusText;
    bool m_statusBusy = false;

    QString m_toastText;
    QString m_toastButton;
    bool m_quitting = false;
    // Closing waits for the quick replies on their way, once and no longer
    // than this.
    int m_closeWaitMs = 10000;
    bool m_closeWaiting = false;
    bool m_closeWaited = false;
    void endCloseWait();
    int m_toastEntry = -1;
    QTimer m_toastTimer;

    // A link's question, while one is open.
    bool m_linkOpen = false;
    // The notice of showNotice, while one is open.
    bool m_noticeOpen = false;
    QString m_noticeHeading, m_noticeBody;
    bool m_linkConfirmed = false;
    QString m_linkUri, m_linkHost, m_linkHeading, m_linkBody, m_linkCancel, m_linkConfirm;

    malachi::ListKey m_cursorKey;
    int m_cursor = -1;
    bool m_readerVisible = true;
    QString m_readerPage = QStringLiteral("none");
    bool m_closed = false;
    QString m_saveFolder;
};
