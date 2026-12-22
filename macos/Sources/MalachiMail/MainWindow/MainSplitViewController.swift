// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The three panes of the main window (window.blp `outer_split` and
/// `inner_split`, flattened into one vertical split): the folder sidebar,
/// the message list and the message, and after them the assistant panel
/// as the inspector (ui/internal/assistant, the In App target; no
/// Blueprint yet). Each pane is a container whose content the sidebar,
/// list, reader and assistant parts replace.
///
/// The GTK breakpoints (900 and 600 sp) become collapses here: below 900 pt
/// the sidebar folds away, below 600 the list too; widening brings back
/// only what folded automatically, never what the user hid. The assistant
/// panel starts folded and exists only while the application allows it
/// (`assistantAllowed`: the Assistant shown and In App chosen); the user
/// opens it with the toolbar's inspector button or View ▸ Show Assistant,
/// a message action of the Assistant menu opens it too. It has a width
/// class of its own and folds first: once the window narrows so that the
/// three panes beside it would have less than the sidebar's breakpoint, it
/// folds, and it comes back when the window is wide enough again. The
/// panes' breakpoints are measured on the width the open panel leaves
/// them, so opening it in a narrow window folds the sidebar (and the
/// list) instead.
///
/// The open panel folds the sidebar (`Assistant.PanelSidebar`): the list
/// moves to the window's edge at the width it had, and the message and the
/// panel share the rest, half each, until the user drags the panel's
/// divider (that width is kept apart from the panel's own). Closing the
/// panel brings the sidebar back, unless it was folded before the panel
/// opened; a sidebar the user toggles under the open panel is theirs, and
/// the panel goes back to its own width.
@MainActor
final class MainSplitViewController: NSSplitViewController {
    enum Pane: Hashable, CaseIterable {
        case sidebar, list, message, assistant
    }

    static let sidebarBreakpoint: CGFloat = 900
    static let listBreakpoint: CGFloat = 600
    static let listMinimum: CGFloat = 280
    /// Where the pane widths the user set are kept. NSSplitView's own
    /// autosave is not used: it restores before the window has its
    /// frame back and, with the holding priorities, ends up recording the
    /// panes at their minimums; the widths here are written only from a
    /// visible window with nothing collapsed, and restored after the frame.
    static let sidebarWidthKey = "main-sidebar-width"
    static let listWidthKey = "main-list-width"
    /// The assistant panel's width, written after the user resized it.
    static let assistantWidthKey = "main-assistant-width"
    static let heldAssistantWidthKey = "main-assistant-held-width"
    /// What the panel that folded the sidebar leaves the message.
    static let heldMessageMinimum: CGFloat = 300
    static let assistantMinimum: CGFloat = 260
    static let assistantMaximum: CGFloat = 480
    /// Narrow enough for the default window (1200 pt) to keep all four.
    static let assistantDefault: CGFloat = 280

    let sidebarContainer = PaneContainerViewController(pane: .sidebar)
    let listContainer = PaneContainerViewController(pane: .list)
    let messageContainer = PaneContainerViewController(pane: .message)
    let assistantContainer = PaneContainerViewController(pane: .assistant)

    private(set) var sidebarItem: NSSplitViewItem!
    private(set) var listItem: NSSplitViewItem!
    private(set) var messageItem: NSSplitViewItem!
    private(set) var assistantItem: NSSplitViewItem!

    /// Whether the assistant panel may be shown (`AssistantController
    /// .panelShown`); while it may not, it is folded and its toggle does
    /// nothing.
    var assistantAllowed = false {
        didSet {
            guard assistantAllowed != oldValue, isViewLoaded else { return }
            if !assistantAllowed {
                autoCollapsed.remove(.assistant)
                setAssistantCollapsed(true, animated: view.window?.isVisible == true)
            }
        }
    }

