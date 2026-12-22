// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The glue between the shell and the parts that plug into it: the mailbox
/// controller and its sidebar, the status bar, the settings window, the
/// account wizard and the desktop notifications. The counterpart of what
/// window.New wires up in Go, plus the list, the reader, the actions and
/// compose.
@MainActor
final class Integration {
    let state: AppState
    let sync: SyncController
    let mailbox: MailboxController
    let sidebar: FolderSidebarViewController
    /// The status line and its popover (window.blp `status_button`, at the
    /// bottom of the window here).
    let statusBar: StatusBarViewController
    /// The drafts an assistant left: the status bar's hint
    /// (waiting_drafts.go).
    let waitingDrafts: WaitingDraftsController
    let notifications: NotificationService
    /// Reading: the message list, the loaded-message cache, the reader
    /// pane and the message windows (window.go's list and pane halves).
    let list: ListController
    let listView: MessageListViewController
    let cache: MessageCache
    let windows: MessageWindows
    let reader: MessageViewController
    /// The reading pane: `reader`, or the whole conversation of a selected
    /// conversation row (ConversationController, Integration+Conversation).
    let conversation: ConversationController
    let readingPane: ReadingPaneViewController
    /// The actions: the RPC half (actions.go, outbox.go, remote.go,
    /// compose_open.go) and its AppKit half behind `MessageActions` /
    /// `MessageActionDelegate`.
    let actions: ActionsController
    let messageActions: MessageActionsController
    /// Compose: windows, drafts, the recipient completion
    /// (compose/manager.go), with the WebKit editor behind `EditorView`.
    let compose: ComposeManager
    /// The assistant panel of the main window (ui/internal/assistant, the
    /// In App target): its controller, its view and its wiring.
    let assistantPanel: AssistantPanelHost

    private(set) weak var mainWindow: MainWindowController?
    /// Toasts over the main window's message pane (window.go `Toast`).
    let mainToast: @MainActor (String) -> Void
    private var tokens: [NotificationHub.Token] = []
    /// Whether the message pane shows the "No Accounts" page (window.blp
    /// `no-accounts`) instead of the reader.
    private var showingNoAccounts = false
    /// The message of a notification clicked before the connection to the
    /// daemon was up (`Integration+Notifications.swift`).
    var notifiedPending: (account: AccountID, message: MessageID)?
    /// The invitations answered from a notification (Accept, Remove from
    /// Calendar) until the daemon answers (`Integration+Calendar.swift`).
    var notifiedAnswers: [InvitationController] = []
    /// The banners across the top of the main window (the update check's,
    /// the sync group's), made by the first that installs one
    /// (`bannerStack()`).
    var banners: MainBannerStack?
    /// Removes the sync group's bar from the group's observers.
    var syncBarObserver: (@MainActor () -> Void)?

