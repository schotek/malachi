// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import AppKit
import MalachiCore

/// The web storage assistant as a sheet (docs/plans/web-storage.md §2.2),
/// the size and shape of the eWay-CRM one: a 44 pt header with Back and the
/// page's title (the host and product under it past the server page), the
/// banner with Trust Certificate…, and the three pages of
/// `StorageWizardController` below: the server address; the sign-in (Sign
/// In with Browser for a Nextcloud, which opens the server's address in the
/// default browser and waits with a Cancel, or the user name and an app
/// password or password; the account's name); and the folder (the path as
/// buttons, Up One Level, New Folder… with its name and Create, the folders
/// of the folder shown as rows that open them, the row that creates
/// "Malachi Mail" in the root, the note under the list). The bar at the
/// bottom: Cancel, the progress, and Next, Continue or Use This Folder
/// (Save when editing). Editing (Settings → Integrations, the row's Edit)
/// opens on the folder page with Sign In Again.
///
/// The flow, the texts and the calls are the controller's; this renders its
/// `state` on every change and feeds the fields back. Everything from the
/// server is plain text (`stringValue`, button titles), never markup.
@MainActor
final class StorageWizardWindowController: NSWindowController, NSTextFieldDelegate {
    /// The open sheets, kept alive while they are up.
    private static var active: [ObjectIdentifier: StorageWizardWindowController] = [:]
    static let size = NSSize(width: 540, height: 600)

    let wizard: StorageWizardController
    private var onDone: (@MainActor (AccountID, AccountConfig) -> Void)?

    // The header.
    private let backButton = NSButton(image: wizardSymbol("chevron.left", pointSize: 14, weight: .semibold), target: nil, action: nil)
    private let titleLabel = NSTextField(labelWithString: "")
    private let subtitleLabel = NSTextField(labelWithString: "")

    // Above every page.
    private let banner = WizardBannerView()
    private let trustButton = NSButton(title: "", target: nil, action: nil)
    private let pinnedLabel = PrefsWrappingLabel("", size: 11, color: .secondaryLabelColor)

    // The server page.
    private let serverPage = prefsColumn(spacing: 10)
    private let serverEntry = WizardEntryField()
    private let serverNote = PrefsWrappingLabel("", size: 11, color: .secondaryLabelColor)

    // The sign-in page.
    private let signInPage = prefsColumn(spacing: 12)
    private let browserBox = prefsColumn(spacing: 8)
    private let browserButton = NSButton(title: "", target: nil, action: nil)
    private let browserHint = PrefsWrappingLabel("", size: 11, color: .secondaryLabelColor)
    private let waitCancelButton = NSButton(title: "", target: nil, action: nil)
    private let signedInLabel = PrefsWrappingLabel("", size: 12)
    private let manualBox = prefsColumn(spacing: 8)
    private let appPasswordHint = PrefsWrappingLabel("", size: 11, color: .secondaryLabelColor)
    private let usernameEntry = WizardEntryField()
    private let passwordEntry = WizardEntryField(secure: true)
    /// Built with the page (it holds `passwordEntry`); its title follows
    /// the state (Password or App Password).
    private var passwordRow: PreferenceRowView!
    private let switchLink = NSButton(title: "", target: nil, action: nil)
    private let nameEntry = WizardEntryField()

    // The folder page.
    private let folderPage = prefsColumn(spacing: 10)
    private let crumbsRow = NSStackView()
    private let upButton = NSButton(title: "", target: nil, action: nil)
    private let newFolderButton = NSButton(title: "", target: nil, action: nil)
    private let newFolderBox = prefsColumn(spacing: 6)
    private let newFolderEntry = WizardEntryField()
    private let newFolderProblem = PrefsWrappingLabel("", size: 11, color: .systemRed)
    private let createButton = NSButton(title: "", target: nil, action: nil)
    private let newFolderCancel = NSButton(title: "", target: nil, action: nil)
    private let folderList = NSStackView()
    private let folderScroll = NSScrollView()
    private let emptyLabel = NSTextField(labelWithString: "")
    private let truncatedLabel = PrefsWrappingLabel("", size: 11, color: .secondaryLabelColor)
    private let suggestButton = NSButton(title: "", target: nil, action: nil)
    private let folderNote = PrefsWrappingLabel("", size: 11, color: .secondaryLabelColor)
    private let signInAgainButton = NSButton(title: "", target: nil, action: nil)

