// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Package window builds the main application window from the Blueprint
// definition in data/ui/window.blp and wires it to the RPC client.
//
// The UI is a thin client: it displays what the backend returns and sends
// commands. No mail logic lives here (see CLAUDE.md rule 1).
package window

import (
	"context"
	"encoding/json"
	"log/slog"
	"sync"
	"time"

	"github.com/diamondburned/gotk4-adwaita/pkg/adw"
	"github.com/diamondburned/gotk4/pkg/gdk/v4"
	"github.com/diamondburned/gotk4/pkg/gio/v2"
	"github.com/diamondburned/gotk4/pkg/glib/v2"
	"github.com/diamondburned/gotk4/pkg/gtk/v4"

	"github.com/schotek/malachi/backend/pkg/api"
	"github.com/schotek/malachi/ui/data"
	"github.com/schotek/malachi/ui/internal/assistant"
	"github.com/schotek/malachi/ui/internal/board"
	"github.com/schotek/malachi/ui/internal/boardtriage"
	"github.com/schotek/malachi/ui/internal/calendar"
	"github.com/schotek/malachi/ui/internal/client"
	"github.com/schotek/malachi/ui/internal/compose"
	"github.com/schotek/malachi/ui/internal/conversation"
	"github.com/schotek/malachi/ui/internal/htmlview"
	"github.com/schotek/malachi/ui/internal/i18n"
	"github.com/schotek/malachi/ui/internal/maildate"
	"github.com/schotek/malachi/ui/internal/quickreply"
	"github.com/schotek/malachi/ui/internal/rulesctl"
	"github.com/schotek/malachi/ui/internal/settings"
	"github.com/schotek/malachi/ui/internal/signin"
	"github.com/schotek/malachi/ui/internal/sound"
	"github.com/schotek/malachi/ui/internal/undo"
	"github.com/schotek/malachi/ui/internal/widget"
)

// reconnectInterval is how often the UI retries a dead backend socket.
const reconnectInterval = 5 // seconds

