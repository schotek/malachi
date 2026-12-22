// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The preferences of this client: what the GTK client keeps in GSettings
// (data/io.github.schotek.Malachi.gschema.xml, ui/internal/settings/store.go),
// under the same key names and with the same defaults, in an INI file
// `settings.ini` of the client's configuration directory. Only what is the
// window's own is here; the options of mail are the daemon's
// (config.get / config.set). One key is this client's alone and has no
// counterpart in the gschema: action-display (KeyActionDisplay) and
// uniform-message-font (KeyUniformMessageFont).
//
// The file is one section of `key=value` lines:
//
//	[General]
//	confirm-delete=false
//	mark-read-delay=5
//	search-scope=account
//	collapsed-folders=["acc_1/f_1","acc_2/f_2"]
//
// A boolean is true/false (1/0 are read too), a list is a JSON array of
// strings on one line (a plain a, b, "c, d" typed by hand is read too).
// The file is read and written by this class itself, not by QSettings:
// QSettings does not write over a file it could not parse, and it decodes
// "@Variant(...)" values of the file through QDataStream.
//
// The file is the user's and may have been edited by hand or by another
// version: a value of the wrong type, out of range or outside its
// enumeration reads as the key's default, a line that is not `key=value`
// is skipped, a file over MaxFileBytes reads as an empty one, and nothing
// here fails for what the file holds. Keys of [General] this version does
// not know are kept when the file is written (MaxForeignKeys at most);
// other sections, comments and lines that do not parse are not.
//
// Several objects (windows, processes) may share one directory: a setter
// reads the file, changes its one key and replaces the file at once
// (QSaveFile), and reload() takes over what another one wrote.
#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>

namespace malachi {

class Settings : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool groupByConversation READ groupByConversation WRITE setGroupByConversation NOTIFY groupByConversationChanged)
    Q_PROPERTY(QString searchScope READ searchScope WRITE setSearchScope NOTIFY searchScopeChanged)
    Q_PROPERTY(bool confirmDelete READ confirmDelete WRITE setConfirmDelete NOTIFY confirmDeleteChanged)
    Q_PROPERTY(bool unifiedInbox READ unifiedInbox WRITE setUnifiedInbox NOTIFY unifiedInboxChanged)
    Q_PROPERTY(bool showAvatars READ showAvatars WRITE setShowAvatars NOTIFY showAvatarsChanged)
    Q_PROPERTY(bool showPreviewLine READ showPreviewLine WRITE setShowPreviewLine NOTIFY showPreviewLineChanged)
    Q_PROPERTY(int markReadDelay READ markReadDelay WRITE setMarkReadDelay NOTIFY markReadDelayChanged)
    Q_PROPERTY(QStringList collapsedAccounts READ collapsedAccounts WRITE setCollapsedAccounts NOTIFY collapsedAccountsChanged)
    Q_PROPERTY(QStringList collapsedFolders READ collapsedFolders WRITE setCollapsedFolders NOTIFY collapsedFoldersChanged)
    Q_PROPERTY(QStringList favouriteFolders READ favouriteFolders WRITE setFavouriteFolders NOTIFY favouriteFoldersChanged)
    Q_PROPERTY(bool desktopNotifications READ desktopNotifications WRITE setDesktopNotifications NOTIFY desktopNotificationsChanged)
    Q_PROPERTY(bool notificationSound READ notificationSound WRITE setNotificationSound NOTIFY notificationSoundChanged)
    Q_PROPERTY(bool runInBackground READ runInBackground WRITE setRunInBackground NOTIFY runInBackgroundChanged)
    Q_PROPERTY(QString messageListDensity READ messageListDensity WRITE setMessageListDensity NOTIFY messageListDensityChanged)
    Q_PROPERTY(QString contactsSuggestScope READ contactsSuggestScope WRITE setContactsSuggestScope NOTIFY contactsSuggestScopeChanged)
    Q_PROPERTY(int windowWidth READ windowWidth WRITE setWindowWidth NOTIFY windowWidthChanged)
    Q_PROPERTY(int windowHeight READ windowHeight WRITE setWindowHeight NOTIFY windowHeightChanged)
    Q_PROPERTY(bool conversationChatLayout READ conversationChatLayout WRITE setConversationChatLayout NOTIFY conversationChatLayoutChanged)
    Q_PROPERTY(bool conversationChatHtml READ conversationChatHtml WRITE setConversationChatHtml NOTIFY conversationChatHtmlChanged)
    Q_PROPERTY(bool conversationChatTruncateMine READ conversationChatTruncateMine WRITE setConversationChatTruncateMine NOTIFY conversationChatTruncateMineChanged)
    Q_PROPERTY(bool conversationChatTruncateOthers READ conversationChatTruncateOthers WRITE setConversationChatTruncateOthers NOTIFY conversationChatTruncateOthersChanged)
    Q_PROPERTY(int messageWindowWidth READ messageWindowWidth WRITE setMessageWindowWidth NOTIFY messageWindowWidthChanged)
    Q_PROPERTY(int messageWindowHeight READ messageWindowHeight WRITE setMessageWindowHeight NOTIFY messageWindowHeightChanged)
    Q_PROPERTY(QString calendarView READ calendarView WRITE setCalendarView NOTIFY calendarViewChanged)
    Q_PROPERTY(QStringList accountServicesDismissed READ accountServicesDismissed WRITE setAccountServicesDismissed NOTIFY accountServicesDismissedChanged)
    Q_PROPERTY(QString boardDefaultStyle READ boardDefaultStyle WRITE setBoardDefaultStyle NOTIFY boardDefaultStyleChanged)
    Q_PROPERTY(QString boardLastStyle READ boardLastStyle WRITE setBoardLastStyle NOTIFY boardLastStyleChanged)
    Q_PROPERTY(QString boardAccountFilter READ boardAccountFilter WRITE setBoardAccountFilter NOTIFY boardAccountFilterChanged)
    Q_PROPERTY(QString boardStartMode READ boardStartMode WRITE setBoardStartMode NOTIFY boardStartModeChanged)
    Q_PROPERTY(QString boardLastMode READ boardLastMode WRITE setBoardLastMode NOTIFY boardLastModeChanged)
    Q_PROPERTY(QString actionDisplay READ actionDisplay WRITE setActionDisplay NOTIFY actionDisplayChanged)
    Q_PROPERTY(bool uniformMessageFont READ uniformMessageFont WRITE setUniformMessageFont NOTIFY uniformMessageFontChanged)
    Q_PROPERTY(bool actionDisplayChosen READ actionDisplayChosen NOTIFY actionDisplayChosenChanged)

