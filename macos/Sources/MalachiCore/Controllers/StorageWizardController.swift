// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation
import os

/// The daemon as the web storage assistant calls it: `RPCClient`, or a
/// fake in the tests.
public protocol StorageCaller: Sendable {
    func call<M: RPCMethod>(_ method: M.Type, _ params: M.Params, timeout: Duration?) async throws -> M.Result
}

extension RPCClient: StorageCaller {}

/// The assistant that adds or edits a web storage account (kind
/// `storage`, docs/api.md §4.24; the design is docs/plans/web-storage.md
/// §2.2): one folder of a Nextcloud or another WebDAV server that the
/// daemon reads and writes only inside. A 1:1 port of
/// ui/internal/storagectl controller.go, tests included; the texts and
/// pure rules are `WebStorage`.
///
/// Three pages. The server: its address (storage.detect, which says
/// whether it is a Nextcloud that signs in in the browser or a WebDAV
/// server). The sign-in: for a Nextcloud Sign In with Browser
/// (storage.loginStart, the view opens the address in the browser,
/// storage.loginWait until the user allowed Malachi Mail; the app password
/// stays in the daemon and the assistant names the session,
/// `Credentials.storageSession`) or, behind "Enter an app password
/// instead", the user name and an app password; for WebDAV the user name
/// and password; and the account's name. The folder: the folders of the
/// server one level at a time (storage.browse), the path above them, Up,
/// New Folder… (storage.createFolder) and Use This Folder, which tests the
/// folder (storage.test) and adds the account (account.add). In the file
/// root the assistant proposes "Malachi Mail": it opens that folder when
/// it exists, and offers to create it otherwise, only on a click.
///
/// Editing an account (`Integrations.Editor.storage`) opens on the folder
/// page with the account's folder, listed through the stored account;
/// Sign In Again leads to the sign-in page (the server stays). Saving is
/// account.update; with new credentials the folder is tested first, with
/// the stored ones the edited configuration is tested before the update.
///
/// A refused certificate offers Trust Certificate…: the confirmation
/// (`onConfirmTrust`) and then the step again with the certificate pinned.
///
/// The state is one value (`state`), read anew on every `onChange`. A
/// reply is dropped once the assistant closed or anything else started
/// since. Nothing typed is logged; the password leaves only in
/// `Credentials`. Wire the callbacks, then call `start()`.
@MainActor
public final class StorageWizardController {
    public typealias Field = WebStorage.Field

    /// storagectl.Page.
    public enum Page: Int, Sendable, Equatable {
        case server, signIn, folder
    }

    /// storagectl.TrustRequest: what the certificate confirmation shows.
    public struct TrustRequest: Sendable, Equatable {
        public var problem: CertTrust.Problem
        /// The server named in the body ("" host: none).
        public var servers: [String]
        public var changed: Bool
        /// The fingerprint trusted before ("" unknown).
        public var previous: String

        /// The account assistant's "Trust This Certificate?" for it; nil
        /// without a certificate.
        public var prompt: TrustPrompt? {
            guard let cert = problem.cert else { return nil }
            return trustPrompt(cert, servers: servers, changed: changed, previous: previous)
        }
    }

    /// storagectl.State: everything the assistant shows. Every string is
    /// plain text, translated and, when it comes from the server, cleaned.
    public struct State: Sendable, Equatable {
        public var editing = false
        public var page = Page.server
        public var canGoBack = false
        /// The sheet's title and the visible page's.
        public var title = ""
        public var pageTitle = ""
        /// The line beside the spinner ("" none); busy: a call runs, the
        /// fields and buttons are off (but Cancel while waiting).
        public var progress = ""
        public var busy = false
        /// The visible page's banner ("" none) and the field to flag.
        public var error = ""
        public var errorField = Field.none
        /// Trust Certificate… beside the banner.
        public var offersTrust = false
        /// The server's certificate is pinned (`certificatePinned`).
        public var pinned = false

        // The server page.
        public var server = ""
        public var serverProblem = ""
        public var canDetect = false