// Window is the main three-pane window.
type Window struct {
	*adw.ApplicationWindow

	app      *adw.Application
	client   *client.Client
	starter  Starter
	log      *slog.Logger
	settings *settings.Store
	compose  *compose.Manager
	// assist is the application's Assistant state (assistant.go), and
	// assistantPanel the panel it may show (assistant_panel.go).
	assist         *Assistant
	assistantPanel *assistantPanel
	// syncGroup is the application's sync group (syncgroup.go): its bar,
	// its sheets, Preferences → Sync and the shared settings.
	syncGroup *syncGroup
	// findingDrafts are the drafts the panel's Open Draft looks up
	// (openSavedDraft).
	findingDrafts map[api.DraftID]bool

	// model caches what the backend returned; the widgets are built from it.
	model mailModel

	// rows are the message list rows by key (a message, or a conversation
	// in grouped mode), kept so appearance settings and flag changes can be
	// pushed to them.
	rows          map[listKey]*widget.MessageRow
	dateFolder    folderKey
	dateCollapsed map[maildate.Group]bool
	dateButtons   map[maildate.Group]*gtk.Button
	dateWeekStart time.Weekday

	// folderRows are the sidebar rows by folder and section (header rows
	// are not kept).
	folderRows map[rowKey]*folderRow

	// reselecting is set while Go code selects or removes list rows itself
	// (rebuilds, restoring the selection); the row-selected handlers ignore
	// those signals so they only react to the user.
	reselecting bool
	// lastSelected are the keys selected when the selection last changed
	// (selection.go): the row a change added is the one not among them.
	lastSelected []listKey
	// selectionPage is the message stack's page while several rows are
	// selected (selection.go); forwardingMany is set while the forward of
	// several of them is being prepared.
	selectionPage  *adw.StatusPage
	forwardingMany bool

	// savingCollapse and savingFavourites are set while this window writes
	// the sidebar's fold state or its pinned folders, so it does not treat
	// its own settings change as somebody else's.
	savingCollapse   bool
	savingFavourites bool

	// loaded caches message.get / message.body results (bounded; see
	// message_view.go).
	loaded map[api.MessageID]*loadedMessage

	// composing holds the messages whose reply or forward the backend is
	// preparing (compose_open.go), so a second click opens no second
	// window.
	composing map[api.MessageID]bool

	// openMessages tracks stand-alone message windows so a second
	// double-click raises the existing window instead of opening another.
	openMessages map[api.MessageID]*MessageWindow
	// notifiedPending is the message of a notification clicked before
	// the connection to the daemon was up (notify_open.go).
	notifiedPending *notifiedTarget

	// openEmbedded tracks the windows of attached messages (embedded.go),
	// by containing message and part, for the same reason.
	openEmbedded map[embeddedKey]*EmbeddedWindow

	// downloads are the message.download calls in flight (download.go), one
	// per message; they are started and joined off the main loop, hence
	// the mutex.
	downloadsMu sync.Mutex
	downloads   map[api.MessageID]*downloadCall
	// spinning holds the messages whose chips show the download spinner,
	// spinTimers the delays before it appears; savingAll the messages whose
	// Save All runs. Main loop only.
	spinning   map[api.MessageID]bool
	spinTimers map[api.MessageID]glib.SourceHandle
	savingAll  map[api.MessageID]bool

	// markReadSource is the pending mark-as-read timer of the message or
	// the conversation's unread members last selected, 0 when none
	// (scheduleMarkRead).
	markReadSource glib.SourceHandle

	// hasAccounts mirrors account.list. It starts true: "unknown" must not
	// show the No Accounts page before the daemon has answered.
	hasAccounts bool

	// syncStates is the last notify.syncState / sync.status per account.
	syncStates map[api.AccountID]api.SyncState
	// notified is the messages whose desktop notification may still show
	// (notified.go). verifying holds the accounts whose notifications are
	// being checked with the daemon; true asks for one more check after
	// the running one (notify.go verifyNotifications).
	notified  notifiedSet
	verifying map[api.AccountID]bool
	// outboxSeen is the last known size of each account's outbox folder and
	// outboxCancelled the drops the user caused (outbox.go: sent toast).
	outboxSeen      map[api.AccountID]int
	outboxCancelled map[api.AccountID]int

	// authBannerAccount is the account auth_banner is shown for, empty when
	// the banner is hidden.
	authBannerAccount api.AccountID
	// authBannerKind says where the banner's account signs in, and so what
	// the button does: the preferences (a password), Settings → Online
	// Accounts, or the browser (the backend's own sign-in).
	authBannerKind signin.Kind
	// authBannerURL is the notification's authUrl: the sign-in page to
	// open when the daemon cannot start a fresh one.
	authBannerURL string
	// authBannerReason is the notification's reason; with a password
	// account it decides whether the button asks for the password
	// (editsPassword).
	authBannerReason api.ErrorCode
	// certBannerAccount is the account cert_banner is shown for, empty
	// when the banner is hidden.
	certBannerAccount api.AccountID

	// conn is what the status line knows of the connection (statusLineFor).
	conn       connView
	connWarned map[string]bool // handshake refusals already logged at Warn (logConnection)
	// statusRows are the status popover's rows by account, and statusOrder
	// the accounts they were built for, in order: the rows are updated in
	// place and only rebuilt when the accounts change (status.go).
	statusRows  map[api.AccountID]*statusRow
	statusOrder []api.AccountID

	// actions are the win.* actions by name (without the prefix).
	actions map[string]*gio.SimpleAction

	// issues is the controller of the Change Status menus of Jira issues
	// (issue_actions.go), shared by the pane and the message windows.
	issues *issueActions
	// chipContacts is the address chips' contacts item (contacts_chips.go),
	// shared by the pane, the conversation cards and the message windows;
	// made on first use.
	chipContacts *chipContacts
	// rules is the controller of the mail rules behind the context menus
	// (rules_menus.go), made on first use; rulesToast is the progress toast
	// of a running Apply Rules….
	rules      *rulesctl.Controller
	rulesToast *adw.Toast

	outerSplit *adw.NavigationSplitView
	innerSplit *adw.NavigationSplitView
	listPage   *adw.NavigationPage
	listTitle  *adw.WindowTitle

	folderStack      *gtk.Stack
	folderList       *gtk.ListBox
	folderStatusPage *adw.StatusPage
	statusButton     *gtk.MenuButton
	statusPopover    *gtk.Popover
	statusAccounts   *gtk.ListBox
	statusDaemon     *gtk.Label
	syncSpinner      *adw.Spinner
	syncLabel        *gtk.Label
	connIcon         *gtk.Image
	// statusNote is the note at the end of the status bar (status.go
	// statusTexts).
	statusNote *gtk.Label
	// waitingButton with waitingLabel is the status bar's hint that
	// drafts an assistant wrote wait (waiting_drafts.go); waitingDrafts
	// are those drafts, waitingGen guards the answer of their listing.
	waitingButton *gtk.Button
	waitingLabel  *gtk.Label
	waitingDrafts []api.Draft
	waitingGen    uint64

	refreshButton *gtk.Button
	searchButton  *gtk.ToggleButton
	searchBar     *gtk.SearchBar
	searchEntry   *gtk.SearchEntry
	searchScope   *adw.ToggleGroup
	searchNote    *gtk.Label
	// The offer to search the servers for mail older than the store holds,
	// under the last page of results and on the page of a search without
	// results, and the spinner while that search runs (search.go).
	serverButton       *gtk.Button
	serverSpinner      *adw.Spinner
	serverEmptyButton  *gtk.Button
	serverEmptySpinner *adw.Spinner
	banner             *adw.Banner
	authBanner         *adw.Banner
	certBanner         *adw.Banner
	messageFilter      *adw.ToggleGroup
	listStack          *gtk.Stack
	listScroller       *gtk.ScrolledWindow
	messageList        *gtk.ListBox
	loadMoreButton     *gtk.Button
	loadMoreSpinner    *adw.Spinner
	listStatusPage     *adw.StatusPage
	listRetryButton    *gtk.Button

	toasts       *adw.ToastOverlay
	messageStack *gtk.Stack
	pane         *messageView // the message pane's display (message_view.go)
	// paneQuoted is what the user revealed of the quoted history of the
	// message in the pane (quoted.go): forgotten with another message.
	paneQuoted     conversation.QuotedReveal
	starButton     *gtk.ToggleButton
	archiveButton  *gtk.Button
	trashButton    *gtk.Button
	messageMenu    *gtk.MenuButton
	assistButton   *gtk.MenuButton
	replyButton    *gtk.Button
	replyAllButton *gtk.Button
	forwardButton  *gtk.Button
	outboxBanner   *adw.Banner
	draftBanner    *adw.Banner // a message of the Drafts folder (drafts.go)

	// conv is the pane's conversation host and its two layouts, made the
	// first time a conversation is shown (conversation_host.go).
	conv *conversationHost
	// quickReply and quickReplyBar are the reading pane's quick-reply bar
	// under a single message and under a conversation shown as chat
	// (quick_reply.go, quick_reply_bar.go), made with the window;
	// paneMessage is the single message the pane's page "message" shows
	// (showPaneMessage), for the bar.
	quickReply    *quickreply.Controller
	quickReplyBar *quickReplyBar
	paneMessage   api.MessageSummary
	// ownWords is the search in the user's own words (search_ownwords.go).
	ownWords ownWords

	// The window's second mode, Board (board.go, board_list.go,
	// board_detail.go, board_actions.go, board_triage_button.go,
	// board_show_in_mail.go): mode is never persisted (board.InitialMode is
	// Mail at every launch). modeStack is window.blp's mode_stack;
	// modeSwitchMail its ToggleGroup in the folders header bar, mirrored by
	// the board page's own (boardPage.modeSwitch); settingModeSwitch guards
	// the notify::active-name handlers against each other's writes, as
	// setListFilter does for message_filter.
	mode              board.Mode
	modeStack         *gtk.Stack
	modeSwitchMail    *adw.ToggleGroup
	settingModeSwitch bool
	// printRows is how many rows win.print would print in Mail (print.go).
	printRows int
	// modeSwitchBoardOn is Show the Board as the mode switches show it
	// (setModeSwitchBoardEnabled): a switch built later, the board page's,
	// takes it over.
	modeSwitchBoardOn bool
	// calendarPageBin is window.blp's StackPage "calendar", which the
	// Calendar's page fills; cal is the page and the source (calendar.go).
	calendarPageBin *adw.Bin
	cal             windowCalendar
	// modeStart is the start mode's decision (setupModeMemory).
	modeStart *modeStart
	// mainMenu is window.blp's primary_menu, the main menu's model, which
	// the board's header reuses (board_list.go wireMenuButton).
	mainMenu gio.MenuModeller
	// typingAllowsAccels is the single-key shortcuts' typing gate
	// (typing_gate.go wireTypingGate, search.go setTypingAccels): false
	// while an editable text widget of the window has the keyboard;
	// combined with the mode (board.Allows CommandMessageAction) by
	// applyMessageAccels.
	typingAllowsAccels bool

	// undo is the session's moves of mail Undo takes back (undo.go);
	// undoToast the toast of the newest, undoReselect what the next list
	// of the folder on display selects after an Undo.
	undo         undo.Stack
	undoGroup    int // last group id of an action across accounts (nextUndoGroup)
	undoToast    *adw.Toast
	undoReselect []undo.Moved

	// boardPage is the board's own page (board.go), built once on first use
	// (ensureBoard): the first switch to Board, or at launch when the
	// application's board triage wants the board's data running in the
	// background (boardtriage.Controller.WantsBoardData). boardPageBin is
	// window.blp's placeholder, filled the way assistant_panel_bin is.
	boardPage    *boardPage
	boardPageBin *adw.Bin
	// boardMoveToAction is win.board-move-to, registered once
	// (board_actions.go registerBoardActions) and read back by
	// applyActionsSensitivity to show the selected case's state as its
	// checked target.
	boardMoveToAction *gio.SimpleAction
	// crmState is the application's eWay-CRM state and crmMain the main
	// window's CRM controls (crm.go, crm_actions.go).
	crmState *crmState
	crmMain  *crmControls
	// mailBar is the Mail mode's customizable toolbar (toolbar_mail.go).
	mailBar *mailToolbar
	// updates is the update check's banner and question (updates.go).
	updates *updateView
	// RequestClose settles inline drafts before closing the main window.
	RequestClose         func()
	boardAutoStartRemove func()
}

