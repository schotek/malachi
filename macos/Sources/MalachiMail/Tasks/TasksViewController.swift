// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The Calendar's Tasks view (W1; the Omarchy client's CalendarTasks.qml,
/// the reference): the scope's heading, the banners of the accounts whose
/// tasks need a permission (Allow Tasks…), the failed load, the sections
/// with their rows — the check box, the importance, the title, the chips,
/// the subtasks, the list's colour and the due text —, the empty state and
/// the quick-add row. Everything comes from the window's
/// `TasksPageController` (`sections`, `empty`, `view.consents`, …); every
/// string is plain text through `stringValue`.
///
/// A click selects a row, a double click (or Return) opens its detail, the
/// check box marks it done, the right button shows its menu
/// (`Tasks.rowMenu`). The list takes the keyboard and hands its keys to
/// the page (`TasksPageController.handleKey`); typing never starts the
/// search (`Tasks.typeToSearch`). While the search shows, the results are
/// selected here (the view's controller selects only its own rows).
@MainActor
final class TasksViewController: NSViewController, NSTextFieldDelegate {
    weak var page: TasksPageController?

    private let heading = calendarLabel(.systemFont(ofSize: 18, weight: .bold))
    private let consents = NSStackView()
    private let failed = NSTextField(wrappingLabelWithString: "")
    private let scroll = NSScrollView()
    let list = TaskListDocumentView()
    private let rows = NSStackView()
    private let empty = TasksEmptyView()
    private let quickRow = NSStackView()
    private let quickField = NSTextField()
    private let quickBusy = calendarLabel(.systemFont(ofSize: NSFont.systemFontSize), color: .secondaryLabelColor)
    private let quickRule = NSBox()

    private var rowViews: [TaskID: TaskRowView] = [:]
    private var shownSections: [Tasks.Section]?
    private var shownSelected: TaskID?
    /// The scope and search the rows' list badges were made for.
    private var shownBadgeKey: String?
    private var shownConsents: [Tasks.Consent]?
    private var quickSerial = 0
    /// The selected result while the search shows.
    private(set) var searchSelected: TaskID?

    override func loadView() {
        let root = NSView()
        root.translatesAutoresizingMaskIntoConstraints = false

        heading.translatesAutoresizingMaskIntoConstraints = false
        heading.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)

        consents.orientation = .vertical
        consents.alignment = .leading
        consents.spacing = 0
        consents.translatesAutoresizingMaskIntoConstraints = false

        failed.textColor = .systemRed
        failed.font = .systemFont(ofSize: NSFont.systemFontSize)
        failed.isSelectable = false
        failed.translatesAutoresizingMaskIntoConstraints = false

        rows.orientation = .vertical
        rows.alignment = .leading
        rows.spacing = 0
        rows.edgeInsets = NSEdgeInsets(top: 0, left: 12, bottom: 16, right: 12)
        rows.translatesAutoresizingMaskIntoConstraints = false
        list.translatesAutoresizingMaskIntoConstraints = false
        list.addSubview(rows)
        list.onKey = { [weak self] event in self?.key(event) ?? false }
        scroll.drawsBackground = false
        scroll.hasVerticalScroller = true
        scroll.autohidesScrollers = true
        scroll.documentView = list
        scroll.translatesAutoresizingMaskIntoConstraints = false

        empty.translatesAutoresizingMaskIntoConstraints = false
        empty.isHidden = true

        quickRule.boxType = .separator
        quickRule.translatesAutoresizingMaskIntoConstraints = false
        let plus = calendarLabel(.systemFont(ofSize: NSFont.systemFontSize + 2, weight: .bold), color: .controlAccentColor)
        plus.stringValue = "+"
        quickField.isBordered = false
        quickField.drawsBackground = false
        quickField.focusRingType = .none
        quickField.font = .systemFont(ofSize: NSFont.systemFontSize)
        quickField.delegate = self
        quickField.cell?.isScrollable = true
        quickField.cell?.wraps = false
        quickField.setContentHuggingPriority(.init(1), for: .horizontal)
        quickBusy.stringValue = "…"
        quickBusy.isHidden = true
        quickRow.setViews([plus, quickField, quickBusy], in: .leading)
        quickRow.orientation = .horizontal
        quickRow.alignment = .centerY
        quickRow.spacing = 10
        quickRow.detachesHiddenViews = true
        quickRow.translatesAutoresizingMaskIntoConstraints = false