        // What storage.detect found (the account's server when editing).
        public var provider: StorageProvider = ""
        public var serverURL = ""
        public var host = ""
        public var product = ""

        // The sign-in page.
        public var loginFlow = false
        public var browserSignIn = false
        public var manual = false
        public var waiting = false
        public var signedInAs = ""
        public var username = ""
        /// Whether a password is typed (never the password).
        public var hasPassword = false
        public var passwordLabel = ""
        public var passwordPlaceholder = ""
        public var name = ""
        public var namePlaceholder = ""
        public var canContinue = false

        // The folder page.
        public var path = ""
        public var crumbs: [WebStorage.Crumb] = []
        public var folders: [WebStorage.Folder] = []
        public var listed = false
        public var empty = ""
        public var truncated = ""
        public var canUp = false
        /// The row that creates `WebStorage.suggestedFolder` in the root
        /// ("" none).
        public var suggest = ""
        public var newFolderName = ""
        public var newFolderProblem = ""
        public var canCreateFolder = false
        public var folderNote = ""
        public var canUseFolder = false
        public var useLabel = ""
        public var canSignInAgain = false

        public var texts = WebStorage.Strings()
    }

    // The RPC budgets are the methods' own (`API.Storage*.timeout`);
    // account.add and account.update test again and store the password.
    public static let saveTimeout: Duration = .seconds(60)

    /// The state changed; the view reads `state` anew.
    public var onChange: (@MainActor () -> Void)?
    /// Opens the address of the browser sign-in in the web browser (an http
    /// or https address with a host).
    public var onOpenURL: (@MainActor (String) -> Void)?
    /// The certificate confirmation; true pins the certificate.
    public var onConfirmTrust: (@MainActor (TrustRequest) async -> Bool)?
    /// The account was stored; the view closes the assistant.
    public var onDone: (@MainActor (AccountID, AccountConfig) -> Void)?

    private let caller: any StorageCaller
    private let texts: WebStorage.Strings
    private let errorText: (String, (any Error)?) -> String
    private let log = Logger(subsystem: "io.github.schotek.Malachi", category: "storagewizard")

    /// The account being edited; nil when adding one.
    private var editing: Account?

    private var pages: [Page] = [.server]
    private var closed = false
    private var stored = false
    private var op = 0
    private var progress = ""
    private var waiting = false

    private var server = ""
    private var detected: StorageDetectResult?
    private var pin = ""
    private var trust: CertTrust.Problem?

    private var manual = false
    private var user = ""
    private var password = ""
    private var name = ""
    /// A complete login session (its user `sessionUser`); `pending` one
    /// started and not complete.
    private var session = ""
    private var sessionUser = ""
    private var pending = ""

    private var path = ""
    private var listing: StorageBrowseResult?
    private var folders: [WebStorage.Folder] = []
    private var newName = ""
    private var suggestLooked = false

    private var errText = ""
    private var errField = Field.none
    private var errPage = Page.server

    /// The assistant: adding an account when `editing` is nil, else editing
    /// that account. `errorText` is the general sentence of a failed call.
    public init(
        caller: any StorageCaller, editing: Account? = nil,
        errorText: @escaping (String, (any Error)?) -> String = rpcErrorText
    ) {
        self.caller = caller
        self.errorText = errorText
        texts = WebStorage.texts()
        guard let a = editing else { return }
        self.editing = a
        pages = [.folder]
        name = a.config.name
        if let sc = a.config.storage {
            detected = StorageDetectResult(
                provider: sc.provider, serverUrl: sc.serverUrl, loginFlow: sc.provider == .nextcloud)
            server = sc.serverUrl
            pin = sc.certificateSha256
            user = sc.username
            path = sc.folder
        }
        manual = detected == nil || !(detected?.loginFlow ?? false)
    }

    /// Lists the edited account's folder; when adding there is nothing to
    /// do but to publish the state.
    public func start() {
        if editing != nil && listing == nil && !busy {
            browse(path, first: true, then: nil)
        }
        changed()
    }