// Starter brings the daemon up before the window dials its socket
// (ui/internal/daemon). Its error only says why no daemon answers; the
// window keeps retrying either way.
type Starter interface {
	Ensure() error
}

// New builds the window, registers its actions and starts connecting to
// the backend, asking starter for a daemon first. Settings from s are
// applied now and whenever they change; as is the Assistant's state as.
func New(app *adw.Application, c *client.Client, log *slog.Logger, s *settings.Store, as *Assistant, cm *compose.Manager, starter Starter) *Window {
	b := data.Builder("window.ui")

	w := &Window{
		ApplicationWindow: b.GetObject("main_window").Cast().(*adw.ApplicationWindow),
		app:               app,
		client:            c,
		starter:           starter,
		log:               log.With("component", "window"),
		settings:          s,
		compose:           cm,
		assist:            as,
		hasAccounts:       true,
		rows:              make(map[listKey]*widget.MessageRow),
		folderRows:        make(map[rowKey]*folderRow),
		loaded:            make(map[api.MessageID]*loadedMessage),
		composing:         make(map[api.MessageID]bool),
		openMessages:      make(map[api.MessageID]*MessageWindow),
		openEmbedded:      make(map[embeddedKey]*EmbeddedWindow),
		downloads:         make(map[api.MessageID]*downloadCall),
		spinning:          make(map[api.MessageID]bool),
		spinTimers:        make(map[api.MessageID]glib.SourceHandle),
		savingAll:         make(map[api.MessageID]bool),
		syncStates:        make(map[api.AccountID]api.SyncState),
		verifying:         make(map[api.AccountID]bool),
		actions:           make(map[string]*gio.SimpleAction),
		findingDrafts:     make(map[api.DraftID]bool),
		// Until the client reports a state, the first attempt is underway.
		conn:       connView{State: client.Connecting},
		statusRows: make(map[api.AccountID]*statusRow),
		// The mail single-key shortcuts are bound at the application level
		// from the start (main.go addActions); the typing gate only ever
		// lifts them from here on, so its baseline must agree.
		typingAllowsAccels: true,

		modeStack:         b.GetObject("mode_stack").Cast().(*gtk.Stack),
		modeSwitchMail:    b.GetObject("mode_switch").Cast().(*adw.ToggleGroup),
		boardPageBin:      b.GetObject("board_page_bin").Cast().(*adw.Bin),
		calendarPageBin:   b.GetObject("calendar_page_bin").Cast().(*adw.Bin),
		modeSwitchBoardOn: true,

		outerSplit: b.GetObject("outer_split").Cast().(*adw.NavigationSplitView),
		innerSplit: b.GetObject("inner_split").Cast().(*adw.NavigationSplitView),
		listPage:   b.GetObject("list_page").Cast().(*adw.NavigationPage),
		listTitle:  b.GetObject("list_title").Cast().(*adw.WindowTitle),

		folderStack:      b.GetObject("folder_stack").Cast().(*gtk.Stack),
		folderList:       b.GetObject("folder_list").Cast().(*gtk.ListBox),
		folderStatusPage: b.GetObject("folder_status_page").Cast().(*adw.StatusPage),

		refreshButton:   b.GetObject("refresh_button").Cast().(*gtk.Button),
		searchButton:    b.GetObject("search_button").Cast().(*gtk.ToggleButton),
		banner:          b.GetObject("backend_banner").Cast().(*adw.Banner),
		authBanner:      b.GetObject("auth_banner").Cast().(*adw.Banner),
		certBanner:      b.GetObject("cert_banner").Cast().(*adw.Banner),
		messageFilter:   b.GetObject("message_filter").Cast().(*adw.ToggleGroup),
		listStack:       b.GetObject("list_stack").Cast().(*gtk.Stack),
		listScroller:    b.GetObject("list_scroller").Cast().(*gtk.ScrolledWindow),
		messageList:     b.GetObject("message_list").Cast().(*gtk.ListBox),
		loadMoreButton:  b.GetObject("load_more_button").Cast().(*gtk.Button),
		loadMoreSpinner: b.GetObject("load_more_spinner").Cast().(*adw.Spinner),
		listStatusPage:  b.GetObject("list_status_page").Cast().(*adw.StatusPage),
		listRetryButton: b.GetObject("list_retry_button").Cast().(*gtk.Button),

		toasts:         b.GetObject("toast_overlay").Cast().(*adw.ToastOverlay),
		messageStack:   b.GetObject("message_stack").Cast().(*gtk.Stack),
		starButton:     b.GetObject("star_button").Cast().(*gtk.ToggleButton),
		archiveButton:  b.GetObject("archive_button").Cast().(*gtk.Button),
		trashButton:    b.GetObject("trash_button").Cast().(*gtk.Button),
		messageMenu:    b.GetObject("message_menu").Cast().(*gtk.MenuButton),
		assistButton:   b.GetObject("assistant_button").Cast().(*gtk.MenuButton),
		replyButton:    b.GetObject("reply_button").Cast().(*gtk.Button),
		replyAllButton: b.GetObject("reply_all_button").Cast().(*gtk.Button),
		forwardButton:  b.GetObject("forward_button").Cast().(*gtk.Button),
		outboxBanner:   b.GetObject("outbox_banner").Cast().(*adw.Banner),
		draftBanner:    b.GetObject("draft_banner").Cast().(*adw.Banner),
	}
	w.bindStatusBar(b)
	w.SetApplication(&app.Application)
	w.issues = &issueActions{
		client:  c,
		log:     w.log.With("component", "issues"),
		post:    func(fn func()) { glib.IdleAdd(fn) },
		account: w.model.account,
		toast:   w.Toast,
		onBusy:  w.setIssueBusy,
		onIssue: w.applyIssue,
	}
	w.pane = newMessageView(w, &w.ApplicationWindow.Window, b)
	w.pane.load = func() {
		if s, ok := w.selectedMessage(); ok {
			w.loadRemoteImages(s.ID)
		}
	}
	w.pane.trust = func() {
		if s, ok := w.selectedMessage(); ok {
			w.trustSender(s.ID)
		}
	}
	w.pane.pictures = func() {
		if s, ok := w.selectedMessage(); ok {
			w.downloadPictures(s.ID, w.Toast)
		}
	}
	w.pane.toast = w.Toast
	w.pane.onQuoted = w.setPaneQuoted
	// The fold of a quoted history in the HTML: its state is the pane's
	// reveal, forgotten with another message like the "•••" button's.
	htmlview.FoldLabels.Show = conversation.QuotedTextLabel(false, i18n.Tr)
	htmlview.FoldLabels.Hide = conversation.QuotedTextLabel(true, i18n.Tr)
	w.pane.foldOpen = w.paneQuoted.IsRevealed
	w.pane.onFold = w.paneQuoted.Set
	w.registerActions()
	w.setupPrint(b)
	w.crmState = newCrmState()
	w.crmMain = newCrmControls(w, "win", &w.ApplicationWindow.Window, b, func(a *gio.SimpleAction) {
		w.AddAction(a)
		w.actions[a.Name()] = a
	}, w.crmMainSubjects, w.Toast)
	// The main window lives as long as the application: no unbinding.
	as.bindAssistantButton(w.assistButton, "win", true, w.syncAssistantActions, w.openAssistantPanel,
		func() int { return len(w.selectedRows()) })
	w.assistantPanel = watchPanelFolders(w, newAssistantPanel(w, b))
	// Sign In… on the panel's "Reconnect to ChatGPT" line (chatgpt.go).
	w.assistantPanel.ctl.ReconnectProvider = as.reconnectChatGPT
	// The quick-reply bar under the reading pane's pages (its ✦ is bound
	// as the toolbar's above).
	w.attachQuickReply(b.GetObject("reading_column").Cast().(*gtk.Box))
	// A Claude app may have been installed or registered meanwhile.
	w.NotifyProperty("is-active", func() {
		if w.IsActive() {
			as.Refresh()
		}
	})
	w.messageStack.SetVisibleChildName(w.emptyPageName())
	w.bindGeometry()
	// HTML views scale with text-zoom; the plain-text label follows internal/style.
	s.OnChanged(settings.KeyTextZoom, func() {
		z := s.TextZoom()
		w.pane.setZoom(z)
		for _, mw := range w.openMessages {
			mw.view.setZoom(z)
		}
		for _, ew := range w.openEmbedded {
			ew.view.setZoom(z)
		}
	})

	// Settings callbacks arrive on the main loop; no IdleAdd needed. The main
	// window lives as long as the application, so the handlers are never
	// removed. Body zoom and font are handled globally by internal/style.
	for _, key := range []string{settings.KeyDensity, settings.KeyShowPreviewLine, settings.KeyShowAvatars} {
		s.OnChanged(key, w.applyListAppearance)
	}
	// Grouping is a different listing (thread.list): loadMessages notices
	// the mode change and starts the folder over, unless the folder keeps
	// its mode (a Jira account's is always grouped).
	s.OnChanged(settings.KeyGroupByConversation, w.groupingChanged)

	// "Run in Background": closing hides the window instead of destroying
	// it. A hidden window still keeps the GtkApplication alive, so no
	// explicit hold is needed; app.show / activation presents it again.
	w.ConnectCloseRequest(func() bool {
		if !w.settings.RunInBackground() {
			if w.RequestClose != nil {
				w.RequestClose()
				return true
			}
			return false // destroy; the application exits with its last window
		}
		w.SetVisible(false)
		return true
	})
	// The user came to the window: the selected folder's notifications are
	// outdated (notify.go withdrawViewedNotifications).
	w.NotifyProperty("is-active", w.withdrawViewedNotifications)

	// Sidebar rows mirror model.entries one to one (rebuildFolderList).
	// Programmatic selection (w.reselecting) is handled by selectFolder
	// itself and must not navigate a collapsed split view to the list.
	// The folded-away parts of the sidebar and the pinned folders are
	// restored from the last session, and follow along when another window
	// folds or pins something.
	w.model.collapsed = loadCollapse(s)
	for _, key := range []string{settings.KeyCollapsedFolders, settings.KeyCollapsedAccounts} {
		s.OnChanged(key, w.onCollapseChanged)
	}
	w.model.favourites = loadFavourites(s)
	s.OnChanged(settings.KeyFavouriteFolders, w.onFavouritesChanged)
	// The All Inboxes item follows its preference (unified.go).
	w.model.unifiedOn = s.UnifiedInbox()
	s.OnChanged(settings.KeyUnifiedInbox, w.unifiedSettingChanged)
	// The filter is deliberately not persisted: a window that came back
	// still hiding most of the mailbox would be read as lost mail.
	w.model.listFilter = api.FilterAll

	w.folderList.ConnectRowSelected(func(row *gtk.ListBoxRow) {
		if row == nil || w.reselecting {
			return
		}
		idx := row.Index()
		if idx < 0 || idx >= len(w.model.entries) {
			return
		}
		e := w.model.entries[idx]
		if e.Header {
			return
		}
		// Remember which of a pinned folder's two rows was clicked, so the
		// highlight stays on it across rebuilds.
		w.model.selectedFav = e.Favourite
		w.selectFolder(folderKey{Account: e.Account.ID, Folder: e.Folder.ID})
		w.outerSplit.SetShowContent(true)
	})

	// Several rows can be selected (selection.go), which also follows the
	// selection; date headings are not messages.
	w.setupSelection()
	// Fires on double-click or Enter (activate-on-single-click is off): a
	// conversation row folds or unfolds, a message opens in a window — a
	// draft in the compose window.
	w.messageList.ConnectRowActivated(func(row *gtk.ListBoxRow) {
		if r, ok := w.rowForWidget(row); ok {
			if r.Thread {
				w.toggleThread(r.Key.Thread)
			} else {
				w.openMessage(r.Message)
			}
		}
	})
	w.initDateGroups()
	w.loadMoreButton.ConnectClicked(w.loadMore)
	w.listScroller.ConnectEdgeReached(func(pos gtk.PositionType) {
		if pos == gtk.PosBottom && !w.reselecting && (!w.usesDateGroups() || len(w.dateCollapsed) == 0) {
			w.loadMore()
		}
	})
	w.listRetryButton.ConnectClicked(w.loadMessages)
	// Unlike "clicked" on a button, notify::active-name also fires for a
	// SetActiveName from Go, so setListFilter guards against the reload
	// its own write-back would otherwise trigger.
	w.messageFilter.NotifyProperty("active-name", func() {
		w.setListFilter(api.MessageFilter(w.messageFilter.ActiveName()))
	})
	w.setupSearch(b)
	w.wireContextMenus()

	// "clicked" fires for user clicks only, not for SetActive from Go. On a
	// conversation row the star acts on every member (flagTarget).
	w.starButton.ConnectClicked(func() {
		w.selectedIDs(func(rows []listRow, ids []api.MessageID) {
			w.setFlaggedIDs(ids, w.flagTargetOf(rows))
		})
	})
	for _, r := range []struct {
		b    *gtk.Button
		kind compose.Kind
	}{{w.replyButton, compose.KindReply}, {w.replyAllButton, compose.KindReplyAll}} {
		r := r
		r.b.ConnectClicked(func() {
			if s, ok := w.selectedMessage(); ok {
				w.openCompose(r.kind, s.ID)
			}
		})
	}
	// Forward forwards the selection: one message, or several in one
	// (forwardSelection).
	w.forwardButton.ConnectClicked(w.forwardSelection)
	w.banner.ConnectButtonClicked(w.reconnect)
	w.authBanner.ConnectButtonClicked(w.onAuthBannerButton)
	w.certBanner.ConnectButtonClicked(w.onCertBannerButton)
	// The only button the outbox banner ever has is Retry (outbox.go).
	w.outboxBanner.ConnectButtonClicked(func() {
		if s, ok := w.selectedMessage(); ok {
			w.retryOutbox(s.ID)
		}
	})
	w.draftBanner.ConnectButtonClicked(func() {
		if s, ok := w.selectedMessage(); ok {
			w.openDraft(s.ID)
		}
	})

	// The popover's rows are brought up to date as it opens and, while it
	// is open, with every refresh of the status line (status.go).
	w.statusPopover.ConnectShow(w.refreshStatusPopover)
	// A little above the line rather than on its top edge, as the Windows
	// flyout and the macOS panel (StatusFlyout) stand.
	w.statusPopover.SetOffset(0, -8)
	// The line names the time of the last check ("Up to date · 15:04"): it
	// is redrawn every minute so that a day later it shows the date.
	glib.TimeoutSecondsAdd(statusRefreshSeconds, func() bool {
		w.refreshSyncLabel()
		return true // keep the timer
	})
	w.refreshSyncLabel()

	// The sync group: its bar over every mode (syncgroup.go); asked once
	// connected.
	w.startSyncGroup(b.GetObject("sync_group_banner").Cast().(*adw.Banner))

	// Client callbacks arrive on a background goroutine; hop to the main loop.
	c.OnStateChange = func(s client.State, err error) {
		glib.IdleAdd(func() { w.showConnectionState(s, err) })
	}
	c.OnNotification = func(method string, params json.RawMessage) {
		glib.IdleAdd(func() { w.handleNotification(method, params) })
	}

	w.reconnect()
	glib.TimeoutSecondsAdd(reconnectInterval, func() bool {
		if w.client.State() == client.Disconnected {
			w.reconnect()
		}
		return true // keep the timer
	})

	if m, ok := b.GetObject("primary_menu").Cast().(gio.MenuModeller); ok {
		w.mainMenu = m
	}
	w.setupMailToolbar(b)
	w.setupBoardMode()
	w.setupModeMemory()
	w.setupUpdates(b)
	w.wireModeKeys()
	w.wireTypingGate()
	w.startDevelopmentScript()
	return w
}

