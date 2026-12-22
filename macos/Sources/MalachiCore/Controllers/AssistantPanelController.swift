// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation
import os

/// The assistant panel of the main window (ui/internal/assistant, the In
/// App target; GTK ui/internal/assistantpanel `Controller`, a port of
/// this) without its views: the conversation with the user's own Claude
/// Code, restricted to the malachi-mcp tools, as a list of items the panel
/// shows.
///
/// A question goes through these steps, each of which may end it:
///
/// 1. `idle` → `preparing`. The first question ever asks for consent
///    (`consent`, the sheet "Send Mail to Claude?"; the answer is kept in
///    `assistant-consent`). Declined: nothing happens, and the typed text
///    goes back into the field (`onRestoreInput`).
/// 2. The question appears in the transcript (a user item: the action's
///    label and the typed text) and a waiting message action is used up.
///    The first question of a conversation pins its context (see below).
/// 3. The ids of the contexts the prompt names are completed: a folded
///    conversation stands for its newest message until its members are
///    known (`resolveContext`, which the application answers with
///    `ListController.selectedIDs`; after `resolveTimeout` the newest
///    message alone is used).
/// 4. The daemon builds the turn (`prompter`, assistant.prompt of purpose
///    panel, docs/api.md §4.18): the message, and for a new conversation
///    the system prompt with the user's profile, the tools and the
///    bridge's arguments (`composeTurn`). Then, without a running process:
///    Claude Code is located (none: "Claude Code was not found on this
///    computer"), the bridge must be there (none: the tools are not
///    available), and Claude Code must not say it is signed out
///    (`ClaudeCodeLocator.signedIn`, asked afresh; not known counts as
///    signed in, and the process then says what is wrong): "Claude Code
///    is not signed in" with Sign In…, see below. Then the process starts
///    (`Assistant.args` over the prompt, `Assistant.childEnv`, the private
///    directory) and is kept for the follow-up questions of the
///    conversation. With another provider in effect (`provider`: Codex, a
///    session the daemon runs over an `ai` account) its session takes the
///    place of the process.
/// 5. `running`: the turn is written to stdin. Its `system/init` must
///    report the bridge connected, or the conversation ends with "The
///    Malachi Mail tools are not available to the assistant". Text deltas
///    stream into the current assistant item, a whole text block replaces
///    it; a tool call is an activity line until its result; a create_draft
///    result whose bridge line names a draft (`Assistant.parseDraftResult`)
///    adds a draft card, whose Open Draft the application checks with
///    draft.list (`openDraft`). The result ends the turn (`idle`); one that
///    is not a success adds "The assistant stopped: …". The process ending
///    during a turn does the same with its stderr's first line. A message
///    Claude Code wrote itself because the API refused the turn
///    (`Assistant.Event.Kind.failure`) is no answer: the result repeats it.
///    When the API refused the sign-in (expired or revoked, whatever
///    `claude auth status` says), the turn ends with "Claude Code is not
///    signed in" and Sign In…, and the process ends, for a new sign-in
///    takes a new one. When Claude Code could not refresh its sign-in
///    (`Assistant.Event.refreshFailed`: another Claude Code was refreshing
///    it, or ended in the middle of that), the turn ends with the result's
///    "The assistant stopped: …" and both Try Again (Claude Code takes the
///    refresh over after about a minute) and Sign In…, and the process ends
///    the same way.
///
/// Sign In… (`signIn(_:)`) sends the same question once more, with Claude
/// Code's own sign-in in front of step 4's start: the line "Waiting for the
/// sign-in in your browser…" is an activity while `claude auth login` runs
/// (`ClaudeCodeLocator.startSignIn`: the browser opens, the application
/// sees no credential), then the process starts and the question is asked.
/// A sign-in that fails, takes too long or is taken over by the settings'
/// ends the turn with its reason and Sign In… again; `stop()` ends it like
/// any turn. "Claude Code was not found on this computer" offers Get Claude
/// Code… (`Offer.install`), which the view opens in the browser, beside Try
/// Again.
///
/// `stop()` ends the process and the turn with the note "The conversation
/// was stopped"; the next question starts a new process (a new
/// conversation for Claude). `newConversation()` ends the process and
/// empties the transcript. Errors of steps 4 and 5 offer Try Again, which
/// sends the same question once more. Nothing is kept on disk: Claude
/// Code runs with `--no-session-persistence` in an empty directory, and
/// the transcript lives in memory. Costs are logged as numbers, never mail
/// or model text.
///
/// A conversation keeps its context. Before its first question the chip
/// follows the list's selection (`setContext`, called by the application)
/// unless its remove button (`removeContext`) leaves it at all mail until
/// the next selection change. The first question (a quick action, a
/// waiting action's words, a free question, a menu's action, Summarize
/// Unread in This Folder) pins what the chip showed then: `pinned` starts
/// with it, the chip names it (`Assistant.conversationLabel`), and from
/// then on the selection only decides whether the bar "Another message is
/// selected" shows (`anotherSelected`). Its Add to Conversation
/// (`addSelection`) appends the selection to `pinned`; its New
/// Conversation (`newConversation`) ends the conversation, and the chip
/// follows the selection again. The quick actions act on the newest
/// pinned context; a menu's action (`run(_:on:)`) or an attachment's
/// question on a message that is part of no pinned context adds it first.
///
/// The model hears of each pinned context once per Claude Code process: a
/// free question goes with every context not yet told (`PromptContext`;
/// the daemon puts a line in front of the question, marked as an added one
/// for a context added after the conversation's first; several untold
/// contexts are told in one message, `composeTurn`), and an action's own
/// prompt, which names its ids, tells the model of its context. A new
/// process (after Stop, or when Claude Code ended) knows nothing, so the
/// contexts are told again.
///
/// Summarize and Tasks and Deadlines send at once, Draft a Reply… and Ask
/// About This Message… (and an attachment's question) wait for the user's
/// words (`pending`: the field's placeholder changes); Summarize Unread in
/// This Folder sends for a folder.
@MainActor
public final class AssistantPanelController {
    /// One entry of the transcript.
    public struct Item: Sendable, Equatable, Identifiable {
        public let id: Int
        public var content: Content
    }

    public enum Content: Sendable, Equatable {
        /// The user's question: the action's label (may be empty) and the
        /// typed text (may be empty).
        case user(label: String, text: String)
        /// The answer as Markdown source (`Assistant.markdown`), still
        /// arriving while `streaming`.
        case assistant(text: String, streaming: Bool)
        /// A tool at work (`Assistant.activityLabel`), `done` at its result.
        case activity(label: String, done: Bool)
        /// A draft the bridge saved, with Open Draft.
        case draft(Assistant.DraftRef)
        /// The first event a list_events or get_event result of the turn
        /// named, with Show in Calendar (docs/calendar.md §5.9).
        case calendar(Assistant.CalendarRef)
        /// A note the assistant proposed for the user's profile
        /// (propose_profile_note), by its id: the view reads its text from
        /// the `ProfileStore` and offers Save, Edit… and Dismiss.
        case proposal(String)
        /// Events the assistant proposed for the calendar (propose_event),
        /// by the proposal's id: the view shows the card of the
        /// `EventProposalStore`'s proposal (`Cal.proposalCard`) with Add,
        /// Edit… and Dismiss.
        case eventProposal(String)
        /// Tasks the assistant proposed (propose_task), by the proposal's
        /// id: the view shows the card of the `TaskProposalStore`'s
        /// proposal (`Tasks.proposalCardOf`) with Add, Edit… and Dismiss.
        /// Only a controller with `showsTaskProposals` adds it.
        case taskProposal(String)
        /// What went wrong; `retry` offers Try Again, `offer` one more
        /// button.
        case error(String, retry: Bool, offer: Offer = .none)
        /// A remark of the panel's own ("The conversation was stopped").
        case note(String)
    }

