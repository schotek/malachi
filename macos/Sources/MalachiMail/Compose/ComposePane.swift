// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore
import os

/// What hosts a `ComposePane`: the compose window (`ComposeWindowController`)
/// or, inline, the board's case detail. The pane tells it of what the
/// window around it shows (the title, Send), of toasts and of its end;
/// everything else (the draft, the fields, the editor) is the pane's.
@MainActor
protocol ComposePaneHost: AnyObject {
    /// The window open panels and alerts go on (nil: the pane's own).
    var paneWindow: NSWindow? { get }
    /// `ComposePane.titleText` changed (the subject was edited).
    func paneTitleChanged(_ pane: ComposePane)
    /// The draft controller enabled or disabled Send (`ComposeForm.setSendEnabled`).
    func paneSendEnabledChanged(_ pane: ComposePane, _ enabled: Bool)
    /// A short message for the user (`ComposeForm.toast`).
    func paneToast(_ text: String)
    /// The draft controller decided the form goes (`ComposeForm.closeWindow`),
    /// or, for the board, that the draft was deleted elsewhere (`.lost`).
    func paneDidEnd(_ pane: ComposePane, _ end: ComposePane.End)
    /// Inline layout: the editor took another height.
    func paneHeightChanged(_ pane: ComposePane)
}

/// The content of a compose window (compose.blp, ui/internal/compose/compose.go):
/// the header fields, the editor and the action card under it (attachments,
/// the assistant's row, the formatting bar behind its toggle, From and
/// Send), the draft behind them
/// (`ComposeDraftController` over `ComposeForm`) and the compose and Format
/// actions of the menu bar, which reach the pane through the responder
/// chain (`MalachiActions`). Every string shown from mail data is plain
/// text.
///
/// Two layouts (`Options.Layout`): `.window` is the compose window's
/// content (the window keeps its title bar with the draft's status and
/// menu, the close question, Escape and the assistant's rewrite, forwards
/// the actions to the pane when it is first responder itself, and wires the
/// assistant's row; Send with ⌘↩ is the card's); `.inline` is a
/// reply edited in place in the board's case detail: no From row (the
/// reply is from-locked; the detail shows the account), the editor in its
/// sized mode (it takes the height of its document between a minimum and a
/// cap, then scrolls inside), and a footer row of its own with Attach, the
/// status line, Discard and Send. The inline Send has no key equivalent: a
/// button's ⌘↩ would fire from anywhere in the main window; ⌘↩ reaches the
/// pane through the menu's Send only while the keyboard is inside it.
///
/// The window layout shows a new reply's or forward's original, as
/// `draft.create` prepared it, in a read-only panel under the editor
/// (`ComposeBodyLayout`): its disclosure only hides it, its checkbox decides
/// whether the draft and the message include it. Below it sits the action
/// card with the assistant's row (`composeAssistantBar`), which the window
/// wires. The
/// inline layout keeps the body whole: the board's reply is a saved draft.
@MainActor
final class ComposePane: NSViewController, NSTextFieldDelegate {
    struct Options {
        enum Layout {
            /// The compose window's content.
            case window
            /// Inline in the board's case detail: sized editor, footer row,
            /// no From row.
            case inline
        }

        var layout: Layout
        /// Who keeps the draft (`ComposeDraftController.owner`).
        var owner: DraftOwner

        init(layout: Layout = .window, owner: DraftOwner = .window) {
            self.layout = layout
            self.owner = owner
        }
    }

    /// How the pane ended (`ComposePaneHost.paneDidEnd`).
    enum End: Equatable {
        /// The message (or comment) was queued; the text is the
        /// confirmation ("Message queued for sending").
        case sent(String)
        /// The user discarded it.
        case discarded
        /// It closed otherwise (nothing at stake, or after the close
        /// question).
        case closed
        /// `.board`: the draft was deleted elsewhere (`ComposeDraftController.onLost`).
        case lost
    }

    let state: AppState
    /// The compose manager's controller: the account list (`accounts`,
    /// `placeholder`, `knownAccounts`) and, for a window, `onSent`.
    let composer: ComposeController
    let params: ComposeParams
    let editor: any EditorView
    let options: Options
    /// The body split for the window layout: the editor's part and the
    /// prepared original under it (empty: none, or the inline layout).
    let bodyLayout: ComposeBodyLayout
    /// The read-only view of `bodyLayout.quotedHTML` (nil without one).
    private let quotedEditor: ComposeEditorView?
    private let quoteSection = FillStackView()
    private let quoteDisclosure = NSButton()
    private let includeQuote = NSButton(checkboxWithTitle: "", target: nil, action: nil)
    /// The view of the original is shown; collapsed at first.
    private var quoteExpanded = false
    /// The window layout's assistant bar; the window wires and shows it.
    let composeAssistantBar = ComposeAssistantBar()
    let draft: ComposeDraftController
    /// The toast overlay of the window layout (installed over the content);
    /// inline toasts go to the host.
    let toasts = ToastPresenter()
    weak var host: (any ComposePaneHost)?

    let header: ComposeHeaderView
    /// The issue and its visibility in place of `header` in comment mode
    /// (ComposePane+Comment.swift); nil for an e-mail.
    private(set) lazy var commentHeader: CommentHeaderView? = params.comment.map { CommentHeaderView(comment: $0) }
    let formatToolbar: FormatToolbar
    let chips = AttachmentChipsView()
    let statusLabel = NSTextField(labelWithString: "")
    private let plainHint = NSTextField(labelWithString: L10n.T("This message will be sent as plain text."))
    private let plainHintRow: NSView

    /// The formatting bar's toggle in the action card, and the bar's
    /// capsule floating over the card while the toggle is on.
    private var formatToggle: NSButton?
    private let formatCapsule = PassthroughView()
    private var imageButton: NSButton?

    /// The footer's buttons (inline), the action card's (window).
    private(set) var attachButton: NSButton?
    private(set) var discardButton: NSButton?
    private(set) var sendButton: NSButton?
    /// Inline layout: the editor's height (sized mode), and the document
    /// height the editor last reported (nil until it did).
    private var editorHeight: NSLayoutConstraint?
    private(set) var contentHeight: CGFloat?

    /// The identities of the From row (`accounts`).
    private(set) var accounts: [Account] = []
    /// The identity the user picked in From (`chosenAccount`); until they
    /// do, `params.accountID` is what From shows, also after the account
    /// list arrives in place of the placeholder.
    private var chosenAccountID: AccountID?
    /// The attachments listed over the formatting bar (`attachments`).
    var attachments: [DraftAttachment] = []
    /// The completion of the To, Cc and Bcc rows (`suggest`).
    private(set) var suggestions: [RecipientSuggestionsController] = []
    /// The formatting at the caret as last reported (for the Format menu).
    private(set) var editorState = EditorState()
    /// The editor content as of the last flush: a `changed` carrying the
    /// same content is the flush's own report, not an edit.
    private var lastFlushedHTML: String?
    /// The confirmation the draft controller gave with a send, for
    /// `End.sent`.
    private var sentText: String?
    /// The pane ended (`paneDidEnd` was called once).
    private(set) var ended = false
    private let log = Logger(subsystem: "io.github.schotek.Malachi", category: "compose")