    init(state: AppState, mainWindow: MainWindowController) {
        self.state = state
        self.mainWindow = mainWindow
        // The controllers' toasts go over the main window's message pane,
        // whatever window is key (window.go `Toast`); a window-local
        // action toasts in its own window through the router.
        let toasts = state.toasts
        let mainToast: @MainActor (String) -> Void = { [weak mainWindow] text in
            if let mainWindow {
                mainWindow.toasts.show(text)
            } else {
                toasts.show(text)
            }
        }
        self.mainToast = mainToast
        sync = SyncController()
        mailbox = MailboxController(client: state.client, settings: state.settings, sync: sync, toast: mainToast)
        sidebar = FolderSidebarViewController(mailbox: mailbox)
        statusBar = StatusBarViewController(sync: sync, mailbox: mailbox)
        waitingDrafts = WaitingDraftsController(mailbox: mailbox)
        // The main window showing the board does not count as looking at
        // the folder (`Board.viewsMail`).
        notifications = NotificationService(settings: state.settings) { [weak mainWindow] in
            mainWindow?.viewsMail ?? false
        }

        list = ListController(mailbox: mailbox, settings: state.settings)
        mainWindow.developmentList = list
        mainWindow.developmentMailbox = mailbox
        listView = MessageListViewController(
            list: list, mailbox: mailbox, connection: state.connection, settings: state.settings)
        cache = MessageCache(client: state.client, toast: mainToast)
        windows = MessageWindows(state: state, cache: cache)
        reader = windows.makePaneView()
        conversation = ConversationController(list: list, cache: cache)
        readingPane = ReadingPaneViewController(
            reader: reader,
            conversation: ConversationHostViewController(state: state, cache: cache, controller: conversation))
        actions = ActionsController(mailbox: mailbox, list: list, cache: cache, settings: state.settings, toast: mainToast)
        messageActions = MessageActionsController(
            state: state, actions: actions, list: list, cache: cache, windows: windows
        ) { [weak mainWindow] in mainWindow?.window }
        compose = ComposeManager(state: state) { ComposeEditorView() }
        assistantPanel = AssistantPanelHost(
            state: state, list: list, actions: actions, messageActions: messageActions, mainWindow: mainWindow)

        mainWindow.install(sidebar: sidebar)
        mainWindow.install(list: listView)
        mainWindow.install(message: reader)
        mainWindow.install(statusBar: statusBar)
        mainWindow.install(assistant: assistantPanel.viewController)
        // Back from the board with nothing to give the keyboard back to.
        mainWindow.mailFocusFallback = { [weak listView] in
            listView?.focusList()
        }
        wireConnection()
        wireNotifications()
        wireCalendarNotifications()
        wireTaskNotifications()
        wireMailbox()
        wireStatusBar()
        wireReading()
        wireActions()
        wireAssistantPanel()
        wireHooks()
        compose.install(into: state)
        wireJira()
        wireConversation()
        wireBoard()
        wireCRM()
        wireContacts()
        wireUpdates()
        wireSyncGroup()
        wireSignatures()
    }

    /// window.go 337-360 and 411-433: the toolbar and menu act on the
    /// selection, every message view (pane and windows) on its message;
    /// the list's mark-read timer and its action-flag changes feed back.
    private func wireActions() {
        windows.delegate = messageActions
        mainWindow?.messageActions = messageActions
        list.onMarkRead = { [weak self] ids in
            self?.actions.setSeen(ids, true)
        }
        list.onActionFlagsChanged = { [weak self] _ in
            self?.mainWindow?.mailToolbar.validateVisibleItems()
            // The selection changed, maybe after the daemon answered.
            self?.mainWindow?.refreshTouchBar()
        }
        // The context menus (ui/internal/contextmenu): a message's acts on
        // the selection a right click made, a folder's on the folder.
        listView.contextMenu = { [weak self] in
            guard let self else { return nil }
            return MessageContextMenu.make(
                state: self.state, mailbox: self.mailbox, rows: self.list.selectedRows, flags: self.messageActions.flags)
        }
        mainWindow?.setMoveToMenu { [weak self] in
            guard let self else { return nil }
            return MessageContextMenu.moveToMenu(mailbox: self.mailbox, rows: self.list.selectedRows)
        }
        sidebar.onMarkFolderRead = { [weak self] k in
            self?.actions.markFolderRead(k)
        }
        sidebar.onEmptyFolder = { [weak self] k in
            self?.actions.emptyFolder(k, parent: self?.mainWindow?.window)
        }
        // Mail rules (AppRules): Apply Rules… of a folder, enabled when an
        // enabled rule runs on the account's mail.
        sidebar.onApplyRules = { [weak self] k, name in
            guard let self else { return }
            self.state.rules.apply(k, folderName: name, on: self.mainWindow?.window)
        }
        sidebar.rulesApply = { [weak self] account in
            self?.state.rules.controller.applies(to: account) ?? false
        }
        state.rules.currentAccount = { [weak self] in self?.mailbox.model.selected?.account }
        state.hooks.composeFrom = { [weak self] in
            guard let self else { return nil }
            return Capabilities.newMessageFrom(
                self.mailbox.model.accounts, folder: self.mailbox.model.selected?.account,
                message: self.list.selectedRow?.message.accountId)
        }
        state.rules.liveFolders = { [weak self] in self?.mailbox.model.folders ?? [:] }
        // Undo of moves (ActionsController+Undo): the toast with its button
        // over the main window's content (Mail or Board), ⌘Z through the
        // window's Edit ▸ Undo, never in the Calendar.
        actions.showUndoToast = { [weak self] text, button, undo in
            guard let toasts = self?.mainWindow?.toasts else {
                self?.mainToast(text)
                return
            }
            toasts.showUndo(text, button: button, onUndo: undo)
        }
        actions.dismissUndoToast = { [weak self] in
            self?.mainWindow?.toasts.dismissUndo()
        }
        if let window = mainWindow?.window as? MainWindow {
            window.mailUndoState = { [weak self] in
                guard let self, let mode = self.mainWindow?.mode, mode != .calendar else { return nil }
                return self.actions.canUndo
            }
            window.onMailUndo = { [weak self] in
                self?.actions.undoLast()
            }
        }
    }

