// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The Preferences window as rows, for a keyboard-first view with no logic
// of its own. The pages, groups, titles and choices are those of
// ui/data/ui/preferences.blp and ui/internal/window/preferences.go (General
// → Startup, Board, Reading, Deleting, Notifications, Mail; Appearance → Message
// List, Conversations; Accounts; Contacts; AI) for what this client
// honours, regrouped on these pages:
//
//   general      Board (preferences_board.go: Show the Board, Board View,
//                Open at Launch, Keep cases for; the daemon's rows are the
//                board bridge's `prefs`, setBoardPrefs(), and go back as
//                boardAction()), Reading, Deleting, Notifications,
//                Appearance (this client's own: actions as text or as
//                icons), Mail (the daemon's set and Disk Space Used)
//   messageList  the unified inbox and Group by Conversation
//   accounts     the mail accounts (AccountsPage) and Add Account
//   integrations GTK's Integrations page (integrations_page.go): the
//                other accounts under Connected Services, the MCP group
//                of the Claude apps' dialog (claude_integration.blp) with
//                one Register with Claude switch per app (McpSetup), and
//                Available Services with Add… (Jira, CalDAV, the AI
//                providers)
//   sync         Sync (ui/internal/syncctl): the sync group's state
//                (syncbridge.h) by its phase, given by setSyncPage(); what
//                its rows ask goes back as syncAction() (the sheets that
//                open are SyncSheet.qml's), Open Integrations is the page
//                before
//   rules        GTK's Rules page (preferences_rules.go), after
//                Integrations as there: Add Rule…, then the rules in the
//                order they run (kind "rule": a switch, its name, its
//                conditions, actions, account and use under it, why the
//                daemon turned it off, whether it sends mail), or the
//                empty state; all of it the rules bridge's `page`
//                (rulesbridge.h), given by setRulesPage(); what the rows
//                ask goes back as rulesAction() (pageEnter as the page
//                shows first, pageLeave as the window closes, toggle,
//                move, remove, edit, add)
//   calendar     GTK's Calendar page (preferences_calendar.go): the rows
//                the calendar bridge publishes (calendarbridge.h, `prefs`),
//                given by setCalendarPage(); every change of one goes back
//                as calendarAction(), as do Add… of CalDAV on Integrations
//                ("caldavOpen") and the page's prefsEnter / prefsLeave;
//                Add… of Web Storage is storageAction("open")
//   contacts     GTK's Contacts page (preferences_contacts.go), after
//                Calendar as there: a group per account with the
//                contacts (its name and kind capsule; Sync Contacts, the
//                consent row with Allow… or the Online Accounts advice,
//                the books' switches; a CardDAV server's note as the
//                group's description), or the empty state, all of it the
//                Contacts bridge's `prefsPage` (contactsbridge.h), given
//                by setContactsPage(); what the rows ask goes back as
//                contactsAction() (prefsEnter as the page shows first,
//                prefsLeave as the window closes, prefsSync, prefsVisible,
//                prefsAllow); then Recipient Suggestions
//                (contacts-suggest-scope, Settings)
//   security     Load Remote Images and the known senders behind "From
//                Known Senders" (no other client lists them), then GTK's
//                OpenPGP Keys (preferences_security.go): Import Key…, the
//                stored keys or the line in their place, as signed mail's
//                `keys` (signaturebridge.h) gives them, setSecurityKeys();
//                what they ask goes back as securityAction() (keysEnter
//                as the page shows first, keysLeave as the window closes,
//                keyAction)
//   ai           GTK's AI page, last as there (preferences.blp ai_page):
//                About You and Suggested by the Assistant
//                (preferences_profile.go), and Board, the board's triage
//                (preferences.go bindBoardTriage: its consent, Model,
//                Triage These Accounts, automatic triage with its interval
//                and daily cap, Status, the tokens of the last 24 hours);
//                all of it the board bridge's `prefs` (board_profile.go,
//                board_prefs.go); between them the Assistant group
//                (preferences.go assistantGroupFor, bindAssistant: Assistant
//                Uses, Show the Assistant Menu, Open In, Model; or Set Up
//                the Assistant… while nothing is set up), the Assistant
//                menu's `prefs` (assistantbridge.h, assistant_prefs.go),
//                given by setAssistantPrefs() and going back as
//                assistantAction(); Integrations shows its `chatgpt` too
//                (ChatGPT's row or entry), so that page enters it as well
//
// A row is {rowId, group, title, subtitle, kind, value, …}; kind is
// "toggle" (value bool), "choice" (value: the position in `options`),
// "number" (value int in minimum..maximum), "info" (value: text),
// "action" (activate() does it) or "account" (value: enabled; the window
// asks `accounts` for the rest); the AI page adds "text" (value: the
// text, with its placeholder, counter and limit; the window edits it in
// a field of its own and hands every change to typeText(), and leaving
// the field to leaveText()) and "proposal" (a note an assistant proposed:
// activate() saves it, editProposal() saves the user's edit,
// dismissProposal() drops it; `labels` holds the texts of its buttons and
// of its Edit… question). `buttons` names the buttons a row of the
// Integrations page has in the mouse's look ("add", "edit", "remove";
// "button": a button with the row's actionLabel). The Calendar page adds
// "calendar" (value: on; color, note) and "days" (days: [{key, title, on,
// enabled}], toggleDay()). setValue(), step() and activate() route a
// change to Settings or to DaemonPreferences, which shows it at once and
// reverts it when the daemon refuses; the rows follow both.
#pragma once

