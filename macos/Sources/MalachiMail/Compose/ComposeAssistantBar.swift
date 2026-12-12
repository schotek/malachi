// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The assistant's row of the compose window's action card: a field for an
/// instruction between the Assistant button and the arrow that sends it,
/// and over them the preview of what the assistant wrote. Generated text is
/// previewed and applied only by an explicit button press.
///
/// What the field asks for follows the message: with nothing written it
/// writes the message (the instruction is needed for a new message, optional
/// for a reply or a forward, which have the original to work from); with
/// text written it changes that text, and the instruction is needed. The
/// Assistant button is the window's (`onQuick`: the ready-made rewrites).
///
/// While the assistant works the row says so where the user was looking:
/// the field reads "The assistant is writing…", the Assistant button
/// pulses, the arrow is Stop, and the preview is open from the start (grey
/// lines until the first text arrives, then the text as it comes). Replace,
/// Try Again and Discard appear with the finished text.
@MainActor
final class ComposeAssistantBar: NSView, NSTextFieldDelegate {
    var onRequest: ((String) -> Void)?
    var onCancel: (() -> Void)?
    var onApply: ((String) -> Void)?
    /// The Assistant button at the start of the row.
    var onQuick: (() -> Void)?

    /// The Assistant button (the rewrite's popover points at it).
    let quickButton = NSButton()
    private let instruction = NSTextField()
    private let brand = NSTextField(labelWithString: "")
    private let go = NSButton()
    private let skeleton = ComposeAssistantSkeleton()
    private let retry = NSButton()
    /// The instruction of the request that runs or ran last (Try Again).
    private var lastInstruction = ""
    private let preview = NSTextView()
    private let previewScroll = NSScrollView()
    private let resultButtons = NSStackView()
    private let apply = NSButton()
    private let discard = NSButton()
    private let error = NSTextField(wrappingLabelWithString: "")
    private var answer = ""
    private var kind: ComposeKind = .new
    private var hasText = false
    private var running = false

    override init(frame: NSRect) {
        super.init(frame: frame)
        translatesAutoresizingMaskIntoConstraints = false

        let assistant = Assistant.texts().assistant
        quickButton.image = Self.symbol("sparkles", 18, assistant)
        quickButton.isBordered = false
        quickButton.contentTintColor = .controlAccentColor
        quickButton.toolTip = assistant
        quickButton.setAccessibilityLabel(assistant)
        quickButton.target = self
        quickButton.action = #selector(quick(_:))
        quickButton.refusesFirstResponder = true
        quickButton.setContentHuggingPriority(.required, for: .horizontal)

        instruction.isBezeled = false
        instruction.isBordered = false
        instruction.drawsBackground = false
        instruction.focusRingType = .none
        instruction.font = .systemFont(ofSize: 14)
        instruction.usesSingleLineMode = true
        instruction.cell?.isScrollable = true
        instruction.cell?.wraps = false
        instruction.target = self
        instruction.action = #selector(request(_:))
        instruction.delegate = self
        instruction.setContentHuggingPriority(.defaultLow, for: .horizontal)
        instruction.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)

        brand.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
        brand.textColor = .tertiaryLabelColor
        brand.lineBreakMode = .byTruncatingTail
        brand.setContentHuggingPriority(.required, for: .horizontal)
        brand.setContentCompressionResistancePriority(NSLayoutConstraint.Priority(200), for: .horizontal)

