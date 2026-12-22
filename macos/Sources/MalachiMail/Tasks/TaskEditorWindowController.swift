// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The New Task / Edit Task window (W3, right; the Omarchy client's
/// TaskEditorWindow.qml, 620×620): a window of its own over the main
/// window's `TaskEditorController` (`TasksPageController.editor`, one at a
/// time). The rows: the title across the form; List (only a new task
/// chooses it); Due (the date in a popover, its time, Remove); Remind;
/// Repeat (as the server has it, read only; only an edited task); Importance;
/// Notes; the message the task is made from (Remove unlinks it). The foot:
/// the problems Save would refuse, the conflict with Reload, Cancel and
/// Save (the default button, ⌘↩ too).
///
/// The title and the notes are written into their fields only when the
/// page's `editorSerial` changes (a new editor, the task arrived, Reload);
/// everything else is read again on every change. Closing with changes
/// asks Save, Discard or Cancel (`Tasks.closeQuestion` through the
/// controller); nothing is stored before Save. No Delete, as in Omarchy.
@MainActor
final class TaskEditorWindowController: NSWindowController, NSWindowDelegate, NSTextFieldDelegate, NSTextViewDelegate {
    static let defaultSize = NSSize(width: 620, height: 620)
    static let minimumSize = NSSize(width: 480, height: 400)

    let controller: TaskEditorController
    private weak var page: TasksPageController?

    let titleField = NSTextField()
    private let loadFailed = NSTextField(wrappingLabelWithString: "")
    private let listPopup = NSPopUpButton()
    let dueButton = NSButton()
    private let timeField = NSTextField()
    private let dueRemove = NSButton()
    private let remindPopup = NSPopUpButton()
    private let repeatText = NSTextField(wrappingLabelWithString: "")
    private let repeatNote = NSTextField(wrappingLabelWithString: "")
    private let importancePopup = NSPopUpButton()
    private let notes = NSTextView()
    private let notesScroll = NSScrollView()
    private let messageText = calendarLabel(.systemFont(ofSize: NSFont.systemFontSize))
    private let messageRemove = NSButton()
    private let problems = NSStackView()
    private let reloadButton = NSButton()
    private let cancelButton = NSButton()
    private let saveButton = NSButton()
    private var grid: NSGridView!
    private var repeatRow: NSGridRow?
    private var messageRow: NSGridRow?

    private var serial = -1
    private var listIDs: [TaskListID] = []
    private var reminderChoices: [Tasks.ReminderChoice] = []
    private var escape: EscapeCloser?
    private var closing = false
    private var closeQuestionPending = false
    private var datePopover: NSPopover?