    /// The assistant panel follows the list's selection, after the reader
    /// (the handler `wireReading` installed keeps running first); the
    /// Assistant menus run in the panel while In App is the target.
    private func wireAssistantPanel() {
        messageActions.assistant.panel = assistantPanel
        let reading = listView.onSelectedMessageChanged
        listView.onSelectedMessageChanged = { [weak self] summary in
            reading?(summary)
            self?.assistantPanel.followSelection()
        }
        // The quick action Summarize Unread in This Folder acts on the
        // sidebar's folder, under the Assistant menu item's condition, and
        // follows it wherever the list's title does (a folder selected, a
        // search, the folders known).
        let panelView = assistantPanel.viewController
        panelView.unreadFolderAvailable = { [weak self] in
            self?.messageActions.canSummarizeUnread ?? false
        }
        panelView.onSummarizeUnread = { [weak self] in
            self?.messageActions.assistant.summarizeUnreadInPanel()
        }
        let title = mailbox.onListTitleChanged
        mailbox.onListTitleChanged = { [weak panelView] t, s in
            title?(t, s)
            panelView?.updateQuickActions()
        }
        panelView.updateQuickActions()
    }

    // MARK: Wiring

    /// window.go `showConnectionState`: the mailbox, which tells the status
    /// line first and loads accounts and the sync status once connected.
    /// Until the connection reports anything the line says the first
    /// attempt is underway; a window made later starts from the state the
    /// hub knows.
    private func wireConnection() {
        let hub = state.notifications
        sync.setConnection(hub.connectionState)
        // Every minute, so "Up to date · 15:04" becomes a date the next day.
        sync.startRefreshing()
        tokens.append(hub.addConnectionState { [weak self] s in
            guard let self else { return }
            self.mailbox.handleConnection(s)
            self.waitingDrafts.handleConnection(s)
            if case .connected = s {
                self.openPendingNotified()
            }
            // After the mailbox: the list's banner and its own reaction
            // (collapse loading rows, drop late replies) follow the model.
            self.listView.showConnectionState(s)
        })
    }

    /// window.go: the selection drives the reader, activation opens a
    /// window, the auth banner's button opens the settings or signs the
    /// account in again, and an outbox
    /// change re-fetches every view showing a message of that account
    /// (outbox.go `refreshOutboxViews`).
    private func wireReading() {
        listView.onSelectedRowChanged = { [weak self] row in
            self?.readingPane.show(row)
        }
        list.onSeveralSelected = { [weak self] n in
            self?.readingPane.showSelection(count: n)
        }
        listView.onActivateMessage = { [weak self] summary in
            self?.windows.openMessage(summary)
        }
        // The rows of drafts without a copy yet are read from the model.
        cache.pendingDraft = { [weak self] id in self?.mailbox.model.pendingDraft(id) }
        list.onPendingDraftsListed = { [weak self] in self?.cache.evictPendingDrafts() }
        list.onActivateDraft = { [weak self] summary in
            self?.actions.openDraft(summary.id)
        }
        listView.onAuthBannerButton = { [weak self] in
            self?.authBannerButton()
        }
        listView.onCertBannerButton = { [weak self] in
            self?.certBannerButton()
        }
        list.onOutboxRefreshed = { [weak self] account in
            guard let self else { return }
            for view in self.windows.views {
                guard let current = view.current, current.accountId == account,
                      self.mailbox.model.inOutbox(current) else { continue }
                self.cache.refetch(current) { _ in }
            }
        }
    }