// ModeAccels are the accelerators of the window's mode actions
// (win.show-mail, win.show-board, win.show-calendar: Ctrl+1, Ctrl+2 from
// board.BoardKeys, Ctrl+3 from calendar.CalendarKeys), which main.go
// registers with the application. They work in every mode and are never
// lifted; mode_keys.go makes them independent of the layout.
func ModeAccels() map[string]string {
	out := make(map[string]string)
	for _, k := range board.BoardKeys(i18n.Tr) {
		if !k.Primary {
			continue
		}
		switch k.Action {
		case board.KeyShowMail:
			out["win.show-mail"] = "<Control>" + string(k.Rune)
		case board.KeyShowBoard:
			out["win.show-board"] = "<Control>" + string(k.Rune)
		}
	}
	for _, k := range calendar.CalendarKeys(i18n.Tr) {
		if k.Action == calendar.KeyShowCalendar && k.Primary && !k.Alt && !k.Control {
			out["win.show-calendar"] = "<Control>" + string(k.Rune)
		}
	}
	return out
}

// setupModeMemory follows the mode the window shows (board.go setMode
// switches mode_stack, whose visible child is the mode): every switch is
// written to board-last-mode, Find… (win.search, Ctrl+F) works only in
// Mail (board.Allows CommandMailView), and coming back to Mail withdraws
// the notifications of the folder now in view (notify.go, as becoming
// active does: board.ViewsMail). It also opens the window in the mode
// board-start-mode asks for (modeStart, board.StartDecision) and keeps the
// mode switch and win.show-board with the board's Show the Board
// (BoardPreferences.Enabled): turned off, the switch stays with its Board
// toggle insensitive (setModeSwitchBoardEnabled) and a window on the Board
// shows Mail.
func (w *Window) setupModeMemory() {
	lastMode, _ := board.ParseMode(w.settings.BoardLastMode())
	ms := &modeStart{
		start: board.ParseStartChoice(string(w.settings.BoardStartMode())),
		last:  lastMode,
		began: time.Now(),
	}
	w.modeStart = ms
	w.modeStack.NotifyProperty("visible-child-name", func() {
		// A switch before the start is decided is the user's own (the
		// decision's own switch comes after decided is set).
		if !ms.decided {
			ms.switched = true
			w.decideStart(false)
		}
		w.modeShown()
	})

	prefs := w.boardPreferences()
	enabled := func() bool {
		if prefs == nil {
			return true
		}
		p, known := prefs.Current()
		return !known || p.Enabled
	}
	apply := func() {
		on := enabled()
		w.setModeSwitchBoardEnabled(on)
		if a := w.actions["show-board"]; a != nil {
			a.SetEnabled(on)
		}
		if !on && w.mode == board.ModeBoard {
			w.setMode(board.ModeMail)
		}
	}
	if prefs != nil {
		// The application's triage lives as long as the window.
		prefs.Observe(apply)
		prefs.ObserveLoaded(func() { w.decideStart(false) })
	}
	apply()
	w.decideStart(false)
	if !ms.decided {
		w.watchMailInteraction()
		glib.TimeoutAdd(uint(board.StartWait/time.Millisecond), func() bool {
			w.decideStart(true)
			return false
		})
	}
	w.modeShown()
}

