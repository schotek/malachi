// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

/// UI-only preferences over `UserDefaults`, the counterpart of
/// ui/internal/settings (GSettings). The keys and defaults are those of
/// data/io.github.schotek.Malachi.gschema.xml; `command-r` and
/// `ui-text-size` are macOS-only.
/// Only presentation options belong here; anything that affects mail
/// handling is the daemon's and goes through config.get/config.set.
///
/// Change handlers fire for every change of a key, from this process or
/// another one (`defaults write`), on the main actor; a change made through
/// this class reaches its handlers before the setter returns.
@MainActor
public final class Settings {
    public enum Key: String, CaseIterable, Sendable {
        case launchAtLogin = "launch-at-login"
        case runInBackground = "run-in-background"
        case markReadDelay = "mark-read-delay"
        case confirmDelete = "confirm-delete"
        case desktopNotifications = "desktop-notifications"
        case notificationSound = "notification-sound"
        case colorScheme = "color-scheme"
        case density = "message-list-density"
        case showPreviewLine = "show-preview-line"
        case groupByConversation = "group-by-conversation"
        /// The conversation in the reading pane as a chat (others on the
        /// left, the user's messages on the right) instead of the timeline
        /// (ui/internal/conversation/chat.go).
        case conversationChatLayout = "conversation-chat-layout"
        /// A bubble of the chat layout as the message's sanitized HTML in a
        /// locked web view instead of its plain text
        /// (ui/internal/conversation/chat.go BubbleRendersHTML).
        case conversationChatHTML = "conversation-chat-html"
        /// A bubble of the user's own message (and a draft) in the chat
        /// layout shortened to about three lines until a click shows the
        /// whole message (ui/internal/conversation/chat.go
        /// ChatPreviewLines, BubbleShortened).
        case conversationChatTruncateMine = "conversation-chat-truncate-mine"
        /// The same for a bubble of the other party's message.
        case conversationChatTruncateOthers = "conversation-chat-truncate-others"
        case searchScope = "search-scope"
        case showAvatars = "show-avatars"
        case monochromeAvatars = "monochrome-avatars"
        case monospacePlainText = "monospace-plain-text"
        case textZoom = "text-zoom"
        case collapsedFolders = "collapsed-folders"
        case collapsedAccounts = "collapsed-accounts"
        case favouriteFolders = "favourite-folders"
        /// The All Inboxes item, the first row of the Favourites section,
        /// while there are two or more mail accounts (ui/internal/unified
        /// Shown). Never part of the three keys above (the section's own
        /// fold is a sentinel among `collapsedAccounts`).
        case unifiedInbox = "unified-inbox"
        /// The Assistant menu (ui/internal/assistant): shown at all, and
        /// the Claude app it opens (Settings → AI → Assistant).
        case assistantMenu = "assistant-menu"
        case assistantTarget = "assistant-target"
        /// The assistant panel (the In App target): the model, where
        /// Claude Code is (empty: the usual places), and whether the user
        /// allowed mail to go to Claude.
        case assistantModel = "assistant-model"
        case assistantClaudePath = "assistant-claude-path"
        case assistantConsent = "assistant-consent"
        // Provider selection and independent, versioned OpenAI disclosures.
        case assistantProvider = "assistant-provider"
        case assistantCodexPath = "assistant-codex-path"
        case assistantChatGPTModel = "assistant-chatgpt-model"
        case assistantChatGPTConsentVersion = "assistant-chatgpt-consent-version"
        /// macOS only for now (the board is Swift-first): whether the user
        /// allowed the board's triage to send mail of the board's cases to
        /// Claude, on top of `assistantConsent` (`BoardTriageController`).
        case boardTriageChatGPTModel = "board-triage-chatgpt-model"
        case boardTriageChatGPTConsentVersion = "board-triage-chatgpt-consent-version"
        case boardTriageConsent = "board-triage-consent"
        /// macOS only for now: the model of the board's triage runs, the
        /// nicks of `assistantModel` but set apart from it (Settings → AI →
        /// Board).
        case boardTriageModel = "board-triage-model"
        /// Board View: the style the board opens in, `Board.DefaultStyle`'s
        /// nicks ("last" = `boardLastStyle`; Settings → General → Board;
        /// `BoardController.boardWillShow`).
        case boardDefaultStyle = "board-default-style"
        /// The style the board was shown in last, `Board.Style`'s nicks;
        /// written on every change of the style.
        case boardLastStyle = "board-last-style"
        /// Open at Launch: `Board.StartChoice`'s nicks (`Board.startMode`).
        case boardStartMode = "board-start-mode"
        /// The mode the main window showed last, `Board.Mode`'s nicks;
        /// written whenever the mode switches.
        case boardLastMode = "board-last-mode"
        /// The account id the board is filtered to, "" for every account;
        /// written whenever the board's account filter changes
        /// (`Board.filterOnShow`).
        case boardAccountFilter = "board-account-filter"
        /// The calendar's view, `Cal.View`'s nicks (day, week, month,
        /// agenda; default week); written whenever the view changes
        /// (`CalendarController.setView`).
        case calendarView = "calendar-view"
        /// The Calendar shows the Tasks view (the gschema's, shared with the
        /// other clients); `calendar-view` keeps the last of its four views
        /// (docs/plans/tasks.md §17).
        case calendarTasksView = "calendar-tasks-view"
        /// Show the tasks due on each day in the Week, Day and Month views
        /// (Settings → Calendar → Tasks; ui/internal/settings).
        case tasksInCalendar = "tasks-in-calendar"
        /// Hide a done task this many days after it was done; 0 keeps them
        /// (0–`tasksHideDoneDaysMax`).
        case tasksHideDoneDays = "tasks-hide-done-days"
        /// Which address books complete the recipients of a new message
        /// (Settings → Contacts → Recipient Suggestions):
        /// `ContactSearchScope`'s values, `account` (default) or `all`;
        /// passed as contact.search's `scope`.
        case contactsSuggestScope = "contacts-suggest-scope"
        /// Not Now of the Calendar's and the Contacts window's offer to sync
        /// an account's calendar or contacts: entries "<account id>:calendar"
        /// and "<account id>:contacts" (`AccountServices.dismissKey`).
        case accountServicesDismissed = "account-services-dismissed"
        /// The size a message window opens at: the last size the user
        /// gave one by resizing it (`messageWindowSize`).
        case messageWindowWidth = "message-window-width"
        case messageWindowHeight = "message-window-height"
        /// The user's arrangement of the main window's toolbars
        /// (`Toolbar`, ui/internal/toolbar): the token list, empty for the
        /// default toolbar (`toolbarLayout(_:)`).
        case toolbarMail = "toolbar-mail"
        case toolbarBoardList = "toolbar-board-list"
        case toolbarBoardFlow = "toolbar-board-flow"
        case toolbarCalendar = "toolbar-calendar"
        /// What every toolbar's items show, `Toolbar.DisplayMode`'s nicks
        /// (default icon).
        case toolbarDisplayMode = "toolbar-display-mode"
        /// macOS only: what ⌘R does (Settings → General → Keyboard).
        case commandR = "command-r"
        /// macOS only: the size of the window text (`Typo`, Settings →
        /// Appearance → Theme), read once at launch.
        case uiTextSize = "ui-text-size"
    }