        for v in [heading, consents, failed, scroll, empty, quickRule, quickRow] as [NSView] {
            root.addSubview(v)
        }
        NSLayoutConstraint.activate([
            heading.topAnchor.constraint(equalTo: root.topAnchor, constant: 14),
            heading.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 20),
            heading.trailingAnchor.constraint(lessThanOrEqualTo: root.trailingAnchor, constant: -20),
            consents.topAnchor.constraint(equalTo: heading.bottomAnchor, constant: 6),
            consents.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            consents.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            failed.topAnchor.constraint(equalTo: consents.bottomAnchor),
            failed.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 20),
            failed.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -20),
            scroll.topAnchor.constraint(equalTo: failed.bottomAnchor),
            scroll.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            scroll.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            scroll.bottomAnchor.constraint(equalTo: quickRule.topAnchor),
            list.topAnchor.constraint(equalTo: scroll.contentView.topAnchor),
            list.leadingAnchor.constraint(equalTo: scroll.contentView.leadingAnchor),
            list.widthAnchor.constraint(equalTo: scroll.contentView.widthAnchor),
            list.heightAnchor.constraint(greaterThanOrEqualTo: scroll.contentView.heightAnchor),
            rows.topAnchor.constraint(equalTo: list.topAnchor),
            rows.leadingAnchor.constraint(equalTo: list.leadingAnchor),
            rows.trailingAnchor.constraint(equalTo: list.trailingAnchor),
            rows.bottomAnchor.constraint(lessThanOrEqualTo: list.bottomAnchor),
            // Nothing else gives the rows or the list a height: without these
            // Auto Layout may stretch any row (a row is only "at least 34")
            // over the room of a short list.
            {
                let c = rows.heightAnchor.constraint(equalToConstant: 0)
                c.priority = .init(240)
                return c
            }(),
            {
                let c = list.heightAnchor.constraint(equalToConstant: 0)
                c.priority = .init(240)
                return c
            }(),
            empty.centerXAnchor.constraint(equalTo: scroll.centerXAnchor),
            empty.centerYAnchor.constraint(equalTo: scroll.centerYAnchor),
            empty.widthAnchor.constraint(lessThanOrEqualToConstant: 460),
            empty.widthAnchor.constraint(lessThanOrEqualTo: scroll.widthAnchor, constant: -48),
            quickRule.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            quickRule.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            quickRule.bottomAnchor.constraint(equalTo: quickRow.topAnchor),
            quickRow.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 20),
            quickRow.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -20),
            quickRow.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            quickRow.heightAnchor.constraint(equalToConstant: 40),
        ])
        view = root
    }

    /// What the selection is in what shows: the view's, or the search's.
    var selected: TaskID? {
        guard let page else { return nil }
        return page.search.isEmpty ? page.view.selected : searchSelected
    }

    /// Reads the page again; rebuilds the rows only when they changed.
    func update() {
        guard let page else { return }
        _ = view
        let c = page.view
        heading.stringValue = c.title
        heading.isHidden = heading.stringValue.isEmpty

        let cs = c.consents
        if cs != shownConsents {
            shownConsents = cs
            rebuildConsents(cs)
        }

        failed.stringValue = page.search.isEmpty ? c.failed : ""
        failed.isHidden = failed.stringValue.isEmpty

        let sections = page.sections
        if !page.search.isEmpty, let s = searchSelected, Tasks.findRow(sections, s) == nil {
            searchSelected = nil
        }
        let sel = selected
        let moved = sel != shownSelected
        let badgeKey = (page.search.isEmpty ? "" : "search ") + c.scope.key
        if sections != shownSections || badgeKey != shownBadgeKey {
            shownSections = sections
            shownBadgeKey = badgeKey
            shownSelected = sel
            rebuildRows(sections, selected: sel)
        } else if sel != shownSelected {
            shownSelected = sel
            for (id, r) in rowViews {
                r.selected = id == sel
            }
        }
        if moved, let sel, let r = rowViews[sel] {
            r.scrollToVisible(r.bounds.insetBy(dx: 0, dy: -8))
        }

        if let e = page.empty {
            empty.set(title: e.title, body: e.body)
            empty.isHidden = false
            scroll.isHidden = true
        } else {
            empty.isHidden = true
            scroll.isHidden = false
        }

        let enabled = page.quickAddEnabled
        quickRow.isHidden = !enabled
        quickRule.isHidden = !enabled
        quickField.placeholderString = Tasks.quickAddPlaceholder
        quickField.isEditable = !page.quickAddBusy
        quickBusy.isHidden = !page.quickAddBusy
        if page.quickAddSerial != quickSerial {
            quickSerial = page.quickAddSerial
            quickField.stringValue = ""
        }
    }

    private func rebuildConsents(_ cs: [Tasks.Consent]) {
        for v in consents.arrangedSubviews {
            consents.removeArrangedSubview(v)
            v.removeFromSuperview()
        }
        for c in cs {
            let banner = TaskConsentBanner(c)
            banner.onSignIn = { [weak self] in self?.page?.view.signIn(c.accountId) }
            consents.addArrangedSubview(banner)
            banner.widthAnchor.constraint(equalTo: consents.widthAnchor).isActive = true
        }
        consents.isHidden = cs.isEmpty
    }

    private func rebuildRows(_ sections: [Tasks.Section], selected sel: TaskID?) {
        for v in rows.arrangedSubviews {
            rows.removeArrangedSubview(v)
            v.removeFromSuperview()
        }
        rowViews = [:]
        for s in sections {
            let h = TaskSectionHeading(s.title)
            rows.addArrangedSubview(h)
            h.widthAnchor.constraint(equalTo: rows.widthAnchor, constant: -24).isActive = true
            for r in s.rows {
                let v = TaskRowView(r, badge: page?.listBadge(r) ?? "")
                v.selected = r.id == sel
                v.onSelect = { [weak self] in self?.select(r.id) }
                v.onOpen = { [weak self] in self?.page?.openDetail(r.id) }
                v.onToggle = { [weak self] in _ = self?.page?.toggle(r.id) }
                v.onMenu = { [weak self] event, view in self?.showMenu(r, event: event, in: view) }
                rows.addArrangedSubview(v)
                v.widthAnchor.constraint(equalTo: rows.widthAnchor, constant: -24).isActive = true
                rowViews[r.id] = v
            }
        }
    }

    // MARK: Selection and the row's actions

    /// Selects a row and takes the keyboard into the list.
    func select(_ id: TaskID) {
        guard let page else { return }
        if page.search.isEmpty {
            page.view.select(id)
        } else {
            searchSelected = id
            update()
        }
        takeKeyboard()
    }

    /// The row of `id` on screen (the detail's anchor); nil when it is not
    /// listed.
    func rowView(for id: TaskID) -> NSView? {
        guard isViewLoaded, let v = rowViews[id], v.window != nil, !v.isHiddenOrHasHiddenAncestor else { return nil }
        return v
    }

    /// The list takes the keyboard.
    func takeKeyboard() {
        view.window?.makeFirstResponder(list)
    }

    private func showMenu(_ r: Tasks.Row, event: NSEvent, in v: NSView) {
        guard let page else { return }
        select(r.id)
        let menu = NSMenu()
        menu.autoenablesItems = false
        for it in page.menu(r) {
            if it.section {
                menu.addItem(.separator())
            }
            let m = TaskMenuItem(title: it.label, action: #selector(TaskMenuItem.picked(_:)), keyEquivalent: "")
            m.target = m
            m.isEnabled = it.enabled
            m.state = it.checked ? .on : .off
            let action = it.action
            let id = r.id
            m.run = { [weak page] in page?.run(action, task: id) }
            menu.addItem(m)
        }
        NSMenu.popUpContextMenu(menu, with: event, for: v)
    }

    // MARK: Keys

    /// A key of the list: the page's keys of the view; over the search's
    /// results the same keys act on the result selected here.
    private func key(_ event: NSEvent) -> Bool {
        guard let page else { return false }
        let p = EventDetailViewController.press(event)
        if page.search.isEmpty {
            return page.handleKey(p).taken
        }
        let order = Tasks.rowOrder(page.sections)
        let sel = searchSelected
        guard let a = Tasks.keyFor(p, Tasks.KeyContext(inTasks: true, inCalendar: true, selected: sel != nil)) else {
            return false
        }
        switch a {
        case .selectPrevious, .selectNext:
            if let id = Tasks.moveSelection(order, current: sel, delta: a == .selectNext ? 1 : -1) {
                select(id)
            }
        case .toggle:
            if let sel { page.toggle(sel) }
        case .detail:
            if let sel { page.openDetail(sel) }
        case .edit, .due:
            if let sel, let t = page.taskOf(sel), Tasks.canEdit(t) {
                page.openEditor(Tasks.EditorRequest(taskId: sel, focus: a == .due ? .due : .title))
            }
        case .delete:
            if let sel { page.run(.delete, task: sel) }
        case .showInMail:
            if let sel { page.showInMail(sel) }
        case .new:
            page.view.newTask()
        case .tasksView, .escape:
            return false
        }
        return true
    }

    // MARK: The quick-add row

    /// Return adds the task (an empty field gives the keyboard back to the
    /// list); Escape empties the field and gives the keyboard back.
    func control(_ control: NSControl, textView: NSTextView, doCommandBy selector: Selector) -> Bool {
        guard control === quickField else { return false }
        switch selector {
        case #selector(NSResponder.insertNewline(_:)):
            let text = quickField.stringValue
            if text.trimmingCharacters(in: .whitespaces).isEmpty {
                takeKeyboard()
            } else if let page {
                Task { await page.quickAdd(text) }
            }
            return true
        case #selector(NSResponder.cancelOperation(_:)):
            quickField.stringValue = ""
            takeKeyboard()
            return true
        default:
            return false
        }
    }

    // MARK: Development

    var developmentFrames: [String] {
        guard isViewLoaded else { return [] }
        func r(_ v: NSView) -> String {
            NSStringFromRect(v.convert(v.bounds, to: nil))
        }
        var lines = [
            "  tasks view \(r(view)) heading '\(heading.stringValue)' \(r(heading))",
            "  tasks list \(r(scroll)) hidden \(scroll.isHidden) rows \(rowViews.count) sections \(shownSections?.count ?? 0)",
            "  tasks quick add \(r(quickRow)) hidden \(quickRow.isHidden) placeholder '\(quickField.placeholderString ?? "")'",
            "  tasks consents \(consents.arrangedSubviews.count) failed '\(failed.stringValue)'",
        ]
        if !empty.isHidden {
            lines.append("  tasks empty \(r(empty)) '\(empty.title)'")
        }
        for v in rows.arrangedSubviews.prefix(8) {
            if let h = v as? TaskSectionHeading {
                lines.append("  tasks section '\(h.title)' \(r(h))")
            } else if let row = v as? TaskRowView {
                lines.append("  tasks row \(r(row)) \(row.summary)")
            }
        }
        return lines
    }
}

