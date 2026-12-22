// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore
import os
import WebKit

/// The rich-text editor of the compose window (ui/internal/editor
/// `Editor`): a `ComposeWebView` showing a contenteditable document,
/// driven through the bridge script's `window.malachi` functions and
/// observed through its messages. It knows nothing about mail. Callers
/// hand it body HTML that is already safe for the page (escaped quotes,
/// backend-sanitised drafts) and read the body's HTML and text back; the
/// backend sanitises whatever is sent.
///
/// The bridge posts `ready` once per document, `changed{seq, html, text}`
/// after edits (debounced) and on `flush`, and `state` when the formatting
/// at the caret changed, and `paste{id, text}` when plain text that looks
/// like Markdown was pasted, which `onPaste` answers with the HTML to
/// insert or nil (`pastedScript`), and `pasteImage` when a picture was
/// pasted, which `onPasteImage` reads from the pasteboard and inserts. `flush(_:)` evaluates `window.malachi.flush()`,
/// which posts a fresh `changed` and returns its `seq`; the callback runs
/// once the `changed` with that `seq` (or a later one) has been seen, so a
/// save reads content at least as new as the moment it asked. GTK's
/// fire-and-forget eval cannot see the returned `seq` and settles for the
/// next `changed`; the `seq` the bridge returns exists for this.
///
/// Sized (`sized: true`, the board's inline reply): the view reports the
/// height of its document through `onHeight` (validated: finite, within
/// `maxReportedHeight`), and while the document fits the view's height the
/// scroll wheel scrolls the enclosing scroll view instead.
@MainActor
final class ComposeEditorView: NSView, EditorView {
    var view: NSView { self }
    private(set) var isReady = false

    var onReady: (@MainActor () -> Void)?
    var onChanged: (@MainActor () -> Void)?
    var onState: (@MainActor (EditorState) -> Void)?
    var onDropFiles: (@MainActor ([URL]) -> Void)? {
        get { web.onDropFiles }
        set { web.onDropFiles = newValue }
    }
    var onCrashed: (@MainActor () -> Void)?
    var onPaste: (@MainActor (_ text: String, _ answer: @escaping @MainActor (String?) -> Void) -> Void)?
    var onPasteImage: (@MainActor () -> Void)?
    var onHeight: (@MainActor (CGFloat) -> Void)?

    /// The largest height a sized editor reports; a document taller than
    /// this scrolls inside the view anyway.
    static let maxReportedHeight: CGFloat = 100_000

    /// Sized mode: the document's height as last reported (nil until then).
    private(set) var contentHeight: CGFloat?

    private let readOnly: Bool
    private let web: ComposeWebView
    private let registry: CIDRegistry
    private let log = Logger(subsystem: "io.github.schotek.Malachi", category: "editor")

    /// The body's last known innerHTML (or what was loaded) and innerText.
    private var lastHTML = ""
    private var lastText = ""
    /// The `seq` of the last `changed` of the current document.
    private var lastSeq = 0
    /// The view refused a document for want of its content rule list and
    /// `onCrashed` has said so; nothing more is said until a document
    /// loads, so the compose window's reload on a failure cannot loop.
    private var reportedUnavailable = false

    /// A `flush` caller: `seq` is what the page's `flush()` returned, nil
    /// until the evaluation came back.
    private struct Waiter {
        let id: Int
        var seq: Int?
        let done: @MainActor () -> Void
    }

    private var waiters: [Waiter] = []
    private var nextWaiterID = 0

    /// An editor over `registry` (the process-wide registry in the
    /// application; the `cid:` handler of the view resolves in the same one).
    init(registry: CIDRegistry = .shared, sized: Bool = false, readOnly: Bool = false) {
        self.readOnly = readOnly
        self.registry = registry
        web = ComposeWebView(registry: registry, sized: sized)
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        wantsLayer = true

        web.translatesAutoresizingMaskIntoConstraints = false
        web.onBridgeMessage = { [weak self] body in
            self?.receive(body)
        }
        web.onCrashed = { [weak self] in
            self?.crashed()
        }
        web.onUnavailable = { [weak self] in
            self?.unavailable()
        }
        if sized {
            web.onSize = { [weak self] css in
                self?.sizeReported(css)
            }
            // The wheel scrolls what the editor sits in while it all shows.
            web.outerScroll = { [weak self] in
                guard let self, self.fits else { return nil }
                return self.enclosingScrollView
            }
        }
        web.onFileDragOver = { [weak self] over in
            self?.dropHighlight.isHidden = !over
        }
        addSubview(web)
        addSubview(dropHighlight)
        NSLayoutConstraint.activate([
            web.topAnchor.constraint(equalTo: topAnchor),
            web.bottomAnchor.constraint(equalTo: bottomAnchor),
            web.leadingAnchor.constraint(equalTo: leadingAnchor),
            web.trailingAnchor.constraint(equalTo: trailingAnchor),
            dropHighlight.topAnchor.constraint(equalTo: topAnchor),
            dropHighlight.bottomAnchor.constraint(equalTo: bottomAnchor),
            dropHighlight.leadingAnchor.constraint(equalTo: leadingAnchor),
            dropHighlight.trailingAnchor.constraint(equalTo: trailingAnchor),
        ])
    }