    // The bar.
    private let progress = JiraWizardProgress()
    private let primaryButton = NSButton(title: "", target: nil, action: nil)
    private let cancelButton = WizardCancelButton()
    private let pageView = WizardPageView()

    /// What the folder list and the crumbs show now (rebuilt on a change).
    private var shownFolders: [WebStorage.Folder] = []
    private var shownCrumbs: [WebStorage.Crumb] = []
    private var shownPage: StorageWizardController.Page?
    /// New Folder… is open.
    private var creating = false

    /// Opens the assistant as a sheet on `parent`; `editing` changes an
    /// existing web storage account. `confirmTrust` is the account
    /// assistant's "Trust This Certificate?"; `onDone` runs after
    /// account.add / account.update succeeded, before the sheet closes.
    static func present(
        from parent: NSWindow, client: RPCClient, editing: Account? = nil, confirmTrust: @escaping WizardConfirmTrust,
        onDone: @escaping @MainActor (AccountID, AccountConfig) -> Void
    ) {
        let c = StorageWizardWindowController(client: client, editing: editing, confirmTrust: confirmTrust)
        c.onDone = onDone
        guard let sheet = c.window else { return }
        active[ObjectIdentifier(c)] = c
        parent.beginSheet(sheet) { _ in
            MainActor.assumeIsolated {
                c.wizard.close()
                active[ObjectIdentifier(c)] = nil
            }
        }
        c.wizard.start()
        c.focusPage()
    }

    private init(client: RPCClient, editing: Account?, confirmTrust: @escaping WizardConfirmTrust) {
        wizard = StorageWizardController(caller: client, editing: editing)
        let window = WizardSheetWindow(
            contentRect: NSRect(origin: .zero, size: Self.size),
            styleMask: [.titled, .fullSizeContentView],
            backing: .buffered, defer: false
        )
        window.titleVisibility = .hidden
        window.titlebarAppearsTransparent = true
        window.isReleasedWhenClosed = false
        window.autorecalculatesKeyViewLoop = true
        super.init(window: window)
        window.contentView = buildContent()
        window.onCancel = { [weak self] in self?.dismiss() }
        cancelButton.onCancel = { [weak self] in self?.dismiss() }
        wizard.onChange = { [weak self] in self?.render() }
        wizard.onOpenURL = { address in
            // The controller lets only an http or https address with a host
            // through (`WebStorage.openable`).
            if let url = URL(string: address) {
                NSWorkspace.shared.open(url)
            }
        }
        wizard.onConfirmTrust = { [weak window] request in
            guard let prompt = request.prompt else { return false }
            return await confirmTrust(window, prompt)
        }
        wizard.onDone = { [weak self] id, cfg in
            guard let self else { return }
            self.onDone?(id, cfg)
            self.dismiss()
        }
        render()
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }

    /// Closes the sheet; late replies are dropped from now on.
    func dismiss() {
        wizard.close()
        guard let window else { return }
        if let parent = window.sheetParent {
            parent.endSheet(window)
        } else {
            window.close()
        }
    }

    // MARK: Building