/// The scrolling list of rows (top-down): it takes the keyboard and hands
/// each key to `onKey` first.
@MainActor
final class TaskListDocumentView: NSView {
    var onKey: ((NSEvent) -> Bool)?

    override var isFlipped: Bool { true }
    override var acceptsFirstResponder: Bool { true }

    override func keyDown(with event: NSEvent) {
        if onKey?(event) == true {
            return
        }
        super.keyDown(with: event)
    }

    override func mouseDown(with event: NSEvent) {
        window?.makeFirstResponder(self)
    }
}

/// A section's heading of the list ("Overdue", "Today", "Done Today").
@MainActor
final class TaskSectionHeading: NSView {
    let title: String

    init(_ title: String) {
        self.title = title
        super.init(frame: .zero)
        let label = calendarLabel(Typo.sidebarHeading, color: .secondaryLabelColor)
        label.stringValue = title
        label.translatesAutoresizingMaskIntoConstraints = false
        addSubview(label)
        NSLayoutConstraint.activate([
            heightAnchor.constraint(equalToConstant: 32),
            label.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 8),
            label.trailingAnchor.constraint(lessThanOrEqualTo: trailingAnchor),
            label.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -4),
        ])
        setAccessibilityElement(true)
        setAccessibilityRole(.staticText)
        setAccessibilityLabel(title)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }
}