    public enum ColorScheme: String, Sendable, CaseIterable {
        case system, light, dark
    }

    public enum Density: String, Sendable, CaseIterable {
        case comfortable, compact
    }

    /// Where a search looks: the selected folder, its account, or every
    /// account (the gschema's SearchScope).
    public enum SearchScope: String, Sendable, CaseIterable {
        case folder, account, all
    }

    /// `reply` follows Mail.app (⌘R replies, ⇧⌘N checks for mail);
    /// `refresh` follows the GTK UI (⌘R checks for mail, ⌥⌘R replies).
    public enum CommandR: String, Sendable, CaseIterable {
        case reply, refresh
    }

    /// `standard` is the original port of libadwaita's sizes (13 pt body,
    /// 10 pt captions); `larger` raises the small text toward what GTK draws
    /// (its points are at 96 DPI) and what other Mac mail clients use.
    public enum TextSize: String, Sendable, CaseIterable {
        case standard, larger
    }

    /// Bounds of the numeric keys; must match the gschema's `<range>`.
    public static let markReadDelayMax = 60
    public static let textZoomMin = 50
    public static let textZoomMax = 200
    public static let textZoomStep = 10
    /// The message window's size before the user resizes one, and the
    /// smallest it can be (message_window.blp default-width,
    /// default-height, width-request, height-request).
    public static let messageWindowDefaultWidth = 1000
    public static let messageWindowDefaultHeight = 780
    public static let messageWindowMinWidth = 360
    public static let messageWindowMinHeight = 294