    private func buildContent() -> NSView {
        let texts = wizard.state.texts
        let root = pageView
        root.frame = NSRect(origin: .zero, size: Self.size)

        // The header: Back, the title and the server under it.
        let header = NSView()
        header.translatesAutoresizingMaskIntoConstraints = false
        titleLabel.font = .systemFont(ofSize: 13, weight: .bold)
        titleLabel.alignment = .center
        titleLabel.lineBreakMode = .byTruncatingTail
        subtitleLabel.font = .systemFont(ofSize: 11)
        subtitleLabel.textColor = .secondaryLabelColor
        subtitleLabel.alignment = .center
        subtitleLabel.lineBreakMode = .byTruncatingMiddle
        let titles = NSStackView(views: [titleLabel, subtitleLabel])
        titles.orientation = .vertical
        titles.spacing = 0
        titles.translatesAutoresizingMaskIntoConstraints = false
        backButton.isBordered = false
        backButton.bezelStyle = .accessoryBarAction
        backButton.imagePosition = .imageOnly
        backButton.setButtonType(.momentaryPushIn)
        backButton.translatesAutoresizingMaskIntoConstraints = false
        backButton.target = self
        backButton.action = #selector(backClicked(_:))
        backButton.refusesFirstResponder = true
        backButton.toolTip = "Back" // macOS-only string (libadwaita's own in GTK)
        let divider = PrefsDivider()
        header.addSubview(backButton)
        header.addSubview(titles)
        header.addSubview(divider)

        // Above the pages: the banner, Trust Certificate…, the pin.
        trustButton.title = texts.trustCertificate
        trustButton.bezelStyle = .rounded
        trustButton.target = self
        trustButton.action = #selector(trustClicked(_:))
        pinnedLabel.stringValue = texts.certificatePinned

        buildServerPage(texts)
        buildSignInPage(texts)
        buildFolderPage(texts)

        let column = prefsColumn(spacing: 14, insets: NSEdgeInsets(top: 20, left: 24, bottom: 20, right: 24))
        for v in [banner, trustButton, pinnedLabel, serverPage, signInPage, folderPage] as [NSView] {
            prefsAddFilling(v, to: column)
        }
        let scroll = prefsScrollView(clampMaximum: 492, content: column)
        scroll.setContentHuggingPriority(.defaultLow, for: .vertical)

        // The bar: Cancel, the progress, the page's button.
        primaryButton.bezelStyle = .rounded
        primaryButton.controlSize = .large
        primaryButton.keyEquivalent = "\r"
        primaryButton.target = self
        primaryButton.action = #selector(primaryClicked(_:))
        let bar = wizardButtonBar([primaryButton], cancel: cancelButton)
        bar.insertView(progress, at: 0, in: .trailing)
        bar.edgeInsets = NSEdgeInsets(top: 12, left: 20, bottom: 16, right: 20)

        for v in [header, scroll, bar] as [NSView] {
            v.translatesAutoresizingMaskIntoConstraints = false
            root.addSubview(v)
        }
        NSLayoutConstraint.activate([
            header.topAnchor.constraint(equalTo: root.topAnchor),
            header.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            header.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            header.heightAnchor.constraint(equalToConstant: WizardRootViewController.headerHeight),
            backButton.leadingAnchor.constraint(equalTo: header.leadingAnchor, constant: 8),
            backButton.centerYAnchor.constraint(equalTo: header.centerYAnchor),
            backButton.widthAnchor.constraint(equalToConstant: 28),
            backButton.heightAnchor.constraint(equalToConstant: 28),
            titles.centerXAnchor.constraint(equalTo: header.centerXAnchor),
            titles.centerYAnchor.constraint(equalTo: header.centerYAnchor),
            titles.leadingAnchor.constraint(greaterThanOrEqualTo: backButton.trailingAnchor, constant: 8),
            titles.trailingAnchor.constraint(lessThanOrEqualTo: header.trailingAnchor, constant: -44),
            divider.leadingAnchor.constraint(equalTo: header.leadingAnchor),
            divider.trailingAnchor.constraint(equalTo: header.trailingAnchor),
            divider.bottomAnchor.constraint(equalTo: header.bottomAnchor),
            scroll.topAnchor.constraint(equalTo: header.bottomAnchor),
            scroll.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            scroll.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            scroll.bottomAnchor.constraint(equalTo: bar.topAnchor),
            bar.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            bar.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            bar.bottomAnchor.constraint(equalTo: root.bottomAnchor),
        ])
        root.returnHandler = { [weak self] field in
            self?.handleReturn(in: field) ?? false
        }
        return root
    }