    init(controller: TaskEditorController, page: TasksPageController) {
        self.controller = controller
        self.page = page
        let w = NSWindow(
            contentRect: NSRect(origin: .zero, size: Self.defaultSize),
            styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered, defer: false)
        w.title = controller.title
        w.minSize = Self.minimumSize
        w.tabbingMode = .disallowed
        w.isReleasedWhenClosed = false
        super.init(window: w)
        w.delegate = self
        w.contentView = makeContent()
        w.setContentSize(Self.defaultSize)
        w.defaultButtonCell = saveButton.cell as? NSButtonCell
        w.initialFirstResponder = titleField
        w.autorecalculatesKeyViewLoop = true
        escape = EscapeCloser.install(on: w)
        escape?.shouldClose = { [weak self] in self?.datePopover?.isShown != true }
        controller.onQuestion = { [weak self] q in
            await TaskQuestions.askSave(q, on: self?.window)
        }
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    // MARK: Building

    private func label(_ f: Tasks.FieldLabel) -> NSTextField {
        let l = calendarLabel(.systemFont(ofSize: NSFont.systemFontSize), color: .secondaryLabelColor)
        l.stringValue = Tasks.labelText(f)
        l.alignment = .right
        return l
    }

    private func makeContent() -> NSView {
        let root = NSView()
        titleField.font = .systemFont(ofSize: NSFont.systemFontSize + 2)
        titleField.placeholderString = Tasks.labelText(.title)
        titleField.delegate = self
        titleField.setAccessibilityLabel(Tasks.labelText(.title))
        loadFailed.textColor = .systemRed
        loadFailed.isSelectable = false

        listPopup.target = self
        listPopup.action = #selector(listChosen(_:))
        listPopup.setAccessibilityLabel(Tasks.labelText(.list))

        dueButton.bezelStyle = .push
        dueButton.target = self
        dueButton.action = #selector(dueClicked(_:))
        dueButton.setAccessibilityLabel(Tasks.labelText(.due))
        timeField.delegate = self
        timeField.alignment = .center
        timeField.widthAnchor.constraint(equalToConstant: 70).isActive = true
        dueRemove.title = L10n.T("Remove")
        dueRemove.bezelStyle = .push
        dueRemove.target = self
        dueRemove.action = #selector(dueRemoved(_:))
        let dueRow = NSStackView(views: [dueButton, timeField, dueRemove])
        dueRow.orientation = .horizontal
        dueRow.spacing = 10
        dueRow.detachesHiddenViews = true

        remindPopup.target = self
        remindPopup.action = #selector(remindChosen(_:))
        remindPopup.setAccessibilityLabel(Tasks.labelText(.remind))
        repeatNote.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
        repeatNote.textColor = .secondaryLabelColor
        for l in [repeatText, repeatNote] {
            l.isSelectable = false
            l.preferredMaxLayoutWidth = 420
        }
        let repeatCol = NSStackView(views: [repeatText, repeatNote])
        repeatCol.orientation = .vertical
        repeatCol.alignment = .leading
        repeatCol.spacing = 2
        repeatCol.detachesHiddenViews = true

        importancePopup.target = self
        importancePopup.action = #selector(importanceChosen(_:))
        importancePopup.setAccessibilityLabel(Tasks.labelText(.importance))
        for i in Tasks.importances {
            importancePopup.addItem(withTitle: Tasks.importanceTitle(i))
        }

        notes.isRichText = false
        notes.importsGraphics = false
        notes.allowsUndo = true
        notes.isAutomaticQuoteSubstitutionEnabled = false
        notes.isAutomaticDashSubstitutionEnabled = false
        notes.font = .systemFont(ofSize: NSFont.systemFontSize)
        notes.delegate = self
        notes.isVerticallyResizable = true
        notes.autoresizingMask = [.width]
        notes.textContainer?.widthTracksTextView = true
        notes.setAccessibilityLabel(Tasks.labelText(.notes))
        notesScroll.documentView = notes
        notesScroll.hasVerticalScroller = true
        notesScroll.borderType = .bezelBorder
        notesScroll.heightAnchor.constraint(equalToConstant: 160).isActive = true

        messageText.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        messageRemove.title = L10n.T("Remove")
        messageRemove.bezelStyle = .push
        messageRemove.target = self
        messageRemove.action = #selector(messageRemoved(_:))
        let messageLine = NSStackView(views: [messageText, messageRemove])
        messageLine.orientation = .horizontal
        messageLine.spacing = 10

        let grid = NSGridView(views: [
            [titleField, NSGridCell.emptyContentView],
            [NSGridCell.emptyContentView, loadFailed],
            [label(.list), listPopup],
            [label(.due), dueRow],
            [label(.remind), remindPopup],
            [label(.repeat), repeatCol],
            [label(.importance), importancePopup],
            [label(.notes), notesScroll],
            [label(.message), messageLine],
        ])
        grid.row(at: 0).mergeCells(in: NSRange(location: 0, length: 2))
        // The title across the form (the label column's trailing placement
        // would leave it its intrinsic width, none).
        grid.cell(atColumnIndex: 0, rowIndex: 0).xPlacement = .fill
        grid.column(at: 0).xPlacement = .trailing
        grid.column(at: 0).width = 110
        grid.rowSpacing = 12
        grid.columnSpacing = 12
        grid.rowAlignment = .firstBaseline
        grid.row(at: 7).rowAlignment = .none
        grid.row(at: 7).yPlacement = .top
        grid.row(at: 0).bottomPadding = 6
        repeatRow = grid.row(at: 5)
        messageRow = grid.row(at: 8)
        grid.translatesAutoresizingMaskIntoConstraints = false
        self.grid = grid

        problems.orientation = .vertical
        problems.alignment = .leading
        problems.spacing = 2
        problems.setHuggingPriority(.init(1), for: .horizontal)
        reloadButton.title = Tasks.reload
        reloadButton.bezelStyle = .push
        reloadButton.target = self
        reloadButton.action = #selector(reloadClicked(_:))
        cancelButton.title = Cal.cancel
        cancelButton.bezelStyle = .push
        cancelButton.target = self
        cancelButton.action = #selector(cancelClicked(_:))
        saveButton.title = L10n.T("Save")
        saveButton.bezelStyle = .push
        saveButton.keyEquivalent = "\r"
        saveButton.target = self
        saveButton.action = #selector(saveClicked(_:))
        let foot = NSStackView(views: [problems, reloadButton, cancelButton, saveButton])
        foot.orientation = .horizontal
        foot.alignment = .centerY
        foot.spacing = 10
        foot.detachesHiddenViews = true
        foot.translatesAutoresizingMaskIntoConstraints = false
        let rule = NSBox()
        rule.boxType = .separator
        rule.translatesAutoresizingMaskIntoConstraints = false

        root.addSubview(grid)
        root.addSubview(rule)
        root.addSubview(foot)
        NSLayoutConstraint.activate([
            grid.topAnchor.constraint(equalTo: root.topAnchor, constant: 20),
            grid.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 24),
            grid.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -24),
            grid.bottomAnchor.constraint(lessThanOrEqualTo: rule.topAnchor, constant: -12),
            rule.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            rule.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            rule.bottomAnchor.constraint(equalTo: foot.topAnchor, constant: -10),
            foot.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 24),
            foot.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -24),
            foot.bottomAnchor.constraint(equalTo: root.bottomAnchor, constant: -12),
            titleField.trailingAnchor.constraint(equalTo: grid.trailingAnchor),
            notesScroll.trailingAnchor.constraint(equalTo: grid.trailingAnchor),
            listPopup.widthAnchor.constraint(lessThanOrEqualToConstant: 360),
            remindPopup.widthAnchor.constraint(lessThanOrEqualToConstant: 360),
        ])
        return root
    }

    // MARK: Presenting

    func present() {
        showWindow(nil)
        window?.makeKeyAndOrderFront(nil)
        NSApp.activate()
    }

    /// The page decided (saved, discarded, another editor): the window goes.
    func closeUnasked() {
        closing = true
        datePopover?.close()
        window?.close()
    }

    /// Reads the controller again.
    func refresh() {
        guard let page else { return }
        let c = controller
        window?.title = c.title
        let fresh = page.editorSerial != serial
        if fresh {
            serial = page.editorSerial
            titleField.stringValue = c.form.title
            notes.string = c.form.notes
        }

        loadFailed.stringValue = c.loadFailed
        loadFailed.isHidden = c.loadFailed.isEmpty

        let lists = c.lists
        listIDs = lists.map(\.id)
        let titles = lists.map(Tasks.listWithCapsule)
        if listPopup.itemTitles != titles {
            listPopup.removeAllItems()
            listPopup.addItems(withTitles: titles)
        }
        if let id = c.form.listId, let i = listIDs.firstIndex(of: id) {
            listPopup.selectItem(at: i)
        }
        listPopup.isEnabled = !c.editing && !c.saving && lists.count > 1

        dueButton.title = c.form.dueDate.rawValue.isEmpty ? Tasks.noDueDate : c.dueText
        let hasDue = !c.form.dueDate.rawValue.isEmpty
        timeField.isHidden = !hasDue
        timeField.isEnabled = c.keepsTime || !c.form.dueTime.isEmpty
        if timeField.currentEditor() == nil {
            timeField.stringValue = c.form.dueTime
        }
        dueRemove.isHidden = !hasDue

        let choices = c.reminderChoices
        reminderChoices = choices.map(\.choice)
        let rtitles = choices.map(\.title)
        if remindPopup.itemTitles != rtitles {
            remindPopup.removeAllItems()
            remindPopup.addItems(withTitles: rtitles)
        }
        if let i = reminderChoices.firstIndex(of: c.form.reminder) {
            remindPopup.selectItem(at: i)
        }

        let rep = c.repeatField
        repeatText.stringValue = rep.text
        repeatNote.stringValue = rep.note
        repeatNote.isHidden = rep.note.isEmpty
        repeatRow?.isHidden = !c.editing

        if let i = Tasks.importances.firstIndex(of: c.form.importance) {
            importancePopup.selectItem(at: i)
        }

        messageText.stringValue = c.form.messageSubject
        messageRow?.isHidden = c.form.message == nil

        for v in problems.arrangedSubviews {
            problems.removeArrangedSubview(v)
            v.removeFromSuperview()
        }
        var lines = c.problems
        if c.conflict {
            lines.append(Tasks.conflictText)
        }
        for p in lines {
            let l = NSTextField(wrappingLabelWithString: p)
            l.textColor = .systemRed
            l.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
            l.isSelectable = false
            problems.addArrangedSubview(l)
        }
        reloadButton.isHidden = !c.conflict
        saveButton.isEnabled = c.canSave
        for f in [titleField, timeField] as [NSControl] {
            f.isEnabled = !c.saving && (f !== timeField || timeField.isEnabled)
        }
        notes.isEditable = !c.saving

        if fresh {
            focus(page.editorFocus)
        }
    }

    private func focus(_ f: Tasks.FieldLabel) {
        guard let window else { return }
        switch f {
        case .due: window.makeFirstResponder(dueButton)
        case .notes: window.makeFirstResponder(notes)
        default: window.makeFirstResponder(titleField)
        }
    }

    // MARK: The fields

    func controlTextDidChange(_ obj: Notification) {
        guard (obj.object as? NSTextField) === titleField else { return }
        controller.setTitle(titleField.stringValue)
    }

    /// The time field commits when it ends editing: "9:05" → "09:05", ""
    /// for the day only; anything else goes back to the form's time.
    func controlTextDidEndEditing(_ obj: Notification) {
        guard (obj.object as? NSTextField) === timeField else { return }
        let t = timeField.stringValue.trimmingCharacters(in: .whitespaces)
        if t.isEmpty {
            controller.setDueTime("")
        } else if let c = Self.clock(t) {
            controller.setDueTime(c)
        }
        timeField.stringValue = controller.form.dueTime
    }

    /// "H:MM" or "HH:MM" of a valid time, as "HH:MM"; nil otherwise.
    static func clock(_ s: String) -> String? {
        let parts = s.split(separator: ":", omittingEmptySubsequences: false)
        guard parts.count == 2, (1...2).contains(parts[0].count), parts[1].count == 2,
              let h = Int(parts[0]), let m = Int(parts[1]), (0...23).contains(h), (0...59).contains(m)
        else { return nil }
        return String(format: "%02d:%02d", h, m)
    }

    func textDidChange(_ notification: Notification) {
        controller.setNotes(notes.string)
    }

    @objc private func listChosen(_ sender: NSPopUpButton) {
        let i = sender.indexOfSelectedItem
        guard listIDs.indices.contains(i) else { return }
        controller.setList(listIDs[i])
    }

    @objc private func remindChosen(_ sender: NSPopUpButton) {
        let i = sender.indexOfSelectedItem
        guard reminderChoices.indices.contains(i) else { return }
        controller.setReminder(reminderChoices[i])
    }

    @objc private func importanceChosen(_ sender: NSPopUpButton) {
        let i = sender.indexOfSelectedItem
        guard Tasks.importances.indices.contains(i) else { return }
        controller.setImportance(Tasks.importances[i])
    }

    @objc private func dueRemoved(_ sender: Any?) {
        controller.setDueDate("")
    }

    @objc private func messageRemoved(_ sender: Any?) {
        controller.removeMessage()
    }

    /// The due date's popover: a calendar picking the day (in the
    /// calendar's zone, as the form's days are).
    @objc private func dueClicked(_ sender: NSButton) {
        let zone = page?.options.env.zone ?? .current
        let picker = NSDatePicker()
        picker.datePickerStyle = .clockAndCalendar
        picker.datePickerElements = .yearMonthDay
        var cal = Foundation.Calendar(identifier: .gregorian)
        cal.timeZone = zone
        picker.calendar = cal
        picker.timeZone = zone
        if let p = controller.form.dueDate.parts {
            picker.dateValue = Cal.date(p.year, p.month, p.day, 12, 0, in: zone)
        } else {
            picker.dateValue = page?.options.now() ?? Date()
        }
        picker.target = self
        picker.action = #selector(datePicked(_:))
        picker.sizeToFit()
        let vc = NSViewController()
        let holder = NSView(frame: NSRect(origin: .zero, size: NSSize(width: picker.frame.width + 16, height: picker.frame.height + 16)))
        picker.frame.origin = NSPoint(x: 8, y: 8)
        holder.addSubview(picker)
        vc.view = holder
        let pop = NSPopover()
        pop.behavior = .transient
        pop.contentViewController = vc
        datePopover = pop
        pop.show(relativeTo: sender.bounds, of: sender, preferredEdge: .maxY)
    }

    @objc private func datePicked(_ sender: NSDatePicker) {
        let zone = page?.options.env.zone ?? .current
        controller.setDueDate(Cal.dateOf(sender.dateValue, zone))
        datePopover?.close()
    }

    // MARK: The foot

    @objc private func reloadClicked(_ sender: Any?) {
        guard let page else { return }
        Task { await page.reloadEditor() }
    }

    @objc private func cancelClicked(_ sender: Any?) {
        window?.performClose(nil)
    }

    @objc func saveClicked(_ sender: Any?) {
        // A time typed but not yet committed counts.
        if timeField.currentEditor() != nil {
            window?.makeFirstResponder(nil)
        }
        Task { await controller.save() }
    }

    // MARK: NSWindowDelegate

    func windowShouldClose(_ sender: NSWindow) -> Bool {
        if closing || controller.closed {
            return true
        }
        guard !closeQuestionPending else { return false }
        closeQuestionPending = true
        Task { [weak self] in
            guard let self else { return }
            // `close()` reaches the page's `onClose` when the window may go.
            _ = await self.controller.close()
            self.closeQuestionPending = false
        }
        return false
    }

    func windowWillClose(_ notification: Notification) {
        closing = true
        escape?.uninstall()
        escape = nil
        datePopover?.close()
    }

    // MARK: Development

    var developmentLines: [String] {
        guard let window, let content = window.contentView else { return [] }
        func r(_ v: NSView) -> String { NSStringFromRect(v.convert(v.bounds, to: nil)) }
        var lines = [
            String(format: "window %ld frame %@ content %@ title '%@'", window.windowNumber, NSStringFromRect(window.frame),
                   NSStringFromRect(content.frame), window.title),
            "title field \(r(titleField)) '\(titleField.stringValue)' first responder \(window.firstResponder === titleField.currentEditor())",
            "list \(r(listPopup)) '\(listPopup.titleOfSelectedItem ?? "")' enabled \(listPopup.isEnabled)",
            "due \(r(dueButton)) '\(dueButton.title)' time hidden \(timeField.isHidden) '\(timeField.stringValue)'",
            "remind '\(remindPopup.titleOfSelectedItem ?? "")' importance '\(importancePopup.titleOfSelectedItem ?? "")'",
            "repeat hidden \(repeatRow?.isHidden ?? true) '\(repeatText.stringValue)' message hidden \(messageRow?.isHidden ?? true)",
            "notes \(r(notesScroll)) problems \(problems.arrangedSubviews.count) save enabled \(saveButton.isEnabled)"
                + " reload hidden \(reloadButton.isHidden) footer \(r(saveButton))",
        ]
        if let grid {
            lines.append("grid \(r(grid)) label column \(grid.column(at: 0).width)")
        }
        return lines
    }
}

extension TaskEditorWindowController: MalachiActions {
    /// ⌘↩ (Message ▸ Send): Save.
    @objc func sendMessage(_ sender: Any?) { saveClicked(sender) }
    /// ⌘S: Save.
    @objc func saveDraft(_ sender: Any?) { saveClicked(sender) }
}

extension TaskEditorWindowController: NSUserInterfaceValidations {
    func validateUserInterfaceItem(_ item: any NSValidatedUserInterfaceItem) -> Bool {
        switch item.action {
        case Action.sendMessage?, Action.saveDraft?: return controller.canSave
        default: return true
        }
    }
}