    /// The button of an error item beyond Try Again.
    public enum Offer: Sendable, Equatable {
        /// OfferNone: no other button.
        case none
        /// OfferSignIn: "Sign In…" beside "Claude Code is not signed in"
        /// (`signIn(_:)`).
        case signIn
        /// OfferInstall: "Get Claude Code…" beside "Claude Code was not
        /// found on this computer"; the view opens `Assistant.installURL`
        /// in the browser.
        case install
        /// "Reconnect to ChatGPT" beside a ChatGPT connection that is
        /// missing or lapsed (`reconnect(_:)`; only when the window gave
        /// `reconnectProvider`).
        case reconnectProvider
        /// "Set Up in Integrations…" (`Assistant.apiText().setUpInIntegrations`)
        /// beside a failure of a session the daemon runs over an `ai`
        /// account that Integrations mend: the account's consent is not
        /// given or the provider refused its key (docs/plans/ai-api.md
        /// §7.4); the view opens the account's settings.
        case setUpInIntegrations
    }

    /// What changed in `items`, for the view.
    public enum Change: Sendable, Equatable {
        case reset
        case appended(Int)
        case updated(Int)
    }

    public enum Phase: Sendable, Equatable {
        case idle
        /// Consent, the context, locating and checking Claude Code, the
        /// process starting.
        case preparing
        /// A turn is under way.
        case running
    }

    /// A message action that waits for the user's words.
    public enum Pending: Sendable, Equatable {
        /// Draft a Reply… or Ask About This Message… on the context.
        case action(Assistant.Action)
        /// A question about an attachment (P12).
        case attachment(accountID: String, messageID: String, partID: String)
    }

    /// What the panel works on: the selected message, or a conversation
    /// of `count` messages (`selection` newest first; with `partial` only
    /// its newest message is known yet).
    public struct Context: Sendable, Equatable {
        public var selection: Assistant.Selection
        public var count: Int
        public var partial: Bool
        /// The message's subject, or the conversation's: what the chip
        /// names once a conversation is about it. Mail text, shown as one
        /// line (`Assistant.conversationLabel`), never sent to the model.
        public var subject: String
        /// The conversation (thread) it belongs to; "" when not known.
        public var threadID: String

        public init(
            selection: Assistant.Selection, count: Int = 1, partial: Bool = false, subject: String = "",
            threadID: String = ""
        ) {
            self.selection = selection
            self.count = max(count, selection.messageIDs.count)
            self.partial = partial
            self.subject = subject
            self.threadID = threadID
        }

        public var conversation: Bool { count > 1 }

        /// Whether `other` is part of this context, or this of it: the same
        /// account and a message in common, or, when either is a
        /// conversation, the same thread (a folded conversation knows only
        /// its newest message until its members are resolved).
        public func overlaps(_ other: Context) -> Bool {
            guard !selection.accountID.isEmpty, selection.accountID == other.selection.accountID else { return false }
            if selection.messageIDs.contains(where: { !$0.isEmpty && other.selection.messageIDs.contains($0) }) {
                return true
            }
            return (conversation || other.conversation) && !threadID.isEmpty && threadID == other.threadID
        }
    }

    /// One context of a conversation that keeps its context: what the
    /// chip showed at its first question, or a selection added since.
    public struct Pinned: Sendable, Equatable {
        /// nil for all mail (nothing was selected, or the chip's context
        /// was removed, when the conversation began).
        public internal(set) var context: Context?
        /// The model was told about it since its Claude Code started.
        public internal(set) var announced: Bool
        /// Its identity while its members are resolved; never reused.
        let key: Int
    }

    /// What a message action or an attachment's question is about: a
    /// pinned context, or one the question pins (or adds) when it is sent.
    enum Target: Sendable, Equatable {
        case pinned(Int)
        case context(Context)
    }

    /// One question, as sent and as retried.
    struct Request: Sendable, Equatable {
        enum Kind: Sendable, Equatable {
            case free
            case action(Assistant.Action)
            case unread(accountID: String, folderID: String)
            case attachment(accountID: String, messageID: String, partID: String)
            /// What's on Today, Find a Free Slot (`Assistant.calendarPrompt`).
            case calendar(Assistant.Action)
        }

        var kind: Kind
        var label: String
        var text: String
        /// What the chip showed when it was asked: what the conversation is
        /// about when this question is its first.
        var inEffect: Context?
        /// What a message action or an attachment's question is about.
        var target: Target?
        /// Sign In… sent it: Claude Code signs in before it starts.
        var signIn = false
        /// Reconnect to ChatGPT sent it: the connection is made again
        /// before the question goes on.
        var reconnect = false
    }

    /// How long the members of a folded conversation are waited for.
    public nonisolated static let defaultResolveTimeout: Duration = .seconds(10)

    // MARK: Dependencies

    /// The provider in effect; nil (or a hook that answers nil) is the
    /// user's Claude Code.
    public var provider: (() -> (any AssistantProvider)?)?
    /// Builds the prompts (the daemon's assistant.prompt); without one no
    /// question can be sent.
    public var prompter: (any AssistantPrompter)?
    /// Connects the ChatGPT account again (its sign-in in the browser);
    /// true when it worked. nil: a lapsed connection offers nothing.
    public var reconnectProvider: (@MainActor () async -> Bool)?
    private var providerSession: (any AssistantSession)?
    private var providerTokens: [Settings.ChangeToken] = []
    public let settings: Settings
    public let locator: ClaudeCodeLocator
    private let bridge: String?
    private let socket: String
    private let directory: URL
    private let environment: [String: String]
    private let killGrace: Duration
    private let log = Logger(subsystem: "io.github.schotek.Malachi", category: "assistant")

    // MARK: Hooks

    /// Asks the user before the first question ever; true allows.
    /// Without a hook nothing is ever sent.
    public var consent: (@MainActor () async -> Bool)?
    /// Completes a partial context (a folded conversation's members,
    /// newest first); `done` should be called once, and the context's own
    /// selection is used when it is not called within `resolveTimeout`.
    public var resolveContext: (@MainActor (Context, @escaping @MainActor (Assistant.Selection) -> Void) -> Void)?
    /// Open Draft of a draft card (`ActionsController.openSavedDraft`).
    public var openDraft: (@MainActor (Assistant.DraftRef) -> Void)?
    /// Show in Calendar of a calendar card: Calendar mode, the Day view of
    /// the event's day.
    public var openInCalendar: (@MainActor (Assistant.CalendarRef) -> Void)?
    /// `items` changed.
    public var onChange: (@MainActor (Change) -> Void)?
    /// The phase, the context, the waiting action or the model changed.
    public var onState: (@MainActor () -> Void)?
    /// The question field should take the keyboard (a message action waits
    /// for the user's words).
    public var onFocusInput: (@MainActor () -> Void)?
    /// A question that was not sent (consent declined): its text goes back
    /// into the field.
    public var onRestoreInput: (@MainActor (String) -> Void)?
    /// The date for the calendar actions' prompts, YYYY-MM-DD.
    public var today: @MainActor () -> String = AssistantPanelController.localDate
    /// The UI language as a BCP 47 tag ("cs"), which the model answers in;
    /// "" or "en" is English.
    public var language: @MainActor () -> String = { Assistant.uiLanguage }
    /// How long `resolveContext` is waited for.
    public var resolveTimeout: Duration = AssistantPanelController.defaultResolveTimeout
    /// The view shows the card of tasks the assistant proposed
    /// (`Content.taskProposal`); without it a propose_task result adds
    /// nothing, as for a client that has no tasks yet.
    public var showsTaskProposals = false