    private func buildServerPage(_ texts: WebStorage.Strings) {
        serverEntry.field.placeholderString = WebStorage.serverPlaceholder
        serverEntry.field.delegate = self
        let group = PreferencesGroupView()
        group.setRows([PreferenceRowView(title: texts.serverLabel, trailing: serverEntry, trailingFills: true)])
        prefsAddFilling(group, to: serverPage)
        prefsAddFilling(serverNote, to: serverPage)
    }

    private func buildSignInPage(_ texts: WebStorage.Strings) {
        // Sign In with Browser, its hint, and Cancel while it waits.
        browserButton.title = texts.signInWithBrowser
        browserButton.bezelStyle = .rounded
        browserButton.controlSize = .large
        browserButton.target = self
        browserButton.action = #selector(browserClicked(_:))
        waitCancelButton.title = texts.cancel
        waitCancelButton.bezelStyle = .rounded
        waitCancelButton.target = self
        waitCancelButton.action = #selector(waitCancelClicked(_:))
        let buttons = NSStackView(views: [browserButton, waitCancelButton])
        buttons.orientation = .horizontal
        buttons.spacing = 8
        browserHint.stringValue = texts.signInHint
        browserBox.addArrangedSubview(buttons)
        prefsAddFilling(browserHint, to: browserBox)
        prefsAddFilling(signedInLabel, to: browserBox)

        // The user name and password.
        appPasswordHint.stringValue = texts.appPasswordHint
        for e in [usernameEntry, passwordEntry, nameEntry, newFolderEntry] {
            e.field.delegate = self
        }
        passwordRow = PreferenceRowView(title: texts.passwordLabel, trailing: passwordEntry, trailingFills: true)
        let fields = PreferencesGroupView()
        fields.setRows([
            PreferenceRowView(title: texts.usernameLabel, trailing: usernameEntry, trailingFills: true),
            passwordRow,
        ])
        prefsAddFilling(appPasswordHint, to: manualBox)
        prefsAddFilling(fields, to: manualBox)

        // The link between the two ways of a Nextcloud.
        switchLink.isBordered = false
        switchLink.contentTintColor = .linkColor
        switchLink.target = self
        switchLink.action = #selector(switchClicked(_:))

        let nameGroup = PreferencesGroupView()
        nameGroup.setRows([PreferenceRowView(title: texts.nameLabel, trailing: nameEntry, trailingFills: true)])

        prefsAddFilling(browserBox, to: signInPage)
        prefsAddFilling(manualBox, to: signInPage)
        signInPage.addArrangedSubview(switchLink)
        prefsAddFilling(nameGroup, to: signInPage)
        signInPage.setCustomSpacing(18, after: switchLink)
    }