    /// The assistant went away; every late reply is dropped, and a login
    /// session that was not used ends.
    public func close() {
        if closed {
            return
        }
        closed = true
        op += 1
        cancelLogin(pending)
        if !stored {
            cancelLogin(session)
        }
        pending = ""
        session = ""
    }

    // MARK: State

    /// What the assistant shows now.
    public var state: State {
        var s = State()
        s.editing = editing != nil
        s.page = top
        s.canGoBack = pages.count > 1
        s.title = s.editing ? texts.editTitle : texts.title
        s.progress = progress
        s.busy = busy
        s.pinned = !pin.isEmpty
        s.server = server
        s.texts = texts
        switch s.page {
        case .server: s.pageTitle = texts.serverTitle
        case .signIn: s.pageTitle = texts.signInTitle
        case .folder: s.pageTitle = texts.folderTitle
        }
        if (!errText.isEmpty || errField != .none) && errPage == s.page {
            s.error = errText
            s.errorField = errField
            s.offersTrust = trust != nil && onConfirmTrust != nil
        }
        let check = WebStorage.checkServer(server)
        s.serverProblem = check.problem
        s.canDetect = check.ok && !s.busy && !s.editing

        if let d = detected {
            s.provider = d.provider
            s.serverURL = d.serverUrl
            s.host = WebStorage.hostOf(d.serverUrl)
            s.product = WebStorage.product(d)
            s.loginFlow = d.loginFlow
        }
        s.manual = manual
        s.browserSignIn = s.loginFlow && !manual
        s.waiting = waiting
        if !session.isEmpty && !manual {
            s.signedInAs = texts.signedInAs(Board.cleanLine(sessionUser, max: API.Limits.maxStorageNameBytes))
        }
        s.username = user
        s.hasPassword = !password.isEmpty
        s.passwordLabel = s.provider == .nextcloud ? texts.appPasswordLabel : texts.passwordLabel
        if editing != nil && !userChanged {
            s.passwordPlaceholder = texts.keepPassword
        }
        s.name = name
        s.namePlaceholder = s.host
        s.canContinue = !s.busy && detected != nil
            && ((manual && !Jira.trimSpace(user).isEmpty) || (!manual && !session.isEmpty))

        s.path = path
        s.crumbs = WebStorage.crumbs(path, root: texts.root)
        s.canUp = !path.isEmpty && !s.busy
        if let listing {
            s.listed = true
            s.folders = folders
            if folders.isEmpty {
                s.empty = texts.noSubfolders
            }
            if listing.truncated {
                s.truncated = WebStorage.truncatedText(API.Limits.maxStorageFolders)
            }
            if offersSuggested {
                s.suggest = texts.createSuggested(WebStorage.suggestedFolder)
            }
        }
        s.newFolderName = newName
        let nameCheck = WebStorage.checkFolderName(path, newName)
        s.newFolderProblem = nameCheck.problem
        s.canCreateFolder = nameCheck.ok && s.listed && !s.busy
        if s.provider == .nextcloud || s.provider == .webdav {
            s.folderNote = texts.unrestricted
        }
        s.canUseFolder = s.listed && !s.busy
        s.useLabel = texts.useFolder
        if s.editing {
            s.useLabel = texts.save
            s.canSignInAgain = s.page == .folder && !s.busy
        }
        return s
    }

    // MARK: Inputs

    /// The server field as typed (not when editing: the server stays). A
    /// changed address forgets what was found for the previous one, its
    /// pinned certificate and a sign-in.
    public func setServer(_ raw: String) {
        if closed || editing != nil || busy || raw == server {
            return
        }
        server = raw
        detected = nil
        pin = ""
        trust = nil
        dropSession()
        clearError()
        changed()
    }

    /// The account's name as typed.
    public func setName(_ s: String) {
        if closed || s == name {
            return
        }
        name = s
        changed()
    }