    /// The gschema defaults, for `UserDefaults.register(defaults:)`.
    public static func registrationDefaults() -> [String: Any] {
        [
            Key.launchAtLogin.rawValue: false,
            // macOS-only default (macos/README.md): closing the main window
            // hides it and the Dock icon brings it back, as Mac apps do;
            // the gschema's is false.
            Key.runInBackground.rawValue: true,
            Key.markReadDelay.rawValue: 2,
            Key.confirmDelete.rawValue: true,
            Key.desktopNotifications.rawValue: true,
            Key.notificationSound.rawValue: false,
            Key.colorScheme.rawValue: ColorScheme.system.rawValue,
            Key.density.rawValue: Density.comfortable.rawValue,
            Key.showPreviewLine.rawValue: true,
            Key.groupByConversation.rawValue: false,
            Key.conversationChatLayout.rawValue: false,
            Key.conversationChatHTML.rawValue: false,
            Key.conversationChatTruncateMine.rawValue: false,
            Key.conversationChatTruncateOthers.rawValue: false,
            Key.searchScope.rawValue: SearchScope.folder.rawValue,
            Key.showAvatars.rawValue: true,
            Key.monochromeAvatars.rawValue: false,
            Key.monospacePlainText.rawValue: false,
            Key.textZoom.rawValue: 100,
            Key.collapsedFolders.rawValue: [String](),
            Key.collapsedAccounts.rawValue: [String](),
            Key.favouriteFolders.rawValue: [String](),
            Key.unifiedInbox.rawValue: true,
            Key.assistantMenu.rawValue: true,
            Key.assistantTarget.rawValue: Assistant.Target.app.rawValue,
            Key.assistantModel.rawValue: Assistant.Model.sonnet.rawValue,
            Key.assistantClaudePath.rawValue: "",
            Key.assistantConsent.rawValue: false,
            Key.assistantProvider.rawValue: "claude",
            Key.boardTriageChatGPTModel.rawValue: "",
            Key.boardTriageChatGPTConsentVersion.rawValue: 0,
            Key.assistantCodexPath.rawValue: "",
            Key.assistantChatGPTModel.rawValue: "",
            Key.assistantChatGPTConsentVersion.rawValue: 0,
            Key.boardTriageConsent.rawValue: false,
            Key.boardTriageModel.rawValue: Assistant.Model.sonnet.rawValue,
            Key.boardDefaultStyle.rawValue: Board.DefaultStyle.last.nick,
            Key.boardLastStyle.rawValue: Board.Style.list.nick,
            Key.boardStartMode.rawValue: Board.StartChoice.mail.nick,
            Key.boardLastMode.rawValue: Board.Mode.mail.nick,
            Key.boardAccountFilter.rawValue: "",
            Key.calendarView.rawValue: Cal.defaultView.nick,
            Key.calendarTasksView.rawValue: false,
            Key.tasksInCalendar.rawValue: true,
            Key.tasksHideDoneDays.rawValue: 7,
            Key.contactsSuggestScope.rawValue: ContactSearchScope.account.rawValue,
            Key.accountServicesDismissed.rawValue: [String](),
            Key.messageWindowWidth.rawValue: messageWindowDefaultWidth,
            Key.messageWindowHeight.rawValue: messageWindowDefaultHeight,
            Key.toolbarMail.rawValue: [String](),
            Key.toolbarBoardList.rawValue: [String](),
            Key.toolbarBoardFlow.rawValue: [String](),
            Key.toolbarCalendar.rawValue: [String](),
            Key.toolbarDisplayMode.rawValue: Toolbar.DisplayMode.icon.rawValue,
            Key.commandR.rawValue: CommandR.reply.rawValue,
            Key.uiTextSize.rawValue: TextSize.larger.rawValue,
        ]
    }

    /// Registers the gschema defaults with `defaults`.
    public static func register(defaults: UserDefaults) {
        defaults.register(defaults: registrationDefaults())
    }

    /// Removes a handler installed by `onChange`. Dropping the token does
    /// not remove the handler; call `cancel()`.
    @MainActor
    public final class ChangeToken {
        private weak var hub: ChangeHub?
        private let key: Key
        private let id: Int

        fileprivate init(hub: ChangeHub, key: Key, id: Int) {
            self.hub = hub
            self.key = key
            self.id = id
        }

        public func cancel() {
            hub?.remove(key, id)
        }
    }