    /// The assistant panel's width: the last one the user gave it, else
    /// the default, within the minimum and maximum.
    private var assistantWidth: CGFloat = MainSplitViewController.savedAssistantWidth()
    /// The assistant panel's width class: whether the window leaves the
    /// three panes their sidebar breakpoint beside it; nil before the
    /// first layout. Acted on only when the window's width changes.
    private var assistantFits: Bool?
    private var lastFullWidth: CGFloat = 0
    /// The panel folds or unfolds with an animation: its frames are not
    /// the user's width meanwhile.
    private var assistantAnimating = false
    /// Whether the open panel keeps the sidebar folded, and the width the
    /// user dragged such a panel to (0: half of what the list leaves).
    private var panelSidebar = Assistant.PanelSidebar()
    private var heldAssistantWidth = CGFloat(UserDefaults.standard.double(forKey: MainSplitViewController.heldAssistantWidthKey))
    /// This controller moves the panel's divider: not a drag of the user's.
    private var applyingAssistantWidth = false

    /// Panes collapsed by a breakpoint, to be brought back by widening.
    private var autoCollapsed: Set<Pane> = []
    /// 0 wide, 1 below the sidebar breakpoint, 2 below the list one, of
    /// the width the assistant panel leaves the three panes.
    private var widthClass = -1
    private var appliedDefaultLayout = false

    /// The GTK width fractions (window.blp `sidebar-width-fraction` 0.2 of
    /// the window; 0.38 of the rest for the list), within the min/max.
    static let sidebarFraction: CGFloat = 0.2
    static let listFraction: CGFloat = 0.38
    init() {
        super.init(nibName: nil, bundle: nil)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        splitView.isVertical = true
        splitView.dividerStyle = .thin

        let sidebar = NSSplitViewItem(sidebarWithViewController: sidebarContainer)
        sidebar.minimumThickness = ModeSwitch.sidebarMinimum
        sidebar.maximumThickness = 320
        sidebar.preferredThicknessFraction = 0.2
        sidebar.holdingPriority = NSLayoutConstraint.Priority(260)
        sidebar.canCollapse = true
        // A collapse gives its width to the siblings, never to the window:
        // the default behaviour shrinks the window like Finder's sidebar
        // toggle does, which the breakpoints below would cascade (800 →
        // 600 → 360). GTK never resizes the window either.
        sidebar.collapseBehavior = .preferResizingSiblingsWithFixedSplitView
        sidebar.allowsFullHeightLayout = true
        sidebar.titlebarSeparatorStyle = .none
        sidebarItem = sidebar

        let list = NSSplitViewItem(contentListWithViewController: listContainer)
        list.minimumThickness = Self.listMinimum
        list.maximumThickness = 460
        list.preferredThicknessFraction = 0.304
        list.holdingPriority = NSLayoutConstraint.Priority(255)
        list.canCollapse = true
        list.collapseBehavior = .preferResizingSiblingsWithFixedSplitView
        listItem = list

        let message = NSSplitViewItem(viewController: messageContainer)
        message.minimumThickness = 300
        message.holdingPriority = NSLayoutConstraint.Priority(250)
        message.canCollapse = false
        messageItem = message

        // The assistant panel (ui/internal/assistant): the inspector, folded
        // until the user opens it; it gives its width to the siblings like
        // the sidebar, and folds by the breakpoint below, not by AppKit's
        // own collapse on a window resize.
        // A folded pane keeps its frame: the panel's own width, not none,
        // while it has never been open.
        assistantContainer.view.setFrameSize(NSSize(width: assistantWidth, height: Self.assistantMinimum))
        let assistant = NSSplitViewItem(inspectorWithViewController: assistantContainer)
        assistant.minimumThickness = Self.assistantMinimum
        assistant.maximumThickness = Self.assistantMaximum
        assistant.holdingPriority = NSLayoutConstraint.Priority(258)
        assistant.canCollapse = true
        assistant.canCollapseFromWindowResize = false
        assistant.collapseBehavior = .preferResizingSiblingsWithFixedSplitView
        assistant.isCollapsed = true
        assistantItem = assistant

        addSplitViewItem(sidebar)
        addSplitViewItem(list)
        addSplitViewItem(message)
        addSplitViewItem(assistant)

        // A selector observer unregisters itself when the controller goes.
        NotificationCenter.default.addObserver(
            self, selector: #selector(splitViewDidResize(_:)),
            name: NSSplitView.didResizeSubviewsNotification, object: splitView)
    }

    override func viewDidLayout() {
        super.viewDidLayout()
        applyBreakpoints(view.bounds.width)
        noteCollapseState()
    }