/// A task's row (Omarchy TaskRowItem): the check box, "!" for a high
/// importance, the title (struck through once closed), the chips, the
/// subtasks, the list's name as a badge where the view mixes lists
/// (`Tasks.listBadge`), the list's colour (its name as the tooltip) and
/// the due text (red when overdue).
@MainActor
final class TaskRowView: NSView {
    /// The widest a list's badge gets; a longer name ends in "…".
    static let badgeMaxWidth: CGFloat = 160

    var onSelect: (() -> Void)?
    var onOpen: (() -> Void)?
    var onToggle: (() -> Void)?
    var onMenu: ((NSEvent, NSView) -> Void)?
    var selected = false {
        didSet {
            if selected != oldValue { needsDisplay = true }
            setAccessibilitySelected(selected)
        }
    }

    let check = NSButton(checkboxWithTitle: "", target: nil, action: nil)
    private let row: Tasks.Row

    init(_ r: Tasks.Row, badge: String) {
        row = r
        super.init(frame: .zero)
        check.allowsMixedState = true
        check.state = r.cancelled ? .mixed : r.checked ? .on : .off
        check.isEnabled = r.canToggle
        check.target = self
        check.action = #selector(toggled)
        check.setAccessibilityLabel(r.title)
        check.toolTip = r.toggleNote.isEmpty ? nil : r.toggleNote
        check.setContentCompressionResistancePriority(.required, for: .horizontal)

        var views: [NSView] = [check]
        if r.important {
            let bang = calendarLabel(.systemFont(ofSize: NSFont.systemFontSize, weight: .bold), color: .systemRed)
            bang.stringValue = "!"
            views.append(bang)
        }
        let title = calendarLabel(.systemFont(ofSize: NSFont.systemFontSize))
        if r.checked || r.cancelled {
            title.attributedStringValue = NSAttributedString(string: r.title, attributes: [
                .font: NSFont.systemFont(ofSize: NSFont.systemFontSize),
                .foregroundColor: NSColor.secondaryLabelColor,
                .strikethroughStyle: NSUnderlineStyle.single.rawValue,
            ])
        } else {
            title.stringValue = r.title
        }
        title.setContentCompressionResistancePriority(.init(240), for: .horizontal)
        title.setContentHuggingPriority(.init(1), for: .horizontal)
        views.append(title)
        for chip in r.chips {
            let pill = PillLabel()
            pill.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
            pill.textColor = .secondaryLabelColor
            pill.stringValue = chip.text
            pill.setContentCompressionResistancePriority(.init(230), for: .horizontal)
            views.append(pill)
        }
        if !r.subtasks.isEmpty {
            let sub = calendarLabel(.systemFont(ofSize: NSFont.smallSystemFontSize), color: .secondaryLabelColor)
            sub.stringValue = r.subtasks
            views.append(sub)
        }
        if !badge.isEmpty {
            let pill = PillLabel()
            pill.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
            pill.textColor = .secondaryLabelColor
            pill.lineBreakMode = .byTruncatingTail
            pill.stringValue = badge
            pill.toolTip = badge
            pill.setContentCompressionResistancePriority(.init(220), for: .horizontal)
            pill.widthAnchor.constraint(lessThanOrEqualToConstant: Self.badgeMaxWidth).isActive = true
            views.append(pill)
        }
        if !r.color.isEmpty {
            let dot = TaskDotView(color: CalendarColor.color(r.color))
            dot.toolTip = r.listName
            views.append(dot)
        }
        if !r.due.isEmpty {
            let due = calendarLabel(.systemFont(ofSize: NSFont.smallSystemFontSize + 1),
                                    color: r.overdue ? .systemRed : .secondaryLabelColor)
            due.stringValue = r.due
            due.setContentCompressionResistancePriority(.init(260), for: .horizontal)
            views.append(due)
        }
        let line = NSStackView(views: views)
        line.orientation = .horizontal
        line.alignment = .centerY
        line.spacing = 10
        line.translatesAutoresizingMaskIntoConstraints = false
        addSubview(line)
        NSLayoutConstraint.activate([
            heightAnchor.constraint(greaterThanOrEqualToConstant: 34),
            line.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 8),
            line.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -10),
            line.centerYAnchor.constraint(equalTo: centerYAnchor),
            line.topAnchor.constraint(greaterThanOrEqualTo: topAnchor, constant: 5),
        ])
        line.setClippingResistancePriority(.init(230), for: .horizontal)
        setAccessibilityElement(true)
        setAccessibilityRole(.row)
        setAccessibilityLabel(r.due.isEmpty ? r.title : Cal.Text.dot(r.title, r.due))
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    /// The row for the development hook.
    var summary: String {
        "'\(row.title)' due '\(row.due)' checked \(row.checked) chips \(row.chips.count) selected \(selected)"
    }

    override func draw(_ dirtyRect: NSRect) {
        guard selected else { return }
        let focused = window?.firstResponder is TaskListDocumentView && window?.isKeyWindow == true
        (focused ? NSColor.selectedContentBackgroundColor.withAlphaComponent(0.25) : Tint.fg(alpha: 0.08)).setFill()
        NSBezierPath(roundedRect: bounds, xRadius: 6, yRadius: 6).fill()
    }

    @objc private func toggled() {
        // The check shows what the source says once it answered.
        check.state = row.cancelled ? .mixed : row.checked ? .on : .off
        onToggle?()
    }

    override func mouseDown(with event: NSEvent) {
        if event.modifierFlags.contains(.control) {
            rightMouseDown(with: event)
            return
        }
        onSelect?()
        if event.clickCount == 2 {
            onOpen?()
        }
    }

    override func rightMouseDown(with event: NSEvent) {
        onMenu?(event, self)
    }

    override func accessibilityPerformPress() -> Bool {
        onOpen?()
        return true
    }
}