public:
    // The key names of the gschema.
    static constexpr char KeyGroupByConversation[] = "group-by-conversation";
    static constexpr char KeySearchScope[] = "search-scope";
    static constexpr char KeyConfirmDelete[] = "confirm-delete";
    static constexpr char KeyUnifiedInbox[] = "unified-inbox";
    static constexpr char KeyShowAvatars[] = "show-avatars";
    static constexpr char KeyShowPreviewLine[] = "show-preview-line";
    static constexpr char KeyMarkReadDelay[] = "mark-read-delay";
    static constexpr char KeyCollapsedAccounts[] = "collapsed-accounts";
    static constexpr char KeyCollapsedFolders[] = "collapsed-folders";
    static constexpr char KeyFavouriteFolders[] = "favourite-folders";
    static constexpr char KeyDesktopNotifications[] = "desktop-notifications";
    static constexpr char KeyNotificationSound[] = "notification-sound";
    static constexpr char KeyRunInBackground[] = "run-in-background";
    static constexpr char KeyMessageListDensity[] = "message-list-density";
    static constexpr char KeyContactsSuggestScope[] = "contacts-suggest-scope";
    static constexpr char KeyWindowWidth[] = "window-width";
    static constexpr char KeyWindowHeight[] = "window-height";
    static constexpr char KeyConversationChatLayout[] = "conversation-chat-layout";
    // The Board's own chat layout (gobridge/board_chat.go writes it): the
    // Board is a part of its own, Mail's choice does not reach it (Omarchy's
    // own: GTK shares conversation-chat-layout).
    static constexpr char KeyBoardChatLayout[] = "board-conversation-chat-layout";
    static constexpr char KeyConversationChatHtml[] = "conversation-chat-html";
    static constexpr char KeyConversationChatTruncateMine[] = "conversation-chat-truncate-mine";
    static constexpr char KeyConversationChatTruncateOthers[] = "conversation-chat-truncate-others";
    static constexpr char KeyMessageWindowWidth[] = "message-window-width";
    static constexpr char KeyMessageWindowHeight[] = "message-window-height";
    // The view the Calendar was shown in last (a nick of CalendarView).
    static constexpr char KeyCalendarView[] = "calendar-view";
    // The offers to sync an account's calendar or contacts answered with
    // Not Now: "<account id>:calendar", "<account id>:contacts".
    static constexpr char KeyAccountServicesDismissed[] = "account-services-dismissed";
    // Board View: the style the Board opens in (a nick of
    // BoardDefaultStyle: the one used last, or a style).
    static constexpr char KeyBoardDefaultStyle[] = "board-default-style";
    // The style the Board was shown in last (a nick of BoardStyle).
    static constexpr char KeyBoardLastStyle[] = "board-last-style";
    // The account the Board is filtered to (the daemon's id; "" every
    // account).
    static constexpr char KeyBoardAccountFilter[] = "board-account-filter";
    // Open at Launch: the mode the main window opens in (a nick of
    // BoardStartMode: Mail, the Board, the Calendar or the one shown last).
    static constexpr char KeyBoardStartMode[] = "board-start-mode";
    // The mode the main window showed last ("mail", "board" or
    // "calendar"), written whenever it switches.
    static constexpr char KeyBoardLastMode[] = "board-last-mode";
    // The user's assistant behind the Board's triage and Suggest Reply
    // (the gschema's; the Go archive reads them by name, gohost.cpp):
    // whether the Assistant shows, where it opens (a nick of
    // AssistantTarget), its model (AssistantModel), Claude Code's path
    // ("" found on its own), the panel's consent, the provider; the
    // triage's own consent and model. No property: assistantChanged
    // tells of any of them.
    static constexpr char KeyAssistantMenu[] = "assistant-menu";
    static constexpr char KeyAssistantTarget[] = "assistant-target";
    static constexpr char KeyAssistantModel[] = "assistant-model";
    static constexpr char KeyAssistantClaudePath[] = "assistant-claude-path";
    static constexpr char KeyAssistantConsent[] = "assistant-consent";
    static constexpr char KeyAssistantProvider[] = "assistant-provider";
    static constexpr char KeyBoardTriageConsent[] = "board-triage-consent";
    static constexpr char KeyBoardTriageModel[] = "board-triage-model";
    // ChatGPT (Codex) as the provider (gobridge/chatgpt.go): where Codex
    // is ("" looked for), the panel's and the board's model ("" the
    // provider's default) and the versions of their consents (1 given).
    static constexpr char KeyAssistantCodexPath[] = "assistant-codex-path";
    static constexpr char KeyAssistantChatGPTModel[] = "assistant-chatgpt-model";
    static constexpr char KeyAssistantChatGPTConsentVersion[] = "assistant-chatgpt-consent-version";
    static constexpr char KeyBoardChatGPTModel[] = "board-triage-chatgpt-model";
    static constexpr char KeyBoardChatGPTConsentVersion[] = "board-triage-chatgpt-consent-version";
    static constexpr char AssistantDesktop[] = "desktop";
    static constexpr char AssistantCode[] = "code";
    static constexpr char AssistantApp[] = "app";
    static constexpr char ModelSonnet[] = "sonnet";
    static constexpr char ModelHaiku[] = "haiku";
    static constexpr char ModelOpus[] = "opus";
    // Omarchy-only (no key of the gschema): how actions are drawn, as their
    // key and name ("text") or as an icon ("icons"). The GTK client's
    // toolbar-display-mode is a different thing (its toolbars, three
    // modes, the default "icon"); this one covers every action of this
    // client's windows and starts unset, so the client asks once.
    static constexpr char KeyActionDisplay[] = "action-display";
    // Omarchy-only: every message is shown in the system font (Omarchy's
    // monospace), whatever fonts its HTML asks for.
    static constexpr char KeyUniformMessageFont[] = "uniform-message-font";
    // Omarchy-only: the widths the user dragged the dividers to, in
    // pixels of the window (Mail's folders and message list, the Board's
    // list of cases beside its detail, the Assistant's panel beside the
    // message while it keeps the folders away); 0 (never dragged, or reset by a
    // double click) follows the window. The gschema's folder-pane-width
    // and message-list-width have fixed defaults, so they cannot say
    // "follow the window". No property: paneWidthsChanged tells of them.
    static constexpr char KeyPaneSidebarWidth[] = "pane-sidebar-width";
    static constexpr char KeyPaneListWidth[] = "pane-list-width";
    static constexpr char KeyPaneBoardListWidth[] = "pane-board-list-width";
    static constexpr char KeyPaneAssistantWidth[] = "pane-assistant-width";
    static constexpr char KeyPaneBoardDeadlinesWidth[] = "pane-board-deadlines-width";
    static constexpr char KeyPaneCalendarSidebarWidth[] = "pane-calendar-sidebar-width";
    // The Calendar's Tasks view (gobridge/tasks.go), keys of the gschema
    // as in the other clients: whether it shows (calendar-view keeps the
    // last of the four views: the gschema's enumeration has no fifth),
    // whether tasks with a due date show in the Week and the Month, and
    // after how many days a list's done tasks are hidden (0 never). No
    // property: tasksSettingsChanged.
    static constexpr char KeyCalendarTasksView[] = "calendar-tasks-view";
    static constexpr char KeyTasksInCalendar[] = "tasks-in-calendar";
    static constexpr char KeyTasksHideDoneDays[] = "tasks-hide-done-days";
    static constexpr int TasksHideDoneMax = 365;

    // The nicks of the SearchScope and Density enumerations.
    static constexpr char SearchFolder[] = "folder";
    static constexpr char SearchAccount[] = "account";
    static constexpr char SearchAll[] = "all";
    static constexpr char DensityComfortable[] = "comfortable";
    static constexpr char DensityCompact[] = "compact";
    // The nicks of ContactsSuggestScope: the scope of contact.search.
    static constexpr char SuggestAccount[] = "account";
    static constexpr char SuggestAll[] = "all";
    // The nicks of CalendarView, in the gschema's order (calendar.Views).
    static constexpr char CalendarDay[] = "day";
    static constexpr char CalendarWeek[] = "week";
    static constexpr char CalendarMonth[] = "month";
    static constexpr char CalendarAgenda[] = "agenda";
    // The nicks of BoardStyle (board.Styles), and of BoardDefaultStyle in
    // the gschema's order: BoardLast, then the styles.
    static constexpr char BoardLast[] = "last";
    static constexpr char BoardList[] = "list";
    static constexpr char BoardColumns[] = "columns";
    static constexpr char BoardToday[] = "today";
    // The nicks of BoardStartMode in the gschema's order (Preferences
    // shows them as Mail, Board, Calendar, Last Used), and of
    // board-last-mode: a mode's nick.
    static constexpr char StartMail[] = "mail";
    static constexpr char StartBoard[] = "board";
    static constexpr char StartLast[] = "last";
    static constexpr char StartCalendar[] = "calendar";
    // The nicks of action-display.
    static constexpr char ActionDisplayText[] = "text";
    static constexpr char ActionDisplayIcons[] = "icons";

    // settings.MarkReadDelayMax: the range of mark-read-delay in the schema.
    static constexpr int MarkReadDelayMax = 60;
    // The schema gives the window's size no range; a size outside these
    // (a hand-edited or damaged file) is clamped to them.
    static constexpr int WindowSizeMin = 200;
    static constexpr int WindowSizeMax = 16384;
    // settings.MessageWindowMinWidth and MessageWindowMinHeight: the
    // message window's smallest size; the gschema declares no range, so a
    // smaller value is held as the minimum (and the largest is
    // WindowSizeMax, this store's own bound).
    static constexpr int MessageWindowMinWidth = 360;
    static constexpr int MessageWindowMinHeight = 294;
    // What a list holds at most; entries beyond the count, empty entries
    // and entries longer than this many bytes of UTF-8 are dropped, on
    // reading and on writing.
    static constexpr int MaxListEntries = 10000;
    static constexpr int MaxListEntryBytes = 1024;
    // A file larger than this is not read; at most this many keys of
    // other versions, of at most MaxForeignBytes a line, are carried over.
    static constexpr qint64 MaxFileBytes = 16 * 1024 * 1024;
    static constexpr int MaxForeignKeys = 1000;
    static constexpr int MaxForeignBytes = 4096;

    // One key of this store as the gschema describes it: the type is "b",
    // "i", "as" or "enum"; the default is written as the schema writes it
    // ("true", "2", "[]", "folder" without the quotes); min and max are the
    // schema's range of an integer (hasRange), and choices the nicks of an
    // enumeration in the schema's order.
    struct KeyInfo {
        QString name;
        QString type;
        QString fallback;
        bool hasRange = false;
        int min = 0;
        int max = 0;
        QStringList choices;
    };
    // Every key this store holds, in the order of the store. A test holds
    // it against the gschema, so a key added there is added here or to the
    // test's list of what this client leaves out.
    static QList<KeyInfo> schema();
    // The keys of this client alone, which the gschema does not have
    // (action-display), described the same way.
    static QList<KeyInfo> omarchyKeys();
    // The value of a key by its gschema name (a bool, an int, a QString of
    // an enumeration or a QStringList); invalid for a key that is not held.
    Q_INVOKABLE QVariant value(const QString &key) const;
    // Sets a key by its name, as its setter does (clamped, an unknown
    // choice ignored); a key that is not held is ignored.
    Q_INVOKABLE void setValue(const QString &key, const QVariant &value);

    // The store of configDir().
    explicit Settings(QObject *parent = nullptr);
    // The store of `directory` (created with mode 0700 when missing).
    explicit Settings(const QString &directory, QObject *parent = nullptr);

    // $MALACHI_OMARCHY_CONFIG_DIR when set and not empty, otherwise
    // "malachi-omarchy" in the generic configuration location
    // (~/.config/malachi-omarchy).
    static QString configDir();
    // The file this store reads and writes: <directory>/settings.ini.
    QString filePath() const;

    // Reads the file again and reports every key whose value differs from
    // the one this object held.
    Q_INVOKABLE void reload();

    bool groupByConversation() const;
    QString searchScope() const; // SearchFolder, SearchAccount or SearchAll
    bool confirmDelete() const;
    bool unifiedInbox() const;
    bool showAvatars() const;
    bool showPreviewLine() const;
    int markReadDelay() const; // seconds, 0..MarkReadDelayMax
    QStringList collapsedAccounts() const;
    QStringList collapsedFolders() const;
    QStringList favouriteFolders() const;
    bool desktopNotifications() const;
    bool notificationSound() const;
    // Closing the window keeps the application running for notifications.
    bool runInBackground() const;
    QString messageListDensity() const; // DensityComfortable or DensityCompact
    QString contactsSuggestScope() const; // SuggestAccount or SuggestAll
    int windowWidth() const;
    int windowHeight() const;
    // The conversation in the reading pane as a chat (off: the timeline),
    // its bubbles' HTML in a locked web view, and the user's own and the
    // other party's bubbles shortened to a preview.
    bool conversationChatLayout() const;
    bool conversationChatHtml() const;
    bool conversationChatTruncateMine() const;
    bool conversationChatTruncateOthers() const;
    // The size a message window opens at (settings.MessageWindowSize):
    // the last size the user gave one, never below the minimum.
    int messageWindowWidth() const;
    int messageWindowHeight() const;
    QString calendarView() const; // CalendarDay, CalendarWeek, CalendarMonth or CalendarAgenda
    QStringList accountServicesDismissed() const;
    QString boardDefaultStyle() const;  // BoardLast, BoardList, BoardColumns or BoardToday
    QString boardLastStyle() const;     // BoardList, BoardColumns or BoardToday
    QString boardAccountFilter() const; // an account id, "" every account
    QString boardStartMode() const;     // StartMail, StartBoard, StartLast or StartCalendar
    QString boardLastMode() const;      // StartMail, StartBoard or StartCalendar (as stored)
    // The mode the main window opens in (board.StartMode, the Board always
    // on): 0 Mail, 1 the Board, 2 the Calendar; Last Used reads
    // board-last-mode, whatever else there is Mail.
    int launchMode() const;
    // A mode of the window (0, 1, 2) as board-last-mode spells it.
    static QString modeNick(int mode);
    // ActionDisplayText or ActionDisplayIcons; text until one is chosen.
    QString actionDisplay() const;
    // The file holds a valid action-display: the user chose one (the
    // question of the first start is not asked again).
    bool actionDisplayChosen() const;
    bool uniformMessageFont() const;
    // A development build (Omarchy-only): the action display is held for
    // this run alone, never written, and a change of the file leaves it.
    void holdActionDisplayForRun();
    bool actionDisplayForRun() const { return m_actionDisplayForRun; }