    // MARK: State

    public private(set) var items: [Item] = []
    public private(set) var phase: Phase = .idle
    /// The list's selection, as the application last set it: the chip's
    /// context before the conversation's first question, compared with
    /// `pinned` after it.
    public private(set) var context: Context?
    /// The chip's remove button: all mail until the selection changes.
    public private(set) var contextRemoved = false
    /// What the conversation is about, in the order it was pinned; empty
    /// until its first question.
    public private(set) var pinned: [Pinned] = []
    /// The message action that waits for the user's words.
    public private(set) var pending: Pending?
    /// What the waiting action acts on; nil for the chip's context when
    /// its words are sent (before the first question).
    private var pendingTarget: Target?
    /// The conversation's Claude Code, kept between the questions.
    public private(set) var process: ClaudeCodeProcess?
    /// Nothing runs any more (the window went).
    public private(set) var closed = false

    /// Bumped by every question, `stop`, `newConversation` and `close`:
    /// the steps of an older question stop at their next `await`.
    private var gen = 0
    private var nextID = 0
    /// The assistant item that deltas stream into.
    private var streaming: Int?
    /// The activity items by tool call id, and each call's tool.
    private var activities: [String: Int] = [:]
    private var toolNames: [String: String] = [:]
    /// The turn has its calendar card.
    private var calendarCarded = false
    /// The question of the turn under way (or the last that failed), for
    /// Try Again.
    private var lastRequest: Request?
    /// The API refused the sign-in in the turn under way; refreshFailed:
    /// Claude Code could not refresh it.
    private var authFailed = false
    private var refreshFailed = false
    /// The sign-in's activity line, and the sign-in the question under way
    /// started.
    private var signingIn: Int?
    private var signInRun: ClaudeCodeLocator.SignInRun?
    private var settingsToken: Settings.ChangeToken?
    /// The next `Pinned.key`.
    private var nextKey = 0
    /// The pinned folded conversations whose members are being asked for.
    private var resolving: [Int: Task<Void, Never>] = [:]

    /// - Parameters:
    ///   - settings: the model, the consent, Claude Code's path.
    ///   - locator: finds and asks Claude Code.
    ///   - bridge: `malachi-mcp` beside the application, nil without.
    ///   - socket: the daemon's socket, for the bridge (`Paths.socket`).
    ///   - directory: Claude Code's working directory (empty, private).
    ///   - environment: the application's environment, filtered by
    ///     `Assistant.childEnv`.
    ///   - killGrace: SIGTERM to SIGKILL (tests shorten it).
    public init(
        settings: Settings, locator: ClaudeCodeLocator, bridge: String?, socket: String,
        directory: URL = ClaudeCodeLocator.defaultDirectory,
        environment: [String: String] = ProcessInfo.processInfo.environment,
        killGrace: Duration = ClaudeCodeProcess.defaultKillGrace
    ) {
        self.settings = settings
        self.locator = locator
        self.bridge = bridge
        self.socket = socket
        self.directory = directory
        self.environment = environment
        self.killGrace = killGrace
        for key in [Settings.Key.assistantProvider, .assistantCodexPath, .assistantChatGPTModel] {
            providerTokens.append(settings.onChange(key) { [weak self] in self?.newConversation() })
        }
        settingsToken = settings.onChange(.assistantModel) { [weak self] in
            self?.onState?()
        }
    }

    /// Ends the conversation for good (the application quits).
    public func close() {
        guard !closed else { return }
        closed = true
        gen += 1
        endSignIn()
        process?.terminate()
        process = nil
        settingsToken?.cancel()
        settingsToken = nil
    }

    // MARK: Reading

    public var running: Bool { phase != .idle }

    /// A question is under way and nothing in the transcript shows it: no
    /// answer streams, no tool and no sign-in is at work. The view shows
    /// that it waits (a spinner below the transcript): from the question
    /// until Claude Code answers, and between a tool's result and what comes
    /// next. It is read from the items, so it holds at every change and
    /// `onState`. (GTK: `Controller.Waiting`.)
    public var waiting: Bool {
        guard phase != .idle else { return false }
        return !items.contains { item in
            switch item.content {
            case .assistant(text: _, streaming: true), .activity(label: _, done: false):
                return true
            default:
                return false
            }
        }
    }

    /// The conversation keeps its context: its first question was asked.
    public var isPinned: Bool { !pinned.isEmpty }

    /// The chip's context before the conversation's first question: the
    /// list's, unless removed.
    public var effectiveContext: Context? {
        contextRemoved ? nil : context
    }

    /// The chip's text: the selection it follows (`Assistant.contextLabel`)
    /// until the conversation's first question, then what the
    /// conversation is about (`pinnedLabel`).
    public var contextLabel: String {
        isPinned ? Self.pinnedLabel(pinned.map(\.context)) : Assistant.contextLabel(effectiveContext?.count ?? 0)
    }

    /// Whether the bar "Another message is selected" shows: the
    /// conversation keeps its context and the list's selection is part of
    /// none of it.
    public var anotherSelected: Bool {
        guard isPinned, !closed, let c = context else { return false }
        return !pinned.contains { $0.context?.overlaps(c) == true }
    }

    /// Whether the quick actions (Summarize, Draft a Reply…, Tasks and
    /// Deadlines) can run: nothing under way, and something to act on.
    public var canRunActions: Bool {
        phase == .idle && !closed && quickTarget != nil
    }

    /// Controller.CanSummarizeUnread: whether the quick action Summarize
    /// Unread in This Folder can run: `folder` says whether the window has
    /// a folder it can be summarised for (the Assistant menu item's
    /// condition), and nothing is under way. It needs no selected message.
    public func canSummarizeUnread(folder: Bool) -> Bool {
        folder && phase == .idle && !closed
    }

    /// What the quick actions act on: the chip's context before the
    /// conversation's first question, the newest pinned context after it
    /// (none when that is all mail).
    private var quickTarget: Target? {
        guard isPinned else { return effectiveContext.map { .context($0) } }
        guard let p = pinned.last, let c = p.context, !c.selection.messageIDs.isEmpty else { return nil }
        return .pinned(p.key)
    }

    /// The chip's text for what a conversation is about (the contexts
    /// in `pinned` order, nil for all mail): one context its subject
    /// (without one, the message or the conversation's count), all mail
    /// "All mail", several the number of their messages, each counted
    /// once (`Assistant.conversationLabel`).
    static func pinnedLabel(_ contexts: [Context?]) -> String {
        let mail = contexts.compactMap { $0 }.filter { !$0.selection.messageIDs.isEmpty }
        if contexts.count == 1 {
            return mail.first.map { subjectLabel($0) } ?? Assistant.contextLabel(0)
        }
        let n = messageCount(mail)
        switch n {
        case 0: return Assistant.contextLabel(0)
        case 1: return subjectLabel(mail[0])
        default: return Assistant.conversationLabel(subject: "", messages: n)
        }
    }

