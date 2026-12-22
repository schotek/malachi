// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The toolbar of the Calendar's Tasks view (docs/plans/tasks.md §17,
/// "Druhé kolo": in Tasks the bar shows no Today, ‹ › or view switcher).
/// The sidebar's section has the mode switch with its Tasks segment
/// selected; after the separator the sidebar toggle, then the window's
/// title "Tasks" with the subtitle (`TasksPageController.headerSubtitle`,
/// set by the window), room, the search field "Search Tasks"
/// (`TasksPageController.setSearch`, Escape ends it), Contacts, + (New
/// Task) and ✦ (the assistant panel, while it can be shown).
///
/// The calendar's toolbar is the user's to arrange
/// (docs/plans/toolbar-customization.md); this one is fixed for now.
@MainActor
final class TasksToolbar: NSObject, NSToolbarDelegate, NSSearchFieldDelegate {
    static let identifier = NSToolbar.Identifier("tasks")

    enum ID {
        static let search = NSToolbarItem.Identifier("tasksSearch")
        static let newTask = NSToolbarItem.Identifier("tasksNewTask")
        static let assistant = NSToolbarItem.Identifier("tasksAssistant")
    }

    static let items: [NSToolbarItem.Identifier] = [
        MainToolbar.ID.mode, .flexibleSpace, .sidebarTrackingSeparator, .toggleSidebar,
        .flexibleSpace, ID.search, MainToolbar.ID.contacts, ID.newTask, ID.assistant,
    ]

    private weak var page: TasksPageController?
    private(set) lazy var toolbar: NSToolbar = {
        let tb = NSToolbar(identifier: Self.identifier)
        tb.delegate = self
        tb.displayMode = .iconOnly
        tb.allowsUserCustomization = false
        tb.autosavesConfiguration = false
        return tb
    }()
    private var made: [NSToolbarItem.Identifier: NSToolbarItem] = [:]
    private var showsAssistant: Bool
    /// ✦ was clicked.
    var onAssistant: (@MainActor () -> Void)?

    init(page: TasksPageController, showsAssistant: Bool) {
        self.page = page
        self.showsAssistant = showsAssistant
        super.init()
    }

    /// The mode switch, once made (the window keeps its selection).
    var modeItem: ModeSwitchItem? {
        made[MainToolbar.ID.mode] as? ModeSwitchItem
    }

    /// The items made so far (the development hook).
    var madeItems: [NSToolbarItem.Identifier: NSToolbarItem] { made }

    /// The search field's text follows the page (a search ended elsewhere).
    func update() {
        guard let page else { return }
        if let field = (made[ID.search] as? NSSearchToolbarItem)?.searchField, field.currentEditor() == nil,
           field.stringValue != page.search
        {
            field.stringValue = page.search
        }
    }

    /// ✦ in or out (at the end).
    func setAssistant(visible: Bool) {
        showsAssistant = visible
        let current = toolbar.items.firstIndex { $0.itemIdentifier == ID.assistant }
        if visible, current == nil {
            toolbar.insertItem(withItemIdentifier: ID.assistant, at: toolbar.items.count)
        } else if !visible, let current {
            toolbar.removeItem(at: current)
        }
    }

    /// ⌘F in the Tasks view.
    func focusSearch() {
        (made[ID.search] as? NSSearchToolbarItem)?.beginSearchInteraction()
    }

    // MARK: NSToolbarDelegate

    func toolbarDefaultItemIdentifiers(_ toolbar: NSToolbar) -> [NSToolbarItem.Identifier] {
        showsAssistant ? Self.items : Self.items.filter { $0 != ID.assistant }
    }

    func toolbarAllowedItemIdentifiers(_ toolbar: NSToolbar) -> [NSToolbarItem.Identifier] {
        Self.items
    }

    func toolbar(
        _ toolbar: NSToolbar, itemForItemIdentifier id: NSToolbarItem.Identifier, willBeInsertedIntoToolbar flag: Bool
    ) -> NSToolbarItem? {
        if let item = made[id] {
            return item
        }
        let item = make(id)
        if let item {
            made[id] = item
            if id == ID.search {
                update()
            }
        }
        return item
    }

    private func make(_ id: NSToolbarItem.Identifier) -> NSToolbarItem? {
        switch id {
        case MainToolbar.ID.mode:
            let it = ModeSwitch.item(id, selected: .calendar, index: ModeSwitch.tasksIndex)
            it.visibilityPriority = .user
            return it
        case ID.search:
            let it = NSSearchToolbarItem(itemIdentifier: id)
            it.label = Tasks.searchTasks
            it.paletteLabel = Tasks.searchTasks
            it.searchField.placeholderString = Tasks.searchTasks
            it.searchField.sendsSearchStringImmediately = true
            it.searchField.sendsWholeSearchString = false
            it.searchField.delegate = self
            it.searchField.target = self
            it.searchField.action = #selector(searchChanged(_:))
            it.preferredWidthForSearchField = CalendarToolbar.searchWidth.upperBound
            it.searchField.widthAnchor.constraint(greaterThanOrEqualToConstant: CalendarToolbar.searchWidth.lowerBound)
                .isActive = true
            it.visibilityPriority = CalendarToolbar.searchPriority
            return it
        case MainToolbar.ID.contacts:
            return MainToolbar.contactsItem(id)
        case ID.newTask:
            let it = NSToolbarItem(itemIdentifier: id)
            it.image = Icon.symbol("plus", size: .toolbar, description: Tasks.newTask)
            it.label = Tasks.newTask
            it.paletteLabel = Tasks.newTask
            it.toolTip = Tasks.newTask + " (⌃⌘N)"
            it.isBordered = true
            it.target = self
            it.action = #selector(newTaskClicked(_:))
            it.visibilityPriority = .high
            return it
        case ID.assistant:
            let label = Assistant.texts().assistant
            let it = NSToolbarItem(itemIdentifier: id)
            it.image = Icon.symbol("sparkles", size: .toolbar, description: label)
            it.label = label
            it.paletteLabel = label
            it.toolTip = label
            it.isBordered = true
            it.target = self
            it.action = #selector(assistantClicked(_:))
            it.visibilityPriority = .low
            return it
        default:
            return nil
        }
    }

    // MARK: Actions

    @objc private func newTaskClicked(_ sender: Any?) {
        page?.view.newTask()
    }

    @objc private func searchChanged(_ sender: NSSearchField) {
        page?.setSearch(sender.stringValue)
    }

    @objc private func assistantClicked(_ sender: Any?) {
        onAssistant?()
    }

    /// Escape in the field ends the search.
    func control(_ control: NSControl, textView: NSTextView, doCommandBy selector: Selector) -> Bool {
        guard selector == #selector(NSResponder.cancelOperation(_:)) else { return false }
        (control as? NSSearchField)?.stringValue = ""
        page?.clearSearch()
        return true
    }
}
