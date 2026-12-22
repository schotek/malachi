// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// A sheet of the sync group (GTK syncgroup_sheet.go, sync_sheet.blp): one
/// window per open sheet of `SyncGroupController` (`State.sheet`), built
/// when the sheet opens and shown anew from every state (`update`);
/// `SyncSheetFields` says which of its parts stand. What the user types or
/// turns goes to the controller; the primary button is its `submit()`,
/// Cancel and Escape its `cancel()` (not while a call runs). The password
/// fields are never filled from the controller (it gives no password back)
/// and are emptied when the sheet goes; nothing typed is logged. Device
/// names, subjects and setting values come from other computers and are
/// plain text only (`stringValue`, button titles).
@MainActor
final class SyncGroupSheetController: NSWindowController, NSTextFieldDelegate {
    static let width: CGFloat = 480
    static let conflictsSize = NSSize(width: 760, height: 600)

    let kind: SyncGroupController.Sheet
    private let controller: SyncGroupController
    /// Cancel or Escape while no call runs (the owner cancels the sheet).
    var onCancel: (@MainActor () -> Void)?

    private let root = NSView()
    private let stack = prefsColumn(spacing: 12)
    private let titleLabel = NSTextField(labelWithString: "")
    private let bodyLabel = PrefsWrappingLabel("", size: 12, color: .secondaryLabelColor)

    // The conflicts.
    private let takeAllRow = NSStackView()
    private let conflictsList = prefsColumn(spacing: 0)
    private let conflictsScroll = NSScrollView()
    private var conflictsKey = ""
    private var conflictButtons: [String: (local: NSButton, remote: NSButton)] = [:]

    // Remove…: Change the password.
    private let newKeyCheck = NSButton(checkboxWithTitle: "", target: nil, action: nil)
    private let newKeyHint = PrefsWrappingLabel("", size: 11, color: .secondaryLabelColor)

    // The passwords.
    private let currentLabel = NSTextField(labelWithString: "")
    private let currentField = NSSecureTextField()
    private let passwordLabel = NSTextField(labelWithString: "")
    private let passwordField = NSSecureTextField()
    private let againLabel = NSTextField(labelWithString: "")
    private let againField = NSSecureTextField()
    private let strengthMeter = NSLevelIndicator()
    private let strengthText = NSTextField(labelWithString: "")
    private let problemLabel = PrefsWrappingLabel("", size: 11, color: .systemRed)

    // The options.
    private let deviceLabel = NSTextField(labelWithString: "")
    private let deviceField = NSTextField()
    private let rememberCheck = NSButton(checkboxWithTitle: "", target: nil, action: nil)
    private let rememberHint = PrefsWrappingLabel("", size: 11, color: .secondaryLabelColor)
    private let deleteFilesCheck = NSButton(checkboxWithTitle: "", target: nil, action: nil)

    // Join: what this computer has.
    private let initialLabel = NSTextField(labelWithString: "")
    private var initialRadios: [NSButton] = []
    private var initialHints: [PrefsWrappingLabel] = []
    private static let initials: [SyncGroupInitial] = [.group, .merge, .local]

    // Create and join: what is shared.
    private let shareLabel = NSTextField(labelWithString: "")
    private let shareBoardCheck = NSButton(checkboxWithTitle: "", target: nil, action: nil)
    private let shareSettingsCheck = NSButton(checkboxWithTitle: "", target: nil, action: nil)
    private let shareTasksCheck = NSButton(checkboxWithTitle: "", target: nil, action: nil)

    private let errorLabel = PrefsWrappingLabel("", size: 12, color: .systemRed)
    private let spinner = NSProgressIndicator()
    private let cancelButton = NSButton(title: "", target: nil, action: nil)
    private let primaryButton = NSButton(title: "", target: nil, action: nil)
    private let bar = NSStackView()

    /// A widget is being set from the state (its handler passes).
    private var setting = false
    /// The sheet went (closed by the owner or by the user).
    private(set) var gone = false