    /// The user name and password as typed.
    public func setCredentials(user u: String, password p: String) {
        if closed || busy || (u == user && p == password) {
            return
        }
        user = u
        password = p
        if errPage == .signIn && (errField == .username || errField == .password) {
            clearError()
        }
        changed()
    }

    /// Switches the sign-in page of a server that signs in in the browser
    /// between Sign In with Browser (false) and the user name and app
    /// password (true). A browser sign-in under way or complete ends.
    public func setManual(_ on: Bool) {
        guard !closed, let d = detected, d.loginFlow, on != manual else { return }
        if waiting {
            op += 1
            setBusy("")
        }
        manual = on
        dropSession()
        if errPage == .signIn {
            clearError()
        }
        changed()
    }

    /// New Folder…'s name as typed.
    public func setNewFolderName(_ s: String) {
        if closed || s == newName {
            return
        }
        newName = s
        if errField == .newFolder {
            clearError()
        }
        changed()
    }

    // MARK: Actions

    /// The visible page's button: Next (storage.detect), Continue (the typed
    /// credentials checked by listing the folders), Use This Folder.
    public func next() {
        if closed || busy {
            return
        }
        switch top {
        case .server: detect()
        case .signIn: continueSignIn()
        case .folder: useFolder()
        }
    }

    /// The header's Back: pops the visible page; a call under way is
    /// dropped and a browser sign-in under way ends.
    public func back() {
        if closed || pages.count < 2 {
            return
        }
        op += 1
        setBusy("")
        if waiting {
            waiting = false
            cancelLogin(pending)
            pending = ""
        }
        pages.removeLast()
        clearError()
        changed()
    }

    /// Starts the browser sign-in (storage.loginStart), opens its address
    /// (`onOpenURL`) and waits for it (storage.loginWait).
    public func signInWithBrowser() {
        guard !closed, !busy, top == .signIn, let d = detected, d.loginFlow, !manual else { return }
        dropSession()
        clearError()
        let params = StorageLoginStartParams(serverUrl: d.serverUrl, certificateSha256: pin)
        setBusy(texts.contacting)
        run(API.StorageLoginStart.self, params) { [weak self] result in
            guard let self else { return }
            self.setBusy("")
            var outcome = result
            if case .success(let res) = result, res.sessionId.isEmpty || !WebStorage.openable(res.loginUrl) {
                outcome = .failure(RPCError(code: .serverError, message: "no login address"))
            }
            switch outcome {
            case .failure(let e):
                self.fail(.signIn, e)
            case .success(let res):
                self.log.info("storage browser sign-in started")
                self.pending = res.sessionId
                self.waiting = true
                self.setBusy(self.texts.waitingForBrowser)
                self.onOpenURL?(res.loginUrl)
                self.wait(res.sessionId)
            }
        }
        changed()
    }

    /// The Cancel beside "Waiting for the sign-in in the browser…": the
    /// session ends (storage.loginCancel).
    public func cancelSignIn() {
        if closed || !waiting {
            return
        }
        op += 1
        waiting = false
        cancelLogin(pending)
        pending = ""
        setBusy("")
        changed()
    }

    /// The folder page's Sign In Again (editing): the sign-in page with the
    /// account's server and user name.
    public func signInAgain() {
        if closed || busy || editing == nil || top != .folder {
            return
        }
        clearError()
        push(.signIn)
        changed()
    }

    /// Shows a folder: one of the list, a part of the path, or the parent.
    /// Any other path is ignored.
    public func open(_ p: String) {
        if closed || busy || top != .folder || !reachable(p) {
            return
        }
        clearError()
        browse(p, first: false, then: nil)
        changed()
    }

    /// Shows the parent folder.
    public func up() {
        if !path.isEmpty {
            open(WebStorage.parent(path))
        }
    }

    /// New Folder…'s Create: the typed name in the folder shown
    /// (storage.createFolder), which is then opened.
    public func createFolder() {
        if closed || busy || top != .folder || listing == nil {
            return
        }
        let check = WebStorage.checkFolderName(path, newName)
        guard check.ok else {
            if !check.problem.isEmpty {
                showError(check.problem, .newFolder)
                changed()
            }
            return
        }
        create(check.path)
    }