    /// One context's chip: its subject; without one, the message or the
    /// conversation's count.
    private static func subjectLabel(_ c: Context) -> String {
        let hasSubject = !Assistant.oneLine(c.subject, limit: Assistant.maxSubject).isEmpty
        return Assistant.conversationLabel(subject: c.subject, messages: hasSubject ? 1 : c.count)
    }

    /// The messages of `contexts`, each counted once; a folded
    /// conversation's members that are not known yet count as its count
    /// says.
    static func messageCount(_ contexts: [Context]) -> Int {
        var seen = Set<[String]>()
        var unknown = 0
        for c in contexts {
            let ids = c.selection.messageIDs.filter { !$0.isEmpty }
            for id in ids {
                seen.insert([c.selection.accountID, id])
            }
            if c.partial {
                unknown += max(0, c.count - ids.count)
            }
        }
        return seen.count + unknown
    }

    /// The question field's placeholder for the waiting action.
    public var placeholder: String {
        let t = Assistant.panelTexts()
        switch pending {
        case .action(.draftReply)?: return t.replyPlaceholder
        case .action?, .attachment?: return t.askPlaceholder
        case nil: return t.placeholder
        }
    }

    /// The label over the question field while an action waits.
    public var pendingLabel: String {
        switch pending {
        case .action(let a)?: return Assistant.panelLabel(a)
        case .attachment?: return Assistant.texts().askFile
        case nil: return ""
        }
    }

    /// The panel's subtitle: "Claude Code · Sonnet", or the provider's
    /// name and model ("ChatGPT (Codex, experimental) · gpt-6", an `ai`
    /// account's name and model).
    public var subtitle: String {
        if let p = provider?() {
            let model = p.model.isEmpty ? L10n.T("Use the provider’s default model") : p.model
            return p.name + " · " + model
        }
        return Assistant.targetName(.code) + " · " + Assistant.modelName(settings.assistantModel)
    }

    // MARK: The context

    /// The list's selection changed: before the conversation's first
    /// question the chip follows it (and a removed context comes back);
    /// after it, the bar "Another message is selected" may come or go.
    public func setContext(_ c: Context?) {
        guard c != context || contextRemoved else { return }
        context = c
        contextRemoved = false
        if !isPinned, c == nil, case .action? = pending {
            pending = nil
            pendingTarget = nil
        }
        onState?()
    }

    /// The chip's remove button: all mail until the next selection. Only
    /// before the conversation's first question.
    public func removeContext() {
        guard !isPinned, !contextRemoved, context != nil else { return }
        contextRemoved = true
        if case .action? = pending {
            pending = nil
            pendingTarget = nil
        }
        onState?()
    }

    /// The bar's Add to Conversation: the list's selection joins what the
    /// conversation is about; the next free question tells the model
    /// (`Assistant.addedContextPreamble`).
    public func addSelection() {
        guard !closed, anotherSelected, let c = context else { return }
        add(c)
        onState?()
    }

    /// Appends `c` to what the conversation is about; a folded
    /// conversation's members are asked for at once, while the list still
    /// shows it selected.
    @discardableResult
    private func add(_ c: Context) -> Int {
        let key = newKey()
        pinned.append(Pinned(context: c, announced: false, key: key))
        if c.partial {
            _ = resolvePinned(key)
        }
        return key
    }

    /// The newest pinned context `c` is part of.
    private func pinnedKey(of c: Context) -> Int? {
        pinned.last { $0.context?.overlaps(c) == true }?.key
    }

    private func pinnedContext(_ key: Int) -> Context? {
        pinned.first { $0.key == key }?.context
    }

    private func newKey() -> Int {
        defer { nextKey += 1 }
        return nextKey
    }

    // MARK: Questions

    /// A quick action (the panel's buttons) on the chip's context, or,
    /// once the conversation keeps its context, on its newest pinned
    /// context: Summarize and Tasks and Deadlines send at once, Draft a
    /// Reply… and Ask About This Message… wait for the user's words.
    /// Nothing while a question is under way or without anything to act
    /// on.
    public func run(_ a: Assistant.Action) {
        guard !closed, phase == .idle, Assistant.messageActions.contains(a), let target = quickTarget else { return }
        perform(a, on: target)
    }

    /// A message action of a menu (the Assistant menu, the Message menu, a
    /// message window) on `c`, the selection or the window's message.
    /// Before the conversation's first question the chip takes `c` and the
    /// action runs on it; after it, the action runs on the pinned context
    /// `c` is part of, and a `c` that is part of none is added first (the
    /// action's prompt names its ids, so the model needs no other word of
    /// it).
    public func run(_ a: Assistant.Action, on c: Context) {
        guard !closed, phase == .idle, Assistant.messageActions.contains(a) else { return }
        guard isPinned else {
            setContext(c)
            run(a)
            return
        }
        perform(a, on: .pinned(pinnedKey(of: c) ?? add(c)))
    }

    private func perform(_ a: Assistant.Action, on target: Target) {
        switch a {
        case .summarize, .tasks:
            start(Request(kind: .action(a), label: Assistant.label(a), text: "", inEffect: effectiveContext, target: target))
        default:
            pending = .action(a)
            pendingTarget = isPinned ? target : nil
            onState?()
            onFocusInput?()
        }
    }

    /// A calendar quick action (`Assistant.calendarActions`): What's on
    /// Today sends at once, Find a Free Slot waits for the user's words
    /// (how long, with whom, when). Neither needs a selection.
    public func runCalendar(_ a: Assistant.Action) {
        guard !closed, phase == .idle, Assistant.isCalendarAction(a) else { return }
        if a == .whatsOnToday {
            start(Request(
                kind: .calendar(a), label: Assistant.calendarLabel(a), text: "", inEffect: effectiveContext, target: nil))
            return
        }
        pending = .action(a)
        pendingTarget = nil
        onState?()
        onFocusInput?()
    }

    /// Whether the calendar quick actions can run: nothing under way.
    public var canRunCalendarActions: Bool {
        phase == .idle && !closed
    }

    /// Summarize Unread in This Folder, for a folder: sent at once.
    public func summarizeUnread(accountID: String, folderID: String) {
        guard !closed, phase == .idle, !accountID.isEmpty, !folderID.isEmpty else { return }
        start(Request(
            kind: .unread(accountID: accountID, folderID: folderID), label: Assistant.label(.unread), text: "",
            inEffect: effectiveContext, target: nil))
    }

    /// An attachment's question: waits for the user's words. Once the
    /// conversation keeps its context, the attachment's message is added
    /// to it when it is part of none of it (`subject` and `threadID` are
    /// the message's).
    public func askAttachment(
        accountID: String, messageID: String, partID: String, subject: String = "", threadID: String = ""
    ) {
        guard !closed, phase == .idle, !accountID.isEmpty, !messageID.isEmpty, !partID.isEmpty else { return }
        let c = Context(
            selection: Assistant.Selection(accountID: accountID, messageIDs: [messageID]), subject: subject,
            threadID: threadID)
        pending = .attachment(accountID: accountID, messageID: messageID, partID: partID)
        pendingTarget = isPinned ? .pinned(pinnedKey(of: c) ?? add(c)) : .context(c)
        onState?()
        onFocusInput?()
    }

    /// Drops the waiting action (a context it added stays).
    public func cancelPending() {
        guard pending != nil else { return }
        pending = nil
        pendingTarget = nil
        onState?()
    }