        // A system button, a size under Send: the window's main action is
        // Send, so this one has no accent fill.
        go.image = Self.symbol("arrow.up", 12, nil)
        go.bezelStyle = .rounded
        go.controlSize = .regular
        if #available(macOS 26.0, *) {
            go.borderShape = .capsule
        }
        go.imagePosition = .imageOnly
        go.title = ""
        go.target = self
        go.action = #selector(goClicked(_:))
        go.refusesFirstResponder = true
        go.setContentHuggingPriority(.required, for: .horizontal)

        let entry = NSStackView(views: [quickButton, instruction, brand, go])
        entry.spacing = 10
        entry.alignment = .centerY
        entry.heightAnchor.constraint(greaterThanOrEqualToConstant: 28).isActive = true

        preview.isEditable = false
        preview.isRichText = false
        preview.font = .systemFont(ofSize: 13)
        preview.textColor = .labelColor
        preview.drawsBackground = false
        preview.isVerticallyResizable = true
        preview.isHorizontallyResizable = false
        preview.autoresizingMask = [.width]
        preview.textContainer?.widthTracksTextView = true
        preview.textContainerInset = NSSize(width: 6, height: 6)
        previewScroll.documentView = preview
        previewScroll.hasVerticalScroller = true
        previewScroll.autohidesScrollers = true
        previewScroll.borderType = .noBorder
        previewScroll.drawsBackground = true
        previewScroll.wantsLayer = true
        previewScroll.layer?.cornerRadius = 8
        previewScroll.heightAnchor.constraint(equalToConstant: 120).isActive = true

        error.font = .systemFont(ofSize: 12)
        error.textColor = .systemRed

        apply.title = L10n.T("Replace")
        apply.bezelStyle = .rounded
        apply.bezelColor = .controlAccentColor
        apply.target = self
        apply.action = #selector(replace(_:))
        discard.title = mn(L10n.T("_Discard"))
        discard.bezelStyle = .rounded
        discard.target = self
        discard.action = #selector(cancel(_:))
        retry.title = Assistant.panelTexts().tryAgain
        retry.bezelStyle = .rounded
        retry.target = self
        retry.action = #selector(tryAgain(_:))
        resultButtons.addArrangedSubview(apply)
        resultButtons.addArrangedSubview(retry)
        resultButtons.addArrangedSubview(discard)
        resultButtons.addArrangedSubview(NSView())

        let inner = FillStackView(fillingViews: [skeleton, previewScroll, resultButtons, entry, error])
        inner.spacing = 8
        inner.edgeInsets = NSEdgeInsets(top: 8, left: 14, bottom: 8, right: 10)
        let separator = NSBox()
        separator.boxType = .separator
        let stack = FillStackView(fillingViews: [inner, separator])
        stack.spacing = 0
        addSubview(stack)
        NSLayoutConstraint.activate([
            stack.topAnchor.constraint(equalTo: topAnchor), stack.bottomAnchor.constraint(equalTo: bottomAnchor),
            stack.leadingAnchor.constraint(equalTo: leadingAnchor), stack.trailingAnchor.constraint(equalTo: trailingAnchor),
        ])
        show(text: "", running: false)
    }

    convenience init() { self.init(frame: .zero) }

    private static func symbol(_ name: String, _ points: CGFloat, _ description: String?) -> NSImage {
        let base = Icon.symbol(name, size: .toolbar, description: description)
        return base.withSymbolConfiguration(NSImage.SymbolConfiguration(pointSize: points, weight: .regular)) ?? base
    }
    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("not used") }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        previewScroll.backgroundColor = NSColor.controlAccentColor.withAlphaComponent(0.08)
    }

    /// Names the provider in effect by its brand
    /// (`ComposeAssistantPrompt.claudeBrand`, `chatGPTBrand`, an `ai`
    /// account's name).
    func setProvider(brand name: String) {
        brand.stringValue = name
        brand.toolTip = ComposeAssistantPrompt.barTitle(for: name)
    }

    func setMode(_ kind: ComposeKind) {
        self.kind = kind
        render()
    }

    /// Whether the message has text of the user's own: the field then asks
    /// how to change it.
    func setHasText(_ on: Bool) {
        guard hasText != on else { return }
        hasText = on
        hideHint()
        render()
    }

    /// The keyboard to the field.
    func focusInstruction() {
        window?.makeFirstResponder(instruction)
    }

    func show(text: String, running: Bool, failure: String = "") {
        let wasRunning = self.running
        self.running = running
        if running, !wasRunning {
            // The field makes room for the note that the assistant works.
            instruction.stringValue = ""
        } else if !running, wasRunning, text.isEmpty {
            // Stopped or failed: the instruction is back to be changed.
            instruction.stringValue = lastInstruction
        }
        answer = running ? "" : text
        preview.string = text
        if running, !text.isEmpty {
            preview.scrollToEndOfDocument(nil)
        }
        skeleton.setShown(running && text.isEmpty)
        previewScroll.isHidden = text.isEmpty
        previewScroll.backgroundColor = NSColor.controlAccentColor.withAlphaComponent(0.08)
        error.stringValue = failure
        error.isHidden = failure.isEmpty
        // The buttons come with the finished text; a run is ended by Stop.
        resultButtons.isHidden = running || text.isEmpty
        instruction.isEnabled = !running
        go.image = Self.symbol(running ? "stop.fill" : "arrow.up", 12, nil)
        pulse(running)
        render()
    }

    /// Whether an empty field is refused as things are.
    private var needsInstruction: Bool {
        hasText || kind == .new || kind == .edit
    }

    private func render() {
        let t = ComposeAssistantPrompt.texts(kind: kind)
        let placeholder = hasText ? t.change : (needsInstruction ? t.required : t.instruction)
        instruction.placeholderString = running ? t.writing : placeholder
        instruction.setAccessibilityLabel(running ? t.writing : placeholder)
        instruction.toolTip = running && !lastInstruction.isEmpty ? lastInstruction : nil
        let label = running ? Assistant.panelTexts().stop : t.write
        go.toolTip = label
        go.setAccessibilityLabel(label)
        let blank = instruction.stringValue.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
        go.contentTintColor = !running && blank && needsInstruction ? .tertiaryLabelColor : .labelColor
    }

    /// The Assistant button breathes while the assistant works.
    private func pulse(_ on: Bool) {
        quickButton.wantsLayer = true
        guard let layer = quickButton.layer else { return }
        if on {
            guard layer.animation(forKey: "pulse") == nil else { return }
            let a = CABasicAnimation(keyPath: "opacity")
            a.fromValue = 1.0
            a.toValue = 0.3
            a.duration = 0.7
            a.autoreverses = true
            a.repeatCount = .infinity
            layer.add(a, forKey: "pulse")
        } else {
            layer.removeAnimation(forKey: "pulse")
        }
    }

    /// The arrow, or Stop while the assistant works.
    @objc private func goClicked(_ sender: Any?) {
        if running {
            cancel(sender)
        } else {
            request(sender)
        }
    }

    /// Try Again: the same instruction once more.
    @objc private func tryAgain(_ sender: Any?) {
        guard !running else { return }
        onRequest?(lastInstruction)
    }

    private func hideHint() {
        guard !running, !error.isHidden, answer.isEmpty else { return }
        error.stringValue = ""
        error.isHidden = true
    }

    func controlTextDidChange(_ obj: Foundation.Notification) {
        hideHint()
        render()
    }

    @objc private func quick(_ sender: Any?) { onQuick?() }

    @objc private func request(_ sender: Any?) {
        guard !running else { return }
        let text = instruction.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
        if text.isEmpty, needsInstruction {
            // Said under the field rather than by a dead button.
            let t = ComposeAssistantPrompt.texts(kind: kind)
            error.stringValue = hasText ? t.needChange : t.needMessage
            error.isHidden = false
            focusInstruction()
            return
        }
        lastInstruction = text
        onRequest?(text)
    }

    /// DEVELOPMENT AID (MALACHI_START `compose-write`): the instruction
    /// put into the field and sent, as the user would.
    func developmentWrite(_ text: String) {
        instruction.stringValue = text
        request(nil)
    }

    @objc private func cancel(_ sender: Any?) { onCancel?(); show(text: "", running: false) }

    @objc private func replace(_ sender: Any?) {
        guard !answer.isEmpty else { return }
        onApply?(answer)
        instruction.stringValue = ""
        show(text: "", running: false)
    }
}