    /// - Parameters:
    ///   - state: the application state (client, settings, alerts).
    ///   - accounts: the compose manager's controller (the From list, the
    ///     placeholder, every known account for a comment).
    ///   - params: what the pane is prefilled with.
    ///   - editor: the formatted-text editor to put into the editor slot
    ///     (`ComposeEditorView(sized: true)` for the inline layout).
    ///   - options: the layout and who keeps the draft.
    init(state: AppState, accounts controller: ComposeController, params: ComposeParams, editor: any EditorView,
         options: Options = Options())
    {
        self.state = state
        composer = controller
        self.params = params
        self.editor = editor
        self.options = options
        bodyLayout = options.layout == .window
            ? ComposeBodyLayout(params) : ComposeBodyLayout(ComposeParams(kind: .edit, bodyHTML: params.bodyHTML))
        quotedEditor = bodyLayout.quotedHTML.isEmpty ? nil : ComposeEditorView(sized: true, readOnly: true)
        header = ComposeHeaderView(showsFrom: false, plain: options.layout == .window)
        formatToolbar = FormatToolbar(flat: options.layout == .window)
        draft = ComposeDraftController(client: state.client, settings: state.settings, placeholder: { [weak controller] in
            controller?.placeholder ?? true
        }, owner: options.owner)

        plainHint.font = Typo.caption
        plainHint.textColor = Tint.secondary
        plainHint.alignment = .left
        plainHintRow = Self.inset(plainHint, top: 4, left: 12, bottom: 4, right: 12)
        plainHintRow.isHidden = composeRichText
        super.init(nibName: nil, bundle: nil)

        view = options.layout == .inline ? buildInlineContent() : buildContent()
        chips.onRemove = { [weak self] id in
            self?.removeAttachment(id)
        }
        chips.onPreview = { [weak self] a, tile in
            guard let self else { return }
            DraftAttachmentPreview.show(a, accountID: self.account.id, client: self.state.client, source: tile) { [weak self] text in
                self?.toast(text)
            }
        }
        // The editor's callbacks first, as in compose.go: `ready` and
        // `state` may follow the load at any time.
        wireEditor()
        applyCommentMode()

        // Prefill before connecting change handlers so it does not count
        // as an edit.
        header.toField.stringValue = AddressList.format(params.to)
        header.ccField.stringValue = AddressList.format(params.cc)
        header.bccField.stringValue = AddressList.format(params.bcc)
        header.subjectField.stringValue = params.subject
        header.setCcBccVisible(cc: !params.cc.isEmpty, bcc: !params.bcc.isEmpty)
        updateTitle()
        draft.setOriginal(inReplyTo: params.inReplyTo, forwarding: params.forwarding, comment: params.comment)
        // A draft opened from the Drafts folder is the user's already: its
        // id and version make the saves updates, and closing never deletes it.
        draft.setOpened(draftID: params.draftID, version: params.version, replaces: params.replaces,
                        fromDrafts: params.kind == .edit)
        // Until the editor reported `ready` and `editorLoaded` marked the
        // user's own text as an edit, closing the window asks.
        draft.ownTextPending = options.layout == .window && !params.ownHTML.isEmpty
        editor.load(bodyHTML: bodyLayout.editorHTML)
        if let quotedEditor {
            quotedEditor.load(bodyHTML: bodyLayout.quotedHTML)
            // The plain text of the original is taken once, whole; what
            // the view then shows is trimmed for the eye only.
            quotedEditor.onReady = { [weak self, weak quotedEditor] in
                quotedEditor?.flush {
                    guard let self, let quotedEditor else { return }
                    if self.quotedPlain == nil {
                        self.quotedPlain = quotedEditor.text()
                    }
                    quotedEditor.trimQuoteDisplay(attribution: self.params.attribution)
                }
            }
            quotedEditor.onCrashed = { [weak self, weak quotedEditor] in
                guard let self else { return }
                quotedEditor?.load(bodyHTML: self.bodyLayout.quotedHTML)
            }
        }
        setAccounts(controller.accounts, placeholder: controller.placeholder)
        // What the backend imported for the template (a quoted original's
        // pictures, a forwarded message's files): listed and shown now,
        // bound by the first save.
        setAttachments(params.attachments)

        wireRows()
        wireToolbar()
        wireDraft()
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    /// The view that should have the keyboard first: To, or the editor of
    /// a comment (the window's `initialFirstResponder`).
    var initialResponder: NSView {
        isComment ? editor.view : header.toField.editor
    }

    /// Escape may close the window: no recipient suggestions and no link
    /// popover are showing (they take Escape themselves).
    var popupsHidden: Bool {
        !suggestions.contains { $0.isVisible } && !formatToolbar.isLinkPopoverShown
    }

    /// The draft controller's finishing step (`.board`): flush, save when
    /// dirty, clean up; true when nothing typed was lost. On false the pane
    /// stays usable (its autosave armed), so the host may keep it and call
    /// again. The host bounds the wait.
    func finish() async -> Bool {
        let ok = await draft.finish()
        if draft.draft.closed {
            tearDown()
        }
        return ok
    }

    /// The plain text of the prepared original ("" without one).
    var quotedText: String { quotedPlain ?? quotedEditor?.text() ?? "" }
    private var quotedPlain: String?

    /// The window really closes (or the host drops the pane): pending
    /// suggestion searches must not touch the rows after this, and the
    /// draft is cleaned up.
    func cleanup() {
        tearDown()
        draft.cleanup()
    }

    private func tearDown() {
        for s in suggestions {
            s.cleanup() // a pending search must not touch the rows after this
        }
    }

    // MARK: Layout

    /// The window layout: the header rows, the plain-text hint, the editor,
    /// the quoted original and the action card, top to bottom. The status
    /// line is the window's (its title bar shows `statusLabel`).
    private func buildContent() -> NSView {
        let editorBox = makeEditorBox()
        editorBox.setContentHuggingPriority(.defaultLow, for: .vertical)
        editorBox.setContentCompressionResistancePriority(.defaultLow, for: .vertical)
        let minimumEditorHeight = editorBox.heightAnchor.constraint(greaterThanOrEqualToConstant: 100)
        minimumEditorHeight.priority = .defaultHigh
        minimumEditorHeight.isActive = true
        configureStatusLabel()
        statusLabel.alignment = .right
        statusLabel.translatesAutoresizingMaskIntoConstraints = false
        statusLabel.widthAnchor.constraint(lessThanOrEqualToConstant: 260).isActive = true
        let top = commentHeader.map { Self.inset($0, top: 12, left: 12, bottom: 6, right: 12) }
            ?? Self.inset(header, top: 0, left: 4, bottom: 0, right: 4)

        let root = FillStackView()
        root.spacing = 0
        // The page never runs out under the window's edge: what does not
        // fit is taken from the quoted original and the editor, not
        // clipped off the action card.
        root.setClippingResistancePriority(.required, for: .vertical)
        // The formatting capsule floats over the end of the editor.
        let editorArea = NSView()
        editorArea.translatesAutoresizingMaskIntoConstraints = false
        editorArea.wantsLayer = true
        editorArea.addSubview(editorBox)
        editorSlot = editorArea
        let capsule = makeFormatCapsule()
        editorArea.addSubview(capsule)
        NSLayoutConstraint.activate([
            editorBox.topAnchor.constraint(equalTo: editorArea.topAnchor),
            editorBox.bottomAnchor.constraint(equalTo: editorArea.bottomAnchor),
            editorBox.leadingAnchor.constraint(equalTo: editorArea.leadingAnchor),
            editorBox.trailingAnchor.constraint(equalTo: editorArea.trailingAnchor),
            capsule.bottomAnchor.constraint(equalTo: editorArea.bottomAnchor, constant: -4),
            capsule.leadingAnchor.constraint(equalTo: editorArea.leadingAnchor),
            capsule.trailingAnchor.constraint(equalTo: editorArea.trailingAnchor),
        ])
        editorArea.setContentHuggingPriority(.defaultLow, for: .vertical)
        editorArea.setContentCompressionResistancePriority(.defaultLow, for: .vertical)
        for v in [top, plainHintRow, editorArea, makeQuoteSection(), makeActionCard()] {
            root.addArrangedSubview(v)
        }
        for v in root.arrangedSubviews where v !== editorArea {
            v.setContentHuggingPriority(.required, for: .vertical)
        }

        // One sheet of the text background from the title bar down: the
        // rows, the editor and the card are parts of the same page.
        let container = NSBox()
        container.boxType = .custom
        container.titlePosition = .noTitle
        container.borderWidth = 0
        container.cornerRadius = 0
        container.fillColor = .textBackgroundColor
        container.contentViewMargins = .zero
        container.translatesAutoresizingMaskIntoConstraints = false
        container.addSubview(root)
        NSLayoutConstraint.activate([
            root.topAnchor.constraint(equalTo: container.topAnchor),
            root.bottomAnchor.constraint(equalTo: container.bottomAnchor),
            root.leadingAnchor.constraint(equalTo: container.leadingAnchor),
            root.trailingAnchor.constraint(equalTo: container.trailingAnchor),
        ])
        toasts.install(over: container)
        return container
    }

    /// The formatting bar of the window layout: a capsule centred over the
    /// action card, there while the card's Formatting toggle is on.
    private func makeFormatCapsule() -> NSView {
        let capsule: NSView
        if #available(macOS 26.0, *) {
            // The system's glass, as the groups of the window's toolbar.
            let glass = ComposeGlassCapsuleView()
            let content = NSView()
            content.addSubview(formatToolbar)
            NSLayoutConstraint.activate([
                formatToolbar.topAnchor.constraint(equalTo: content.topAnchor),
                formatToolbar.bottomAnchor.constraint(equalTo: content.bottomAnchor),
                formatToolbar.leadingAnchor.constraint(equalTo: content.leadingAnchor),
                formatToolbar.trailingAnchor.constraint(equalTo: content.trailingAnchor),
            ])
            glass.contentView = content
            NSLayoutConstraint.activate([
                glass.widthAnchor.constraint(equalTo: formatToolbar.widthAnchor),
                glass.heightAnchor.constraint(equalTo: formatToolbar.heightAnchor),
            ])
            capsule = glass
        } else {
            let drawn = ComposeCapsuleView()
            drawn.addSubview(formatToolbar)
            NSLayoutConstraint.activate([
                formatToolbar.topAnchor.constraint(equalTo: drawn.topAnchor),
                formatToolbar.bottomAnchor.constraint(equalTo: drawn.bottomAnchor),
                formatToolbar.leadingAnchor.constraint(equalTo: drawn.leadingAnchor),
                formatToolbar.trailingAnchor.constraint(equalTo: drawn.trailingAnchor),
            ])
            capsule = drawn
        }
        formatCapsule.translatesAutoresizingMaskIntoConstraints = false
        formatCapsule.addSubview(capsule)
        NSLayoutConstraint.activate([
            capsule.topAnchor.constraint(equalTo: formatCapsule.topAnchor, constant: 6),
            formatCapsule.bottomAnchor.constraint(equalTo: capsule.bottomAnchor, constant: 6),
            capsule.centerXAnchor.constraint(equalTo: formatCapsule.centerXAnchor),
            capsule.leadingAnchor.constraint(greaterThanOrEqualTo: formatCapsule.leadingAnchor, constant: 14),
            formatCapsule.trailingAnchor.constraint(greaterThanOrEqualTo: capsule.trailingAnchor, constant: 14),
        ])
        formatCapsule.isHidden = true
        return formatCapsule
    }