    /// The sign-in banner's button (sync.go `onAuthBannerButton`):
    /// `signInAgain` for the banner's account and its reason; the
    /// preferences for an account the banner has no route for (GNOME Online
    /// Accounts, whose panel does not exist on macOS, a keyring failure).
    private func authBannerButton() {
        switch sync.authBannerAction {
        case .editAccount(let id, let reason)?:
            signInAgain(.password, reason: reason, accountId: id)
        case .signInAgain(let id, _)?:
            signInAgain(.oauth, reason: 0, accountId: id)
        default:
            state.hooks.openPreferences?()
        }
    }

    /// Repairs the sign-in of account `id` the way it signs in, after a
    /// failure with `reason` (the banner's notify.authRequired reason, or
    /// the code of the error of the account's authRequired state; 0 when
    /// unknown) (sync.go `signInAgain`): the account's edit wizard asking
    /// for the password when it is missing or refused (`editsPassword`),
    /// the browser for the daemon's own sign-in (the sign-in banner's page
    /// as the fallback when it is up for this account), the preferences
    /// otherwise (GNOME Online Accounts has no panel here).
    private func signInAgain(_ kind: SignInKind, reason: ErrorCode, accountId id: AccountID) {
        // An AI provider account's key is replaced in its own dialog (GTK
        // sync.go `signInAgain`), never the mail wizard.
        if let a = mailbox.model.account(id), a.config.protocolKind == .ai {
            state.hooks.editAIAccount?(a, true)
            return
        }
        // A Jira account signs in with a token, like a password: `editAccount`
        // opens its own assistant (`accountEditor`) asking for it.
        if editsPassword(kind, reason), mailbox.model.account(id) != nil {
            editAccount(id, requestPassword: reason)
            return
        }
        guard kind == .oauth else {
            state.hooks.openPreferences?()
            return
        }
        var fallback: String?
        if case .signInAgain(let banner, let url)? = sync.authBannerAction, banner == id {
            fallback = url
        }
        signIn(accountId: id, fallback: fallback)
    }

    /// Signs account `id` of the browser sign-in in again (sync.go
    /// `signInAgain` / `signInInBrowser`): a fresh session and its page in
    /// the browser, or `fallback` (the notification's page) when the daemon
    /// cannot start one. The daemon completes the sign-in by itself.
    private func signIn(accountId id: AccountID, fallback: String?) {
        let client = state.client
        Task { [weak self] in
            guard let self else { return }
            switch await self.sync.requestSignInURL(client: client, accountId: id, fallbackURL: fallback) {
            case .open(let url):
                openInBrowser(url) { [weak self] text in self?.mainToast(text) }
            case .failed(let text):
                self.mainToast(text)
            }
        }
    }

    /// The certificate banner's "Edit Account…" (sync.go
    /// `onCertBannerButton`): `editAccount` for the banner's account.
    private func certBannerButton() {
        guard let id = sync.certBannerAccount else { return }
        editAccount(id)
    }