    public let defaults: UserDefaults
    /// The build's distribution: in the App Store build the keys of the
    /// local agents read as off (`assistantTarget`, `assistantProvider`).
    public let distribution: Distribution
    private let hub: ChangeHub
    private let observer: DefaultsObserver

    public init(defaults: UserDefaults = .standard, distribution: Distribution = .current) {
        self.defaults = defaults
        self.distribution = distribution
        Settings.register(defaults: defaults)
        let hub = ChangeHub()
        self.hub = hub
        observer = DefaultsObserver(defaults: defaults, keys: Key.allCases.map(\.rawValue)) { keyPath in
            guard let key = Key(rawValue: keyPath) else { return }
            if Thread.isMainThread {
                MainActor.assumeIsolated { hub.fire(key) }
            } else {
                Task { @MainActor in hub.fire(key) }
            }
        }
    }

    // MARK: General

    /// Mirrors the login item's state; `SMAppService`, not this key, is
    /// authoritative.
    public var launchAtLogin: Bool {
        get { bool(.launchAtLogin) }
        set { set(.launchAtLogin, newValue) }
    }

    public var runInBackground: Bool {
        get { bool(.runInBackground) }
        set { set(.runInBackground, newValue) }
    }

    /// Seconds a message must be shown before it is marked read; 0 = at once.
    public var markReadDelay: Int {
        get { min(max(integer(.markReadDelay), 0), Settings.markReadDelayMax) }
        set { set(.markReadDelay, min(max(newValue, 0), Settings.markReadDelayMax)) }
    }

    public var confirmDelete: Bool {
        get { bool(.confirmDelete) }
        set { set(.confirmDelete, newValue) }
    }

    public var desktopNotifications: Bool {
        get { bool(.desktopNotifications) }
        set { set(.desktopNotifications, newValue) }
    }

    public var notificationSound: Bool {
        get { bool(.notificationSound) }
        set { set(.notificationSound, newValue) }
    }

    public var commandR: CommandR {
        get { CommandR(rawValue: string(.commandR)) ?? .reply }
        set { set(.commandR, newValue.rawValue) }
    }

    // MARK: Window geometry

    /// The size a new message window opens at, in points: the last size
    /// the user gave one, never smaller than the window's minimum (the
    /// gschema declares no range). The window keeps it on screen.
    public var messageWindowSize: (width: Int, height: Int) {
        get {
            (max(integer(.messageWindowWidth), Settings.messageWindowMinWidth),
             max(integer(.messageWindowHeight), Settings.messageWindowMinHeight))
        }
        set {
            set(.messageWindowWidth, max(newValue.width, Settings.messageWindowMinWidth))
            set(.messageWindowHeight, max(newValue.height, Settings.messageWindowMinHeight))
        }
    }

    // MARK: Appearance

    /// The window text size; the app reads it at launch only.
    public var uiTextSize: TextSize {
        get { TextSize(rawValue: string(.uiTextSize)) ?? .larger }
        set { set(.uiTextSize, newValue.rawValue) }
    }

    public var colorScheme: ColorScheme {
        get { ColorScheme(rawValue: string(.colorScheme)) ?? .system }
        set { set(.colorScheme, newValue.rawValue) }
    }

    public var density: Density {
        get { Density(rawValue: string(.density)) ?? .comfortable }
        set { set(.density, newValue.rawValue) }
    }

    public var showPreviewLine: Bool {
        get { bool(.showPreviewLine) }
        set { set(.showPreviewLine, newValue) }
    }

    public var groupByConversation: Bool {
        get { bool(.groupByConversation) }
        set { set(.groupByConversation, newValue) }
    }

    /// Show the conversation as a chat instead of the timeline (the toggle
    /// above it; no row in Settings).
    public var conversationChatLayout: Bool {
        get { bool(.conversationChatLayout) }
        set { set(.conversationChatLayout, newValue) }
    }

    /// Render a chat bubble's HTML in a locked web view instead of its
    /// plain text (Settings → Message List, next to Group by
    /// Conversation).
    public var conversationChatHTML: Bool {
        get { bool(.conversationChatHTML) }
        set { set(.conversationChatHTML, newValue) }
    }

    /// Shorten a chat bubble of the user's own message (and a draft) to
    /// about three lines until a click shows the whole message
    /// (Settings → Message List → Conversations, after Render HTML in
    /// Chat).
    public var conversationChatTruncateMine: Bool {
        get { bool(.conversationChatTruncateMine) }
        set { set(.conversationChatTruncateMine, newValue) }
    }