    /// The row that creates `WebStorage.suggestedFolder` in the root and
    /// opens it.
    public func createSuggested() {
        if closed || busy || top != .folder || !offersSuggested {
            return
        }
        create(WebStorage.suggestedFolder)
    }

    /// Use This Folder (Save when editing): the folder shown is tested
    /// (storage.test) and the account stored (account.add or
    /// account.update).
    public func useFolder() {
        if closed || busy || top != .folder || listing == nil {
            return
        }
        clearError()
        let cfg = accountConfig(path)
        if let editing, !fresh {
            // The edited configuration with the stored password (the daemon
            // uses it while server, user name and pin are the account's),
            // tested before anything is saved.
            test(StorageTarget(accountId: editing.id.rawValue, config: cfg.storage)) { [weak self] in
                self?.save(cfg)
            }
            changed()
            return
        }
        test(target(path)) { [weak self] in
            self?.save(cfg)
        }
        changed()
    }

    /// Trust Certificate…: the confirmation, then the step again with the
    /// certificate pinned. Editing with the stored credentials, the new
    /// certificate needs a new sign-in: the sign-in page opens.
    public func trustCertificate() {
        guard !closed, let p = trust, let cert = p.cert, let confirm = onConfirmTrust else { return }
        let h = host
        let req = TrustRequest(
            problem: p, servers: h.isEmpty ? [] : [h], changed: p.category == .changed, previous: p.expected)
        let current = op
        Task { [weak self] in
            let yes = await confirm(req)
            guard yes, let self, !self.closed, current == self.op, self.trust == p else { return }
            self.pin = cert.sha256
            self.trust = nil
            self.clearError()
            self.retry()
            self.changed()
        }
    }

    /// Runs the visible page's step again after a certificate was pinned.
    private func retry() {
        switch top {
        case .server:
            detect()
        case .signIn:
            if manual {
                continueSignIn()
            }
        case .folder:
            if editing != nil && !fresh {
                push(.signIn)
                return
            }
            browse(path, first: false, then: nil)
        }
    }

    // MARK: Steps

    private func detect() {
        let check = WebStorage.checkServer(server)
        guard check.ok else {
            showError(check.problem, .server)
            changed()
            return
        }
        clearError()
        let params = StorageDetectParams(serverUrl: Jira.trimSpace(server), certificateSha256: pin)
        setBusy(texts.contacting)
        run(API.StorageDetect.self, params) { [weak self] result in
            guard let self else { return }
            self.setBusy("")
            var outcome = result
            if case .success(let res) = result,
               res.serverUrl.isEmpty || (res.provider != .nextcloud && res.provider != .webdav) {
                outcome = .failure(RPCError(code: .serverError, message: "unknown storage"))
            }
            switch outcome {
            case .failure(let e):
                self.fail(.detect, e)
            case .success(let res):
                self.log.info("storage server found: \(res.provider.rawValue, privacy: .public), loginFlow \(res.loginFlow)")
                self.detected = res
                self.manual = !res.loginFlow
                self.dropSession()
                self.push(.signIn)
            }
        }
        changed()
    }

    /// One storage.loginWait of session `id`; again while it is not done.
    private func wait(_ id: String) {
        run(API.StorageLoginWait.self, StorageSessionParams(sessionId: id)) { [weak self] result in
            guard let self else { return }
            // A wait that timed out on this side, or answered not done yet,
            // waits again.
            switch result {
            case .failure(let e):
                if case .timeout? = e as? RPCClient.ClientError {
                    self.wait(id)
                    return
                }
            case .success(let res):
                if !res.done {
                    self.wait(id)
                    return
                }
            }
            self.waiting = false
            self.pending = ""
            self.setBusy("")
            switch result {
            case .failure(let e):
                self.fail(.signIn, e)
            case .success(let res):
                self.log.info("storage browser sign-in complete")
                self.session = id
                self.sessionUser = res.username
                self.afterSignIn()
            }
        }
    }