    /// The panes are about to come back into the window, into a slot of
    /// `size` (the window may have been resized while the board showed):
    /// the split view takes that size while it is still out of the window,
    /// and the breakpoints fold and unfold the panes for it without
    /// animation, so that the panes come back laid out for the window's
    /// width and none is unfolded and remembered at a width from the
    /// board's time. Folding comes before the new width when it narrows,
    /// unfolding after it when it widens, so that the open panes' minimums
    /// always fit.
    func prepare(for size: NSSize) {
        guard isViewLoaded, size.width > 0, size.height > 0 else { return }
        let widening = size.width > view.frame.width
        if !widening {
            applyBreakpoints(size.width)
        }
        view.translatesAutoresizingMaskIntoConstraints = true
        view.setFrameSize(size)
        view.layoutSubtreeIfNeeded()
        if widening {
            applyBreakpoints(size.width)
            view.layoutSubtreeIfNeeded()
        }
        noteCollapseState()
    }

    /// The first time the window shows, the panes get the widths of the
    /// last session, or the GTK proportions when there are none:
    /// `preferredThicknessFraction` is not honoured once the toolbar's
    /// tracking separators have had their say, and the list would sit at
    /// its maximum. This runs after the window frame was restored, so the
    /// widths apply to the real width.
    override func viewDidAppear() {
        super.viewDidAppear()
        guard !appliedDefaultLayout else { return }
        let width = splitView.bounds.width
        guard width > 0 else { return }
        appliedDefaultLayout = true
        let defaults = UserDefaults.standard
        let savedSidebar = defaults.object(forKey: Self.sidebarWidthKey) as? Double
        let savedList = defaults.object(forKey: Self.listWidthKey) as? Double
        // Positioning a divider expands a collapsed pane, so a pane the
        // breakpoints folded (a narrow restored window) is left alone.
        var sidebar: CGFloat = 0
        if !sidebarItem.isCollapsed {
            let wanted = savedSidebar.map { CGFloat($0) } ?? width * Self.sidebarFraction
            sidebar = min(max(wanted, sidebarItem.minimumThickness), sidebarItem.maximumThickness)
            splitView.setPosition(sidebar, ofDividerAt: 0)
            sidebar += splitView.dividerThickness
        }
        if !listItem.isCollapsed {
            let wanted = savedList.map { CGFloat($0) } ?? (width - sidebar) * Self.listFraction
            let list = min(max(wanted, listItem.minimumThickness), listItem.maximumThickness)
            splitView.setPosition(sidebar + list, ofDividerAt: 1)
        }
    }

    /// Records the sidebar and list widths after a divider drag (or any
    /// other resize) of a visible, uncollapsed layout; a squeeze by a
    /// narrow window is recorded too, like the panes themselves keep it.
    @objc private func splitViewDidResize(_ note: Foundation.Notification) {
        rememberPaneWidths()
        if panelSidebar.holds {
            followHeldAssistant(dragged: note.userInfo?["NSSplitViewDividerIndex"] != nil)
        } else {
            rememberAssistantWidth()
        }
    }

    /// The panel that folded the sidebar was resized: by a drag of a
    /// divider its width is the user's and kept; otherwise (the window's
    /// width changed) it gets its width for the new room.
    private func followHeldAssistant(dragged: Bool) {
        guard appliedDefaultLayout, view.window?.isVisible == true, !assistantItem.isCollapsed,
              !assistantAnimating, !applyingAssistantWidth else { return }
        let w = assistantContainer.view.frame.width
        guard abs(w - assistantShownWidth) > 0.5 else { return }
        if dragged {
            heldAssistantWidth = w
            UserDefaults.standard.set(Double(w), forKey: Self.heldAssistantWidthKey)
            return
        }
        // After this layout pass: moving a divider lays out again.
        DispatchQueue.main.async { [weak self] in
            guard let self, self.panelSidebar.holds, !self.assistantItem.isCollapsed, !self.assistantAnimating else { return }
            self.applyAssistantWidth(self.assistantShownWidth)
        }
    }

    private func rememberPaneWidths() {
        guard appliedDefaultLayout, view.window?.isVisible == true, widthClass == 0,
              !sidebarItem.isCollapsed, !listItem.isCollapsed else { return }
        let defaults = UserDefaults.standard
        defaults.set(Double(sidebarContainer.view.frame.width), forKey: Self.sidebarWidthKey)
        defaults.set(Double(listContainer.view.frame.width), forKey: Self.listWidthKey)
    }