    /// Shorten a chat bubble of the other party's message the same way.
    public var conversationChatTruncateOthers: Bool {
        get { bool(.conversationChatTruncateOthers) }
        set { set(.conversationChatTruncateOthers, newValue) }
    }

    /// The last scope chosen for a search.
    public var searchScope: SearchScope {
        get { SearchScope(rawValue: string(.searchScope)) ?? .folder }
        set { set(.searchScope, newValue.rawValue) }
    }

    public var showAvatars: Bool {
        get { bool(.showAvatars) }
        set { set(.showAvatars, newValue) }
    }

    public var monochromeAvatars: Bool {
        get { bool(.monochromeAvatars) }
        set { set(.monochromeAvatars, newValue) }
    }

    public var monospacePlainText: Bool {
        get { bool(.monospacePlainText) }
        set { set(.monospacePlainText, newValue) }
    }

    /// Message body zoom in percent, clamped to `textZoomMin…textZoomMax`.
    public var textZoom: Int {
        get { min(max(integer(.textZoom), Settings.textZoomMin), Settings.textZoomMax) }
        set { set(.textZoom, min(max(newValue, Settings.textZoomMin), Settings.textZoomMax)) }
    }

    // MARK: Sidebar state

    /// Folded-away nodes of the folder sidebar, one entry per node; the
    /// model owns the encoding and tolerates entries it cannot parse.
    public var collapsedFolders: [String] {
        get { stringList(.collapsedFolders) }
        set { set(.collapsedFolders, newValue) }
    }

    public var collapsedAccounts: [String] {
        get { stringList(.collapsedAccounts) }
        set { set(.collapsedAccounts, newValue) }
    }

    /// Folders pinned to the Favourites section, encoded like `collapsedFolders`.
    public var unifiedInbox: Bool {
        get { bool(.unifiedInbox) }
        set { set(.unifiedInbox, newValue) }
    }

    public var favouriteFolders: [String] {
        get { stringList(.favouriteFolders) }
        set { set(.favouriteFolders, newValue) }
    }

    // MARK: Tasks

    /// tasks-hide-done-days' range in the gschema.
    public static let tasksHideDoneDaysMax = 365

    /// The Calendar shows the Tasks view (macOS only, like Omarchy's key);
    /// written only when it changes.
    public var calendarTasksView: Bool {
        get { bool(.calendarTasksView) }
        set { if newValue != bool(.calendarTasksView) { set(.calendarTasksView, newValue) } }
    }

    /// "Tasks in Week and Month"; written only when it changes.
    public var tasksInCalendar: Bool {
        get { bool(.tasksInCalendar) }
        set { if newValue != bool(.tasksInCalendar) { set(.tasksInCalendar, newValue) } }
    }

    /// "Hide Done Tasks" in days (0 keeps them); a value outside the
    /// gschema's range is ignored, written only when it changes.
    public var tasksHideDoneDays: Int {
        get { integer(.tasksHideDoneDays) }
        set {
            guard (0...Self.tasksHideDoneDaysMax).contains(newValue), newValue != integer(.tasksHideDoneDays) else { return }
            set(.tasksHideDoneDays, newValue)
        }
    }

    /// Not Now of the offers to sync an account's calendar or contacts
    /// (`AccountServices`); written only when it changes.
    public var accountServicesDismissed: [String] {
        get { stringList(.accountServicesDismissed) }
        set {
            guard newValue != stringList(.accountServicesDismissed) else { return }
            set(.accountServicesDismissed, newValue)
        }
    }

    // MARK: Assistant

    /// Whether the Assistant menu is shown (the toolbar button, the Message
    /// menu's submenu, the attachment menu's item).
    public var assistantMenu: Bool {
        get { bool(.assistantMenu) }
        set { set(.assistantMenu, newValue) }
    }

    /// Where the Assistant menu opens Claude: the gschema enum
    /// AssistantTarget's nicks, read with `Assistant.parseTarget` (an
    /// unknown nick is Claude Desktop).
    ///
    /// In the App Store build In App reads as Claude Desktop and is never
    /// written: a value the DMG stored (carried over by the container
    /// migration) stays for a return to the DMG
    /// (`Distribution.allowsLocalAgents`). With an AI provider account as
    /// the provider In App exists there too (`assistantTargets`): the
    /// daemon runs the assistant, not a local agent.
    public var assistantTarget: Assistant.Target {
        get {
            let t = Assistant.parseTarget(string(.assistantTarget))
            return t == .app && !assistantTargets.contains(.app) ? .desktop : t
        }
        set {
            let t = Assistant.parseTarget(newValue.rawValue)
            if t == .app && !assistantTargets.contains(.app) { return }
            set(.assistantTarget, t.rawValue)
        }
    }