/// The banner of a Microsoft account whose tasks need a permission: the
/// sentence, the advice where the sign-in is not the daemon's, Allow
/// Tasks… where it is.
@MainActor
final class TaskConsentBanner: NSView {
    var onSignIn: (() -> Void)?

    init(_ c: Tasks.Consent) {
        super.init(frame: .zero)
        wantsLayer = true
        layer?.backgroundColor = Tint.fg(alpha: 0.05).cgColor
        let text = NSTextField(wrappingLabelWithString: "")
        text.stringValue = c.text
        text.isSelectable = false
        let advice = NSTextField(wrappingLabelWithString: "")
        advice.stringValue = c.advice
        advice.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
        advice.textColor = .secondaryLabelColor
        advice.isSelectable = false
        advice.isHidden = c.advice.isEmpty
        let col = NSStackView(views: [text, advice])
        col.orientation = .vertical
        col.alignment = .leading
        col.spacing = 2
        col.detachesHiddenViews = true
        col.setHuggingPriority(.init(1), for: .horizontal)
        var views: [NSView] = [col]
        if c.signIn, !c.button.isEmpty {
            let b = NSButton(title: c.button, target: self, action: #selector(signIn))
            b.bezelStyle = .push
            b.setContentCompressionResistancePriority(.required, for: .horizontal)
            views.append(b)
        }
        let row = NSStackView(views: views)
        row.orientation = .horizontal
        row.alignment = .centerY
        row.spacing = 12
        row.translatesAutoresizingMaskIntoConstraints = false
        addSubview(row)
        NSLayoutConstraint.activate([
            row.topAnchor.constraint(equalTo: topAnchor, constant: 8),
            row.bottomAnchor.constraint(equalTo: bottomAnchor, constant: -8),
            row.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 20),
            row.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -20),
        ])
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    @objc private func signIn() {
        onSignIn?()
    }
}