    /// The outline over the editor while files are dragged over it (GTK
    /// `webkitwebview.compose-editor:drop(active)`).
    private let dropHighlight = DropHighlightView()

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    // MARK: Appearance

    /// The slot shows the text background until the page paints.
    override var wantsUpdateLayer: Bool { true }

    override func updateLayer() {
        layer?.backgroundColor = NSColor.textBackgroundColor.cgColor
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        needsDisplay = true
    }

    // MARK: EditorView

    /// editor.Load: replaces the document with `bodyHTML` (already safe for
    /// the page). Callers waiting on a `flush` of the old document are
    /// released, as they would be were the page not ready.
    func load(bodyHTML: String) {
        isReady = false
        lastHTML = bodyHTML
        lastText = ""
        lastSeq = 0
        drainWaiters()
        var document = editorDocument(body: bodyHTML)
        if readOnly {
            document = document.replacingOccurrences(of: "<body contenteditable=\"true\">", with: "<body contenteditable=\"false\">")
        }
        web.loadDocument(document)
    }

    func html() -> String {
        lastHTML
    }

    func text() -> String {
        lastText
    }

    /// editor.Flush: asks the page for its current content and calls
    /// `done` once the `changed` message it produced has arrived, or at
    /// once when the bridge is not running. Should the evaluation fail
    /// (the page went away), `done` runs too: a save must never hang.
    func flush(_ done: @escaping @MainActor () -> Void) {
        guard isReady else {
            done()
            return
        }
        let id = nextWaiterID
        nextWaiterID += 1
        waiters.append(Waiter(id: id, seq: nil, done: done))
        web.run("window.malachi.flush()") { [weak self] result, error in
            self?.flushed(id, result: result, error: error)
        }
    }

    /// editor.Exec: runs an editing command (`bold`, `formatBlock` with
    /// `h1`, `createLink`, `foreColor`, `insertImage`, `justifyLeft`,
    /// `insertUnorderedList`, `removeFormat`, `unlink`, …) on the current
    /// selection through the bridge's `exec`. Ignored until the document
    /// is ready; an empty argument is no argument, as in GTK.
    func exec(_ command: String, _ argument: String?) {
        guard isReady else { return }
        let arg: String
        if let argument, !argument.isEmpty {
            arg = jsString(argument)
        } else {
            arg = "null"
        }
        web.run("window.malachi.exec(\(jsString(command)), \(arg))")
    }

    /// Room under the last line of the document, for what floats over the
    /// end of the view (the compose window's formatting capsule). It is the
    /// body's own style, so it is not part of `html()`.
    func setBottomPadding(_ points: CGFloat) {
        bottomPadding = max(0, points)
        applyBottomPadding()
    }

    private var bottomPadding: CGFloat = 0

    private func applyBottomPadding() {
        guard isReady else { return }
        web.run("document.body.style.paddingBottom = '\(Int(bottomPadding))px'")
    }

    /// A read-only view of a quoted original, for showing only: the empty
    /// blocks it opens with go, and so does the line that says who wrote
    /// it when it is `attribution` (the panel's heading says that).
    func trimQuoteDisplay(attribution: String) {
        guard isReady, readOnly else { return }
        web.run("""
            (function (a) {
              var b = document.body;
              function blank(n) {
                if (n.nodeType === 3) { return !n.textContent.trim(); }
                if (n.nodeType !== 1) { return true; }
                return n.tagName === 'BR' || (!n.textContent.trim() && !n.querySelector('img,hr,table'));
              }
              while (b.firstChild && blank(b.firstChild)) { b.removeChild(b.firstChild); }
              var f = b.firstElementChild;
              if (a && f && f.textContent.trim() === a) { b.removeChild(f); }
              while (b.firstChild && blank(b.firstChild)) { b.removeChild(b.firstChild); }
              b.style.marginTop = '4px';
            })(\(jsString(attribution.trimmingCharacters(in: .whitespacesAndNewlines))))
            """)
    }

    /// editor.FocusStart: focuses the view and, once the bridge runs, puts
    /// the caret at the start of the body.
    func focusStart() {
        window?.makeFirstResponder(web)
        if isReady {
            web.run("window.malachi.focusStart()")
        }
    }

    /// The assistant's rewrite: the bridge's `rewriteTarget`, answered with
    /// what it returned (nil until the page is ready, or when it failed).
    func rewriteTarget(attribution: String, _ done: @escaping @MainActor (RewriteTarget?) -> Void) {
        guard isReady else {
            done(nil)
            return
        }
        web.run(RewriteTarget.script(attribution: attribution)) { result, error in
            done(error == nil ? RewriteTarget.decode(result) : nil)
        }
    }

    /// The assistant's rewrite: the answer into the page as plain text
    /// (`rewriteApplyScript`). Ignored until the document is ready.
    func applyRewrite(_ text: String, below: Bool) {
        guard isReady else { return }
        web.run(rewriteApplyScript(text, below: below))
    }