#include "core/accountspage.h"
#include "core/daemonprefs.h"
#include "core/mcpsetup.h"

#include <QAbstractListModel>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

namespace malachi {

class Catalog;
class Settings;

namespace prefrow {
// The rows' ids.
// General → Board (preferences_board.go): Board View and Open at Launch.
inline constexpr char BoardDefaultStyle[] = "board-default-style";
inline constexpr char BoardStartMode[] = "board-start-mode";
// General → Board, the daemon's (the board bridge's `prefs`,
// board_prefs.go): Show the Board and Keep cases for (BoardWindowPrefix +
// a state's nick); AI → Board: the triage (its consent, automatic triage,
// its interval and daily cap, its status).
inline constexpr char BoardShow[] = "board-show";
inline constexpr char BoardTriageConsent[] = "board-triage-switch";
inline constexpr char BoardAutoTriage[] = "board-triage-auto";
inline constexpr char BoardTriageInterval[] = "board-triage-interval";
inline constexpr char BoardTriageDaily[] = "board-triage-daily";
inline constexpr char BoardTriageStatus[] = "board-triage-status";
inline constexpr char BoardWindowPrefix[] = "board-window-";
// AI → Board (preferences.go bindBoardTriage) adds Model, Triage These
// Accounts (its line, then a switch per account:
// BoardTriageAccountPrefix + the account's id) and the tokens of the last
// 24 hours.
inline constexpr char BoardTriageModel[] = "board-triage-model";
inline constexpr char BoardTriageAccounts[] = "board-triage-accounts";
inline constexpr char BoardTriageAccountPrefix[] = "board-triage-account:";
inline constexpr char BoardTriageUsage[] = "board-triage-usage";
// AI → Assistant (preferences.go assistantGroupFor): Assistant Uses, Show
// the Assistant Menu, Open In, Model (In App's alone) and Set Up the
// Assistant… (Integrations), the Assistant menu's `prefs`.
inline constexpr char AssistantSource[] = "assistant-source";
inline constexpr char AssistantMenu[] = "assistant-menu";
inline constexpr char AssistantTarget[] = "assistant-target";
inline constexpr char AssistantModel[] = "assistant-model";
inline constexpr char AssistantSetUp[] = "assistant-setup";
// AI → About You (preferences_profile.go, the board bridge's
// `prefs.about`): I Write As, the user's text, a note per mail and Jira
// account (AboutNotePrefix + the account's id), Send the Profile to Apps
// over MCP; Suggested by the Assistant (ProposalPrefix + the proposal's
// id).
inline constexpr char AboutGender[] = "ai-gender";
inline constexpr char AboutText[] = "ai-text";
inline constexpr char AboutNotePrefix[] = "ai-note:";
inline constexpr char AboutShare[] = "ai-share";
inline constexpr char ProposalPrefix[] = "ai-proposal:";
inline constexpr char MarkReadDelay[] = "mark-read-delay";
inline constexpr char ConfirmDelete[] = "confirm-delete";
inline constexpr char DesktopNotifications[] = "desktop-notifications";
inline constexpr char NotificationSound[] = "notification-sound";
inline constexpr char SuggestScope[] = "contacts-suggest-scope";
// Omarchy-only: actions as text or as icons (Settings::KeyActionDisplay).
inline constexpr char ActionDisplay[] = "action-display";
// Omarchy-only: every message in the system font (Settings::KeyUniformMessageFont).
inline constexpr char UniformMessageFont[] = "uniform-message-font";
inline constexpr char CheckInterval[] = "check-interval";
inline constexpr char OfflineDays[] = "offline-days";
inline constexpr char AttachmentDays[] = "attachment-days";
inline constexpr char NeverStoreAttachments[] = "never-store-attachments";
inline constexpr char CompressStore[] = "compress-store";
inline constexpr char DiskSpace[] = "disk-space";
inline constexpr char MailError[] = "mail-error";
inline constexpr char UnifiedInbox[] = "unified-inbox";
inline constexpr char GroupByConversation[] = "group-by-conversation";
inline constexpr char ChatHtml[] = "conversation-chat-html";
inline constexpr char ChatTruncateMine[] = "conversation-chat-truncate-mine";
inline constexpr char ChatTruncateOthers[] = "conversation-chat-truncate-others";
inline constexpr char AddAccount[] = "add-account";
// Security → OpenPGP Keys (preferences_security.go): Import Key… (the
// window's import sheet), the line in place of the keys, and a key's row
// (KeyPrefix + its fingerprint).
inline constexpr char KeyImport[] = "pgp-import";
inline constexpr char KeyStatus[] = "pgp-status";
inline constexpr char KeyPrefix[] = "pgp-key:";
// Integrations: Available Services → Jira (the Jira assistant), and
// "add-ai:<provider>" (the AI provider's dialog).
inline constexpr char AddJiraAccount[] = "add-jira-account";
// Integrations: Available Services → CalDAV Calendar (the calendar's
// Add CalDAV Calendar sheet).
inline constexpr char AddCalDAVAccount[] = "add-caldav-account";
// Integrations: Available Services → Web Storage (the storage bridge's
// assistant, storagebridge.h).
inline constexpr char AddStorageAccount[] = "add-storage-account";
inline constexpr char AddAiPrefix[] = "add-ai:";
inline constexpr char NoIntegrations[] = "no-integrations";
// ChatGPT (Codex) on Integrations (integrations_page.go's local row and
// catalogue entry, the Assistant's prefs' `chatgpt`): connected, its row
// of Connected Services (Settings); else its entry of Available Services
// (Add…). Both open the dialog (the Assistant's chatgptOpen).
inline constexpr char ChatGPT[] = "chatgpt";
inline constexpr char AddChatGPT[] = "add-chatgpt";
// Integrations → MCP: "mcp:<client>" (claude-desktop, claude-code), and
// why the bridge cannot be asked.
inline constexpr char McpPrefix[] = "mcp:";
inline constexpr char McpError[] = "mcp-error";
inline constexpr char NoAccounts[] = "no-accounts";
inline constexpr char AccountsError[] = "accounts-error";
inline constexpr char RemoteImages[] = "remote-images";
inline constexpr char NoSenders[] = "no-known-senders";
inline constexpr char SendersError[] = "known-senders-error";
// The Calendar page: "cal:<accountId>:<row>" ("cal::weekStart" for
// Display), a calendar's "cal:<accountId>:calendar:<key>".
inline constexpr char CalendarPrefix[] = "cal:";
// "account:<id>" and "known-sender:<address>".
inline constexpr char AccountPrefix[] = "account:";
// Rules (preferences_rules.go): Add Rule…, the empty state, and a rule's
// row (RulePrefix + its id).
inline constexpr char RuleAdd[] = "rule-add";
inline constexpr char RuleEmpty[] = "rule-empty";
inline constexpr char RulePrefix[] = "rule:";
// Contacts (preferences_contacts.go): an account's Sync Contacts and its
// consent row (prefix + the account's id), a book's switch (prefix + the
// book's id), the empty state.
inline constexpr char ContactsSyncPrefix[] = "contacts-sync:";
inline constexpr char ContactsConsentPrefix[] = "contacts-consent:";
inline constexpr char ContactsBookPrefix[] = "contacts-book:";
inline constexpr char ContactsEmpty[] = "contacts-empty";
inline constexpr char SenderPrefix[] = "known-sender:";
// Sync (ui/internal/syncctl): the page's lines and buttons, and a
// computer of the group (prefix + its id).
inline constexpr char SyncProgress[] = "sync-progress";
inline constexpr char SyncError[] = "sync-error";
inline constexpr char SyncEnded[] = "sync-ended";
inline constexpr char SyncNoStorage[] = "sync-no-storage";
inline constexpr char SyncOpenIntegrations[] = "sync-open-integrations";
inline constexpr char SyncStorage[] = "sync-storage";
inline constexpr char SyncSetUp[] = "sync-set-up";
inline constexpr char SyncStatus[] = "sync-status";
inline constexpr char SyncUnlock[] = "sync-unlock";
inline constexpr char SyncDeviceName[] = "sync-device-name";
inline constexpr char SyncNow[] = "sync-now";
inline constexpr char SyncChangePassword[] = "sync-change-password";
inline constexpr char SyncLock[] = "sync-lock";
inline constexpr char SyncLeave[] = "sync-leave";
inline constexpr char SyncConflicts[] = "sync-conflicts";
inline constexpr char SyncDevicePrefix[] = "sync-device:";
inline constexpr char SyncWaiting[] = "sync-waiting";
inline constexpr char SyncKeyNote[] = "sync-key-note";
inline constexpr char SyncShared[] = "sync-shared";
// What this computer shares in its group: the board, the settings and
// the tasks (switches while in a group with a daemon that knows them;
// the tasks' with one that shares them), and the notes about the
// settings and the tasks.
inline constexpr char SyncScopeBoard[] = "sync-scope-board";
inline constexpr char SyncScopeSettings[] = "sync-scope-settings";
inline constexpr char SyncScopeTasks[] = "sync-scope-tasks";
inline constexpr char SyncSharedSettings[] = "sync-shared-settings";
inline constexpr char SyncSharedTasks[] = "sync-shared-tasks";
} // namespace prefrow

class PreferencesModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QStringList pages READ pages NOTIFY pagesChanged)
    Q_PROPERTY(QStringList pageIds READ pageIds CONSTANT)
    Q_PROPERTY(int currentPage READ currentPage WRITE setCurrentPage NOTIFY currentPageChanged)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(int count READ count NOTIFY rowsChanged)
    Q_PROPERTY(malachi::AccountsPage *accounts READ accounts CONSTANT)
    Q_PROPERTY(malachi::DaemonPreferences *daemon READ daemon CONSTANT)