    /// The wizard in edit mode for account `id` (sync.go `editAccount`: the
    /// banners, an account's row in the status popover), as a sheet on the
    /// main window, where the connection test shows a refused certificate
    /// and offers to trust it. With `requestPassword` it opens on the
    /// identity page asking for the password (`WizardController
    /// .requestPassword`). The sidebar and the banners follow
    /// notify.accountsChanged and notify.syncState after the save.
    private func editAccount(_ id: AccountID, requestPassword: ErrorCode? = nil) {
        guard let account = mailbox.model.account(id), let parent = mainWindow?.window else { return }
        if accountEditor(account) == .jira {
            // Its token, asked for with the same reason (Integration+Jira).
            editJiraAccount(account, parent: parent, requestToken: requestPassword)
            return
        }
        if Integrations.rowFor(account).editor == .storage {
            // A web storage account signs in again in its own assistant
            // (sync.go `editAccount`, `signInAgain`).
            StorageWizardWindowController.present(
                from: parent, client: state.client, editing: account, confirmTrust: Self.confirmTrust(state.alerts)
            ) { _, _ in }
            return
        }
        AccountWizardController.present(
            from: parent, client: state.client, editing: account, requestPassword: requestPassword,
            confirmTrust: Self.confirmTrust(state.alerts)
        ) { _, _ in }
    }

    /// The status popover's rows (status.go `onStatusAction`, `showOutbox`):
    /// the popover has closed already; a dialog, the browser or the list
    /// takes over.
    private func wireStatusBar() {
        statusBar.onAction = { [weak self] st in
            self?.statusAction(st)
        }
        statusBar.onShowOutbox = { [weak self] acc in
            guard let self, self.mailbox.model.outboxKey(acc) != nil else { return }
            self.showInList { $0.showOutbox(acc) }
        }
        // waiting_drafts.go `openWaitingDrafts`: the one draft opens in the
        // compose window, several show the Drafts folder of the newest one's
        // account.
        statusBar.onWaitingDrafts = { [weak self] in
            guard let self else { return }
            switch PendingDraft.waitingOpens(self.waitingDrafts.drafts) {
            case .draft(let d)?:
                self.actions.editThreadDraft(d)
            case .folder(let acc)?:
                guard self.mailbox.model.folderByRole(acc, .drafts) != nil else { return }
                self.showInList { $0.showDrafts(acc) }
            case nil:
                break
            }
        }
        statusBar.attachWaiting(waitingDrafts)
    }

    /// Shows a folder the status bar leads to. It shows in the list: the
    /// board gives way to the mail first, so the list that then shows the
    /// folder gets the keyboard.
    private func showInList(_ select: (MailboxController) -> Bool) {
        if let mainWindow {
            mainWindow.setMode(Board.mode(for: .showOutbox, current: mainWindow.mode))
        }
        _ = select(mailbox)
        // GTK shows the content pane (outerSplit.SetShowContent); here a
        // list folded by a narrow window unfolds, or only the title would
        // change.
        if let split = mainWindow?.split, split.isListCollapsed {
            split.toggleMessageList(nil)
        }
    }

    /// Runs the action of an account's row in the status popover (status.go
    /// `onStatusAction`): check or try again, sign in (`signInAgain`, as the
    /// banner does: the edit wizard asking for a missing or refused
    /// password, the browser, or the preferences), or the account
    /// assistant.
    private func statusAction(_ st: AccountStatus) {
        switch st.action {
        case .check, .retry:
            mailbox.triggerSync(accountId: st.account)
        case .signIn:
            signInAgain(st.signIn, reason: st.reason, accountId: st.account)
        case .edit:
            editAccount(st.account)
        case .noAction:
            break
        }
    }

    /// The account wizard's "Trust This Certificate?" through the shell's
    /// alerts.
    static func confirmTrust(_ alerts: any Alerts) -> WizardConfirmTrust {
        { window, p in
            await alerts.confirmTrustCertificate(
                on: window, heading: p.heading, body: p.body, details: p.details, confirmLabel: p.confirmLabel)
        }
    }