    /// The card under the editor of the window layout: the attachment
    /// tiles, the assistant's row and the row
    /// `[Formatting] [Attach] [Image] … From [Send]`.
    /// Send is the suggested action with ⌘↩; a comment has neither the
    /// attachments nor From.
    private func makeActionCard() -> NSView {
        // TRANSLATORS: Tooltip of the button of the compose window that shows or hides the formatting bar.
        let toggle = Self.cardButton("format-text-rich", L10n.T("Formatting"), self, #selector(toggleFormatting(_:)))
        toggle.setButtonType(.pushOnPushOff)
        formatToggle = toggle
        let attach = Self.cardButton("mail-attachment", L10n.T("Attach Files"), self, Action.attachFiles)
        attachButton = attach
        let image = Self.cardButton("insert-image", L10n.T("Insert Image"), self, Action.insertImage)
        image.isHidden = isComment && !Jira.commentAllows(.image)
        imageButton = image

        let from = header.fromPopup
        from.font = .systemFont(ofSize: 12)
        from.isHidden = isComment
        let fromLabel = NSTextField(labelWithString: L10n.T("From"))
        fromLabel.font = .systemFont(ofSize: 12)
        fromLabel.textColor = Tint.secondary
        fromLabel.isHidden = isComment
        fromLabel.setContentHuggingPriority(.required, for: .horizontal)
        from.setContentCompressionResistancePriority(NSLayoutConstraint.Priority(200), for: .horizontal)
        from.widthAnchor.constraint(lessThanOrEqualToConstant: 260).isActive = true

        let send = NSButton(title: mn(L10n.T("_Send")), image: Icon.symbol("paperplane.fill", size: .toolbar),
                            target: self, action: Action.sendMessage)
        // A filled capsule in the accent colour where the system has the
        // shape (the glass bezel drops the fill).
        send.bezelStyle = .rounded
        send.controlSize = .large
        if #available(macOS 26.0, *) {
            send.borderShape = .capsule
        }
        send.imagePosition = .imageLeading
        send.imageScaling = .scaleProportionallyDown
        send.bezelColor = .controlAccentColor
        send.keyEquivalent = "\r"
        send.keyEquivalentModifierMask = .command
        send.toolTip = mn(L10n.T("_Send")) + " (⌘↩)"
        send.setAccessibilityLabel(mn(L10n.T("_Send")))
        send.setContentHuggingPriority(.required, for: .horizontal)
        send.setContentCompressionResistancePriority(.required, for: .horizontal)
        sendButton = send

        let spacer = NSView()
        spacer.setContentHuggingPriority(NSLayoutConstraint.Priority(1), for: .horizontal)
        let row = NSStackView(views: [toggle, attach, image, spacer, fromLabel, from, send])
        row.orientation = .horizontal
        row.alignment = .centerY
        row.spacing = 4
        row.setCustomSpacing(2, after: fromLabel)
        row.setCustomSpacing(12, after: from)
        row.edgeInsets = NSEdgeInsets(top: 8, left: 8, bottom: 8, right: 8)

        let stack = FillStackView(fillingViews: [chips, composeAssistantBar, row])
        stack.spacing = 0
        for v in stack.arrangedSubviews {
            v.setContentHuggingPriority(.required, for: .vertical)
        }

        let card = NSBox()
        card.boxType = .custom
        card.titlePosition = .noTitle
        card.cornerRadius = 16
        card.borderWidth = 1
        card.borderColor = Tint.cardBorder
        card.fillColor = Tint.cardFill
        card.contentViewMargins = .zero
        card.translatesAutoresizingMaskIntoConstraints = false
        if let content = card.contentView {
            content.addSubview(stack)
            NSLayoutConstraint.activate([
                stack.topAnchor.constraint(equalTo: content.topAnchor),
                stack.bottomAnchor.constraint(equalTo: content.bottomAnchor),
                stack.leadingAnchor.constraint(equalTo: content.leadingAnchor),
                stack.trailingAnchor.constraint(equalTo: content.trailingAnchor),
            ])
        }
        return Self.inset(card, top: 6, left: 14, bottom: 14, right: 14)
    }