// modeStart is the start mode's decision while the daemon's board
// preferences may still be on their way (board.StartDecision): until it is
// decided the window shows Mail and writes nothing to board-last-mode, so a
// Last Used that was the Board survives a daemon that never answers.
type modeStart struct {
	start                         board.StartChoice
	last                          board.Mode
	began                         time.Time
	decided, switched, interacted bool
	// unwatch removes watchMailInteraction's controllers.
	unwatch func()
}

// boardPreferences is the application's board preferences (nil without the
// board's triage).
func (w *Window) boardPreferences() *boardtriage.Preferences {
	if w.assist != nil {
		if bt := w.assist.BoardTriage(); bt != nil {
			return bt.Preferences()
		}
	}
	return nil
}

// decideStart asks board.StartDecision again (the preferences arrived,
// the user switched or acted in Mail, timedOut: the StartWait bound
// fired) and, once decided, opens the Board or the Calendar if the
// decision says so.
func (w *Window) decideStart(timedOut bool) {
	ms := w.modeStart
	if ms == nil || ms.decided {
		return
	}
	known, enabled := true, true
	if prefs := w.boardPreferences(); prefs != nil {
		_, known = prefs.Stored()
		if p, k := prefs.Current(); k {
			enabled = p.Enabled
		}
	}
	waited := time.Since(ms.began)
	if timedOut && waited < board.StartWait {
		waited = board.StartWait
	}
	mode, decided := board.StartDecision(ms.start, ms.last, known, enabled, ms.switched, ms.interacted, waited)
	if !decided {
		return
	}
	ms.decided = true
	if ms.unwatch != nil {
		ms.unwatch()
		ms.unwatch = nil
	}
	if mode != board.ModeMail && w.mode == board.ModeMail {
		w.startMode(mode)
	}
}