    /// The targets this build offers with the provider chosen
    /// (`Assistant.targets(for:provider:)`): In App in the DMG, and in the
    /// App Store build while `assistantProvider` names an `ai` account.
    public var assistantTargets: [Assistant.Target] {
        Assistant.targets(for: distribution, provider: assistantProvider)
    }

    /// The model of the assistant panel: the gschema enum AssistantModel's
    /// nicks, read with `Assistant.parseModel` (an unknown nick is Sonnet).
    public var assistantModel: Assistant.Model {
        get { Assistant.parseModel(string(.assistantModel)) }
        set { set(.assistantModel, Assistant.parseModel(newValue.rawValue).rawValue) }
    }

    /// The claude executable the panel runs; "" looks in the usual places
    /// (`ClaudeCodeLocator`).
    public var assistantClaudePath: String {
        get { string(.assistantClaudePath) }
        set { set(.assistantClaudePath, newValue) }
    }

    /// Whether the user allowed the panel to send mail to Claude (asked
    /// before the first question).
    public var assistantConsent: Bool {
        get { bool(.assistantConsent) }
        set { set(.assistantConsent, newValue) }
    }

    /// Whether the user allowed the board's triage to send the board's
    /// mail to Claude (asked before the first triage; withdrawn in
    /// Settings). The board's `assistant` preference follows it.
    public var boardTriageConsent: Bool {
        get { bool(.boardTriageConsent) }
        set { set(.boardTriageConsent, newValue) }
    }

    /// The model of the board's triage runs, apart from the panel's
    /// (`assistantModel`): the same nicks, read with `Assistant.parseModel`
    /// (an unknown nick is Sonnet).
    public var boardTriageModel: Assistant.Model {
        get { Assistant.parseModel(string(.boardTriageModel)) }
        set { set(.boardTriageModel, Assistant.parseModel(newValue.rawValue).rawValue) }
    }

    /// Board View: `Board.DefaultStyle`'s nicks, read with
    /// `Board.parseDefaultStyle` (an unknown or empty nick is Last Used).
    public var boardDefaultStyle: Board.DefaultStyle {
        get { Board.parseDefaultStyle(string(.boardDefaultStyle)) }
        set { set(.boardDefaultStyle, newValue.nick) }
    }

    /// The style the board was shown in last: `Board.Style`'s nicks, read
    /// with `Board.parseStyle` (an unknown or empty nick is the List).
    public var boardLastStyle: Board.Style {
        get { Board.parseStyle(string(.boardLastStyle)) }
        set { set(.boardLastStyle, newValue.nick) }
    }

    /// Open at Launch, read with `Board.parseStartChoice` (an unknown or
    /// empty nick is Mail).
    public var boardStartMode: Board.StartChoice {
        get { Board.parseStartChoice(string(.boardStartMode)) }
        set { set(.boardStartMode, newValue.nick) }
    }

    /// The mode shown last; an unknown nick is Mail.
    public var boardLastMode: Board.Mode {
        get { Board.parseMode(string(.boardLastMode)) ?? .mail }
        set { set(.boardLastMode, newValue.nick) }
    }

    /// Open at Launch as stored: `Board.StartChoice`'s nicks or
    /// "calendar" (the Calendar mode, docs/calendar.md §5.2), which
    /// `boardStartMode` reads as Mail until `Board.StartChoice` has it.
    public var boardStartModeNick: String {
        get { string(.boardStartMode) }
        set { set(.boardStartMode, newValue) }
    }

    /// The mode shown last as stored: `Board.Mode`'s nicks or "calendar".
    public var boardLastModeNick: String {
        get { string(.boardLastMode) }
        set { set(.boardLastMode, newValue) }
    }

    /// The settings key of `bar`'s arrangement.
    public static func key(_ bar: Toolbar.Bar) -> Key {
        switch bar {
        case .mail: .toolbarMail
        case .boardList: .toolbarBoardList
        case .boardFlow: .toolbarBoardFlow
        case .calendar: .toolbarCalendar
        }
    }

    /// `bar`'s arrangement, normalized (`Toolbar.normalize`: an empty or
    /// unreadable list is the default); writing stores `Toolbar.stored`,
    /// so the default is kept as nothing.
    public func toolbarLayout(_ bar: Toolbar.Bar) -> Toolbar.Layout {
        Toolbar.normalize(bar, stringList(Self.key(bar)))
    }