    /// The question field's Send: with a waiting action its prompt and the
    /// words, otherwise a free question. False when nothing was taken
    /// (empty, or a question under way); the field keeps its text then.
    @discardableResult
    public func submit(_ text: String) -> Bool {
        guard !closed, phase == .idle else { return false }
        let words = text.trimmingCharacters(in: .whitespacesAndNewlines)
        switch pending {
        case .action(let a)? where Assistant.isCalendarAction(a):
            guard !words.isEmpty else { return false }
            start(Request(
                kind: .calendar(a), label: Assistant.calendarLabel(a), text: words, inEffect: effectiveContext, target: nil))
        case .action(let a)?:
            // A reply may be drafted without instructions.
            guard !words.isEmpty || a == .draftReply,
                  let target = pendingTarget ?? effectiveContext.map({ .context($0) }) else { return false }
            start(Request(kind: .action(a), label: Assistant.label(a), text: words, inEffect: effectiveContext, target: target))
        case .attachment(let acc, let msg, let part)?:
            guard !words.isEmpty else { return false }
            start(Request(
                kind: .attachment(accountID: acc, messageID: msg, partID: part), label: Assistant.texts().askFile,
                text: words, inEffect: effectiveContext, target: pendingTarget))
        case nil:
            guard !words.isEmpty else { return false }
            start(Request(kind: .free, label: "", text: words, inEffect: effectiveContext, target: nil))
        }
        return true
    }

    /// Try Again on an error item: the same question once more.
    public func retry(_ itemID: Int) {
        guard !closed, phase == .idle, let req = lastRequest,
              let idx = items.firstIndex(where: { $0.id == itemID }),
              case .error(let text, true, let offer) = items[idx].content else { return }
        items[idx].content = .error(text, retry: false, offer: offer)
        onChange?(.updated(idx))
        start(req, echo: false)
    }

    /// Sign In… on an error item: Claude Code's own sign-in in the browser,
    /// then the same question once more.
    public func signIn(_ itemID: Int) {
        guard !closed, phase == .idle, var req = lastRequest,
              let idx = items.firstIndex(where: { $0.id == itemID }),
              case .error(let text, let retry, .signIn) = items[idx].content else { return }
        items[idx].content = .error(text, retry: retry, offer: .none)
        onChange?(.updated(idx))
        req.signIn = true
        start(req, echo: false)
    }

    /// Reconnect to ChatGPT on an error item: the account's sign-in, then
    /// the same question once more (GTK `ReconnectProvider`).
    public func reconnect(_ itemID: Int) {
        guard !closed, phase == .idle, var req = lastRequest, reconnectProvider != nil,
              let idx = items.firstIndex(where: { $0.id == itemID }),
              case .error(let text, let retry, .reconnectProvider) = items[idx].content else { return }
        items[idx].content = .error(text, retry: retry, offer: .none)
        onChange?(.updated(idx))
        req.reconnect = true
        start(req, echo: false)
    }

    /// A draft card's Open Draft.
    public func openDraft(_ itemID: Int) {
        guard let item = items.first(where: { $0.id == itemID }), case .draft(let ref) = item.content else { return }
        openDraft?(ref)
    }

    /// A calendar card's Show in Calendar.
    public func openCalendar(_ itemID: Int) {
        guard let item = items.first(where: { $0.id == itemID }), case .calendar(let ref) = item.content else { return }
        openInCalendar?(ref)
    }

    /// Stop: ends the process and the turn under way. The conversation
    /// keeps its context; the next question starts a new process, which is
    /// told the context again.
    public func stop() {
        guard phase != .idle else { return }
        gen += 1
        endSignIn()
        endProcess()
        closeTurn()
        phase = .idle
        append(.note(Assistant.panelTexts().stopped))
        onState?()
    }

    /// New Conversation (the header's button and the bar's): ends the
    /// process, empties the transcript and forgets what the conversation
    /// was about; the chip follows the selection again.
    public func newConversation() {
        gen += 1
        endSignIn()
        endProcess()
        items = []
        streaming = nil
        signingIn = nil
        activities = [:]
        toolNames = [:]
        pending = nil
        pendingTarget = nil
        lastRequest = nil
        pinned = []
        resolving = [:]
        contextRemoved = false
        phase = .idle
        onChange?(.reset)
        onState?()
    }

    // MARK: Sending

    private func start(_ req: Request, echo: Bool = true) {
        guard !closed, phase == .idle else { return }
        gen += 1
        let my = gen
        phase = .preparing
        onState?()
        Task { @MainActor [weak self] in
            await self?.prepare(req, my, echo: echo)
        }
    }

    /// The consent of the provider in effect: the settings' key for Claude
    /// Code and ChatGPT (`selectedAssistantConsent`); an `ai` account's is
    /// the account's own in the daemon (`AssistantProvider.hasConsent`,
    /// recorded by `acceptConsent`), never a key (GTK `providerSettings`).
    var consentGiven: Bool {
        if Assistant.sourceOf(settings.assistantProvider) == .account {
            return provider?()?.hasConsent == true
        }
        return settings.selectedAssistantConsent
    }

    private func recordConsent() {
        if Assistant.sourceOf(settings.assistantProvider) == .account {
            provider?()?.acceptConsent()
        } else {
            settings.selectedAssistantConsent = true
        }
    }

    private func prepare(_ req: Request, _ my: Int, echo: Bool) async {
        // 1. Consent, once ever.
        if !consentGiven {
            let allowed = await consent?() ?? false
            guard my == gen else { return }
            guard allowed else {
                phase = .idle
                onState?()
                if !req.text.isEmpty {
                    onRestoreInput?(req.text)
                }
                return
            }
            recordConsent()
        }
        // 2. The question in the transcript; the conversation's first
        // question pins what the chip showed, and what the question is
        // about joins it when it is part of none of it; a waiting action is
        // used up.
        var req = req
        if pinned.isEmpty {
            let key = newKey()
            pinned = [Pinned(context: req.inEffect, announced: false, key: key)]
            if req.inEffect?.partial == true {
                _ = resolvePinned(key)
            }
        }
        if case .context(let c)? = req.target {
            req.target = .pinned(pinnedKey(of: c) ?? add(c))
        }
        // Try Again sends the question, not the sign-in.
        var last = req
        last.signIn = false
        last.reconnect = false
        lastRequest = last
        clearRetries()
        if echo {
            append(.user(label: req.label, text: req.text))
        }
        pending = nil
        pendingTarget = nil
        onState?()
        // 3. What the model is told: a new Claude Code knows nothing of
        // the conversation yet; the contexts the prompt names have their
        // members first.
        if process?.running != true && providerSession?.running != true {
            for i in pinned.indices {
                pinned[i].announced = false
            }
        }
        for key in unresolved(req) {
            await resolvePinned(key).value
            guard my == gen else { return }
        }
        let turn: Turn
        let told: [Int]
        do {
            (turn, told) = try self.prompt(req)
        } catch {
            log.warning("assistant prompt: \(String(describing: error), privacy: .public)")
            fail(Assistant.stoppedText(String(describing: error)), retry: false)
            return
        }
        if Assistant.sourceOf(settings.assistantProvider) != .claude {
            if req.reconnect, reconnectProvider != nil {
                guard await reconnectFirst(my) else { return }
            }
            await providerPrompt(turn, told: told, generation: my)
            return
        }
        guard let prompter else {
            fail(Assistant.stoppedText(AssistantRequest.noPrompter), retry: false)
            return
        }
        // 4. The daemon's prompt: the message, and for a new conversation
        // the system prompt and the tools as well.
        let res: PromptResult
        do {
            (res, _) = try await Self.composeTurn(prompter, promptParams, turn)
        } catch {
            guard my == gen, !closed else { return }
            log.warning("assistant prompt: \(String(describing: error), privacy: .public)")
            fail(Assistant.stoppedText(AssistantRequest.promptReason(error)), retry: true)
            return
        }
        guard my == gen, !closed else { return }
        // Claude Code, started when the conversation has none.
        if process?.running != true {
            process = nil
            guard let path = locator.locate() else {
                fail(Assistant.panelTexts().notFound, retry: true, offer: .install)
                return
            }
            guard let bridge else {
                fail(Assistant.panelTexts().toolsMissing, retry: false)
                return
            }
            if req.signIn {
                guard await signInFirst(my) else { return }
            } else {
                locator.refresh()
                let signedIn = await locator.signedIn()
                guard my == gen else { return }
                if signedIn == false {
                    fail(Assistant.panelTexts().notSignedIn, retry: false, offer: .signIn)
                    return
                }
            }
            do {
                process = try launch(path, bridge, res)
            } catch {
                log.warning("assistant: \(String(describing: error), privacy: .public)")
                fail(Assistant.stoppedText(String(describing: error)), retry: true)
                return
            }
        }
        // 5. The turn, the message as the daemon built it.
        send(res.message, told: told)
    }