    private func buildFolderPage(_ texts: WebStorage.Strings) {
        crumbsRow.orientation = .horizontal
        crumbsRow.alignment = .firstBaseline
        crumbsRow.spacing = 4
        crumbsRow.setHuggingPriority(.defaultLow, for: .horizontal)

        upButton.title = texts.up
        upButton.bezelStyle = .rounded
        upButton.target = self
        upButton.action = #selector(upClicked(_:))
        newFolderButton.title = texts.newFolder
        newFolderButton.bezelStyle = .rounded
        newFolderButton.target = self
        newFolderButton.action = #selector(newFolderClicked(_:))
        let tools = NSStackView(views: [upButton, newFolderButton])
        tools.orientation = .horizontal
        tools.spacing = 8

        // New Folder…: its name, the problem under it, Create and Cancel.
        let nameGroup = PreferencesGroupView()
        nameGroup.setRows([PreferenceRowView(title: texts.newFolderName, trailing: newFolderEntry, trailingFills: true)])
        createButton.title = texts.create
        createButton.bezelStyle = .rounded
        createButton.target = self
        createButton.action = #selector(createClicked(_:))
        newFolderCancel.title = texts.cancel
        newFolderCancel.bezelStyle = .rounded
        newFolderCancel.target = self
        newFolderCancel.action = #selector(newFolderCancelClicked(_:))
        let createRow = NSStackView(views: [createButton, newFolderCancel])
        createRow.orientation = .horizontal
        createRow.spacing = 8
        prefsAddFilling(nameGroup, to: newFolderBox)
        prefsAddFilling(newFolderProblem, to: newFolderBox)
        newFolderBox.addArrangedSubview(createRow)
        newFolderBox.isHidden = true

        // The folders, a row each, in a framed list of a fixed height.
        folderList.orientation = .vertical
        folderList.alignment = .leading
        folderList.spacing = 0
        folderList.translatesAutoresizingMaskIntoConstraints = false
        let doc = FlippedView()
        doc.translatesAutoresizingMaskIntoConstraints = false
        doc.addSubview(folderList)
        emptyLabel.textColor = .secondaryLabelColor
        emptyLabel.translatesAutoresizingMaskIntoConstraints = false
        doc.addSubview(emptyLabel)
        folderScroll.documentView = doc
        folderScroll.hasVerticalScroller = true
        folderScroll.autohidesScrollers = true
        folderScroll.borderType = .bezelBorder
        folderScroll.drawsBackground = true
        folderScroll.translatesAutoresizingMaskIntoConstraints = false
        NSLayoutConstraint.activate([
            folderScroll.heightAnchor.constraint(equalToConstant: 200),
            doc.leadingAnchor.constraint(equalTo: folderScroll.contentView.leadingAnchor),
            doc.trailingAnchor.constraint(equalTo: folderScroll.contentView.trailingAnchor),
            doc.topAnchor.constraint(equalTo: folderScroll.contentView.topAnchor),
            folderList.topAnchor.constraint(equalTo: doc.topAnchor, constant: 4),
            folderList.leadingAnchor.constraint(equalTo: doc.leadingAnchor, constant: 4),
            folderList.trailingAnchor.constraint(equalTo: doc.trailingAnchor, constant: -4),
            folderList.bottomAnchor.constraint(equalTo: doc.bottomAnchor, constant: -4),
            emptyLabel.centerXAnchor.constraint(equalTo: doc.centerXAnchor),
            emptyLabel.topAnchor.constraint(equalTo: doc.topAnchor, constant: 12),
        ])

        suggestButton.bezelStyle = .rounded
        suggestButton.target = self
        suggestButton.action = #selector(suggestClicked(_:))
        signInAgainButton.title = texts.signInAgain
        signInAgainButton.bezelStyle = .rounded
        signInAgainButton.target = self
        signInAgainButton.action = #selector(signInAgainClicked(_:))

        folderPage.addArrangedSubview(crumbsRow)
        folderPage.addArrangedSubview(tools)
        prefsAddFilling(newFolderBox, to: folderPage)
        prefsAddFilling(folderScroll, to: folderPage)
        prefsAddFilling(truncatedLabel, to: folderPage)
        folderPage.addArrangedSubview(suggestButton)
        prefsAddFilling(folderNote, to: folderPage)
        folderPage.addArrangedSubview(signInAgainButton)
    }

    // MARK: Rendering