public slots:
    // A setter whose value is the one held writes nothing and emits
    // nothing. Integers are clamped to their range; a string outside its
    // enumeration is ignored (as the GTK store's setters do).
    void setGroupByConversation(bool value);
    void setSearchScope(const QString &value);
    void setConfirmDelete(bool value);
    void setUnifiedInbox(bool value);
    void setShowAvatars(bool value);
    void setShowPreviewLine(bool value);
    void setMarkReadDelay(int seconds);
    void setCollapsedAccounts(const QStringList &value);
    void setCollapsedFolders(const QStringList &value);
    void setFavouriteFolders(const QStringList &value);
    void setDesktopNotifications(bool value);
    void setNotificationSound(bool value);
    void setRunInBackground(bool value);
    void setMessageListDensity(const QString &value);
    void setContactsSuggestScope(const QString &value);
    void setWindowWidth(int value);
    void setWindowHeight(int value);
    void setConversationChatLayout(bool value);
    void setConversationChatHtml(bool value);
    void setConversationChatTruncateMine(bool value);
    void setConversationChatTruncateOthers(bool value);
    void setMessageWindowWidth(int value);
    void setMessageWindowHeight(int value);
    void setCalendarView(const QString &value);
    void setAccountServicesDismissed(const QStringList &value);
    void setBoardDefaultStyle(const QString &value);
    void setBoardLastStyle(const QString &value);
    void setBoardAccountFilter(const QString &value);
    void setBoardStartMode(const QString &value);
    void setBoardLastMode(const QString &value);
    // Writes the key even when the value is the one held (the default,
    // text), so that a choice of the default is remembered as a choice.
    void setActionDisplay(const QString &value);
    void setUniformMessageFont(bool value);