    public func setToolbarLayout(_ bar: Toolbar.Bar, _ layout: Toolbar.Layout) {
        set(Self.key(bar), Toolbar.stored(bar, layout))
    }

    /// What every toolbar's items show (`Toolbar.parseDisplayMode`: an
    /// unknown nick is icons only).
    public var toolbarDisplayMode: Toolbar.DisplayMode {
        get { Toolbar.parseDisplayMode(string(.toolbarDisplayMode)) }
        set { set(.toolbarDisplayMode, newValue.rawValue) }
    }

    /// The calendar's view (`Cal.parseView`: an unknown nick is Week).
    public var calendarView: Cal.View {
        get { Cal.parseView(string(.calendarView)).0 }
        set { set(.calendarView, newValue.nick) }
    }

    /// settings.Store.ContactsSuggestScope: Recipient Suggestions' scope;
    /// an unknown or empty stored value is `.account`, the default. A value
    /// outside `ContactBook.scopes` is not written.
    public var contactsSuggestScope: ContactSearchScope {
        get {
            let v = ContactSearchScope(string(.contactsSuggestScope))
            return ContactBook.scopes.contains(v) ? v : ContactBook.scopes[0]
        }
        set {
            guard ContactBook.scopes.contains(newValue), string(.contactsSuggestScope) != newValue.rawValue else { return }
            set(.contactsSuggestScope, newValue.rawValue)
        }
    }

    /// The board's saved account filter: the daemon's account id, "" for
    /// every account.
    public var boardAccountFilter: String {
        get { string(.boardAccountFilter) }
        set { set(.boardAccountFilter, newValue) }
    }

    /// The mode a new main window opens in (`Board.startMode` over
    /// `boardStartMode` and `boardLastMode`); Mail while the board is
    /// turned off.
    public func boardModeOnLaunch(boardEnabled: Bool) -> Board.Mode {
        Board.startMode(start: string(.boardStartMode), last: string(.boardLastMode), boardEnabled: boardEnabled)
    }

    /// The In App assistant's provider (docs/plans/ai-api.md D14):
    /// `Assistant.providerClaude`, `Assistant.providerChatGPT` or the id of
    /// an `ai` account, normalised (`Assistant.normalizeProvider`: an
    /// unknown value is Claude). In the App Store build the local agents
    /// read as Claude whatever was stored and are never written there; an
    /// account id passes.
    public var assistantProvider: String {
        get {
            let stored = Assistant.normalizeProvider(string(.assistantProvider))
            guard distribution.allowsLocalAgents || Assistant.isAccountProvider(stored) else { return Assistant.providerClaude }
            return stored
        }
        set {
            let value = Assistant.normalizeProvider(newValue)
            guard distribution.allowsLocalAgents || Assistant.isAccountProvider(value) || value == Assistant.providerClaude else { return }
            set(.assistantProvider, value)
        }
    }
    public var assistantCodexPath: String {
        get { string(.assistantCodexPath) }
        set { set(.assistantCodexPath, newValue) }
    }
    public var assistantChatGPTModel: String {
        get { string(.assistantChatGPTModel) }
        set { set(.assistantChatGPTModel, newValue) }
    }
    public var assistantChatGPTConsentVersion: Int {
        get { integer(.assistantChatGPTConsentVersion) }
        set { set(.assistantChatGPTConsentVersion, newValue) }
    }
    public var boardTriageChatGPTModel: String {
        get { string(.boardTriageChatGPTModel) }
        set { set(.boardTriageChatGPTModel, newValue) }
    }
    public var boardTriageChatGPTConsentVersion: Int {
        get { integer(.boardTriageChatGPTConsentVersion) }
        set { set(.boardTriageChatGPTConsentVersion, newValue) }
    }
    /// The consent of the provider in effect for the panel, the compose
    /// window and the suggested reply: Claude Code's `assistant-consent`,
    /// ChatGPT's version key. An AI provider account keeps its consent in
    /// the daemon (`AIConfig.consent`, `AssistantProvider.hasConsent` /
    /// `acceptConsent`), so here it reads false and writes nothing: no
    /// gschema key is ever set for an account (docs/plans/ai-api.md §14).
    public var selectedAssistantConsent: Bool {
        get {
            switch Assistant.sourceOf(assistantProvider) {
            case .chatgpt: return assistantChatGPTConsentVersion == 1
            case .account: return false
            case .claude: return assistantConsent
            }
        }
        set {
            switch Assistant.sourceOf(assistantProvider) {
            case .chatgpt: assistantChatGPTConsentVersion = newValue ? 1 : 0
            case .account: break
            case .claude: assistantConsent = newValue
            }
        }
    }
    /// The board's consent of the provider in effect; over an AI provider
    /// account the board's consent is the account's (one consent for the
    /// panel and the board), kept in the daemon: false here, no key.
    public var selectedBoardConsent: Bool {
        get {
            switch Assistant.sourceOf(assistantProvider) {
            case .chatgpt: return boardTriageChatGPTConsentVersion == 1
            case .account: return false
            case .claude: return boardTriageConsent
            }
        }
        set {
            switch Assistant.sourceOf(assistantProvider) {
            case .chatgpt: boardTriageChatGPTConsentVersion = newValue ? 1 : 0
            case .account: break
            case .claude: boardTriageConsent = newValue
            }
        }
    }