    /// Step 5: the turn, `message` as the daemon built it.
    private func send(_ message: String, told: [Int]) {
        guard let process, process.send(Assistant.userMessage(message)) else {
            fail(Assistant.stoppedText("claude is not running"), retry: true)
            return
        }
        for i in pinned.indices where told.contains(pinned[i].key) {
            pinned[i].announced = true
        }
        authFailed = false
        refreshFailed = false
        phase = .running
        onState?()
    }

    /// The prompter's parameters of the panel: the purpose and the UI
    /// language (`composeTurn` adds the input).
    var promptParams: AssistantPromptParams {
        AssistantPromptParams(purpose: .panel, language: language())
    }

    /// What a question sends: the text, and the contexts to tell the model
    /// about in front of it (none, one, or several when more than one
    /// pinned context is untold).
    struct Turn: Sendable, Equatable {
        var text: String
        var contexts: [PromptContext] = []
    }

    /// assistantpanel.composeTurn: the daemon's prompt of `turn` under
    /// `params`: the system prompt, the tools and the bridge's arguments of
    /// the panel, and the message of the turn; and the input a provider's
    /// session submits for it. With at most one context both are one
    /// assistant.prompt call. With several (a new process after Stop with
    /// two pinned contexts, two selections added before a question) the
    /// daemon is asked once per context, the context line of each answer
    /// (what precedes the text) is taken, and the message is the lines, one
    /// per line, a blank line and the text, as the clients composed it
    /// before the prompts moved to the daemon; the input is then that whole
    /// message as the text, without a context, so that a session gets the
    /// same message (assistant.prompt takes one context per turn,
    /// docs/api.md §4.18).
    static func composeTurn(
        _ prompter: any AssistantPrompter, _ params: AssistantPromptParams, _ turn: Turn
    ) async throws -> (PromptResult, PromptInput) {
        var params = params
        if turn.contexts.count <= 1 {
            let input = PromptInput(text: turn.text, context: turn.contexts.first)
            params.input = input
            return (try await prompter.prompt(params), input)
        }
        var first = PromptResult(systemPrompt: "")
        var lines: [String] = []
        for (i, c) in turn.contexts.enumerated() {
            params.input = PromptInput(text: turn.text, context: c)
            let res = try await prompter.prompt(params)
            if i == 0 {
                first = res
            }
            let suffix = "\n\n" + turn.text
            if res.message.hasSuffix(suffix) {
                let line = String(res.message.dropLast(suffix.count))
                if !line.isEmpty {
                    lines.append(line)
                }
            }
        }
        var message = turn.text
        if !lines.isEmpty {
            message = lines.joined(separator: "\n") + "\n\n" + turn.text
        }
        first.message = message
        return (first, PromptInput(text: message))
    }

    /// assistantpanel.providerPrompt: the turn of a provider's session:
    /// the daemon's prompt of `turn` (`composeTurn`) is asked for first;
    /// the running session then gets the turn's input, else a session is
    /// opened with the panel's prompt (the system prompt with the profile,
    /// the tools and the bridge's arguments) and gets it.
    private func providerPrompt(_ turn: Turn, told: [Int], generation my: Int) async {
        guard let provider = provider?(), let bridge else {
            fail(L10n.T("Could not connect to ChatGPT."), retry: false)
            return
        }
        guard let prompter else {
            fail(Assistant.stoppedText(AssistantRequest.noPrompter), retry: false)
            return
        }
        let res: PromptResult
        let input: PromptInput
        do {
            (res, input) = try await Self.composeTurn(prompter, promptParams, turn)
        } catch {
            guard my == gen, !closed else { return }
            log.warning("assistant prompt: \(String(describing: error), privacy: .public)")
            fail(Assistant.stoppedText(AssistantRequest.promptReason(error)), retry: true)
            return
        }
        guard my == gen, !closed else { return }
        if providerSession?.running == true {
            await sendProvider(input, told: told, generation: my)
            return
        }
        do {
            let session = try await provider.start(AssistantSessionSpec(
                purpose: .panel, language: language(), bridgePath: bridge, systemPrompt: res.systemPrompt,
                tools: AssistantRequest.Tools(
                    bridge: bridge, socket: socket, bridgeArgs: res.bridgeArgs, allowed: Assistant.prefixTools(res.tools))))
            guard my == gen, !closed else {
                session.terminate()
                return
            }
            providerSession = session
            session.onEvents = { [weak self, weak session] events in
                guard let self, let session, self.providerSession === session, !self.closed else { return }
                self.handle(events)
            }
            session.onExit = { [weak self, weak session] reason in
                guard let self, let session, self.providerSession === session, !self.closed else { return }
                self.providerSession = nil
                if self.phase == .running {
                    self.providerFail(reason, retry: true)
                }
            }
        } catch {
            guard my == gen, !closed else { return }
            providerFail((error as? ChatGPTFailure)?.code ?? "chatgpt_request_failed", retry: false)
            return
        }
        await sendProvider(input, told: told, generation: my)
    }

    /// The turn's input to the provider's session.
    private func sendProvider(_ input: PromptInput, told: [Int], generation my: Int) async {
        guard let session = providerSession else {
            providerFail("codex_session_closed", retry: false)
            return
        }
        for i in pinned.indices where told.contains(pinned[i].key) {
            pinned[i].announced = true
        }
        authFailed = false
        refreshFailed = false
        phase = .running
        onState?()
        do {
            try await session.submit(input)
        } catch {
            guard my == gen, providerSession === session, phase == .running else { return }
            endProcess()
            providerFail((error as? ChatGPTFailure)?.code ?? "chatgpt_request_failed", retry: false)
        }
    }

    /// The error line of a provider's reason (GTK `providerFail`,
    /// `providerFailure`): Codex missing offers Try Again; a connection
    /// that is missing or lapsed offers Reconnect to ChatGPT (when the
    /// window gave `reconnectProvider`), an `ai` account whose consent is
    /// not given or whose key was refused Set Up in Integrations…; the
    /// plan's limit offers Try Again; anything else is the failure's own
    /// line (a daemon session's failure class has a sentence of its own)
    /// with `retry`.
    private func providerFail(_ reason: String, retry: Bool) {
        let f = AssistantRequest.providerFailure(reason)
        var text = f.text
        var retry = retry
        var offer: Offer = .none
        switch f {
        case .notFound:
            retry = true
        case .notSignedIn(let r):
            retry = false
            if r.hasPrefix(Assistant.apiFailurePrefix) {
                offer = .setUpInIntegrations
            } else if reconnectProvider != nil {
                offer = .reconnectProvider
                text = L10n.T("Could not connect to ChatGPT.")
            }
        case .limit:
            retry = true
        default:
            break
        }
        if offer == .reconnectProvider || offer == .setUpInIntegrations {
            // The next question needs a new session of the account.
            endProcess()
        }
        fail(text, retry: retry, offer: offer)
    }