    /// A plain icon of the action card's row, as the assistant's beside
    /// the field above it.
    static func cardButton(_ icon: String, _ label: String, _ target: AnyObject?, _ action: Selector) -> NSButton {
        let big = NSImage.SymbolConfiguration(pointSize: 17, weight: .regular)
        let glyph = Icon.image(icon, size: .toolbar)
        let b = NSButton(image: glyph.withSymbolConfiguration(big) ?? glyph, target: target, action: action)
        b.isBordered = false
        b.imagePosition = .imageOnly
        b.contentTintColor = .secondaryLabelColor
        // A 32 pt square to aim at; a toggle that is on fills it.
        b.wantsLayer = true
        b.layer?.cornerRadius = 8
        b.translatesAutoresizingMaskIntoConstraints = false
        NSLayoutConstraint.activate([
            b.widthAnchor.constraint(equalToConstant: 32),
            b.heightAnchor.constraint(equalToConstant: 32),
        ])
        b.refusesFirstResponder = true
        b.toolTip = label
        b.setAccessibilityLabel(label)
        b.setContentHuggingPriority(.required, for: .horizontal)
        return b
    }

    /// The card's Formatting toggle: the bar shows or goes.
    @objc private func toggleFormatting(_ sender: Any?) {
        let on = formatToggle?.state == .on
        formatToggle?.contentTintColor = on ? .controlAccentColor : .secondaryLabelColor
        formatToggle?.layer?.backgroundColor = on ? NSColor.controlAccentColor.withAlphaComponent(0.14).cgColor : nil
        formatCapsule.isHidden = !on
        // Room under the last line, so the capsule covers no text.
        (editor as? ComposeEditorView)?.setBottomPadding(on ? 56 : 0)
    }

    /// The inline layout: the header without From (or the comment's), the
    /// attachment chips, the formatting bar, the plain-text hint, the sized
    /// editor and the footer row `[Attach] status … [Discard] [Send]`, top
    /// to bottom, as tall as its content (the host scrolls it).
    private func buildInlineContent() -> NSView {
        let editorBox = makeEditorBox()
        let height = editorBox.heightAnchor.constraint(equalToConstant: EditorHeight.minimum)
        height.isActive = true
        editorHeight = height
        configureStatusLabel()

        let root = FillStackView()
        root.spacing = 0
        for v in [
            Self.inset(commentHeader.map { $0 as NSView } ?? header, top: 0, left: 0, bottom: 6, right: 0),
            chips, formatToolbar, plainHintRow, editorBox, footerRow(),
        ] {
            root.addArrangedSubview(v)
            v.setContentHuggingPriority(.required, for: .vertical)
        }
        let container = NSView()
        container.translatesAutoresizingMaskIntoConstraints = false
        container.addSubview(root)
        NSLayoutConstraint.activate([
            root.topAnchor.constraint(equalTo: container.topAnchor),
            root.bottomAnchor.constraint(equalTo: container.bottomAnchor),
            root.leadingAnchor.constraint(equalTo: container.leadingAnchor),
            root.trailingAnchor.constraint(equalTo: container.trailingAnchor),
        ])
        return container
    }

    /// The prepared original under the editor (window layout; hidden
    /// without one): a hairline, a row that says who wrote it (the
    /// attribution; "Quoted Message" without one) with the checkbox that
    /// decides whether the message includes it at its end, and, unfolded,
    /// the original itself as tall as it is up to a share of the window.
    /// The hairline is a handle: dragging it shares the height between the
    /// editor and the original as the user likes (a double click gives the
    /// choice back), for this window.
    private func makeQuoteSection() -> NSView {
        quoteSection.spacing = 0
        guard let quotedEditor else {
            quoteSection.isHidden = true
            return quoteSection
        }
        let texts = ComposeAssistantPrompt.texts(kind: params.kind)
        // One line: a forward's attribution is a block of header lines
        // under a ruled title, and the heading is that title without its
        // rule; the block stays in the original below.
        var who = params.attribution.trimmingCharacters(in: .whitespacesAndNewlines)
        if let end = who.firstIndex(where: \.isNewline) {
            who = String(who[..<end])
        }
        who = who.trimmingCharacters(in: .whitespaces)
            .trimmingCharacters(in: CharacterSet(charactersIn: "-"))
            .trimmingCharacters(in: .whitespaces)
        if who.hasSuffix(":") {
            who.removeLast()
            who = who.trimmingCharacters(in: .whitespaces)
        }
        quoteDisclosure.title = who.isEmpty ? texts.quoted : who
        quoteDisclosure.bezelStyle = .inline
        quoteDisclosure.isBordered = false
        quoteDisclosure.font = .systemFont(ofSize: 12)
        quoteDisclosure.contentTintColor = .secondaryLabelColor
        quoteDisclosure.imagePosition = .imageLeading
        quoteDisclosure.lineBreakMode = .byTruncatingTail
        quoteDisclosure.alignment = .left
        quoteDisclosure.target = self
        quoteDisclosure.action = #selector(toggleQuote(_:))
        quoteDisclosure.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        includeQuote.state = .on
        includeQuote.title = texts.include
        includeQuote.controlSize = .small
        includeQuote.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
        includeQuote.contentTintColor = .secondaryLabelColor
        includeQuote.target = self
        includeQuote.action = #selector(changeQuoteIncluded(_:))
        includeQuote.setContentHuggingPriority(.required, for: .horizontal)
        includeQuote.setContentCompressionResistancePriority(.required, for: .horizontal)
        let spacer = NSView()
        spacer.setContentHuggingPriority(NSLayoutConstraint.Priority(1), for: .horizontal)
        let heading = NSStackView(views: [quoteDisclosure, spacer, includeQuote])
        heading.spacing = 12
        // The rows of the header are 16 pt in; so is this one.
        let handle = QuoteResizeHandle(inset: 16)
        handle.onBegin = { [weak self] in
            guard let self else { return }
            if !self.quoteExpanded {
                self.quoteExpanded = true
                self.renderQuoteDisclosure()
            }
            self.quoteDragStart = self.quoteHeight?.constant ?? Self.quoteMinimum
        }
        handle.onDrag = { [weak self] up in
            guard let self else { return }
            self.quoteUserHeight = self.quoteDragStart + up
            self.applyQuoteHeight()
        }
        handle.onReset = { [weak self] in
            self?.quoteUserHeight = nil
            self?.applyQuoteHeight()
        }
        quoteSection.addArrangedSubview(handle)
        quoteSection.addArrangedSubview(Self.inset(heading, top: 3, left: 16, bottom: 7, right: 16))
        // The page's own margin is 12 pt.
        quoteSection.addArrangedSubview(Self.inset(quotedEditor, top: 0, left: 4, bottom: 0, right: 4))
        let height = quotedEditor.heightAnchor.constraint(equalToConstant: Self.quoteMinimum)
        // Under the priority a window keeps its size with (500): a tall
        // original takes its height from the editor, never from the
        // window, which would otherwise grow with it off the screen.
        height.priority = NSLayoutConstraint.Priority(490)
        height.isActive = true
        quoteHeight = height
        quotedEditor.setContentCompressionResistancePriority(.defaultLow, for: .vertical)
        quotedEditor.onHeight = { [weak self] h in
            self?.quoteContentHeight = h
            self?.applyQuoteHeight()
        }
        renderQuoteDisclosure()
        return quoteSection
    }