    private func render() {
        let s = wizard.state
        window?.title = s.title
        titleLabel.stringValue = s.pageTitle
        let sub = s.page == .server ? "" : [s.host, s.product].filter { !$0.isEmpty }.joined(separator: " · ")
        subtitleLabel.stringValue = sub
        subtitleLabel.isHidden = sub.isEmpty
        backButton.isHidden = !s.canGoBack

        banner.reveal(s.error.isEmpty ? nil : s.error)
        trustButton.isHidden = !s.offersTrust
        trustButton.isEnabled = !s.busy
        pinnedLabel.isHidden = !s.pinned

        serverPage.isHidden = s.page != .server
        signInPage.isHidden = s.page != .signIn
        folderPage.isHidden = s.page != .folder

        // The server page.
        setText(serverEntry, s.server)
        serverEntry.isEnabled = !s.busy && !s.editing
        serverEntry.hasError = s.errorField == .server || !s.serverProblem.isEmpty
        if s.serverProblem.isEmpty {
            serverNote.stringValue = s.texts.serverHint
            serverNote.textColor = .secondaryLabelColor
        } else {
            serverNote.stringValue = s.serverProblem
            serverNote.textColor = .systemRed
        }

        // The sign-in page.
        browserBox.isHidden = !s.browserSignIn
        browserButton.isHidden = s.waiting
        browserButton.isEnabled = !s.busy
        waitCancelButton.isHidden = !s.waiting
        browserHint.isHidden = s.waiting
        signedInLabel.stringValue = s.signedInAs
        signedInLabel.isHidden = s.signedInAs.isEmpty || s.waiting
        manualBox.isHidden = !s.manual
        appPasswordHint.isHidden = !s.loginFlow
        setText(usernameEntry, s.username)
        passwordRow.title = s.passwordLabel
        passwordEntry.field.placeholderString = s.passwordPlaceholder
        usernameEntry.hasError = s.errorField == .username
        passwordEntry.hasError = s.errorField == .password
        for e in [usernameEntry, passwordEntry] {
            e.isEnabled = !s.busy
        }
        switchLink.isHidden = !s.loginFlow || s.waiting
        switchLink.title = s.manual ? s.texts.useBrowser : s.texts.useAppPassword
        setText(nameEntry, s.name)
        nameEntry.field.placeholderString = s.namePlaceholder
        nameEntry.isEnabled = !s.busy

        // The folder page.
        if s.crumbs != shownCrumbs {
            shownCrumbs = s.crumbs
            rebuildCrumbs(s)
        }
        for v in crumbsRow.arrangedSubviews {
            (v as? NSButton)?.isEnabled = !s.busy
        }
        upButton.isEnabled = s.canUp
        newFolderButton.isEnabled = !s.busy && s.listed
        newFolderBox.isHidden = !creating
        setText(newFolderEntry, s.newFolderName)
        newFolderEntry.isEnabled = !s.busy
        newFolderEntry.hasError = s.errorField == .newFolder || !s.newFolderProblem.isEmpty
        newFolderProblem.stringValue = s.newFolderProblem
        newFolderProblem.isHidden = s.newFolderProblem.isEmpty
        createButton.isEnabled = s.canCreateFolder
        if s.folders != shownFolders {
            shownFolders = s.folders
            rebuildFolders()
        }
        for v in folderList.arrangedSubviews {
            (v as? NSButton)?.isEnabled = !s.busy
        }
        emptyLabel.stringValue = s.listed ? s.empty : ""
        emptyLabel.isHidden = !s.folders.isEmpty || s.empty.isEmpty
        truncatedLabel.stringValue = s.truncated
        truncatedLabel.isHidden = s.truncated.isEmpty
        suggestButton.title = s.suggest
        suggestButton.isHidden = s.suggest.isEmpty
        suggestButton.isEnabled = !s.busy
        folderNote.stringValue = s.folderNote
        folderNote.isHidden = s.folderNote.isEmpty
        signInAgainButton.isHidden = !s.editing || s.page != .folder
        signInAgainButton.isEnabled = s.canSignInAgain

        // The bar.
        progress.show(s.progress.isEmpty ? nil : s.progress)
        switch s.page {
        case .server:
            primaryButton.title = s.texts.next
            primaryButton.isEnabled = s.canDetect
        case .signIn:
            primaryButton.title = s.texts.continueLabel
            primaryButton.isEnabled = s.canContinue
        case .folder:
            primaryButton.title = s.useLabel
            primaryButton.isEnabled = s.canUseFolder
        }

        if shownPage != s.page {
            let first = shownPage == nil
            shownPage = s.page
            if s.page != .folder {
                creating = false
                newFolderBox.isHidden = true
            }
            if !first {
                focusPage()
            }
        }
    }