    /// The sign-in page's Continue.
    private func continueSignIn() {
        if detected == nil {
            popTo(.server)
            changed()
            return
        }
        if !manual {
            if !session.isEmpty {
                afterSignIn()
                changed()
            }
            return
        }
        if Jira.trimSpace(user).isEmpty {
            showError("", .username)
            changed()
            return
        }
        if password.isEmpty && editing != nil && !userChanged && pin == storedPin {
            // Nothing new: back to the folder with the stored credentials.
            clearError()
            afterSignIn()
            changed()
            return
        }
        if password.isEmpty {
            showError(texts.passwordPrompt, .password)
            changed()
            return
        }
        clearError()
        afterSignIn()
        changed()
    }

    /// Lists the folder the assistant starts with (the root, or the folder
    /// shown when editing) with the credentials just given, then shows the
    /// folder page.
    private func afterSignIn() {
        let start = editing == nil ? "" : path
        browse(start, first: editing != nil) { [weak self] in self?.push(.folder) }
    }

    /// Lists `p` (storage.browse) and shows it; then runs `then` after the
    /// listing. `first`: a folder that is gone falls back to the root, with
    /// the banner (the edited account's folder, removed on the server).
    private func browse(_ p: String, first: Bool, then: (@MainActor () -> Void)?) {
        let params = StorageBrowseParams(target: target(path), path: p)
        setBusy(top == .signIn ? texts.signingIn : texts.loading)
        run(API.StorageBrowse.self, params) { [weak self] result in
            guard let self else { return }
            self.setBusy("")
            switch result {
            case .failure(let e):
                if first, !p.isEmpty, (e as? RPCError)?.code == .remoteFolderNotFound {
                    let gone = WebStorage.failureOf(.browse, e).banner
                    self.browse("", first: false) { [weak self] in
                        then?()
                        self?.showError(gone, .none)
                    }
                    return
                }
                self.fail(.browse, e)
            case .success(let res):
                self.listed(p, res)
                then?()
                if self.editing == nil && p.isEmpty && !self.suggestLooked {
                    self.suggestLooked = true
                    if self.folders.contains(where: { $0.path == WebStorage.suggestedFolder }) {
                        self.browse(WebStorage.suggestedFolder, first: false, then: nil)
                    }
                }
            }
        }
    }

    /// Takes the folders of `p`: only those directly in it, at most
    /// `maxStorageFolders`, their names cleaned.
    private func listed(_ p: String, _ res: StorageBrowseResult) {
        var res = res
        path = p
        folders = []
        for f in res.folders {
            if folders.count == API.Limits.maxStorageFolders {
                res.truncated = true
                break
            }
            if f.path.isEmpty || WebStorage.parent(f.path) != p || f.path == p || !WebStorage.validPath(f.path) {
                continue
            }
            folders.append(WebStorage.Folder(name: WebStorage.cleanName(f.name), path: f.path))
        }
        listing = res
    }

    /// Makes `p` (storage.createFolder) and opens it.
    private func create(_ p: String) {
        clearError()
        let params = StorageCreateFolderParams(target: target(path), path: p)
        setBusy(texts.creating)
        run(API.StorageCreateFolder.self, params) { [weak self] result in
            guard let self else { return }
            self.setBusy("")
            if case .failure(let e) = result {
                var f = WebStorage.failureOf(.create, e)
                if f.field == .none {
                    f.field = .newFolder
                }
                self.failWith(f, e)
                return
            }
            self.log.info("storage folder created")
            self.newName = ""
            self.browse(p, first: false, then: nil)
        }
        changed()
    }

    /// storage.test of `t`; `then` runs after it passed.
    private func test(_ t: StorageTarget, then: @escaping @MainActor () -> Void) {
        setBusy(texts.testing)
        run(API.StorageTest.self, t) { [weak self] result in
            guard let self else { return }
            self.setBusy("")
            if case .failure(let e) = result {
                self.fail(.test, e)
                return
            }
            then()
        }
    }