    private static func savedAssistantWidth() -> CGFloat {
        let saved = (UserDefaults.standard.object(forKey: assistantWidthKey) as? Double).map { CGFloat($0) }
        return min(max(saved ?? assistantDefault, assistantMinimum), assistantMaximum)
    }

    /// Records the assistant panel's width after the user dragged its
    /// divider (not while it folds or unfolds).
    private func rememberAssistantWidth() {
        guard appliedDefaultLayout, view.window?.isVisible == true, !assistantItem.isCollapsed,
              !assistantAnimating else { return }
        let w = assistantContainer.view.frame.width
        guard w >= Self.assistantMinimum - 0.5, w <= Self.assistantMaximum + 0.5, abs(w - assistantWidth) > 0.5 else {
            return
        }
        assistantWidth = w
        UserDefaults.standard.set(Double(w), forKey: Self.assistantWidthKey)
        // A new width moves the panel's breakpoint; a drag is no reason to
        // fold it, only the window's next resize is.
        let full = view.bounds.width
        if full > 0 {
            assistantFits = full - assistantThickness >= Self.sidebarBreakpoint
        }
    }

    // MARK: Collapsing

    var isSidebarCollapsed: Bool { sidebarItem.isCollapsed }
    var isListCollapsed: Bool { listItem.isCollapsed }
    var isAssistantCollapsed: Bool { assistantItem.isCollapsed }

    /// The panel at its own width and the divider before it: what the
    /// breakpoints count with, whether or not the panel has folded the
    /// sidebar and has another width (the three panes are measured as if
    /// the sidebar still stood beside them).
    private var assistantThickness: CGFloat {
        assistantWidth + splitView.dividerThickness
    }

    /// The open panel's width: its own, or while it keeps the sidebar
    /// folded half of what the list leaves the message and the panel (the
    /// window less the list and the two dividers), or the width it was
    /// dragged to.
    private var assistantShownWidth: CGFloat {
        let room = view.bounds.width - listContainer.view.frame.width - 2 * splitView.dividerThickness
        return panelSidebar.width(own: assistantWidth, room: room, dragged: heldAssistantWidth,
                                  minimum: Self.assistantMinimum, messageMinimum: Self.heldMessageMinimum)
    }

    /// The panel that folded the sidebar has no maximum of its own: the
    /// message's minimum is its bound.
    private func applyAssistantLimits() {
        assistantItem.maximumThickness = panelSidebar.holds ? NSSplitViewItem.unspecifiedDimension : Self.assistantMaximum
    }

    /// Called when the list pane folds or unfolds, from a breakpoint, the
    /// View menu or a divider drag. A collapsed pane keeps its frame while
    /// hidden, so the toolbar separator tracking its divider would stay
    /// where the pane was and keep that width reserved in the toolbar (the
    /// window could not get narrower than the list's minimum plus the
    /// message section); the window takes the separator out meanwhile.
    var onListCollapseChanged: (@MainActor (Bool) -> Void)?
    private var lastListCollapsed: Bool?

    private func noteCollapseState() {
        let collapsed = listItem.isCollapsed
        guard collapsed != lastListCollapsed else { return }
        lastListCollapsed = collapsed
        // Unlike a sidebar item, a collapsed content-list item keeps its
        // minimum thickness in the window's minimum width; it is lifted
        // while the pane is away so the window can go down to its own
        // minimum (the GTK 360).
        listItem.minimumThickness = collapsed ? 0 : Self.listMinimum
        onListCollapseChanged?(collapsed)
    }

    /// The native toggle (⌃⌘S, the toolbar's sidebar item). A pane the user
    /// toggles is theirs from then on: a breakpoint no longer restores it.
    override func toggleSidebar(_ sender: Any?) {
        guard panelSidebar.holds else {
            super.toggleSidebar(sender)
            autoCollapsed.remove(.sidebar)
            return
        }
        // Under the open assistant panel: the sidebar comes back as the
        // user's own, and the panel gives its room back.
        panelSidebar.toggled()
        autoCollapsed.remove(.sidebar)
        applyAssistantLimits()
        let width = assistantWidth
        // The panel's frames on the way are not a width the user gave it.
        assistantAnimating = true
        NSAnimationContext.runAnimationGroup({ _ in
            super.toggleSidebar(sender)
        }, completionHandler: { [weak self] in
            MainActor.assumeIsolated {
                guard let self else { return }
                self.assistantAnimating = false
                self.applyAssistantWidth(width)
            }
        })
    }