    func registerCID(_ id: String, path: String, contentType: String) {
        registry.register(id, path: path, contentType: contentType)
    }

    func registerCIDFetcher(_ id: String, fetch: @escaping CIDFetcher) {
        registry.registerFetcher(id, fetch: fetch)
    }

    func unregisterCID(_ id: String) {
        registry.unregister(id)
    }

    // MARK: Sized mode

    /// The document is no taller than the view (or has not reported yet).
    var fits: Bool {
        guard let h = contentHeight else { return true }
        return h <= bounds.height + 0.5
    }

    /// The size script's report: a finite, positive number of CSS pixels,
    /// scaled by the page zoom and capped, or nothing.
    private func sizeReported(_ css: Double) {
        guard css.isFinite, css > 0 else { return }
        let h = min(CGFloat(css) * max(web.pageZoom, 0.1), Self.maxReportedHeight).rounded(.up)
        guard h != contentHeight else { return }
        contentHeight = h
        onHeight?(h)
    }

    // MARK: Bridge

    /// editor.onMessage: one message the bridge posted. Anything that is
    /// not a string holding one of the three message shapes is dropped;
    /// the content is never logged.
    private func receive(_ body: Any) {
        guard let raw = body as? String, let message = try? BridgeMessage.decode(raw) else {
            log.debug("bad bridge message")
            return
        }
        switch message.type {
        case "ready":
            isReady = true
            reportedUnavailable = false
            log.debug("bridge ready")
            applyBottomPadding()
            onReady?()
        case "changed":
            lastHTML = message.html
            lastText = message.text
            lastSeq = message.seq
            log.debug("content changed seq=\(message.seq, privacy: .public) bytes=\(message.html.utf8.count, privacy: .public)")
            resolveWaiters()
            onChanged?()
        case "state":
            onState?(message.state)
        case "paste":
            pasted(message.id, text: message.text)
        case "pasteImage":
            // Only an editable, ready document takes a picture; the page
            // has already held WebKit's own paste back.
            guard isReady, !readOnly else { return }
            onPasteImage?()
        default:
            log.debug("bad bridge message")
        }
    }

    /// The bridge kept a paste of plain text that looks like Markdown:
    /// `onPaste` decides what goes in (the text as it is without one), and
    /// the page inserts it where the paste was. The text is never logged.
    private func pasted(_ id: Int, text: String) {
        guard let onPaste else {
            web.run(pastedScript(id: id, html: nil))
            return
        }
        onPaste(text) { [weak self] html in
            self?.web.run(pastedScript(id: id, html: html))
        }
    }

    /// The page's `flush()` returned (the `seq` of the `changed` it
    /// posted), or failed.
    private func flushed(_ id: Int, result: Any?, error: (any Error)?) {
        guard let index = waiters.firstIndex(where: { $0.id == id }) else {
            return
        }
        guard error == nil, let seq = (result as? NSNumber)?.intValue else {
            let waiter = waiters.remove(at: index)
            log.debug("flush failed")
            waiter.done()
            return
        }
        waiters[index].seq = seq
        resolveWaiters()
    }

    /// Calls every waiter whose `changed` has arrived, in order.
    private func resolveWaiters() {
        let due = waiters.filter { waiter in
            guard let seq = waiter.seq else { return false }
            return seq <= lastSeq
        }
        guard !due.isEmpty else { return }
        waiters.removeAll { waiter in due.contains { $0.id == waiter.id } }
        for waiter in due {
            waiter.done()
        }
    }

    /// Releases every waiter: the document they asked about is gone.
    private func drainWaiters() {
        let all = waiters
        waiters = []
        for waiter in all {
            waiter.done()
        }
    }

    /// The web content process died; the view is blank until `load` is
    /// called again (the compose window reloads `html()`).
    private func crashed() {
        isReady = false
        drainWaiters()
        onCrashed?()
    }

    /// The view could not install its content rule list and dropped the
    /// document (docs/security.md §3.3: without the list nothing loads).
    /// Reported once as a failure of the editor, which the compose window
    /// answers with its toast and a reload of `html()`; a reload that
    /// fails the same way stays quiet, and the window keeps the text it
    /// loaded (`html()`), so a save loses nothing.
    private func unavailable() {
        isReady = false
        drainWaiters()
        guard !reportedUnavailable else {
            log.debug("document refused again without the rule list")
            return
        }
        reportedUnavailable = true
        onCrashed?()
    }
}

/// An accent outline drawn over the editor while a file drag it takes is
/// over it. It never takes a click or a drag: hit testing passes through to
/// the web view below, which stays the drag destination.
@MainActor
private final class DropHighlightView: NSView {
    static let width: CGFloat = 2

    override init(frame: NSRect) {
        super.init(frame: frame)
        translatesAutoresizingMaskIntoConstraints = false
        wantsLayer = true
        isHidden = true
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        nil
    }

    override var wantsUpdateLayer: Bool { true }

    override func updateLayer() {
        layer?.borderWidth = Self.width
        layer?.borderColor = NSColor.controlAccentColor.cgColor
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        needsDisplay = true
    }
}