    /// account.add, or account.update when editing, of `cfg`.
    private func save(_ cfg: AccountConfig) {
        let creds = fresh ? credentials : Credentials()
        setBusy(editing != nil ? texts.saving : texts.adding)
        if let editing {
            let id = editing.id
            let params = AccountUpdateParams(accountId: id, config: cfg, credentials: creds)
            run(API.AccountUpdate.self, params, timeout: Self.saveTimeout) { [weak self] result in
                switch result {
                case .success: self?.saved(id, cfg, nil)
                case .failure(let e): self?.saved(id, cfg, e)
                }
            }
            return
        }
        run(API.AccountAdd.self, AccountAddParams(config: cfg, credentials: creds), timeout: Self.saveTimeout) {
            [weak self] result in
            switch result {
            case .success(let res) where res.accountId.rawValue.isEmpty:
                self?.saved(res.accountId, cfg, RPCError(code: .serverError, message: "no account id"))
            case .success(let res):
                self?.saved(res.accountId, cfg, nil)
            case .failure(let e):
                self?.saved("", cfg, e)
            }
        }
    }

    private func saved(_ id: AccountID, _ cfg: AccountConfig, _ error: (any Error)?) {
        setBusy("")
        if let error {
            fail(.save, error)
            return
        }
        log.info("storage account saved, edit \(self.editing != nil)")
        // A login session is consumed by the account; the edited account
        // now is what was saved.
        session = ""
        sessionUser = ""
        password = ""
        if editing != nil {
            editing?.config = cfg
            pin = storedPin
        }
        stored = true
        onDone?(id, cfg)
    }

    // MARK: Configuration

    /// Credentials given in this assistant: a complete browser sign-in or a
    /// typed password.
    private var fresh: Bool {
        (!manual && !session.isEmpty) || (manual && !password.isEmpty)
    }

    private var credentials: Credentials {
        if !manual && !session.isEmpty {
            return Credentials(storageSession: session)
        }
        return Credentials(password: password)
    }

    /// The login name the credentials belong to.
    private var username: String {
        if !manual && !session.isEmpty {
            return sessionUser
        }
        return Jira.trimSpace(user)
    }

    /// The edited account's pin.
    private var storedPin: String {
        editing?.config.storage?.certificateSha256 ?? ""
    }

    /// A user name other than the edited account's (always when adding):
    /// the stored password never goes to another user.
    private var userChanged: Bool {
        guard let sc = editing?.config.storage else { return true }
        return username != sc.username
    }

    /// The account's storage block with `folder`.
    private func storageConfig(_ folder: String) -> StorageConfig {
        var sc = editing?.config.storage ?? StorageConfig(provider: "", serverUrl: "", username: "")
        if let d = detected {
            sc.provider = d.provider
            sc.serverUrl = d.serverUrl
        }
        let u = username
        if u != sc.username {
            // The user id is the daemon's, of the user name it was read for.
            sc.username = u
            sc.userId = ""
        }
        sc.folder = folder
        sc.certificateSha256 = pin
        return sc
    }

    /// The account's configuration with `folder`.
    private func accountConfig(_ folder: String) -> AccountConfig {
        let sc = storageConfig(folder)
        // The daemon requires a name; an empty field means its placeholder.
        var n = Jira.trimSpace(name)
        if n.isEmpty {
            n = host
        }
        if let editing {
            var cfg = editing.config
            cfg.name = n
            cfg.storage = sc
            return cfg
        }
        return AccountConfig(name: n, email: "", kind: .storage, storage: sc)
    }

    /// The server of storage.browse, createFolder and test: the stored
    /// account while editing with its credentials and pin, else the
    /// configuration with the credentials given here.
    private func target(_ folder: String) -> StorageTarget {
        if let editing, !fresh, pin == storedPin {
            return StorageTarget(accountId: editing.id.rawValue)
        }
        return StorageTarget(config: storageConfig(folder), credentials: credentials)
    }