    /// View ▸ Show/Hide Message List (⌥⌘L).
    @objc func toggleMessageList(_ sender: Any?) {
        NSAnimationContext.runAnimationGroup { ctx in
            ctx.allowsImplicitAnimation = true
            listItem.animator().isCollapsed.toggle()
        }
        autoCollapsed.remove(.list)
        noteCollapseState()
    }

    /// The toolbar's inspector button and View ▸ Show/Hide Assistant: the
    /// assistant panel, while it is allowed. The user's choice from then on:
    /// the breakpoint no longer brings it back.
    override func toggleInspector(_ sender: Any?) {
        guard assistantAllowed else { return }
        autoCollapsed.remove(.assistant)
        setAssistantCollapsed(!assistantItem.isCollapsed, animated: view.window?.isVisible == true)
    }

    /// Opens the assistant panel (a message action of the Assistant menu
    /// with In App chosen); nothing while it is not allowed.
    func revealAssistant() {
        guard assistantAllowed, assistantItem.isCollapsed else { return }
        autoCollapsed.remove(.assistant)
        setAssistantCollapsed(false, animated: view.window?.isVisible == true)
    }

    /// Folds or unfolds the assistant panel. Unfolding gives it its width
    /// (AppKit restores the width it had when it folded, which for a panel
    /// that has never been open is not the one it should have) and folds
    /// the sidebar, whose room the panel takes; folding it brings back the
    /// sidebar it folded.
    private func setAssistantCollapsed(_ collapsed: Bool, animated: Bool) {
        guard assistantItem.isCollapsed != collapsed else { return }
        var foldSidebar = false
        var restoreSidebar = false
        if collapsed {
            restoreSidebar = panelSidebar.closed()
        } else {
            foldSidebar = panelSidebar.opened(sidebarShown: !sidebarItem.isCollapsed)
        }
        let width = assistantShownWidth
        if !collapsed {
            applyAssistantLimits()
            let frame = assistantContainer.view.frame
            assistantContainer.view.setFrameSize(NSSize(width: width, height: frame.height))
        }
        guard animated else {
            if foldSidebar {
                sidebarItem.isCollapsed = true
            }
            assistantItem.isCollapsed = collapsed
            if collapsed {
                applyAssistantLimits()
                if restoreSidebar {
                    bringSidebarBack(animated: false)
                }
            } else {
                applyAssistantWidth(width)
            }
            return
        }
        assistantAnimating = true
        NSAnimationContext.runAnimationGroup({ ctx in
            ctx.allowsImplicitAnimation = true
            if foldSidebar {
                sidebarItem.animator().isCollapsed = true
            }
            assistantItem.animator().isCollapsed = collapsed
            if restoreSidebar {
                bringSidebarBack(animated: true)
            }
        }, completionHandler: { [weak self] in
            MainActor.assumeIsolated {
                guard let self else { return }
                self.assistantAnimating = false
                if collapsed, self.assistantItem.isCollapsed {
                    self.applyAssistantLimits()
                } else if !collapsed, !self.assistantItem.isCollapsed {
                    self.applyAssistantWidth(self.assistantShownWidth)
                }
            }
        })
    }

    /// The sidebar the closed panel had folded comes back where the window
    /// is wide enough for it; in a narrower one it is the breakpoint's from
    /// here on, and comes back with the width.
    private func bringSidebarBack(animated: Bool) {
        guard sidebarItem.isCollapsed else { return }
        if view.bounds.width >= Self.sidebarBreakpoint {
            if animated {
                sidebarItem.animator().isCollapsed = false
            } else {
                sidebarItem.isCollapsed = false
            }
        } else {
            autoCollapsed.insert(.sidebar)
        }
    }

    /// Moves the panel's divider so that the open panel is `width` wide.
    private func applyAssistantWidth(_ width: CGFloat) {
        guard !assistantItem.isCollapsed, let index = splitViewItems.firstIndex(where: { $0 === assistantItem }),
              index > 0 else { return }
        splitView.layoutSubtreeIfNeeded()
        guard abs(assistantContainer.view.frame.width - width) > 0.5 else { return }
        applyingAssistantWidth = true
        splitView.setPosition(splitView.bounds.width - width - splitView.dividerThickness, ofDividerAt: index - 1)
        applyingAssistantWidth = false
    }