    private static let quoteMinimum: CGFloat = 48
    /// The share of the pane's height the unfolded original may take.
    private static let quoteShare: CGFloat = 0.4
    private var quoteHeight: NSLayoutConstraint?
    private var quoteContentHeight: CGFloat?
    /// The height the user dragged the original to (nil: ours), and the
    /// height the drag in progress began at.
    private var quoteUserHeight: CGFloat?
    private var quoteDragStart: CGFloat = 0
    /// The editor's part of the window layout, and the least of it a
    /// dragged original leaves.
    private weak var editorSlot: NSView?
    private static let editorLeast: CGFloat = 100

    /// The original is as tall as its document, up to a share of the pane;
    /// or as tall as the user dragged it, while the editor keeps its room.
    private func applyQuoteHeight() {
        guard let quoteHeight else { return }
        let h: CGFloat
        if let user = quoteUserHeight {
            // The original and the editor share what they have between
            // them now; the editor keeps its least.
            let shown = quotedEditor?.frame.height ?? quoteHeight.constant
            let shared = shown + (editorSlot?.frame.height ?? Self.editorLeast)
            let most = max(Self.quoteMinimum, shared - Self.editorLeast)
            h = min(max(user, Self.quoteMinimum), most)
        } else {
            let cap = max(Self.quoteMinimum, view.bounds.height * Self.quoteShare)
            h = min(max(quoteContentHeight ?? Self.quoteMinimum, Self.quoteMinimum), cap)
        }
        if abs(quoteHeight.constant - h) >= 0.5 {
            quoteHeight.constant = h
        }
    }

    @objc private func toggleQuote(_ sender: Any?) {
        quoteExpanded.toggle()
        renderQuoteDisclosure()
    }

    private func renderQuoteDisclosure() {
        quotedEditor?.superview?.isHidden = !quoteExpanded
        let chevron = NSImage(systemSymbolName: quoteExpanded ? "chevron.down" : "chevron.right", accessibilityDescription: nil)
        quoteDisclosure.image = chevron?.withSymbolConfiguration(NSImage.SymbolConfiguration(pointSize: 10, weight: .semibold))
        quoteDisclosure.setAccessibilityValue(quoteExpanded ? L10n.T("Expanded") : L10n.T("Collapsed"))
        applyQuoteHeight()
    }

    /// An original the message leaves out is dimmed.
    private func renderQuoteIncluded() {
        let on = includeQuote.state == .on
        quotedEditor?.alphaValue = on ? 1 : 0.4
        quoteDisclosure.alphaValue = on ? 1 : 0.55
    }

    @objc private func changeQuoteIncluded(_ sender: Any?) {
        renderQuoteIncluded()
        draft.markDirty()
    }

    /// The footer of the inline layout. Send is the suggested action but
    /// has no key equivalent (`ComposePane` comment); Attach is not there
    /// in comment mode (`applyCommentMode`).
    private func footerRow() -> NSView {
        let attach = NSButton(image: Icon.image("mail-attachment", size: .toolbar), target: self, action: Action.attachFiles)
        attach.bezelStyle = .rounded
        attach.toolTip = L10n.T("Attach Files")
        attach.setAccessibilityLabel(L10n.T("Attach Files"))
        attach.setContentHuggingPriority(.required, for: .horizontal)
        attachButton = attach
        let discard = NSButton(title: mn(L10n.T("_Discard")), target: self, action: Action.discardDraft)
        discard.bezelStyle = .rounded
        discard.setAccessibilityLabel(mn(L10n.T("_Discard")))
        discard.setContentHuggingPriority(.required, for: .horizontal)
        discardButton = discard
        let send = NSButton(title: mn(L10n.T("_Send")), image: Icon.symbol("paperplane.fill", size: .toolbar),
                            target: self, action: Action.sendMessage)
        send.bezelStyle = .rounded
        send.imagePosition = .imageLeading
        send.imageScaling = .scaleProportionallyDown
        send.bezelColor = .controlAccentColor
        send.keyEquivalent = ""
        send.setAccessibilityLabel(mn(L10n.T("_Send")))
        send.setContentHuggingPriority(.required, for: .horizontal)
        sendButton = send
        statusLabel.setContentHuggingPriority(.defaultLow, for: .horizontal)
        let row = NSStackView(views: [attach, statusLabel, discard, send])
        row.orientation = .horizontal
        row.alignment = .centerY
        row.distribution = .fill
        row.spacing = 8
        row.edgeInsets = NSEdgeInsets(top: 8, left: 0, bottom: 0, right: 0)
        row.translatesAutoresizingMaskIntoConstraints = false
        return row
    }

    /// The editor in its slot, on the text background.
    private func makeEditorBox() -> NSBox {
        let editorBox = NSBox()
        editorBox.boxType = .custom
        editorBox.titlePosition = .noTitle
        editorBox.borderWidth = 0
        editorBox.cornerRadius = 0
        editorBox.fillColor = .textBackgroundColor
        editorBox.contentViewMargins = .zero
        editorBox.translatesAutoresizingMaskIntoConstraints = false
        let editorView = editor.view
        editorView.translatesAutoresizingMaskIntoConstraints = false
        if let content = editorBox.contentView {
            content.addSubview(editorView)
            NSLayoutConstraint.activate([
                editorView.topAnchor.constraint(equalTo: content.topAnchor),
                editorView.bottomAnchor.constraint(equalTo: content.bottomAnchor),
                editorView.leadingAnchor.constraint(equalTo: content.leadingAnchor),
                editorView.trailingAnchor.constraint(equalTo: content.trailingAnchor),
            ])
        }
        return editorBox
    }