    /// window/notify.go `handleNotification`, and the withdrawal of
    /// outdated desktop notifications: the mailbox decides which, the
    /// service removes them; the main window becoming key counts as viewing
    /// the selected folder (window.go, `is-active`).
    private func wireNotifications() {
        let hub = state.notifications
        tokens.append(hub.addNewMessage { [weak self] n in
            guard let self else { return }
            // GTK order: the desktop notification first, then the list.
            if self.notifications.deliver(n) {
                self.mailbox.recordNotification(n)
            }
            self.mailbox.handleNewMessage(n)
        })
        mailbox.onWithdrawNotifications = { [weak self] identifiers in
            self?.notifications.withdraw(identifiers)
        }
        mailbox.isMainWindowKey = { [weak self] in
            self?.mainWindow?.viewsMail ?? false
        }
        mainWindow?.onBecomeKey = { [weak self] in
            self?.mailbox.withdrawViewedNotifications()
        }
        notifications.onActivate = { [weak self] target in
            guard let self else { return }
            guard let target else {
                self.state.showMainWindow()
                return
            }
            self.openNotifiedMessage(account: target.account, id: target.message)
        }
        tokens.append(hub.addSyncState { [weak self] s in
            self?.mailbox.handleSyncState(s)
        })
        tokens.append(hub.addAuthRequired { [weak self] a in
            self?.mailbox.handleAuthRequired(a)
        })
        tokens.append(hub.addAccountsChanged { [weak self] in
            self?.mailbox.handleAccountsChanged()
        })
        tokens.append(hub.addDraftsChanged { [weak self] d in
            self?.mailbox.handleDraftsChanged(d)
            self?.waitingDrafts.refresh()
        })
    }

    /// window.go `refreshListTitle`: the selected folder is the window's
    /// title and its counts the subtitle.
    private func wireMailbox() {
        mailbox.onListTitleChanged = { [weak self] title, subtitle in
            guard let self else { return }
            self.mainWindow?.folderTitle = title
            self.mainWindow?.folderSubtitle = subtitle
        }
        mailbox.onAccountsLoaded = { [weak self] _ in
            // Calendar-only CalDAV accounts alone are no account in Mail
            // (`MailboxController.hasAccounts`, set before the call).
            guard let self else { return }
            self.showNoAccountsPage(!self.mailbox.hasAccounts)
            self.waitingDrafts.refresh()
        }
    }

    /// The application-level entry points (ui/main.go `addActions`).
    private func wireHooks() {
        let state = state
        state.hooks.checkForNewMail = { [weak self] in
            self?.mailbox.triggerSync()
        }
        state.hooks.setMessageFilter = { [weak self] f in
            self?.list.setListFilter(f)
        }
        state.hooks.messageFilter = { [weak self] in
            self?.list.listFilter ?? .all
        }
        // The toolbar search field drives the list's search (search.go).
        state.hooks.searchActive = { [weak self] in
            self?.list.searchActive ?? false
        }
        mainWindow?.onSearchText = { [weak self] text in
            self?.list.setSearchText(text)
        }
        mainWindow?.onSearchReturn = { [weak self] text in
            self?.list.activateSearch(text)
        }
        state.hooks.openPreferences = { [weak state] in
            guard let state else { return }
            Integration.showPreferences(state)
        }
        // The Assistant menu's "Set Up the Assistant…".
        state.hooks.openAISettings = { [weak state] in
            guard let state else { return }
            Integration.showPreferences(state).select(.ai)
        }
        PreferencesHooks.install(in: state)
        state.hooks.addAccount = { [weak self] window in
            guard let self, let parent = window ?? self.mainWindow?.window else { return }
            // The sidebar reloads on notify.accountsChanged; nothing to do here.
            AccountWizardController.present(
                from: parent, client: self.state.client, confirmTrust: Self.confirmTrust(self.state.alerts)
            ) { _, _ in }
        }
    }