// watchMailInteraction counts a click or a key anywhere in Mail (the
// folders, the list, the reader) as the user acting there, which settles
// the start in Mail (board.StartDecision). Capture phase, never claimed:
// the click or key goes on as always.
func (w *Window) watchMailInteraction() {
	mail := w.modeStack.ChildByName("mail")
	if mail == nil {
		return
	}
	acted := func() {
		if ms := w.modeStart; ms != nil && !ms.decided && w.mode == board.ModeMail {
			ms.interacted = true
			w.decideStart(false)
		}
	}
	click := gtk.NewGestureClick()
	click.SetButton(0)
	click.SetPropagationPhase(gtk.PhaseCapture)
	click.ConnectPressed(func(int, float64, float64) { acted() })
	keys := gtk.NewEventControllerKey()
	keys.SetPropagationPhase(gtk.PhaseCapture)
	keys.ConnectKeyPressed(func(uint, uint, gdk.ModifierType) bool {
		// After this key: the decision may switch modes, which must not
		// happen under the key's own handling.
		glib.IdleAdd(acted)
		return false
	})
	base := gtk.BaseWidget(mail)
	base.AddController(click)
	base.AddController(keys)
	w.modeStart.unwatch = func() {
		base.RemoveController(click)
		base.RemoveController(keys)
	}
}

// modeShown is setupModeMemory's follow-up of a mode switch.
func (w *Window) modeShown() {
	if ms := w.modeStart; ms == nil || ms.decided {
		w.settings.SetBoardLastMode(w.mode.Nick())
	}
	if a := w.actions["search"]; a != nil {
		a.SetEnabled(board.Allows(board.CommandMailView, w.mode))
	}
	if w.mode == board.ModeMail {
		w.withdrawViewedNotifications()
	}
}