    private func configureStatusLabel() {
        statusLabel.font = Typo.caption
        statusLabel.textColor = Tint.secondary
        statusLabel.alignment = .left
        statusLabel.lineBreakMode = .byTruncatingTail
        statusLabel.maximumNumberOfLines = 1
        statusLabel.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
    }

    /// A view with margins around it (the Blueprint's margin-* properties).
    static func inset(_ v: NSView, top: CGFloat, left: CGFloat, bottom: CGFloat, right: CGFloat) -> NSView {
        let c = NSView()
        c.translatesAutoresizingMaskIntoConstraints = false
        v.translatesAutoresizingMaskIntoConstraints = false
        c.addSubview(v)
        NSLayoutConstraint.activate([
            v.topAnchor.constraint(equalTo: c.topAnchor, constant: top),
            c.bottomAnchor.constraint(equalTo: v.bottomAnchor, constant: bottom),
            v.leadingAnchor.constraint(equalTo: c.leadingAnchor, constant: left),
            c.trailingAnchor.constraint(equalTo: v.trailingAnchor, constant: right),
        ])
        return c
    }

    // MARK: Inline height

    /// The current height of the inline editor (0 in the window layout).
    var editorFrameHeight: CGFloat { editorHeight?.constant ?? 0 }

    /// The height the cap is taken from: the visible height of the scroll
    /// view the pane sits in, else the window's content.
    private var visibleHeight: CGFloat {
        if let scroll = view.enclosingScrollView {
            return scroll.contentView.bounds.height
        }
        return view.window?.contentLayoutRect.height ?? 0
    }

    /// Sized editor: the document's height, clamped to the inline rule.
    private func editorReported(_ h: CGFloat) {
        contentHeight = h
        applyEditorHeight()
    }

    private func applyEditorHeight() {
        guard let editorHeight else { return }
        let h = EditorHeight(content: contentHeight ?? 0, visible: visibleHeight).height
        guard abs(editorHeight.constant - h) >= 0.5 else { return }
        editorHeight.constant = h
        host?.paneHeightChanged(self)
    }

    /// A new visible height moves the cap.
    override func viewDidLayout() {
        super.viewDidLayout()
        applyQuoteHeight()
        applyEditorHeight()
    }

    // MARK: Wiring

    private func wireEditor() {
        editor.onState = { [weak self] st in
            guard let self else { return }
            self.editorState = st
            self.formatToolbar.applyState(st)
        }
        editor.onChanged = { [weak self] in
            guard let self else { return }
            self.noteOwnText()
            // The `changed` a flush produces reports what is being saved;
            // only other content is an edit (see `flushEditor`).
            if let flushed = self.lastFlushedHTML, flushed == self.editor.html() {
                return
            }
            self.lastFlushedHTML = nil
            self.draft.markDirty()
        }
        editor.onReady = { [weak self] in
            guard let self else { return }
            if self.params.kind != .new, self.params.kind != .edit {
                self.editor.focusStart()
            }
            // The draft controller learns how the editor wrote what it was
            // given (the board's pane, `editorReady`), and text the user
            // typed before the window opened (the chat's quick-reply bar,
            // `ComposeParams.ownHTML`) counts as an edit, so the autosave
            // and the question on close apply.
            self.draft.editorLoaded(ownText: self.options.layout == .window && !self.params.ownHTML.isEmpty)
            self.noteOwnText()
        }
        editor.onCrashed = { [weak self] in
            guard let self, !self.draft.draft.closed else { return }
            self.toast(L10n.T("The editor crashed; your last text was restored"))
            self.editor.load(bodyHTML: self.editor.html())
        }
        editor.onDropFiles = { [weak self] urls in
            guard let self else { return }
            for url in urls where url.isFileURL {
                self.importFile(path: url.path, name: url.lastPathComponent, inline: false, then: nil)
            }
        }
        // Pasted text that looks like Markdown: the daemon renders it
        // (draft.markdown); without an answer the text goes in as it is.
        let client = state.client
        editor.onPaste = { text, answer in
            Task { @MainActor in
                answer(await markdownPaste(text, client: client))
            }
        }
        // A pasted picture goes in as Insert Image puts one (an inline
        // cid: part); WebKit's own paste would be lost on saving.
        editor.onPasteImage = { [weak self] in
            self?.pasteImage()
        }
        if options.layout == .inline {
            editor.onHeight = { [weak self] h in
                self?.editorReported(h)
            }
        }
    }