    /// Connects ChatGPT again, shown as an activity line; true once it
    /// worked. Otherwise the turn ends with Could not connect and
    /// Reconnect to ChatGPT again.
    private func reconnectFirst(_ my: Int) async -> Bool {
        endProcess() // a session of the account that lapsed is no use
        signingIn = append(.activity(label: Assistant.signInTexts().waiting, done: false))
        let ok = await reconnectProvider?() ?? false
        guard my == gen, !closed else { return false }
        closeSignIn()
        if !ok {
            fail(L10n.T("Could not connect to ChatGPT."), retry: false, offer: .reconnectProvider)
        }
        return ok
    }

    /// Runs Claude Code's sign-in, shown as an activity line; true once it
    /// is signed in. Anything else ends the turn with the reason and Sign
    /// In… again (false, as when the question was overtaken meanwhile).
    private func signInFirst(_ my: Int) async -> Bool {
        let texts = Assistant.signInTexts()
        signingIn = append(.activity(label: texts.waiting, done: false))
        let run = locator.startSignIn()
        signInRun = run
        let result = await run.result
        guard my == gen else { return false }
        signInRun = nil
        closeSignIn()
        switch result {
        case .done:
            return true
        case .failed(let reason):
            fail(Assistant.signInFailedText(reason), retry: false, offer: .signIn)
        case .timedOut:
            fail(texts.timedOut, retry: false, offer: .signIn)
        case .notFound:
            fail(Assistant.panelTexts().notFound, retry: true, offer: .install)
        case .cancelled: // the settings' sign-in took its place
            fail(Assistant.panelTexts().notSignedIn, retry: false, offer: .signIn)
        }
        return false
    }

    /// Ends the sign-in the question under way started; its end is not
    /// reported.
    private func endSignIn() {
        guard let run = signInRun else { return }
        signInRun = nil
        locator.cancelSignIn(run)
    }

    /// The sign-in's activity line is over.
    private func closeSignIn() {
        guard let idx = signingIn else { return }
        signingIn = nil
        if items.indices.contains(idx), case .activity(let label, false) = items[idx].content {
            items[idx].content = .activity(label: label, done: true)
            onChange?(.updated(idx))
        }
    }

    /// The turn of a question (the daemon builds the message from it,
    /// `composeTurn`) and the keys of the pinned contexts it tells the
    /// model about. A free question carries every context not told yet
    /// (the conversation's first as it is, one added later marked `added`;
    /// the daemon's context line goes in front of the question); a message
    /// action names its context's ids in its own prompt, and an
    /// attachment's question its message's.
    private func prompt(_ req: Request) throws -> (Turn, [Int]) {
        switch req.kind {
        case .free:
            var turn = Turn(text: req.text)
            var told: [Int] = []
            for (i, p) in pinned.enumerated() where !p.announced {
                told.append(p.key)
                guard let s = p.context?.selection else { continue }
                if let c = Self.promptContext(s, added: i > 0) {
                    turn.contexts.append(c)
                }
            }
            return (turn, told)
        case .action(let a):
            guard case .pinned(let key)? = req.target, let c = pinnedContext(key) else {
                throw Assistant.Failure.noMessages
            }
            return (Turn(text: try Assistant.prompt(.app, a, c.selection) + req.text), [key])
        case .unread(let acc, let folder):
            return (Turn(text: try Assistant.unreadPrompt(accountID: acc, folderID: folder)), [])
        case .calendar(let a):
            return (Turn(text: try Assistant.calendarPrompt(a, date: today()) + req.text), [])
        case .attachment(let acc, let msg, let part):
            let p = try Assistant.attachmentPrompt(accountID: acc, messageID: msg, partID: part) + req.text
            if case .pinned(let key)? = req.target,
               pinnedContext(key)?.selection == Assistant.Selection(accountID: acc, messageIDs: [msg]) {
                return (Turn(text: p), [key])
            }
            return (Turn(text: p), [])
        }
    }

    /// assistantpanel.promptContext: the context of a turn for `sel`: the
    /// account and the ids newest first, at most `Assistant.maxMessages`
    /// non-empty ones (the daemon names them); nil without an account or
    /// without an id, and then the question goes alone.
    static func promptContext(_ sel: Assistant.Selection, added: Bool) -> PromptContext? {
        guard !sel.accountID.isEmpty else { return nil }
        var ids: [MessageID] = []
        for id in sel.messageIDs where !id.isEmpty {
            if ids.count == Assistant.maxMessages {
                break
            }
            ids.append(MessageID(rawValue: id))
        }
        guard !ids.isEmpty else { return nil }
        return PromptContext(accountId: AccountID(rawValue: sel.accountID), messageIds: ids, added: added)
    }

    /// The pinned folded conversations whose members the prompt of `req`
    /// needs: every one a free question tells the model about, a message
    /// action's own.
    private func unresolved(_ req: Request) -> [Int] {
        let keys: [Int]
        switch req.kind {
        case .free:
            keys = pinned.filter { !$0.announced }.map(\.key)
        case .action:
            guard case .pinned(let key)? = req.target else { return [] }
            keys = [key]
        case .unread, .attachment, .calendar:
            return []
        }
        return keys.filter { pinnedContext($0)?.partial == true }
    }

    /// Asks once for the members of a pinned folded conversation (the
    /// application answers while the list still shows it selected, and
    /// with its own selection otherwise); a question that needs them waits
    /// for the same answer.
    private func resolvePinned(_ key: Int) -> Task<Void, Never> {
        if let t = resolving[key] {
            return t
        }
        let t = Task { @MainActor [weak self] in
            guard let self, let c = self.pinnedContext(key), c.partial else { return }
            let sel = await self.resolve(c)
            self.resolving[key] = nil
            self.settle(key, sel)
        }
        resolving[key] = t
        return t
    }

    /// A pinned folded conversation's members arrived.
    private func settle(_ key: Int, _ sel: Assistant.Selection) {
        guard let i = pinned.firstIndex(where: { $0.key == key }), var c = pinned[i].context, c.partial,
              !sel.messageIDs.isEmpty, sel != c.selection else { return }
        c.selection = sel
        c.count = sel.messageIDs.count
        c.partial = false
        pinned[i].context = c
        onState?()
    }

    /// The context's selection, its members asked for when partial.
    private func resolve(_ c: Context) async -> Assistant.Selection {
        guard c.partial, let resolveContext else { return c.selection }
        return await withCheckedContinuation { (cont: CheckedContinuation<Assistant.Selection, Never>) in
            let once = Once()
            resolveContext(c) { sel in
                if once.fire() {
                    cont.resume(returning: sel.messageIDs.isEmpty ? c.selection : sel)
                }
            }
            let timeout = resolveTimeout
            Task { @MainActor in
                try? await Task.sleep(for: timeout)
                if once.fire() {
                    cont.resume(returning: c.selection)
                }
            }
        }
    }