    init(controller: SyncGroupController, state st: SyncGroupController.State) {
        self.controller = controller
        kind = st.sheet
        let size = st.sheet == .conflicts ? Self.conflictsSize : NSSize(width: Self.width, height: 300)
        let window = WizardSheetWindow(
            contentRect: NSRect(origin: .zero, size: size),
            styleMask: [.titled, .fullSizeContentView],
            backing: .buffered, defer: false
        )
        window.titleVisibility = .hidden
        window.titlebarAppearsTransparent = true
        window.isReleasedWhenClosed = false
        window.autorecalculatesKeyViewLoop = true
        super.init(window: window)
        build(st)
        window.contentView = root
        window.onCancel = { [weak self] in self?.cancelClicked(nil) }
        update(st)
        focusFirst(st)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    // MARK: Building

    private func build(_ st: SyncGroupController.State) {
        let t = st.texts
        root.translatesAutoresizingMaskIntoConstraints = true
        titleLabel.font = .systemFont(ofSize: 15, weight: .bold)
        titleLabel.lineBreakMode = .byTruncatingTail
        prefsAddFilling(titleLabel, to: stack)
        prefsAddFilling(bodyLabel, to: stack)

        // The conflicts: All as on “…”, then a row per conflict.
        takeAllRow.orientation = .horizontal
        takeAllRow.alignment = .centerY
        takeAllRow.spacing = 8
        prefsAddFilling(takeAllRow, to: stack)
        let doc = PrefsDocumentView()
        doc.translatesAutoresizingMaskIntoConstraints = false
        doc.addSubview(conflictsList)
        conflictsScroll.hasVerticalScroller = true
        conflictsScroll.hasHorizontalScroller = false
        conflictsScroll.autohidesScrollers = true
        conflictsScroll.borderType = .bezelBorder
        conflictsScroll.drawsBackground = true
        conflictsScroll.backgroundColor = .controlBackgroundColor
        conflictsScroll.documentView = doc
        let clip = conflictsScroll.contentView
        NSLayoutConstraint.activate([
            conflictsList.topAnchor.constraint(equalTo: doc.topAnchor),
            conflictsList.bottomAnchor.constraint(equalTo: doc.bottomAnchor),
            conflictsList.leadingAnchor.constraint(equalTo: doc.leadingAnchor),
            conflictsList.trailingAnchor.constraint(equalTo: doc.trailingAnchor),
            doc.leadingAnchor.constraint(equalTo: clip.leadingAnchor),
            doc.trailingAnchor.constraint(equalTo: clip.trailingAnchor),
            doc.topAnchor.constraint(equalTo: clip.topAnchor),
        ])
        prefsAddFilling(conflictsScroll, to: stack)
        conflictsScroll.heightAnchor.constraint(equalToConstant: 380).isActive = true

        // Remove…: Change the password, with its hint.
        newKeyCheck.title = t.removeNewKey
        newKeyCheck.target = self
        newKeyCheck.action = #selector(newKeyToggled(_:))
        newKeyHint.stringValue = t.removeNewKeyHint
        prefsAddFilling(newKeyCheck, to: stack)
        prefsAddFilling(newKeyHint, to: stack)

        // The password fields, each under its label; the meter and the
        // problem under them.
        for (label, field) in [(currentLabel, currentField), (passwordLabel, passwordField), (againLabel, againField)] {
            label.font = .systemFont(ofSize: 12, weight: .medium)
            field.delegate = self
            field.font = .systemFont(ofSize: 13)
            prefsAddFilling(label, to: stack)
            prefsAddFilling(field, to: stack)
        }
        strengthMeter.levelIndicatorStyle = .discreteCapacity
        strengthMeter.minValue = 0
        strengthMeter.maxValue = Double(SyncGroup.Strength.strong.rawValue)
        strengthMeter.isEditable = false
        strengthMeter.translatesAutoresizingMaskIntoConstraints = false
        strengthMeter.widthAnchor.constraint(equalToConstant: 160).isActive = true
        strengthText.font = .systemFont(ofSize: 11)
        let strengthRow = NSStackView(views: [strengthMeter, strengthText])
        strengthRow.orientation = .horizontal
        strengthRow.alignment = .centerY
        strengthRow.spacing = 8
        strengthRow.detachesHiddenViews = true
        prefsAddFilling(strengthRow, to: stack)
        prefsAddFilling(problemLabel, to: stack)

        // The options.
        deviceLabel.stringValue = t.deviceNameLabel
        deviceLabel.font = .systemFont(ofSize: 12, weight: .medium)
        deviceField.delegate = self
        deviceField.font = .systemFont(ofSize: 13)
        deviceField.stringValue = st.form.deviceName
        prefsAddFilling(deviceLabel, to: stack)
        prefsAddFilling(deviceField, to: stack)
        rememberCheck.title = t.rememberLabel
        rememberCheck.target = self
        rememberCheck.action = #selector(rememberToggled(_:))
        rememberHint.stringValue = t.rememberHint
        prefsAddFilling(rememberCheck, to: stack)
        prefsAddFilling(rememberHint, to: stack)
        deleteFilesCheck.title = t.leaveDeleteFiles
        deleteFilesCheck.target = self
        deleteFilesCheck.action = #selector(deleteFilesToggled(_:))
        prefsAddFilling(deleteFilesCheck, to: stack)

        // Join: the three choices, each with its hint.
        initialLabel.stringValue = t.initialLabel
        initialLabel.font = .systemFont(ofSize: 12, weight: .medium)
        prefsAddFilling(initialLabel, to: stack)
        for (title, hint) in [(t.initialGroup, t.initialGroupHint), (t.initialMerge, t.initialMergeHint), (t.initialLocal, t.initialLocalHint)] {
            let radio = NSButton(radioButtonWithTitle: title, target: self, action: #selector(initialChosen(_:)))
            let label = PrefsWrappingLabel(hint, size: 11, color: .secondaryLabelColor)
            initialRadios.append(radio)
            initialHints.append(label)
            prefsAddFilling(radio, to: stack)
            prefsAddFilling(label, to: stack)
        }

        // Create and join: what is shared.
        shareLabel.stringValue = t.shareLabel
        shareLabel.font = .systemFont(ofSize: 12, weight: .medium)
        shareBoardCheck.title = t.shareBoard
        shareBoardCheck.target = self
        shareBoardCheck.action = #selector(shareToggled(_:))
        shareSettingsCheck.title = t.shareSettings
        shareSettingsCheck.target = self
        shareSettingsCheck.action = #selector(shareToggled(_:))
        shareTasksCheck.title = t.shareTasks
        shareTasksCheck.target = self
        shareTasksCheck.action = #selector(shareToggled(_:))
        prefsAddFilling(shareLabel, to: stack)
        prefsAddFilling(shareBoardCheck, to: stack)
        prefsAddFilling(shareSettingsCheck, to: stack)
        prefsAddFilling(shareTasksCheck, to: stack)

        prefsAddFilling(errorLabel, to: stack)
        stack.detachesHiddenViews = true

        // The bar: Cancel at the start, the spinner and the primary button
        // at the end.
        spinner.style = .spinning
        spinner.controlSize = .small
        spinner.isIndeterminate = true
        spinner.isDisplayedWhenStopped = false
        cancelButton.title = t.cancel
        cancelButton.bezelStyle = .rounded
        cancelButton.controlSize = .large
        cancelButton.target = self
        cancelButton.action = #selector(cancelClicked(_:))
        primaryButton.bezelStyle = .rounded
        primaryButton.controlSize = .large
        primaryButton.target = self
        primaryButton.action = #selector(primaryClicked(_:))
        // Enter presses the primary button, unless it removes or leaves.
        if !SyncSheetFields.of(st).destructive {
            primaryButton.keyEquivalent = "\r"
        } else {
            primaryButton.hasDestructiveAction = true
        }
        bar.orientation = .horizontal
        bar.alignment = .centerY
        bar.spacing = 8
        bar.addView(cancelButton, in: .leading)
        bar.addView(spinner, in: .trailing)
        bar.addView(primaryButton, in: .trailing)
        bar.translatesAutoresizingMaskIntoConstraints = false

        root.addSubview(stack)
        root.addSubview(bar)
        NSLayoutConstraint.activate([
            stack.topAnchor.constraint(equalTo: root.topAnchor, constant: 24),
            stack.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 20),
            stack.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -20),
            bar.topAnchor.constraint(greaterThanOrEqualTo: stack.bottomAnchor, constant: 16),
            bar.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 20),
            bar.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -20),
            bar.bottomAnchor.constraint(equalTo: root.bottomAnchor, constant: -16),
        ])
    }

    private func focusFirst(_ st: SyncGroupController.State) {
        let f = SyncSheetFields.of(st)
        let first: NSView? = f.current ? currentField : f.password ? passwordField : f.device ? deviceField : nil
        window?.initialFirstResponder = first ?? cancelButton
    }

    // MARK: Showing

    /// Shows `st` (the same sheet as `kind`).
    func update(_ st: SyncGroupController.State) {
        guard !gone else { return }
        setting = true
        defer { setting = false }
        let f = st.form
        let fields = SyncSheetFields.of(st)
        titleLabel.stringValue = f.title
        window?.title = f.title
        primaryButton.title = f.primary
        primaryButton.isEnabled = SyncSheetFields.canSubmit(st)
        cancelButton.isEnabled = !st.busy
        if st.busy {
            spinner.startAnimation(nil)
        } else {
            spinner.stopAnimation(nil)
        }
        bodyLabel.stringValue = f.body
        bodyLabel.isHidden = f.body.isEmpty
        errorLabel.stringValue = st.error
        errorLabel.isHidden = st.error.isEmpty

        // The password fields: only those of this sheet; the labels may
        // change (Remove… with Change the password).
        currentLabel.stringValue = fields.currentLabel
        passwordLabel.stringValue = fields.passwordLabel
        againLabel.stringValue = fields.againLabel
        currentLabel.isHidden = !fields.current
        currentField.isHidden = !fields.current
        passwordLabel.isHidden = !fields.password
        passwordField.isHidden = !fields.password
        againLabel.isHidden = !fields.again
        againField.isHidden = !fields.again
        strengthMeter.superview?.isHidden = !fields.strength
        strengthMeter.doubleValue = Double(f.strength.rawValue)
        let weak = f.strength == .weak
        strengthMeter.fillColor = weak ? .systemRed : .controlAccentColor
        strengthText.stringValue = f.strengthText
        strengthText.textColor = weak ? .systemRed : .secondaryLabelColor
        problemLabel.stringValue = f.passwordProblem
        problemLabel.isHidden = f.passwordProblem.isEmpty || !(fields.password || fields.again)

        deviceLabel.isHidden = !fields.device
        deviceField.isHidden = !fields.device
        rememberCheck.isHidden = !fields.remember
        rememberHint.isHidden = !fields.remember
        rememberCheck.state = f.remember ? .on : .off
        deleteFilesCheck.isHidden = !fields.deleteFiles
        deleteFilesCheck.state = f.deleteFiles ? .on : .off
        newKeyCheck.isHidden = !fields.newKey
        newKeyHint.isHidden = !fields.newKey
        newKeyCheck.state = f.newKey ? .on : .off
        initialLabel.isHidden = !fields.initial
        for (i, radio) in initialRadios.enumerated() {
            radio.isHidden = !fields.initial
            initialHints[i].isHidden = !fields.initial
            radio.state = Self.initials[i] == f.initial ? .on : .off
        }
        shareLabel.isHidden = !fields.share
        shareBoardCheck.isHidden = !fields.share
        shareSettingsCheck.isHidden = !fields.share
        shareTasksCheck.isHidden = !fields.share
        shareBoardCheck.state = f.shareBoard ? .on : .off
        shareSettingsCheck.state = f.shareSettings ? .on : .off
        shareTasksCheck.state = f.shareTasks ? .on : .off

        takeAllRow.isHidden = !(fields.conflicts && !st.takeAll.isEmpty)
        conflictsScroll.isHidden = !(fields.conflicts && !st.conflictRows.isEmpty)
        if fields.conflicts {
            showConflicts(st)
        }
        // Nothing while a call runs: what is typed then would not be what
        // was sent.
        let free = !st.busy
        let controls: [NSControl] = [currentField, passwordField, againField, deviceField, rememberCheck, deleteFilesCheck,
                                     newKeyCheck, shareBoardCheck, shareSettingsCheck, shareTasksCheck]
        for c in controls + initialRadios {
            c.isEnabled = free
        }
        for v in takeAllRow.arrangedSubviews {
            (v as? NSButton)?.isEnabled = free
        }
        for pair in conflictButtons.values {
            pair.local.isEnabled = free
            pair.remote.isEnabled = free
        }
        fit()
    }

    /// Sizes the sheet to its content (the conflicts' sheet is fixed).
    private func fit() {
        guard let window, kind != .conflicts else { return }
        // Twice: the wrapping labels learn their width in the first pass.
        root.layoutSubtreeIfNeeded()
        root.layoutSubtreeIfNeeded()
        let height = 24 + stack.frame.height + 16 + bar.fittingSize.height + 16
        let size = NSSize(width: Self.width, height: max(160, ceil(height)))
        if window.contentRect(forFrameRect: window.frame).size != size {
            window.setContentSize(size)
        }
    }

    /// Builds the conflicts' rows when they changed and shows the choices.
    private func showConflicts(_ st: SyncGroupController.State) {
        var key = ""
        for k in st.conflictRows {
            for s in [k.id, k.subject, k.kind, k.local, k.remote, k.remoteName, k.remoteDevice] {
                key += s + "\u{0}"
            }
            key += "\u{1}"
        }
        for a in st.takeAll {
            key += a.deviceId + "\u{0}" + a.title + "\u{1}"
        }
        if key != conflictsKey {
            conflictsKey = key
            for v in takeAllRow.arrangedSubviews {
                takeAllRow.removeArrangedSubview(v)
                v.removeFromSuperview()
            }
            for a in st.takeAll {
                let b = SyncDeviceButton()
                b.title = a.title
                b.target = self
                b.action = #selector(takeAllClicked(_:))
                b.deviceId = a.deviceId
                b.setButtonType(.momentaryPushIn)
                b.bezelStyle = .rounded
                takeAllRow.addArrangedSubview(b)
            }
            for v in conflictsList.arrangedSubviews {
                conflictsList.removeArrangedSubview(v)
                v.removeFromSuperview()
            }
            conflictButtons = [:]
            for (i, k) in st.conflictRows.enumerated() {
                if i > 0 {
                    prefsAddFilling(PrefsDivider(), to: conflictsList)
                }
                prefsAddFilling(conflictRow(k, thisComputer: st.texts.takeThis), to: conflictsList)
            }
        }
        for k in st.conflictRows {
            guard let pair = conflictButtons[k.id] else { continue }
            pair.local.state = k.take == "local" ? .on : .off
            pair.remote.state = k.take == "remote" ? .on : .off
        }
    }

    /// A conflict: what it is about, and both versions to choose, each
    /// under its computer's name.
    private func conflictRow(_ k: SyncGroupController.Conflict, thisComputer: String) -> NSView {
        let column = prefsColumn(spacing: 6, insets: NSEdgeInsets(top: 12, left: 12, bottom: 12, right: 12))
        prefsAddFilling(PrefsWrappingLabel(k.subject, size: 13, weight: .semibold), to: column)
        if !k.kind.isEmpty {
            prefsAddFilling(PrefsWrappingLabel(k.kind, size: 11, color: .secondaryLabelColor), to: column)
        }
        func side(_ name: String, _ value: String, _ take: String) -> NSButton {
            let radio = SyncChoiceButton()
            radio.setButtonType(.radio)
            radio.title = name
            radio.target = self
            radio.action = #selector(conflictChosen(_:))
            radio.conflictId = k.id
            radio.take = take
            radio.font = .systemFont(ofSize: 12, weight: .semibold)
            prefsAddFilling(radio, to: column)
            let label = PrefsWrappingLabel(value, size: 12)
            let indented = prefsColumn(spacing: 0, insets: NSEdgeInsets(top: 0, left: 22, bottom: 4, right: 0))
            prefsAddFilling(label, to: indented)
            prefsAddFilling(indented, to: column)
            return radio
        }
        // Each pair in its own column: AppKit groups radio buttons with
        // the same action and superview.
        let local = side(thisComputer, k.local, "local")
        let remote = side(k.remoteName, k.remote, "remote")
        conflictButtons[k.id] = (local, remote)
        return column
    }

    // MARK: Closing

    /// Empties the password fields (their handlers pass).
    private func clearPasswords() {
        let was = setting
        setting = true
        for f in [currentField, passwordField, againField] {
            f.stringValue = ""
        }
        setting = was
    }

    /// Closes the sheet; the passwords are emptied.
    override func close() {
        guard !gone else { return }
        gone = true
        clearPasswords()
        guard let window else { return }
        if let parent = window.sheetParent {
            parent.endSheet(window)
        } else {
            window.close()
        }
    }

    // MARK: Actions

    private var live: Bool { !setting && !gone }

    @objc private func cancelClicked(_ sender: Any?) {
        guard live, cancelButton.isEnabled else { return }
        onCancel?()
    }

    @objc private func primaryClicked(_ sender: Any?) {
        guard live, controller.state.sheet == kind, SyncSheetFields.canSubmit(controller.state) else { return }
        controller.submit()
    }

    @objc private func newKeyToggled(_ sender: NSButton) {
        guard live else { return }
        controller.setNewKey(sender.state == .on)
    }

    @objc private func rememberToggled(_ sender: NSButton) {
        guard live else { return }
        controller.setRemember(sender.state == .on)
    }

    @objc private func deleteFilesToggled(_ sender: NSButton) {
        guard live else { return }
        controller.setDeleteFiles(sender.state == .on)
    }

    @objc private func initialChosen(_ sender: NSButton) {
        guard live, let i = initialRadios.firstIndex(where: { $0 === sender }) else { return }
        controller.setInitial(Self.initials[i])
    }

    @objc private func shareToggled(_ sender: NSButton) {
        guard live else { return }
        if sender === shareBoardCheck {
            controller.setShareBoard(sender.state == .on)
        } else if sender === shareTasksCheck {
            controller.setShareTasks(sender.state == .on)
        } else {
            controller.setShareSettings(sender.state == .on)
        }
    }

    @objc private func takeAllClicked(_ sender: SyncDeviceButton) {
        guard live else { return }
        controller.chooseAll(sender.deviceId)
    }

    @objc private func conflictChosen(_ sender: SyncChoiceButton) {
        guard live else { return }
        controller.choose(sender.conflictId, take: sender.take)
    }

    // MARK: NSTextFieldDelegate

    func controlTextDidChange(_ obj: Foundation.Notification) {
        guard live, let field = obj.object as? NSTextField else { return }
        switch field {
        case currentField: controller.setCurrent(field.stringValue)
        case passwordField: controller.setPassword(field.stringValue)
        case againField: controller.setAgain(field.stringValue)
        case deviceField: controller.setDeviceName(field.stringValue)
        default: break
        }
    }

    /// Enter in a field presses the primary button, unless it removes or
    /// leaves (then it does nothing).
    func control(_ control: NSControl, textView: NSTextView, doCommandBy selector: Selector) -> Bool {
        guard selector == #selector(NSResponder.insertNewline(_:)) else { return false }
        let st = controller.state
        if live, st.sheet == kind, !SyncSheetFields.of(st).destructive, SyncSheetFields.canSubmit(st) {
            controller.submit()
        }
        return true
    }
}