    /// The assistant's row asks for a message or for a change of what is
    /// written, by whether the editor holds text.
    private func noteOwnText() {
        composeAssistantBar.setHasText(!editor.text().trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
    }

    /// compose.go `wireRows`.
    private func wireRows() {
        let client = state.client
        for field in header.recipientFields {
            let s = RecipientSuggestionsController(field: field, client: client) { [weak self] in
                self?.account.id ?? ComposeController.placeholderAccounts[0].id
            }
            s.onChanged = { [weak self] in
                guard let self, !self.draft.draft.closed else { return }
                self.validateRow(field)
                self.draft.markDirty()
            }
            suggestions.append(s)
        }
        header.subjectField.delegate = self
        header.onFromChanged = { [weak self] in
            guard let self else { return }
            self.chosenAccountID = self.account.id
            self.draft.markDirty()
            // Another identity means other address books: what is shown
            // was asked on behalf of the previous one.
            for s in self.suggestions {
                s.hide()
            }
        }
        header.onShowCcBcc = { [weak self] in
            self?.header.setCcBccVisible(cc: true, bcc: true)
        }
    }

    private func wireToolbar() {
        formatToolbar.exec = { [weak self] command, argument in
            self?.editor.exec(command, argument)
        }
        formatToolbar.focusEditor = { [weak self] in
            self?.focusEditor()
        }
        formatToolbar.onInsertImage = { [weak self] in
            self?.insertImage(nil)
        }
    }

    private func wireDraft() {
        draft.form = self
        let alerts = state.alerts
        draft.confirmDiscard = { [weak self] heading, body, label in
            await alerts.confirmDestructive(on: self?.dialogWindow, heading: heading, body: body, confirmLabel: label)
        }
        draft.saveDraftQuestion = { [weak self] in
            switch await alerts.saveDraftQuestion(on: self?.dialogWindow) {
            case .save: return .save
            case .discard: return .discard
            case .cancel: return .cancel
            }
        }
        draft.onSent = { [weak self] text in
            guard let self else { return }
            self.sentText = text
            // The window's confirmation goes to the main window through the
            // manager, as it always did; an inline host shows its own.
            if self.options.layout == .window {
                self.composer.onSent?(text)
            }
        }
        draft.onLost = { [weak self] in
            self?.end(.lost)
        }
    }

    /// The window sheets and alerts go on.
    var dialogWindow: NSWindow? {
        host?.paneWindow ?? view.window
    }

    private func end(_ e: End) {
        guard !ended else { return }
        ended = true
        host?.paneDidEnd(self, e)
    }

    // MARK: Rows

    /// compose.go `validateRow`: whether a recipient row is free of
    /// unparsable tokens. The row shows them itself, as red badges.
    @discardableResult
    func validateRow(_ field: RecipientTokenField) -> Bool {
        field.resolved().invalid.isEmpty
    }

    /// The window's title: the subject, or "New Message"; a comment
    /// names its issue (`Jira.commentTitle`).
    private(set) var titleText = ""

    /// compose.go `updateTitle`.
    func updateTitle() {
        if let c = params.comment {
            titleText = Jira.commentTitle(c.issue.key)
        } else {
            let s = header.subjectField.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
            titleText = s.isEmpty ? L10n.T("New Message") : s
        }
        // A window binds its title to its content view controller's.
        title = titleText
        host?.paneTitleChanged(self)
    }

    /// The subject row (`subject.ConnectChanged`).
    func controlTextDidChange(_ obj: Foundation.Notification) {
        guard (obj.object as? NSTextField) === header.subjectField else { return }
        updateTitle()
        draft.markDirty()
    }

    /// editor.GrabFocus: the keyboard back to the page.
    func focusEditor() {
        guard let window = view.window else { return }
        let v = editor.view
        if v.acceptsFirstResponder {
            window.makeFirstResponder(v)
        } else if let inner = Self.firstResponderCandidate(in: v) {
            window.makeFirstResponder(inner)
        }
    }

    private static func firstResponderCandidate(in v: NSView) -> NSView? {
        for s in v.subviews {
            if s.acceptsFirstResponder {
                return s
            }
            if let deeper = firstResponderCandidate(in: s) {
                return deeper
            }
        }
        return nil
    }
}

// MARK: - ComposeForm

extension ComposePane: ComposeForm {
    /// compose.go `account`: the selected identity; a comment's is the
    /// issue's account (`commentAccount`).
    var account: Account {
        if let a = commentAccount {
            return a
        }
        // Inline (the board's draft): there is no From row, so the account
        // is the draft's own, never the row's placeholder or first entry.
        if options.layout == .inline, let id = params.accountID {
            return accounts.first { $0.id == id } ?? composer.knownAccounts.first { $0.id == id }
                ?? Account(id: id, config: AccountConfig(name: "", email: ""), enabled: true,
                           state: SyncState(accountId: id, status: .idle))
        }
        let i = header.selectedAccountIndex
        if i >= 0, i < accounts.count {
            return accounts[i]
        }
        return accounts.first ?? ComposeController.placeholderAccounts[0]
    }

    /// compose.go `self`.
    var selfAddress: Address {
        let a = account
        return Address(name: a.config.displayName, address: a.config.email)
    }

    func recipients() -> (to: [Address], cc: [Address], bcc: [Address], ok: Bool) {
        var ok = true
        func parse(_ f: RecipientTokenField) -> [Address] {
            let (addresses, invalid) = f.resolved()
            if !invalid.isEmpty {
                ok = false
            }
            return addresses
        }
        let to = parse(header.toField)
        let cc = parse(header.ccField)
        let bcc = parse(header.bccField)
        return (to, cc, bcc, ok)
    }

    var subject: String { header.subjectField.stringValue }

    func editorHTML() -> String { bodyLayout.html(own: editor.html(), includeQuote: includeQuote.state == .on) }

    func editorText() -> String {
        bodyLayout.text(own: editor.text(), quote: quotedText, includeQuote: includeQuote.state == .on)
    }

    func flushEditor(_ done: @escaping @MainActor () -> Void) {
        editor.flush { [weak self] in
            self?.lastFlushedHTML = self?.editor.html()
            guard let quoted = self?.quotedEditor else { done(); return }
            quoted.flush(done)
        }
    }

    func setStatus(_ text: String) {
        statusLabel.stringValue = text
        statusLabel.toolTip = text.isEmpty ? nil : text
    }

    /// A toast in the host (the window's overlay, the board's page).
    func toast(_ text: String) {
        if let host {
            host.paneToast(text)
        } else {
            toasts.show(text)
        }
    }

    func setSendEnabled(_ enabled: Bool) {
        sendButton?.isEnabled = enabled
        host?.paneSendEnabledChanged(self, enabled)
    }

    /// The draft controller decided the form goes: sent, discarded, or
    /// closed.
    func closeWindow() {
        if let sentText {
            end(.sent(sentText))
        } else if draft.draft.discard {
            end(.discarded)
        } else {
            end(.closed)
        }
    }
}

// MARK: - ComposeWindowHandle

extension ComposePane: ComposeWindowHandle {
    /// manager.go `FindDraft`: the same saved draft, or the same Drafts
    /// message taken over.
    func edits(_ d: Draft) -> Bool {
        if let id = d.id, draft.draft.draftID == id {
            return true
        }
        if let replaces = d.replaces, params.replaces == replaces {
            return true
        }
        return false
    }

    /// compose.go `fromLocked`: From is fixed to `params.accountID` for a
    /// reply or a forward (a draft reopened from Drafts included).
    var fromLocked: Bool { params.inReplyTo != nil || params.forwarding != nil }

    /// compose.go `setAccounts`: fills the From row, keeping the selected
    /// identity the user picked when it is still listed; until they pick,
    /// the account the window was opened for. The row is only enabled with
    /// a choice, and never for a reply or a forward.
    func setAccounts(_ list: [Account], placeholder: Bool) {
        let selectedID = chosenAccountID ?? params.accountID
        accounts = list
        let full = list.map { a -> String in
            var name = (a.config.displayName ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            if name.isEmpty {
                name = a.config.name
            }
            // The account's own text, as plain text. GTK elides it at 30
            // characters (fromFactory's max-width-chars); the pop-up here
            // truncates to the width the row gives it (lineBreakMode).
            return formatAddress(Address(name: name, address: a.config.email))
        }
        // Beside Send the window has room for the address alone; the whole
        // identity is the item's tooltip.
        let labels = options.layout == .window ? zip(list, full).map { $0.config.email.isEmpty ? $1 : $0.config.email } : full
        let found = list.firstIndex { $0.id == selectedID }
        // A reply or a forward goes out from the account the original is
        // in (compose.go `fromLocked`): its quoted pictures and forwarded
        // files were copied into that account.
        header.setAccounts(labels: labels, selected: found ?? 0, enabled: list.count > 1 && !(fromLocked && found != nil))
        if options.layout == .window {
            for (item, tip) in zip(header.fromPopup.itemArray, full) {
                item.toolTip = tip
            }
            header.fromPopup.toolTip = L10n.T("From")
        }
        if placeholder, !isComment {
            setStatus(L10n.T("Using placeholder account"))
        } else if statusLabel.stringValue == L10n.T("Using placeholder account") {
            // The accounts arrived: the note of the placeholder goes.
            setStatus("")
        }
    }
}

// MARK: - Actions (compose.blp `compose.*`, the Format menu)

extension ComposePane: MalachiActions {
    @objc func sendMessage(_ sender: Any?) {
        draft.send()
    }