// onMessageRowSelected shows the message behind row in the pane, or the
// placeholder when row is nil (selection cleared). The list code calls it
// directly when it changes the selection on the user's behalf.
func (w *Window) onMessageRowSelected(row *gtk.ListBoxRow) {
	if w.assistantPanel != nil {
		w.assistantPanel.followSelection()
	}
	if row == nil {
		w.hideConversation()
		w.paneQuoted.Clear()
		w.messageStack.SetVisibleChildName(w.emptyPageName())
		w.outboxBanner.SetRevealed(false)
		w.draftBanner.SetRevealed(false)
		w.setMessageActionsSensitive(false)
		w.scheduleMarkRead()
		return
	}
	r, ok := w.rowForWidget(row)
	if !ok {
		return
	}
	// A folded conversation row shows the whole conversation, marking its
	// newest message read (conversation_view.go); any other row its message.
	if w.showConversation(r) {
		w.setMessageActionsSensitive(true)
		w.innerSplit.SetShowContent(true)
		return
	}
	s := r.Message
	w.showMessage(s.ID)
	w.setMessageActionsSensitive(true)
	w.innerSplit.SetShowContent(true)
	if w.model.inOutbox(s) {
		w.scheduleMarkRead() // the daemon refuses flags on outbox messages
	} else {
		w.scheduleMarkRead(s.ID)
	}
}

// MessageAccels are the keyboard shortcuts of the main window's win.*
// actions, which main.go registers with the application. The single-key
// ones (no modifier) are lifted while a text field of the window has the
// keyboard (typing_gate.go): typing an "a" into the search entry or the
// assistant's question must not archive the selected message.
var MessageAccels = map[string]string{
	"win.trash":       "Delete",
	"win.archive":     "a",
	"win.junk":        "j",
	"win.mark-unread": "u",
	"win.toggle-flag": "s",
	"win.refresh":     "<Control>r",
	"win.search":      "<Control>f",
	"win.undo":        "<Control>z",
	"win.print":       PrintAccel,
}

// registerActions adds the win.* actions. All but refresh start disabled;
// setMessageActionsSensitive enables them while a message is selected.
// Accelerators are assigned in main.go.
func (w *Window) registerActions() {
	forSelected := func(fn func(api.MessageID)) func() {
		return func() {
			if s, ok := w.selectedMessage(); ok {
				fn(s.ID)
			}
		}
	}
	// forRows acts on every message the selected rows stand for: one
	// each, or all the folder members of a conversation row.
	forRows := func(fn func([]listRow, []api.MessageID)) func() {
		return func() { w.selectedIDs(fn) }
	}
	w.addAction("refresh", true, w.triggerSync)
	// The mode keys (Ctrl+1, Ctrl+2, Ctrl+3; ModeAccels). show-board
	// follows Show the Board (setupModeMemory).
	w.addAction("show-mail", true, func() { w.setMode(board.ModeMail) })
	w.addAction("show-board", true, func() { w.setMode(board.ModeBoard) })
	w.addAction("show-calendar", true, func() { w.setMode(board.ModeCalendar) })
	w.addAction("search", true, w.startSearch)
	w.addAction("undo", true, w.undoLast)
	w.addAction("trash", false, forRows(func(rows []listRow, ids []api.MessageID) { w.trashIDs(w, ids, selectionSubject(rows)) }))
	w.addAction("archive", false, forRows(func(_ []listRow, ids []api.MessageID) { w.archiveIDs(ids) }))
	w.addAction("junk", false, forRows(func(rows []listRow, ids []api.MessageID) { w.junkIDs(w, ids, selectionSubject(rows)) }))
	w.addAction("mark-read", false, forRows(func(_ []listRow, ids []api.MessageID) { w.setSeenIDs(ids, true) }))
	w.addAction("mark-unread", false, forRows(func(_ []listRow, ids []api.MessageID) { w.setSeenIDs(ids, false) }))
	w.addAction("toggle-flag", false, forRows(func(rows []listRow, ids []api.MessageID) { w.setFlaggedIDs(ids, w.flagTargetOf(rows)) }))
	// The message's context menu (context_menus.go) reaches these too:
	// open (several rows: a window each, selection.MaxOpen), the replies
	// (the header bar's buttons call openCompose themselves), forward (the
	// selection in one message) and Move To with the target folder's id.
	w.addAction("open-message", false, w.openSelection)
	for _, r := range []struct {
		name string
		kind compose.Kind
	}{{"reply", compose.KindReply}, {"reply-all", compose.KindReplyAll}} {
		r := r
		w.addAction(r.name, false, forSelected(func(id api.MessageID) { w.openCompose(r.kind, id) }))
	}
	w.addAction("forward", false, w.forwardSelection)
	// Create Rule from Message… of the message menu (rules_menus.go); the
	// menu enables it when it offers it.
	w.addAction("create-rule", false, w.createRuleFromSelection)
	moveTo := gio.NewSimpleAction("move-to", glib.NewVariantType("s"))
	moveTo.SetEnabled(false)
	moveTo.ConnectActivate(func(v *glib.Variant) {
		if v == nil {
			return
		}
		target := api.FolderID(v.String())
		w.selectedIDs(func(_ []listRow, ids []api.MessageID) { w.moveIDsTo(ids, target) })
	})
	w.AddAction(moveTo)
	w.actions["move-to"] = moveTo
	w.addAction("load-images", false, forSelected(w.loadRemoteImages))
	w.addAction("trust-sender", false, forSelected(w.trustSender))
	// Change Status pops up the menu of the issue card on display: the
	// conversation's, or the single message's.
	w.addAction("change-status", false, func() {
		switch {
		case w.conversationShown():
			if c := w.conv.shownIssueCard(); c != nil {
				c.popupStatus()
			}
		case w.pane.card != nil:
			w.pane.card.popupStatus()
		}
	})
	// The Assistant menu (assistant.go), enabled as it opens
	// (syncAssistantActions).
	ask := gio.NewSimpleAction("assistant", glib.NewVariantType("s"))
	ask.SetEnabled(false)
	ask.ConnectActivate(func(v *glib.Variant) {
		if v != nil {
			w.askAssistant(assistant.Action(v.String()))
		}
	})
	w.AddAction(ask)
	w.actions["assistant"] = ask
	w.addAction("assistant-unread", false, w.summarizeUnread)
}

// setIssueBusy shows the spinner of a running transition on the issue
// cards showing the issue key of acc (issueActions onBusy).
func (w *Window) setIssueBusy(acc api.AccountID, key string, busy bool) {
	for _, v := range w.messageViews() {
		if v.card != nil && v.shown.AccountID == acc {
			v.card.setBusy(busy, key)
		}
	}
	w.conversationSetIssueBusy(acc, key, busy)
}

// applyIssue shows the refreshed issue of a transition on every card
// showing it (issueActions onIssue); the list and the messages follow with
// the daemon's notifications.
func (w *Window) applyIssue(acc api.AccountID, info api.IssueInfo) {
	for _, v := range w.messageViews() {
		v.applyIssue(acc, info)
	}
	w.conversationApplyIssue(acc, info)
}