    /// Puts `text` into an entry unless the user is typing in it (the
    /// caret would jump).
    private func setText(_ entry: WizardEntryField, _ text: String) {
        if entry.field.currentEditor() == nil, entry.field.stringValue != text {
            entry.field.stringValue = text
        }
    }

    /// The path above the list: every part but the last a link-like button
    /// that opens it, the last one bold.
    private func rebuildCrumbs(_ s: StorageWizardController.State) {
        for v in crumbsRow.arrangedSubviews {
            crumbsRow.removeArrangedSubview(v)
            v.removeFromSuperview()
        }
        for (i, c) in s.crumbs.enumerated() {
            if i > 0 {
                let slash = NSTextField(labelWithString: "/")
                slash.textColor = .secondaryLabelColor
                crumbsRow.addArrangedSubview(slash)
            }
            if c.path == s.path {
                let label = NSTextField(labelWithString: c.name)
                label.font = .boldSystemFont(ofSize: 13)
                label.lineBreakMode = .byTruncatingMiddle
                label.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
                crumbsRow.addArrangedSubview(label)
            } else {
                let b = PathButton(title: c.name, path: c.path, target: self, action: #selector(crumbClicked(_:)))
                b.contentTintColor = .linkColor
                crumbsRow.addArrangedSubview(b)
            }
        }
    }

    /// A row per folder; a click opens it.
    private func rebuildFolders() {
        for v in folderList.arrangedSubviews {
            folderList.removeArrangedSubview(v)
            v.removeFromSuperview()
        }
        for f in shownFolders {
            let b = PathButton(title: f.name, path: f.path, target: self, action: #selector(folderClicked(_:)))
            b.image = wizardSymbol("folder", pointSize: 13)
            b.imagePosition = .imageLeading
            b.alignment = .left
            b.lineBreakMode = .byTruncatingMiddle
            b.toolTip = WebStorage.displayPath(f.path)
            folderList.addArrangedSubview(b)
            b.widthAnchor.constraint(equalTo: folderList.widthAnchor).isActive = true
            b.heightAnchor.constraint(equalToConstant: 24).isActive = true
        }
        folderScroll.documentView?.scroll(.zero)
    }

    /// The first field of the visible page takes the keyboard.
    private func focusPage() {
        guard let window else { return }
        let s = wizard.state
        let target: NSView?
        switch s.page {
        case .server: target = serverEntry.field
        case .signIn:
            if s.manual {
                target = s.username.isEmpty ? usernameEntry.field : passwordEntry.field
            } else {
                target = browserButton
            }
        case .folder: target = nil
        }
        window.makeFirstResponder(target)
        window.recalculateKeyViewLoop()
    }

    // MARK: Actions

    /// Feeds the field that changed back to the controller.
    private func sync(_ field: NSTextField?) {
        switch field {
        case serverEntry.field?:
            wizard.setServer(serverEntry.field.stringValue)
        case nameEntry.field?:
            wizard.setName(nameEntry.field.stringValue)
        case usernameEntry.field?, passwordEntry.field?:
            wizard.setCredentials(user: usernameEntry.field.stringValue, password: passwordEntry.field.stringValue)
        case newFolderEntry.field?:
            wizard.setNewFolderName(newFolderEntry.field.stringValue)
        default:
            break
        }
    }

    private func syncAll() {
        let s = wizard.state
        switch s.page {
        case .server:
            wizard.setServer(serverEntry.field.stringValue)
        case .signIn:
            wizard.setName(nameEntry.field.stringValue)
            if s.manual {
                wizard.setCredentials(user: usernameEntry.field.stringValue, password: passwordEntry.field.stringValue)
            }
        case .folder:
            break
        }
    }

    @objc private func primaryClicked(_ sender: Any?) {
        syncAll()
        wizard.next()
    }

    @objc private func backClicked(_ sender: Any?) {
        wizard.back()
    }

    @objc private func trustClicked(_ sender: Any?) {
        wizard.trustCertificate()
    }

    @objc private func browserClicked(_ sender: Any?) {
        wizard.setName(nameEntry.field.stringValue)
        wizard.signInWithBrowser()
    }

    @objc private func waitCancelClicked(_ sender: Any?) {
        wizard.cancelSignIn()
    }

    @objc private func switchClicked(_ sender: Any?) {
        wizard.setManual(!wizard.state.manual)
        focusPage()
    }

    @objc private func upClicked(_ sender: Any?) {
        wizard.up()
    }

    @objc private func crumbClicked(_ sender: PathButton) {
        wizard.open(sender.path)
    }

    @objc private func folderClicked(_ sender: PathButton) {
        wizard.open(sender.path)
    }

    @objc private func newFolderClicked(_ sender: Any?) {
        creating = true
        wizard.setNewFolderName("")
        newFolderEntry.field.stringValue = ""
        render()
        window?.makeFirstResponder(newFolderEntry.field)
    }

    @objc private func newFolderCancelClicked(_ sender: Any?) {
        closeNewFolder()
    }

    private func closeNewFolder() {
        creating = false
        wizard.setNewFolderName("")
        newFolderEntry.field.stringValue = ""
        render()
    }

    @objc private func createClicked(_ sender: Any?) {
        wizard.setNewFolderName(newFolderEntry.field.stringValue)
        wizard.createFolder()
        // Create succeeded once the name was taken (the controller empties
        // it before it opens the new folder); a refused name stays.
        if wizard.state.newFolderProblem.isEmpty && wizard.state.busy {
            creating = false
            render()
        }
    }

    @objc private func suggestClicked(_ sender: Any?) {
        wizard.createSuggested()
    }

    @objc private func signInAgainClicked(_ sender: Any?) {
        wizard.signInAgain()
    }

    /// Return in a field: New Folder's Create in its name, the next field in
    /// the user name, else the page's button.
    private func handleReturn(in field: NSTextField) -> Bool {
        sync(field)
        switch field {
        case newFolderEntry.field:
            createClicked(nil)
        case usernameEntry.field:
            window?.makeFirstResponder(passwordEntry.field)
        default:
            syncAll()
            wizard.next()
        }
        return true
    }

    // MARK: NSTextFieldDelegate

    func controlTextDidChange(_ obj: Foundation.Notification) {
        sync(obj.object as? NSTextField)
    }

    func control(_ control: NSControl, textView: NSTextView, doCommandBy commandSelector: Selector) -> Bool {
        // Escape in New Folder's name closes it, not the sheet.
        if commandSelector == #selector(NSResponder.cancelOperation(_:)), control === newFolderEntry.field, creating {
            closeNewFolder()
            return true
        }
        return false
    }
}

/// A borderless button that carries the folder path it opens (a crumb or a
/// row of the list); its title is the cleaned name, plain text.
@MainActor
private final class PathButton: NSButton {
    let path: String

    init(title: String, path: String, target: AnyObject, action: Selector) {
        self.path = path
        super.init(frame: .zero)
        self.title = title
        self.target = target
        self.action = action
        isBordered = false
        setButtonType(.momentaryPushIn)
        translatesAutoresizingMaskIntoConstraints = false
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) {
        fatalError("not used")
    }
}

/// The folder list's document view, laid out from the top.
private final class FlippedView: NSView {
    override var isFlipped: Bool { true }
}