    /// Not in comment mode: no Drafts folder keeps a comment.
    @objc func saveDraft(_ sender: Any?) {
        guard !isComment else { return }
        draft.save(reason: .explicit)
    }

    @objc func discardDraft(_ sender: Any?) {
        draft.discard()
    }

    @objc func formatBold(_ sender: Any?) {
        editor.exec("bold", nil)
    }

    @objc func formatItalic(_ sender: Any?) {
        editor.exec("italic", nil)
    }

    @objc func formatUnderline(_ sender: Any?) {
        editor.exec("underline", nil)
    }

    @objc func formatParagraph(_ sender: Any?) {
        formatToolbar.setBlock("p")
    }

    @objc func formatHeading1(_ sender: Any?) {
        formatToolbar.setBlock("h1")
    }

    @objc func formatHeading2(_ sender: Any?) {
        formatToolbar.setBlock("h2")
    }

    @objc func formatHeading3(_ sender: Any?) {
        formatToolbar.setBlock("h3")
    }

    @objc func alignLeft(_ sender: Any?) {
        formatToolbar.setAlign("left")
    }

    @objc func alignCenter(_ sender: Any?) {
        formatToolbar.setAlign("center")
    }

    @objc func alignRight(_ sender: Any?) {
        formatToolbar.setAlign("right")
    }

    @objc func bulletedList(_ sender: Any?) {
        editor.exec("insertUnorderedList", nil)
    }

    @objc func numberedList(_ sender: Any?) {
        editor.exec("insertOrderedList", nil)
    }

    @objc func quoteBlock(_ sender: Any?) {
        formatToolbar.toggleQuote()
    }

    @objc func insertLink(_ sender: Any?) {
        formatToolbar.showLinkPopover()
    }

    @objc func clearFormatting(_ sender: Any?) {
        formatToolbar.clearFormatting()
    }
}

extension ComposePane: NSUserInterfaceValidations {
    /// Send is off while sending; the Format items carry check marks for
    /// the formatting at the caret.
    func validateUserInterfaceItem(_ item: any NSValidatedUserInterfaceItem) -> Bool {
        guard let action = item.action else { return false }
        if isComment, !Self.commentAllows(action) {
            return false
        }
        let st = editorState
        let block: String
        switch st.block {
        case "h1", "h2", "h3", "blockquote": block = st.block
        default: block = "p"
        }
        let align = (st.align == "center" || st.align == "right") ? st.align : "left"
        var checked: Bool?
        switch action {
        case Action.sendMessage:
            return !draft.draft.sending
        case Action.formatBold: checked = st.bold
        case Action.formatItalic: checked = st.italic
        case Action.formatUnderline: checked = st.underline
        case Action.bulletedList: checked = st.ul
        case Action.numberedList: checked = st.ol
        case Action.quoteBlock: checked = block == "blockquote"
        case Action.formatParagraph: checked = block == "p"
        case Action.formatHeading1: checked = block == "h1"
        case Action.formatHeading2: checked = block == "h2"
        case Action.formatHeading3: checked = block == "h3"
        case Action.alignLeft: checked = align == "left"
        case Action.alignCenter: checked = align == "center"
        case Action.alignRight: checked = align == "right"
        default:
            break
        }
        if let checked, let menuItem = item as? NSMenuItem {
            menuItem.state = checked ? .on : .off
        }
        return true
    }
}

extension ComposePane: NSToolbarItemValidation {
    func validateToolbarItem(_ item: NSToolbarItem) -> Bool {
        item.action == Action.sendMessage ? !draft.draft.sending : true
    }
}

/// The capsule the window's formatting bar floats in: the card's fill and
/// hairline, fully rounded, with a soft shadow. As wide as what it holds.
@MainActor
final class ComposeCapsuleView: NSView {
    init() {
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        wantsLayer = true
        let shadow = NSShadow()
        shadow.shadowColor = NSColor.black.withAlphaComponent(0.12)
        shadow.shadowBlurRadius = 8
        shadow.shadowOffset = NSSize(width: 0, height: -2)
        self.shadow = shadow
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("not used") }

    override var wantsUpdateLayer: Bool { true }

    override func updateLayer() {
        layer?.backgroundColor = Tint.cardFill.cgColor
        layer?.borderColor = Tint.cardBorder.cgColor
        layer?.borderWidth = 1
        layer?.cornerRadius = bounds.height / 2
    }

    override func layout() {
        super.layout()
        needsDisplay = true
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        needsDisplay = true
    }
}

/// The formatting bar's capsule on the system's glass (macOS 26 and
/// later), fully rounded.
@available(macOS 26.0, *)
@MainActor
final class ComposeGlassCapsuleView: NSGlassEffectView {
    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        translatesAutoresizingMaskIntoConstraints = false
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("not used") }

    override func layout() {
        super.layout()
        let r = bounds.height / 2
        if cornerRadius != r {
            cornerRadius = r
        }
    }
}

/// A view that takes no clicks itself: they reach what lies under it,
/// except where one of its subviews is.
@MainActor
final class PassthroughView: NSView {
    override func hitTest(_ point: NSPoint) -> NSView? {
        let hit = super.hitTest(point)
        return hit === self ? nil : hit
    }
}

/// The hairline over the quoted original of a compose window, as a handle:
/// a strip a little taller than the line, with the cursor of a divider,
/// that reports how far up it was dragged; a double click resets.
@MainActor
final class QuoteResizeHandle: NSView {
    /// A drag begins.
    var onBegin: (@MainActor () -> Void)?
    /// The pointer is `up` points above where the drag began.
    var onDrag: (@MainActor (CGFloat) -> Void)?
    /// A double click.
    var onReset: (@MainActor () -> Void)?
    private var start: CGFloat = 0

    init(inset: CGFloat) {
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        let line = NSBox()
        line.boxType = .separator
        line.translatesAutoresizingMaskIntoConstraints = false
        addSubview(line)
        NSLayoutConstraint.activate([
            heightAnchor.constraint(equalToConstant: 9),
            line.centerYAnchor.constraint(equalTo: centerYAnchor),
            line.leadingAnchor.constraint(equalTo: leadingAnchor, constant: inset),
            trailingAnchor.constraint(equalTo: line.trailingAnchor, constant: inset),
        ])
        setAccessibilityElement(true)
        setAccessibilityRole(.splitter)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("not used") }

    override func resetCursorRects() {
        addCursorRect(bounds, cursor: .resizeUpDown)
    }

    // The line inside takes no clicks of its own.
    override func hitTest(_ point: NSPoint) -> NSView? {
        super.hitTest(point) == nil ? nil : self
    }

    override func mouseDown(with event: NSEvent) {
        if event.clickCount == 2 {
            onReset?()
            return
        }
        start = event.locationInWindow.y
        onBegin?()
    }

    override func mouseDragged(with event: NSEvent) {
        onDrag?(event.locationInWindow.y - start)
    }
}