/// Why there is no row: the heading and the sentence under it.
@MainActor
final class TasksEmptyView: NSView {
    private let titleLabel = NSTextField(wrappingLabelWithString: "")
    private let body = NSTextField(wrappingLabelWithString: "")
    var title: String { titleLabel.stringValue }

    override init(frame: NSRect) {
        super.init(frame: frame)
        titleLabel.font = Typo.title1
        titleLabel.alignment = .center
        titleLabel.isSelectable = false
        body.font = .systemFont(ofSize: Typo.bodySize)
        body.textColor = .secondaryLabelColor
        body.alignment = .center
        body.isSelectable = false
        let col = NSStackView(views: [titleLabel, body])
        col.orientation = .vertical
        col.alignment = .centerX
        col.spacing = 10
        col.detachesHiddenViews = true
        col.translatesAutoresizingMaskIntoConstraints = false
        addSubview(col)
        NSLayoutConstraint.activate([
            col.topAnchor.constraint(equalTo: topAnchor),
            col.bottomAnchor.constraint(equalTo: bottomAnchor),
            col.leadingAnchor.constraint(equalTo: leadingAnchor),
            col.trailingAnchor.constraint(equalTo: trailingAnchor),
        ])
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    func set(title: String, body text: String) {
        titleLabel.stringValue = title
        body.stringValue = text
        body.isHidden = text.isEmpty
    }
}

/// A menu item that runs a closure (the row's context menu).
@MainActor
final class TaskMenuItem: NSMenuItem {
    var run: (() -> Void)?

    @objc func picked(_ sender: Any?) {
        run?()
    }
}