signals:
    // After a key's value changed (a setter or reload()), with the key's
    // name; the key's own signal follows.
    void changed(const QString &key);
    void groupByConversationChanged();
    void searchScopeChanged();
    void confirmDeleteChanged();
    void unifiedInboxChanged();
    void showAvatarsChanged();
    void showPreviewLineChanged();
    void markReadDelayChanged();
    void collapsedAccountsChanged();
    void collapsedFoldersChanged();
    void favouriteFoldersChanged();
    void desktopNotificationsChanged();
    void notificationSoundChanged();
    void runInBackgroundChanged();
    void messageListDensityChanged();
    void contactsSuggestScopeChanged();
    void windowWidthChanged();
    void windowHeightChanged();
    void conversationChatLayoutChanged();
    void boardChatLayoutChanged();
    void conversationChatHtmlChanged();
    void conversationChatTruncateMineChanged();
    void conversationChatTruncateOthersChanged();
    void messageWindowWidthChanged();
    void messageWindowHeightChanged();
    void calendarViewChanged();
    void accountServicesDismissedChanged();
    void boardDefaultStyleChanged();
    void boardLastStyleChanged();
    void boardAccountFilterChanged();
    void boardStartModeChanged();
    void boardLastModeChanged();
    void actionDisplayChanged();
    void actionDisplayChosenChanged();
    void uniformMessageFontChanged();
    // One of the assistant's keys (KeyAssistant*, KeyBoardTriage*,
    // KeyBoardChatGPT*).
    void assistantChanged();
    // One of the dragged widths (KeyPane*).
    void paneWidthsChanged();
    void tasksSettingsChanged();

private:
    QVariant held(const char *key) const;
    // store: write the value even when it is the one held, when the file
    // does not hold the key yet.
    void set(const char *key, const QVariant &value, bool store = false);
    void setChosen(bool chosen);
    void readAll(bool notify);

    QString m_directory;
    QHash<QString, QVariant> m_values;
    bool m_actionDisplayChosen = false;
    bool m_actionDisplayForRun = false;
    // Run-only: a value was set this run (the file's no longer counts).
    bool m_actionDisplaySetForRun = false;
};

} // namespace malachi