/// A button of All as on “…”: the computer it takes.
@MainActor
private final class SyncDeviceButton: NSButton {
    var deviceId = ""
}

/// A version of a conflict: the conflict and the side it takes.
@MainActor
private final class SyncChoiceButton: NSButton {
    var conflictId = ""
    var take = ""
}

/// The parts of the sheet's window a sheet shows, and the labels of its
/// password fields (GTK syncgroup_view.go `syncSheetFieldsOf`).
struct SyncSheetFields {
    var current = false, password = false, again = false, strength = false
    var device = false, remember = false, deleteFiles = false
    var initial = false, share = false, newKey = false, conflicts = false
    var currentLabel = "", passwordLabel = "", againLabel = ""
    /// The primary button removes or leaves; Enter never presses it.
    var destructive = false

    static func of(_ st: SyncGroupController.State) -> SyncSheetFields {
        let t = st.texts
        let f = st.form
        var s = SyncSheetFields()
        func newPassword(_ label: String, _ again: String) {
            s.password = true
            s.again = true
            s.strength = true
            s.passwordLabel = label
            s.againLabel = again
        }
        switch st.sheet {
        case .create:
            newPassword(t.passwordLabel, t.passwordAgain)
            s.device = true
            s.remember = true
            s.share = f.showShare
        case .join:
            s.password = true
            s.passwordLabel = t.passwordLabel
            s.device = true
            s.remember = true
            s.initial = true
            s.share = f.showShare
        case .unlock:
            s.password = true
            s.passwordLabel = t.passwordLabel
            s.remember = true
        case .changePassword:
            s.current = true
            s.currentLabel = t.currentPassword
            newPassword(t.newPassword, t.newPasswordAgain)
        case .remove:
            s.newKey = true
            s.destructive = true
            if f.newKey {
                s.current = true
                s.currentLabel = t.currentPassword
                newPassword(t.newPassword, t.newPasswordAgain)
            }
        case .leave:
            s.deleteFiles = true
            s.destructive = true
        case .conflicts:
            s.conflicts = true
        case .none:
            break
        }
        // The meter stands only once something is typed.
        s.strength = s.strength && f.strength != SyncGroup.Strength.none
        return s
    }

    /// The primary button may be pressed now.
    static func canSubmit(_ st: SyncGroupController.State) -> Bool {
        if st.busy || st.sheet == .none {
            return false
        }
        if st.sheet == .conflicts {
            return st.canResolve
        }
        return st.form.canSubmit
    }
}