    /// The assistant panel's width class (it folds first): when the window
    /// narrows so that the three panes beside the panel would drop below
    /// the sidebar's breakpoint, the open panel folds; when it widens past
    /// that again, a panel that folded this way comes back. A panel the
    /// user opened in a narrower window stays open.
    private func applyAssistantBreakpoint(_ full: CGFloat) {
        let fits = full - assistantThickness >= Self.sidebarBreakpoint
        let previous = assistantFits
        let resized = full != lastFullWidth
        assistantFits = fits
        lastFullWidth = full
        guard let previous, resized, fits != previous else { return }
        let animated = view.window != nil
        if !fits, !assistantItem.isCollapsed {
            autoCollapsed.insert(.assistant)
            setAssistantCollapsed(true, animated: animated)
        } else if fits, autoCollapsed.contains(.assistant) {
            autoCollapsed.remove(.assistant)
            if assistantAllowed {
                setAssistantCollapsed(false, animated: animated)
            }
        }
    }

    private func applyBreakpoints(_ full: CGFloat) {
        guard full > 0, isViewLoaded else { return }
        applyAssistantBreakpoint(full)
        // The panes' classes on the width the open panel leaves them.
        let width = assistantItem.isCollapsed ? full : full - assistantThickness
        let cls: Int
        if width < Self.listBreakpoint {
            cls = 2
        } else if width < Self.sidebarBreakpoint {
            cls = 1
        } else {
            cls = 0
        }
        guard cls != widthClass else { return }
        let previous = widthClass
        widthClass = cls
        // No animation for the first pass or before the view is on screen
        // (a layout at the view's initial size happens before the window
        // shows; an animation started then can leave a pane half-way).
        // Visible, not only in a window: a fold animated before the window
        // is on screen (a start from a narrow saved frame lays out at the
        // default size first) leaves AppKit holding every pane at its
        // width at 999.9 (`NSSplitView.PreferredSize.N`), above the
        // window's own size, so that a resize without dragging (a zoom,
        // the panes back from the board) snaps back to their sum.
        let animated = previous >= 0 && view.window?.isVisible == true
        // Narrowing: fold what the class demands and remember it. The list
        // goes first: every collapse re-solves the layout, and with the
        // sidebar gone but the list still open the minimums (280 + 300)
        // would exceed a window under 581 pt and widen it for good.
        if cls >= 2, !listItem.isCollapsed {
            autoCollapsed.insert(.list)
            setCollapsed(listItem, true, animated: animated)
        }
        if cls >= 1, !sidebarItem.isCollapsed {
            autoCollapsed.insert(.sidebar)
            setCollapsed(sidebarItem, true, animated: animated)
        }
        // Widening: only what folded on its own comes back.
        if cls <= 1, autoCollapsed.contains(.list) {
            autoCollapsed.remove(.list)
            setCollapsed(listItem, false, animated: animated)
        }
        if cls == 0, autoCollapsed.contains(.sidebar) {
            autoCollapsed.remove(.sidebar)
            if assistantItem.isCollapsed {
                setCollapsed(sidebarItem, false, animated: animated)
            } else {
                // Under the open assistant panel the sidebar stays folded,
                // the panel's from here on, and the panel takes its room.
                _ = panelSidebar.opened(sidebarShown: true)
                applyAssistantLimits()
                // After this layout pass: moving a divider lays out again.
                DispatchQueue.main.async { [weak self] in
                    guard let self, self.panelSidebar.holds, !self.assistantItem.isCollapsed else { return }
                    self.applyAssistantWidth(self.assistantShownWidth)
                }
            }
        }
    }

    private func setCollapsed(_ item: NSSplitViewItem, _ collapsed: Bool, animated: Bool) {
        guard item.isCollapsed != collapsed else { return }
        if animated {
            NSAnimationContext.runAnimationGroup { ctx in
                ctx.allowsImplicitAnimation = true
                item.animator().isCollapsed = collapsed
            }
        } else {
            item.isCollapsed = collapsed
        }
        noteCollapseState()
    }
}