public:
    enum Role {
        RowIdRole = Qt::UserRole + 1,
        GroupRole,            // the group's title; rows of a group follow each other
        GroupDescriptionRole, // under the group's title, may be empty
        TitleRole,
        SubtitleRole,
        KindRole,      // toggle, choice, number, info, action, account
        ValueRole,     // see the file's comment
        OptionsRole,   // the labels of a choice
        MinimumRole,   // of a number
        MaximumRole,
        EnabledRole,   // false: shown dimmed, nothing changes it
        StatusRole,    // an account's status text
        BadgeRole,     // an account's capsule
        ActionLabelRole, // the button of an action row
        AccountIdRole, // of an account row
        SignInRole,    // an account waits for the browser sign-in
        CanMoveUpRole,
        CanMoveDownRole,
        ButtonsRole,   // the row's buttons in the mouse's look
        ColorRole,     // a calendar's "#rrggbb"
        NoteRole,      // a calendar's note after its name
        DaysRole,      // the working days' toggles
        DestructiveRole, // an action in the colour of danger (Remove Account)
        DimRole,       // an info row in the empty state's look
        GroupBadgeRole, // the capsule after the group's title (an account's kind)
        PlaceholderRole, // a text row's text while it is empty
        CounterRole,   // a text row's characters of its limit ("12 / 2000")
        LimitRole,     // the most characters a text row or a proposal's edit takes
        LabelsRole,    // a proposal's texts: save, edit, dismiss, heading, cancel
        PillsRole,     // a key's pills: [{text, tone: good|dim|bad}]
        MonoRole,      // the subtitle in a monospace face (a key's fingerprint)
        RemoveLabelRole, // the label of a row's Remove (Del): Remove Key…
        OutgoingRole,  // a rule that sends mail (forward, reply)
        UnavailableRole, // a choice's entries that cannot be chosen, a line
                         // each: "name — why" (Assistant Uses: GTK's
                         // tooltip of an insensitive entry); "" none
        OffersSwitchRole, // an account row with its Enabled switch (false:
                          // CalDAV and a web storage, integrations.Row)
        ServiceRole,   // a row of Accounts and Integrations (PreferenceBody.qml)
        LineRole,      // its line under the title: the service in words
        GlyphRole,     // the icon of its kind (actionicons)
        AttentionRole, // its status waits for the user
    };
    Q_ENUM(Role)

    // Everything outlives this. Without `mcp` the Integrations page has
    // no MCP group.
    PreferencesModel(Settings *settings, DaemonPreferences *daemon, AccountsPage *accounts,
                     const Catalog *catalog, McpSetup *mcp = nullptr, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QStringList pages() const;
    QStringList pageIds() const;
    int currentPage() const { return m_page; }
    void setCurrentPage(int page);
    // The window is shown: the disk space is polled while the General
    // page is, the known senders load when Security is, the bridge is
    // asked when Integrations is.
    bool active() const { return m_active; }
    void setActive(bool on);
    int count() const { return int(m_rows.size()); }
    AccountsPage *accounts() const { return m_accounts; }
    DaemonPreferences *daemon() const { return m_daemon; }

    // The row of an id on the current page; -1 when it is not shown.
    Q_INVOKABLE int indexOf(const QString &rowId) const;
    // The id of the row at a position of the current page; empty out of
    // range.
    Q_INVOKABLE QString rowIdAt(int row) const;
    // Every role of a shown row by its name (roleNames); empty when it is
    // not shown.
    Q_INVOKABLE QVariantMap rowData(const QString &rowId) const;
    // The value of a shown row; invalid when it is not shown.
    Q_INVOKABLE QVariant value(const QString &rowId) const;
    // Sets a toggle (bool), a choice (position) or a number (clamped);
    // false for a row not shown, disabled, of another kind or a value of
    // the wrong type.
    Q_INVOKABLE bool setValue(const QString &rowId, const QVariant &value);
    // ←/→: a choice moves by delta (stops at the ends), a number by delta
    // (clamped), a toggle is set on (delta > 0) or off; false when nothing
    // changed.
    Q_INVOKABLE bool step(const QString &rowId, int delta);
    // Space/Enter: a toggle flips, an action does its thing (Add Account,
    // remove a known sender), an account asks for its editor, an OpenPGP
    // key its first action (Confirm Key… or Remove Confirmation). Import
    // Key… is the window's (its sheet).
    Q_INVOKABLE bool activate(const QString &rowId);
    // Space on a day of the Calendar page's working days: that day
    // switched (the bridge keeps the last one on); false when the row is
    // no days row, disabled, or the day is out of range or disabled.
    Q_INVOKABLE bool toggleDay(const QString &rowId, int index);
    // The capsule after a group's title on the current page ("" none),
    // and the line under it.
    Q_INVOKABLE QString groupBadge(const QString &group) const;
    Q_INVOKABLE QString groupDescription(const QString &group) const;
    // A text row of the AI page: what its field holds now, on every
    // change (saved after a second of quiet), and the field left (saved
    // now); false for a row that is no text row or is disabled.
    Q_INVOKABLE bool typeText(const QString &rowId, const QString &text);
    Q_INVOKABLE bool leaveText(const QString &rowId);
    // A proposal of the AI page: saved with the user's text (Edit…), or
    // dismissed.
    Q_INVOKABLE bool editProposal(const QString &rowId, const QString &text);
    Q_INVOKABLE bool dismissProposal(const QString &rowId);
    // Delete on an OpenPGP key: Remove Key… (signed mail asks first);
    // false for a row that is no key.
    Q_INVOKABLE bool removeKey(const QString &rowId);
    // A rule's Remove Rule (Del; the bridge asks first) and its place
    // (Ctrl+Up/Down, Alt+Up/Down); false for a row that is no rule or
    // cannot move that way.
    Q_INVOKABLE bool removeRule(const QString &rowId);
    Q_INVOKABLE bool moveRule(const QString &rowId, int delta);
    // ChatGPT's row on Integrations (integrations.LocalRowFor): the
    // question its Remove asks first ({heading, body, confirm}; empty
    // while the row is not shown or has no Remove), and its Disconnect
    // once that is answered (the Assistant's chatgptDisconnect {prefs};
    // false without the Remove).
    QVariantMap chatGPTRemoveQuestion() const;
    bool disconnectChatGPT();

    // The Calendar page: the bridge's `prefs` (calendarbridge.h). Its
    // rows follow at once when the page is shown.
    void setCalendarPage(const QVariantMap &page);
    // General → Board's rows of the daemon and the AI page: the board
    // bridge's `prefs` (boardbridge.h); none while it is empty or not
    // shown.
    void setBoardPrefs(const QVariantMap &prefs);
    // AI → Assistant: the Assistant menu's `prefs` (assistantbridge.h);
    // none while it is empty or not shown.
    void setAssistantPrefs(const QVariantMap &prefs);
    // Security → OpenPGP Keys: signed mail's `keys` (signaturebridge.h);
    // none while it is empty or not shown.
    void setSecurityKeys(const QVariantMap &keys);
    // Rules: the rules bridge's `page` (rulesbridge.h); its rows follow
    // at once when the page is shown.
    void setRulesPage(const QVariantMap &page);
    // Contacts: the Contacts bridge's `prefsPage` (contactsbridge.h); its
    // rows follow at once when the page is shown.
    void setContactsPage(const QVariantMap &page);
    // Sync: the sync group's `state` (syncbridge.h); its rows follow at
    // once when the page is shown.
    void setSyncPage(const QVariantMap &state);

signals:
    void currentPageChanged();
    void activeChanged();
    void rowsChanged();
    void pagesChanged();
    // What the Calendar page asks of the calendar bridge: an action of
    // calendarbridge.h (prefsEnter, prefsLeave, prefsSet, prefsActivate,
    // caldavOpen) and its arguments.
    void calendarAction(const QString &name, const QVariantMap &args);
    // What General → Board and the AI page ask of the board bridge:
    // prefsEnter (General or AI shows), prefsLeave (neither does any
    // more), aiEnter (AI comes up), prefsSet {row, on | value},
    // profileType {row, text}, profileFlush {row}, profileResolve {id,
    // accept, edited, text}.
    void boardAction(const QString &name, const QVariantMap &args);
    // What AI → Assistant asks of the Assistant menu: prefsEnter (AI
    // shows), prefsLeave (not any more), prefsSet {row, on | value}, and
    // applyStatus {clients} on every report of Integrations → MCP (GTK's
    // Assistant.Apply).
    void assistantAction(const QString &name, const QVariantMap &args);
    // What Security asks of signed mail: keysEnter (the page shows first),
    // keysLeave (the window closes), keyAction {action, fingerprint}.
    void securityAction(const QString &name, const QVariantMap &args);
    // What Rules asks of the rules bridge: pageEnter (the page shows
    // first), pageLeave (the window closes), toggle {id, on}, move {id,
    // delta}, remove {id}, edit {id}, add.
    void rulesAction(const QString &name, const QVariantMap &args);
    // What Integrations asks of the web storage assistant: open (Add… of
    // Web Storage; a storage row's Edit goes through the accounts page).
    void storageAction(const QString &name, const QVariantMap &args);
    // What Contacts asks of the Contacts bridge: prefsEnter (the page
    // shows first), prefsLeave (the window closes), prefsSync {accountId,
    // on}, prefsVisible {id, on}, prefsAllow {accountId}.
    void contactsAction(const QString &name, const QVariantMap &args);
    // What Sync asks of the sync group (syncbridge.h): chooseStorage {id},
    // setUp, unlock, resolve, syncNow, changePassword, lock, leave, remove
    // {id}; the ones that ask open the group's sheet.
    void syncAction(const QString &name, const QVariantMap &args);

private:
    struct Row {
        QString id;
        QString group;
        QString groupDescription;
        QString title;
        QString subtitle;
        QString kind;
        QVariant value;
        QStringList options;
        int minimum = 0;
        int maximum = 0;
        bool enabled = true;
        QString status;
        QString badge;
        QString actionLabel;
        QString accountId;
        bool signIn = false;
        bool canMoveUp = false;
        bool canMoveDown = false;
        QStringList buttons;
        // The Calendar page's: the bridge's names of the row, a choice's
        // values (options' order), and what it draws.
        bool calendar = false;
        QString calendarAccount;
        QString calendarRow;
        QString key;
        QStringList optionValues;
        QString color;
        QString note;
        QVariantList days;
        bool destructive = false;
        bool dim = false;
        QString groupBadge;
        // An Integrations row whose Edit is the Calendar page (CalDAV).
        bool editsCalendar = false;
        // An account row's Enabled switch (integrations.Row.OffersSwitch).
        bool offersSwitch = true;
        // A row of Accounts and Integrations (the roles of these names).
        bool service = false;
        QString line;
        QString glyph;
        bool attention = false;
        // A row of the board bridge: its row name there (prefsSet; a
        // text row's field for profileType).
        QString boardRow;
        // A row of the Assistant menu: its row name there (prefsSet), and
        // for a choice which of its options can be chosen (none listed:
        // all).
        QString assistantRow;
        QList<bool> usable;
        // Why an entry cannot be chosen, by its position ("" it can).
        QStringList problems;
        // A text row's, and a proposal's (labels, limit; proposal its id).
        QString placeholder;
        QString counter;
        int limit = 0;
        QVariantMap labels;
        QString proposal;
        // An OpenPGP key's: its pills, its fingerprint and its actions'
        // ids in order (the first is Enter's); Remove's label.
        QVariantList pills;
        bool mono = false;
        QString fingerprint;
        QStringList keyActions;
        QString removeLabel;
        // A rule's: its id, and whether it sends mail.
        QString ruleId;
        bool outgoing = false;
        // A row of Contacts: its account (Sync Contacts, the consent row)
        // or its book (the switch).
        QString contactsAccount;
        QString contactsBook;
        // A computer of the sync group that may be removed: its id.
        QString syncDevice;
    };

    QList<Row> build() const;
    void buildGeneral(QList<Row> &rows) const;
    void buildMessageList(QList<Row> &rows) const;
    void buildAccounts(QList<Row> &rows) const;
    void buildIntegrations(QList<Row> &rows) const;
    void buildCalendar(QList<Row> &rows) const;
    void buildSecurity(QList<Row> &rows) const;
    void buildKeys(QList<Row> &rows) const;
    void buildRules(QList<Row> &rows) const;
    void buildSync(QList<Row> &rows) const;
    void buildContacts(QList<Row> &rows) const;
    void buildAi(QList<Row> &rows) const;
    void buildAboutYou(QList<Row> &rows) const;
    void buildTriage(QList<Row> &rows) const;
    void buildAssistant(QList<Row> &rows) const;
    bool writeAssistant(const Row &row, const QVariant &value);
    // The next usable option of a choice from its value on, by delta.
    static int stepChoice(const Row &row, int delta);
    bool resolve(const Row &row, bool accept, bool edited, const QString &text);
    bool writeCalendar(const Row &row, const QVariant &value);
    void buildBoardPage(QList<Row> &rows) const;
    void buildBoard(QList<Row> &rows, const QString &group) const;
    bool writeBoard(const Row &row, const QVariant &value);
    void refresh();
    void follow();
    const Row *find(const QString &rowId) const;
    bool write(const Row &row, const QVariant &value);

    Settings *m_settings;
    DaemonPreferences *m_daemon;
    AccountsPage *m_accounts;
    const Catalog *m_catalog;
    McpSetup *m_mcp;
    QList<Row> m_rows;
    int m_page = 0;
    bool m_active = false;
    QVariantMap m_calendar;
    // prefsEnter was sent and prefsLeave not yet.
    bool m_calendarEntered = false;
    QVariantMap m_board;
    // The board's prefsEnter was sent and prefsLeave not yet; aiEnter
    // was sent for the AI page on show.
    bool m_boardEntered = false;
    bool m_aiEntered = false;
    QVariantMap m_assistant;
    // The Assistant's prefsEnter was sent and prefsLeave not yet.
    bool m_assistantEntered = false;
    QVariantMap m_keys;
    // Signed mail's keysEnter was sent and keysLeave not yet.
    bool m_keysEntered = false;
    QVariantMap m_rules;
    // The rules' pageEnter was sent and pageLeave not yet.
    bool m_rulesEntered = false;
    QVariantMap m_sync;
    QVariantMap m_contacts;
    // The contacts' prefsEnter was sent and prefsLeave not yet.
    bool m_contactsEntered = false;
};

} // namespace malachi