/// What the preview shows until the assistant's first text: three grey
/// lines that fade in and out, on the preview's tint.
@MainActor
final class ComposeAssistantSkeleton: NSView {
    private let lines = [CALayer(), CALayer(), CALayer()]
    private static let widths: [CGFloat] = [0.92, 0.78, 0.5]

    init() {
        super.init(frame: .zero)
        translatesAutoresizingMaskIntoConstraints = false
        wantsLayer = true
        layer?.cornerRadius = 8
        for l in lines {
            l.cornerRadius = 4
            layer?.addSublayer(l)
        }
        heightAnchor.constraint(equalToConstant: 68).isActive = true
        isHidden = true
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("not used") }

    override var wantsUpdateLayer: Bool { true }

    override func updateLayer() {
        layer?.backgroundColor = NSColor.controlAccentColor.withAlphaComponent(0.08).cgColor
        for l in lines {
            l.backgroundColor = NSColor.tertiaryLabelColor.cgColor
        }
    }

    override func layout() {
        super.layout()
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        for (i, l) in lines.enumerated() {
            // Top to bottom, whichever way the layer's y axis runs.
            let fromTop = 14 + CGFloat(i) * 16
            let y = isFlipped ? fromTop : bounds.height - fromTop - 8
            l.frame = NSRect(x: 12, y: y, width: max(0, (bounds.width - 24) * Self.widths[i]), height: 8)
        }
        CATransaction.commit()
    }

    func setShown(_ on: Bool) {
        isHidden = !on
        for (i, l) in lines.enumerated() {
            if on {
                guard l.animation(forKey: "pulse") == nil else { continue }
                let a = CABasicAnimation(keyPath: "opacity")
                a.fromValue = 0.9
                a.toValue = 0.25
                a.duration = 0.8
                a.beginTime = CACurrentMediaTime() + Double(i) * 0.15
                a.autoreverses = true
                a.repeatCount = .infinity
                l.add(a, forKey: "pulse")
            } else {
                l.removeAnimation(forKey: "pulse")
            }
        }
    }
}