extension MainSplitViewController {
    // NSSplitViewController validates toggleSidebar: itself; the titles
    // alternate between Show and Hide here.
    override func validateUserInterfaceItem(_ item: any NSValidatedUserInterfaceItem) -> Bool {
        guard let action = item.action else { return false }
        let menuItem = item as? NSMenuItem
        switch action {
        case Action.toggleSidebar:
            // macOS-only strings
            menuItem?.title = isSidebarCollapsed ? "Show Sidebar" : "Hide Sidebar"
            return super.validateUserInterfaceItem(item)
        case Action.toggleMessageList:
            // macOS-only strings
            menuItem?.title = isListCollapsed ? "Show Message List" : "Hide Message List"
            return true
        case Action.toggleInspector:
            // The assistant panel: the View menu's item and the toolbar's
            // inspector button say what a click does.
            let texts = Assistant.panelTexts()
            let title = isAssistantCollapsed ? texts.show : texts.hide
            menuItem?.title = title
            (item as? NSToolbarItem)?.toolTip = title
            return assistantAllowed
        default:
            return super.validateUserInterfaceItem(item)
        }
    }

    /// The assistant panel's divider cannot be dragged while the panel is
    /// folded: it opens with its toggle only (and not at all while it is
    /// not allowed).
    override func splitView(
        _ splitView: NSSplitView, effectiveRect proposedEffectiveRect: NSRect, forDrawnRect drawnRect: NSRect,
        ofDividerAt dividerIndex: Int
    ) -> NSRect {
        if let index = splitViewItems.firstIndex(where: { $0 === assistantItem }), dividerIndex == index - 1,
           assistantItem.isCollapsed {
            return .zero
        }
        return super.splitView(splitView, effectiveRect: proposedEffectiveRect, forDrawnRect: drawnRect, ofDividerAt: dividerIndex)
    }
}

/// One pane of the split view: hosts whatever view controller the pane's
/// owner installs, and keeps an optional overlay (the toast presenter of
/// the message pane) above it.
@MainActor
final class PaneContainerViewController: NSViewController {
    let pane: MainSplitViewController.Pane
    private(set) var content: NSViewController?
    /// A view kept on top of the content across installs.
    private(set) var overlay: NSView?

    init(pane: MainSplitViewController.Pane) {
        self.pane = pane
        super.init(nibName: nil, bundle: nil)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    override func loadView() {
        let v = NSView()
        v.translatesAutoresizingMaskIntoConstraints = false
        view = v
    }

    /// Replaces the pane's content.
    func install(_ vc: NSViewController) {
        if let old = content {
            old.view.removeFromSuperview()
            old.removeFromParent()
        }
        content = vc
        addChild(vc)
        let sub = vc.view
        sub.translatesAutoresizingMaskIntoConstraints = false
        // The overlay may be elsewhere for now (the toasts over the board
        // page, MainWindowController+Mode); it comes back with `setOverlay`.
        view.addSubview(sub, positioned: .below, relativeTo: overlay?.superview === view ? overlay : nil)
        NSLayoutConstraint.activate([
            sub.topAnchor.constraint(equalTo: view.topAnchor),
            sub.bottomAnchor.constraint(equalTo: view.bottomAnchor),
            sub.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            sub.trailingAnchor.constraint(equalTo: view.trailingAnchor),
        ])
    }

    /// Installs `view` above the content, filling the pane.
    func setOverlay(_ overlayView: NSView) {
        overlay?.removeFromSuperview()
        overlay = overlayView
        overlayView.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(overlayView, positioned: .above, relativeTo: nil)
        NSLayoutConstraint.activate([
            overlayView.topAnchor.constraint(equalTo: view.topAnchor),
            overlayView.bottomAnchor.constraint(equalTo: view.bottomAnchor),
            overlayView.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            overlayView.trailingAnchor.constraint(equalTo: view.trailingAnchor),
        ])
    }
}

/// A pane's placeholder until its real content arrives: a status page.
@MainActor
final class StatusPageViewController: NSViewController {
    let statusPage: StatusPageView

    init(illustration: StatusPageView.Illustration, title: String, description: String) {
        statusPage = StatusPageView(illustration: illustration, title: title, description: description)
        super.init(nibName: nil, bundle: nil)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    override func loadView() {
        view = statusPage
    }
}