    /// Starts Claude Code for a new conversation with the daemon's prompt
    /// `res`: the system prompt with the user's profile, the tools and the
    /// bridge's arguments.
    private func launch(_ path: String, _ bridge: String, _ res: PromptResult) throws -> ClaudeCodeProcess {
        try FileManager.default.createDirectory(
            at: directory, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
        let options = Assistant.Options(bridge: bridge, socket: socket, model: settings.assistantModel, prompt: res)
        let p = ClaudeCodeProcess(
            executable: path, arguments: Assistant.args(options),
            environment: Assistant.childEnvironment(environment, claudePath: path), directory: directory,
            killGrace: killGrace)
        p.onEvents = { [weak self, weak p] events in
            guard let self, let p, p === self.process else { return }
            self.handle(events)
        }
        p.onExit = { [weak self, weak p] exit in
            guard let self, let p, p === self.process else { return }
            self.exited(exit)
        }
        try p.start()
        return p
    }

    // MARK: The stream

    private func handle(_ events: [Assistant.Event]) {
        for e in events {
            guard process != nil || providerSession != nil else { return }
            switch e.kind {
            case .systemInit:
                guard e.bridgeConnected else {
                    log.warning("assistant: the malachi MCP server is not connected")
                    endProcess()
                    fail(Assistant.panelTexts().toolsMissing, retry: false)
                    return
                }
            case .textDelta:
                if let idx = streaming, case .assistant(let text, _) = items[idx].content {
                    items[idx].content = .assistant(text: text + e.text, streaming: true)
                    onChange?(.updated(idx))
                } else if !e.text.isEmpty {
                    streaming = append(.assistant(text: e.text, streaming: true))
                }
            case .text:
                if let idx = streaming, case .assistant(let text, _) = items[idx].content {
                    items[idx].content = .assistant(text: e.text.isEmpty ? text : e.text, streaming: false)
                    streaming = nil
                    onChange?(.updated(idx))
                } else if !e.text.isEmpty {
                    append(.assistant(text: e.text, streaming: false))
                }
            case .toolUse:
                closeStreaming()
                let idx = append(.activity(label: Assistant.activityLabel(e.tool), done: false))
                if !e.toolUseID.isEmpty {
                    activities[e.toolUseID] = idx
                    toolNames[e.toolUseID] = e.tool
                }
            case .toolResult:
                if let idx = activities.removeValue(forKey: e.toolUseID), case .activity(let label, false) = items[idx].content {
                    items[idx].content = .activity(label: label, done: true)
                    onChange?(.updated(idx))
                }
                let tool = toolNames.removeValue(forKey: e.toolUseID)
                if tool == "create_draft", !e.isError, let ref = Assistant.parseDraftResult(e.resultText) {
                    append(.draft(ref))
                } else if tool == Assistant.proposeProfileTool, !e.isError, let id = Assistant.parseProposalResult(e.resultText) {
                    append(.proposal(id))
                } else if tool == Assistant.proposeEventTool, !e.isError, let id = Assistant.parseEventProposalResult(e.resultText) {
                    append(.eventProposal(id))
                } else if tool == Assistant.proposeTaskTool, !e.isError {
                    if showsTaskProposals, let id = Assistant.parseTaskProposalResult(e.resultText) {
                        append(.taskProposal(id))
                    }
                } else if let tool, !e.isError, !calendarCarded,
                          let ref = Assistant.parseCalendarResult(tool: tool, e.resultText) {
                    calendarCarded = true
                    append(.calendar(ref))
                }
            case .result:
                log.info("assistant turn: success \(e.success, privacy: .public), cost \(e.costUSD, privacy: .public) USD, \(e.denied.count, privacy: .public) denied")
                for tool in e.denied {
                    log.info("assistant: denied \(tool, privacy: .public)")
                }
                closeTurn()
                phase = .idle
                if e.success {
                    lastRequest = nil
                } else if authFailed {
                    // A new sign-in takes a new Claude Code.
                    endProcess()
                    append(.error(Assistant.panelTexts().notSignedIn, retry: false, offer: .signIn))
                } else if refreshFailed {
                    // Its words say what happened and what helps: Try Again
                    // in a minute, or a new sign-in now; either way a new
                    // Claude Code.
                    endProcess()
                    append(.error(Assistant.stoppedText(e.resultText), retry: true, offer: .signIn))
                } else {
                    append(.error(Assistant.stoppedText(e.resultText), retry: true))
                }
                authFailed = false
                refreshFailed = false
                onState?()
            case .failure:
                // Claude Code's own words for a turn the API refused: the
                // result repeats them.
                log.info("assistant: the API refused the turn: \(e.failure, privacy: .public)")
                if e.notSignedIn {
                    authFailed = true
                } else if e.refreshFailed {
                    refreshFailed = true
                }
            case .other:
                continue
            }
        }
    }

    /// The process ended: during a turn that is an error with its reason;
    /// between turns (or while the next question is being prepared) the
    /// next question starts a new one.
    private func exited(_ exit: ClaudeCodeProcess.Exit) {
        process = nil
        log.info("assistant: claude ended with status \(exit.status, privacy: .public)")
        guard phase == .running else { return }
        closeTurn()
        phase = .idle
        append(.error(Assistant.stoppedText(exit.description), retry: true))
        onState?()
    }

    /// Ends the turn with an error line and its buttons.
    private func fail(_ text: String, retry: Bool, offer: Offer = .none) {
        closeTurn()
        phase = .idle
        append(.error(text, retry: retry, offer: offer))
        onState?()
    }

    /// Try Again and the offers belong to the last question only.
    private func clearRetries() {
        for (idx, item) in items.enumerated() {
            if case .error(let text, let retry, let offer) = item.content, retry || offer != .none {
                items[idx].content = .error(text, retry: false, offer: .none)
                onChange?(.updated(idx))
            }
        }
    }

    /// Terminates the conversation's process; its end is not reported.
    private func endProcess() {
        let session = providerSession; providerSession = nil
        session?.onEvents = nil; session?.onExit = nil; session?.terminate()
        let p = process
        process = nil
        p?.terminate()
    }

    /// Nothing streams any more and every activity is over.
    private func closeTurn() {
        closeStreaming()
        closeSignIn()
        for idx in activities.values.sorted() {
            if case .activity(let label, false) = items[idx].content {
                items[idx].content = .activity(label: label, done: true)
                onChange?(.updated(idx))
            }
        }
        activities = [:]
        toolNames = [:]
        calendarCarded = false
    }

    private func closeStreaming() {
        guard let idx = streaming else { return }
        streaming = nil
        if case .assistant(let text, true) = items[idx].content {
            items[idx].content = .assistant(text: text, streaming: false)
            onChange?(.updated(idx))
        }
    }

    @discardableResult
    private func append(_ c: Content) -> Int {
        items.append(Item(id: nextID, content: c))
        nextID += 1
        let idx = items.count - 1
        onChange?(.appended(idx))
        return idx
    }

    /// Today in the user's time zone, YYYY-MM-DD.
    public static func localDate() -> String {
        let f = DateFormatter()
        f.locale = Locale(identifier: "en_US_POSIX")
        f.calendar = Calendar(identifier: .gregorian)
        f.timeZone = .current
        f.dateFormat = "yyyy-MM-dd"
        return f.string(from: Date())
    }
}

/// A flag that fires once.
@MainActor
private final class Once {
    private var fired = false

    func fire() -> Bool {
        guard !fired else { return false }
        fired = true
        return true
    }
}