    // MARK: Helpers

    private var top: Page { pages[pages.count - 1] }
    private var busy: Bool { !progress.isEmpty }

    private var host: String {
        WebStorage.hostOf(detected?.serverUrl ?? server)
    }

    /// The row that creates the suggested folder: the root listed whole
    /// without it.
    private var offersSuggested: Bool {
        guard let listing else { return false }
        return path.isEmpty && !listing.truncated && !folders.contains { $0.path == WebStorage.suggestedFolder }
    }

    /// A path `open` may show: a listed folder, a part of the path shown
    /// (the root included), or the folder shown.
    private func reachable(_ p: String) -> Bool {
        if p == path || p.isEmpty {
            return true
        }
        if folders.contains(where: { $0.path == p }) {
            return true
        }
        return path.hasPrefix(p + "/")
    }

    private func push(_ p: Page) {
        if let i = pages.firstIndex(of: p) {
            pages = Array(pages[...i])
        } else {
            pages.append(p)
        }
    }

    private func popTo(_ p: Page) {
        if let i = pages.firstIndex(of: p) {
            pages = Array(pages[...i])
        }
    }

    private func setBusy(_ text: String) {
        progress = text
    }

    private func showError(_ text: String, _ field: Field) {
        errText = text
        errField = field
        errPage = top
        trust = nil
    }

    private func clearError() {
        errText = ""
        errField = .none
        trust = nil
    }

    /// A failed step: its banner (the general sentence when the step has
    /// none), the field flagged, Trust Certificate… for a certificate that
    /// may be trusted.
    private func fail(_ step: WebStorage.Step, _ error: any Error) {
        failWith(WebStorage.failureOf(step, error), error)
    }

    private func failWith(_ f: WebStorage.Failure, _ error: any Error) {
        let e = error as? RPCError
        log.info("storage assistant step failed: \(e?.code.rawValue ?? 0)")
        var banner = f.banner
        if banner.isEmpty {
            banner = errorText(f.what, error)
        }
        showError(banner, f.field)
        trust = trustable(e)
    }

    /// The TLS problem the assistant may offer to trust: an https server, a
    /// certificate the system refused or one other than the pinned (never a
    /// connection failure), and not the pinned one.
    private func trustable(_ e: RPCError?) -> CertTrust.Problem? {
        guard let e, e.code == .tlsError else { return nil }
        let s = detected?.serverUrl ?? Jira.trimSpace(server)
        if s.contains("://") && !s.lowercased().hasPrefix("https://") {
            return nil
        }
        guard let p = CertTrust.details(e), let cert = p.cert, p.category != .connection, cert.sha256 != pin else {
            return nil
        }
        return p
    }

    /// Ends a browser sign-in under way or complete.
    private func dropSession() {
        cancelLogin(pending)
        cancelLogin(session)
        pending = ""
        session = ""
        sessionUser = ""
        waiting = false
    }

    /// Ends a login session in the daemon; nothing waits for it.
    private func cancelLogin(_ id: String) {
        if id.isEmpty {
            return
        }
        let caller = caller
        Task {
            _ = try? await caller.call(API.StorageLoginCancel.self, StorageSessionParams(sessionId: id), timeout: nil)
        }
    }

    /// Calls `method` and runs `done` with its result on the main actor,
    /// unless the assistant closed or another call started since.
    private func run<M: RPCMethod>(
        _ method: M.Type, _ params: M.Params, timeout: Duration? = nil,
        _ done: @escaping @MainActor (Result<M.Result, any Error>) -> Void
    ) {
        op += 1
        let current = op
        let caller = caller
        Task { [weak self] in
            let result: Result<M.Result, any Error>
            do {
                result = .success(try await caller.call(method, params, timeout: timeout))
            } catch {
                result = .failure(error)
            }
            guard let self, !self.closed, current == self.op else { return }
            done(result)
            self.changed()
        }
    }

    private func changed() {
        if !closed {
            onChange?()
        }
    }
}