// messageViews are the displays of one message: the pane's and every
// message window's.
func (w *Window) messageViews() []*messageView {
	out := []*messageView{w.pane}
	for _, mw := range w.openMessages {
		out = append(out, mw.view)
	}
	return out
}

// addAction registers one stateless win.<name> action.
func (w *Window) addAction(name string, enabled bool, fn func()) {
	a := gio.NewSimpleAction(name, nil)
	a.SetEnabled(enabled)
	a.ConnectActivate(func(*glib.Variant) { fn() })
	w.AddAction(a)
	w.actions[name] = a
}

// CloseAssistant ends the assistant panel's Claude Code for good; main.go
// calls it when the application shuts down.
func (w *Window) CloseAssistant() {
	w.assistantPanel.close()
}

// Toast shows a transient message over the message pane.
func (w *Window) Toast(text string) {
	w.toasts.AddToast(widget.PlainToast(text))
}

// ToastFor is Toast with an explicit timeout in seconds (0 = stays until
// dismissed) instead of libadwaita's default 5 s.
func (w *Window) ToastFor(text string, seconds uint) {
	t := widget.PlainToast(text)
	t.SetTimeout(seconds)
	w.toasts.AddToast(t)
}

// playNewMailSound plays the theme's new-mail event; failures are logged
// once at debug level (no sound theme or server is a normal desktop state).
func (w *Window) playNewMailSound() {
	if err := sound.Play("message-new-email", i18n.T("New mail")); err != nil {
		w.log.Debug("notification sound", "err", err)
	}
}

// reconnect starts a connection attempt off the main loop: first the
// daemon is brought up (or found running), then the socket is dialled.
// Ensure blocks while a freshly started daemon opens its socket; the
// client's own state guard makes the overlapping attempts of the retry
// timer harmless.
func (w *Window) reconnect() {
	go func() {
		if w.starter != nil {
			if err := w.starter.Ensure(); err != nil {
				// The supervisor logs a daemon's exit itself; what is left
				// here is the backoff and "nothing to start", both routine.
				w.log.Debug("backend not started", "err", err)
			}
		}
		_ = w.client.Connect()
	}()
}

// showConnectionState runs on the main loop. The state is kept for the
// status line (refreshSyncLabel), which names it while there is no
// connection; what system.info and sync.status said is forgotten with
// every change and asked again on connecting. A protocol mismatch stays
// until an attempt ends otherwise (nextConnView); how the attempts end is
// logged (logConnection).
func (w *Window) showConnectionState(s client.State, err error) {
	w.conn = nextConnView(w.conn, s, err)
	w.logConnection(s, err)
	w.modeConnectionChanged(s == client.Connected)
	defer w.refreshSyncLabel()
	switch s {
	case client.Connecting:
		// Only the status line tells.
	case client.Connected:
		w.banner.SetRevealed(false)
		go w.fetchSystemInfo()
		w.loadAccounts()
		w.loadSyncStatus()
		w.syncGroup.connected()
		w.rulesRefresh()
		if w.assist != nil {
			w.assist.AccountsChanged()
		}
		// The compose windows' accounts, and whether New Message is on
		// (an issue tracker alone writes no mail), may have changed with
		// the daemon.
		w.compose.Invalidate()
		w.openPendingNotified()
	default:
		// A daemon of another protocol version does run (the status line
		// names it): the banner saying that none does would be wrong.
		w.banner.SetRevealed(w.conn.Mismatch == 0)
		// The sessions of the daemon's assistant went with the connection.
		if w.assist != nil {
			w.assist.disconnected()
		}
		// Late replies of in-flight calls are dropped; what is shown stays
		// until the reconnect reloads it. A conversation waiting for its
		// members folds back, so no spinner outlives its reply.
		w.model.bumpAll()
		if w.model.grouped {
			w.model.collapseLoading()
			w.syncRows()
		}
		w.showLoadMore()
	}
}

// refreshListTitle shows the selected folder above the message list, with
// its counts (folderCountsText) under the name, or "Messages" while no
// folder is selected. The page takes the name as well: it is the back
// button's tooltip, and the page's accessible name, while the split view is
// collapsed. Called wherever the selection or the cached counts change:
// selectFolder, updateFolderRow and rebuildFolderList.
func (w *Window) refreshListTitle() {
	if w.model.search.active {
		w.refreshSearchScope()
		title := i18n.T("Search")
		w.listPage.SetTitle(title)
		w.listTitle.SetTitle(title)
		w.listTitle.SetSubtitle(searchTotalText(w.model.total, w.model.search.shown))
		return
	}
	title, subtitle := i18n.T("Messages"), ""
	if f, ok := w.model.folder(w.model.selected); ok {
		title, subtitle = folderTitle(f), folderCountsText(f)
	}
	w.listPage.SetTitle(title)
	w.listTitle.SetTitle(title)
	w.listTitle.SetSubtitle(subtitle)
}

// emptyPageName is the message pane's placeholder: the No Accounts call to
// action while the daemon has no account, otherwise the usual empty page.
func (w *Window) emptyPageName() string {
	if !w.hasAccounts {
		return "no-accounts"
	}
	return "empty"
}

// checkAccounts re-runs account.list (loadAccounts, which also toggles the
// No Accounts placeholder). Safe to call from any goroutine.
//
// Deprecated: call loadAccounts on the main loop instead.
func (w *Window) checkAccounts() {
	glib.IdleAdd(w.loadAccounts)
}

// fetchSystemInfo runs system.info off the main loop and keeps the answer
// (or its failure) for the status line: a protocol mismatch takes the line
// over, the daemon's version and pid go to the foot of its popover.
func (w *Window) fetchSystemInfo() {
	ctx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
	defer cancel()
	var info api.SystemInfoResult
	err := w.client.Call(ctx, api.MethodSystemInfo, api.SystemInfoParams{}, &info)
	glib.IdleAdd(func() {
		if w.conn.State != client.Connected {
			return // the connection this answer was for is gone
		}
		if err != nil {
			w.log.Error("system.info", "err", err)
			w.conn.InfoFailed = true
		} else {
			w.conn.Info = &info
		}
		w.refreshSyncLabel()
	})
}