    /// Opens the settings window (or brings it to the front) with what
    /// its pages need from the application.
    @discardableResult
    static func showPreferences(_ state: AppState) -> PreferencesWindowController {
        let c = PreferencesWindowController.show(
            client: state.client, settings: state.settings, bridge: state.paths.mcpBridge?.path,
            assistant: state.assistant, claudeDesktop: state.claudeDesktop,
            confirmRestart: { window in
                let t = Assistant.restartTexts()
                return await state.alerts.confirm(
                    on: window, heading: t.heading, body: t.body, confirmLabel: t.restart, declineLabel: t.later)
            },
            triage: state.triage,
            confirmTriage: { window in
                await state.confirmTriageConsent(on: window)
            },
            confirmRemoval: { window, c in
                let answer = await state.alerts.confirmDestructiveExtra(
                    on: window, heading: c.heading, body: c.body, confirmLabel: c.confirmLabel,
                    extraLabel: c.extraLabel, extraDefault: c.extraDefault)
                return (confirmed: answer.confirmed, deleteLocalData: answer.extra)
            },
            confirmTrust: Integration.confirmTrust(state.alerts)
        )
        c.aiPane.configureProfile(state.profile)
        c.integrationsPane.configure(notifications: state.notifications)
        c.integrationsPane.websiteFeatures = { window in WebsiteFeaturesDialog.show(for: window, state: state) }
        c.contactsPane.configure(state.contacts)
        c.rulesPane.configure(state.rules)
        c.syncPane.configure(state.syncGroup)
        if state.settings.distribution.offersUpdates {
            c.generalPane.configureUpdates(state.updates)
        }
        c.securityPane.configure(state: state)
        return c
    }

    // MARK: No Accounts page

    /// window.blp `no-accounts`: shown in the message pane instead of
    /// "No Message Selected" while account.list is empty. Under the button
    /// for a mail account sits the one for an issue tracker (the Jira
    /// assistant), as in the GTK window.
    private func showNoAccountsPage(_ show: Bool) {
        guard show != showingNoAccounts, let mainWindow else { return }
        showingNoAccounts = show
        if show {
            let page = StatusPageViewController(
                illustration: .icon("system-users-symbolic"),
                title: L10n.T("No Accounts"),
                description: L10n.T("Add a mail account to start reading and sending mail."))
            let button = NSButton(title: mn(L10n.T("_Add Account…")), target: self, action: #selector(addAccount(_:)))
            button.bezelStyle = .rounded
            button.controlSize = .large
            button.bezelColor = .controlAccentColor
            button.keyEquivalent = "\r"
            let jira = NSButton(
                title: mn(Jira.wizardTexts().addMenu), target: self, action: #selector(addJiraAccount(_:)))
            jira.bezelStyle = .rounded
            jira.controlSize = .large
            // A CalDAV calendar is an account of its own (docs/calendar.md §5.8).
            let caldav = NSButton(
                title: Cal.Prefs.addCalDAV, target: self, action: #selector(addCalDAVCalendar(_:)))
            caldav.bezelStyle = .rounded
            caldav.controlSize = .large
            var views: [NSView] = [button, jira, caldav]
            // The first run's note about the update check (updates.WizardNote),
            // only where the app checks (`Distribution.offersUpdates`).
            if state.settings.distribution.offersUpdates {
                let note = NSTextField(wrappingLabelWithString: Updates.wizardNote)
                note.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
                note.textColor = .secondaryLabelColor
                note.alignment = .center
                note.isSelectable = false
                note.preferredMaxLayoutWidth = 360
                note.widthAnchor.constraint(lessThanOrEqualToConstant: 360).isActive = true
                views.append(note)
            }
            let buttons = NSStackView(views: views)
            buttons.orientation = .vertical
            buttons.alignment = .centerX
            buttons.spacing = 12
            buttons.setCustomSpacing(20, after: caldav)
            page.statusPage.setChild(buttons)
            mainWindow.install(message: page)
        } else {
            // The reader shows "No Message Selected" itself while nothing
            // is selected.
            mainWindow.install(message: readingPane)
        }
    }

    @objc private func addAccount(_ sender: Any?) {
        state.hooks.addAccount?(mainWindow?.window)
    }

    @objc private func addJiraAccount(_ sender: Any?) {
        state.hooks.addJiraAccount?(mainWindow?.window)
    }

    @objc private func addCalDAVCalendar(_ sender: Any?) {
        state.showAddCalDAVCalendar(from: mainWindow?.window)
    }
}