    // MARK: Change notification

    /// Calls `f` whenever `key` changes, from any source. The handler may
    /// cancel its own token.
    public func onChange(_ key: Key, _ f: @escaping @MainActor () -> Void) -> ChangeToken {
        ChangeToken(hub: hub, key: key, id: hub.add(key, f))
    }

    // MARK: Storage

    private func bool(_ key: Key) -> Bool {
        defaults.bool(forKey: key.rawValue)
    }

    private func integer(_ key: Key) -> Int {
        defaults.integer(forKey: key.rawValue)
    }

    private func string(_ key: Key) -> String {
        defaults.string(forKey: key.rawValue) ?? ""
    }

    /// Always a fresh array (a value type), so a caller may keep and
    /// mutate it without touching the store.
    private func stringList(_ key: Key) -> [String] {
        defaults.stringArray(forKey: key.rawValue) ?? []
    }

    /// Stores a value that differs from the current one; an unchanged
    /// write is not a change and fires no handler (as GSettings does).
    private func set(_ key: Key, _ value: Bool) {
        guard value != bool(key) else { return }
        defaults.set(value, forKey: key.rawValue)
    }

    private func set(_ key: Key, _ value: Int) {
        guard value != integer(key) else { return }
        defaults.set(value, forKey: key.rawValue)
    }

    private func set(_ key: Key, _ value: String) {
        guard value != string(key) else { return }
        defaults.set(value, forKey: key.rawValue)
    }

    private func set(_ key: Key, _ value: [String]) {
        guard value != stringList(key) else { return }
        defaults.set(value, forKey: key.rawValue)
    }
}

/// The handler table, separate from `Settings` so the KVO observer can
/// reach it without a reference to the partly initialised settings object.
@MainActor
final class ChangeHub {
    private var handlers: [Settings.Key: [Int: @MainActor () -> Void]] = [:]
    private var nextID = 0

    func add(_ key: Settings.Key, _ f: @escaping @MainActor () -> Void) -> Int {
        let id = nextID
        nextID += 1
        handlers[key, default: [:]][id] = f
        return id
    }

    func remove(_ key: Settings.Key, _ id: Int) {
        handlers[key]?[id] = nil
    }

    func fire(_ key: Settings.Key) {
        // Copy first: a handler may remove itself.
        let fs = (handlers[key] ?? [:]).sorted { $0.key < $1.key }.map(\.value)
        for f in fs {
            f()
        }
    }
}

/// Observes the keys on `UserDefaults` through KVO (hyphenated key names
/// are ordinary KVC keys there) and forwards each change; it removes itself
/// when it goes away with its `Settings`.
private final class DefaultsObserver: NSObject {
    private let defaults: UserDefaults
    private let keys: [String]
    private let fire: @Sendable (String) -> Void

    init(defaults: UserDefaults, keys: [String], fire: @escaping @Sendable (String) -> Void) {
        self.defaults = defaults
        self.keys = keys
        self.fire = fire
        super.init()
        for key in keys {
            defaults.addObserver(self, forKeyPath: key, options: [.new], context: nil)
        }
    }

    deinit {
        for key in keys {
            defaults.removeObserver(self, forKeyPath: key)
        }
    }

    override func observeValue(forKeyPath keyPath: String?, of object: Any?, change: [NSKeyValueChangeKey: Any]?, context: UnsafeMutableRawPointer?) {
        guard let keyPath else { return }
        fire(keyPath)
    }
}
