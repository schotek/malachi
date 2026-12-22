// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The texts and the pure rules of the web storage assistant (docs/api.md
// §4.24, docs/plans/web-storage.md §2.2): a 1:1 port of
// ui/internal/storagectl text.go and folder.go, tests included
// (WebStorageTests). The flow is `StorageWizardController`.

import Darwin
import Foundation

/// The web storage assistant's texts and rules (Go storagectl).
public enum WebStorage {
    /// storagectl.SuggestedFolder: the folder proposed in the server's file
    /// root, the application's name, never translated.
    public static let suggestedFolder = "Malachi Mail"

    /// storagectl.ServerPlaceholder: an address, not a text to translate.
    public static let serverPlaceholder = "https://cloud.example.com" // macOS-only string (an address, the same in every language)

    /// storagectl.Strings: the fixed texts of the assistant.
    public struct Strings: Sendable, Equatable {
        public var title = "", editTitle = ""

        // The server page.
        public var serverTitle = "", serverLabel = "", serverHint = "", serverHTTPS = ""
        public var next = "", contacting = ""

        // The sign-in page.
        public var signInTitle = "", signInWithBrowser = "", signInHint = "", useAppPassword = "", useBrowser = ""
        public var appPasswordHint = "", usernameLabel = "", passwordLabel = "", appPasswordLabel = ""
        public var keepPassword = "", passwordPrompt = "", nameLabel = "", continueLabel = "", signingIn = ""
        public var waitingForBrowser = "", cancel = "", signInAgain = ""

        // The folder page.
        public var folderTitle = "", root = "", up = "", newFolder = "", newFolderTitle = "", newFolderName = ""
        public var create = "", noSubfolders = "", loading = "", creating = "", useFolder = "", save = ""
        public var testing = "", adding = "", saving = ""
        /// The sentence under the folder: the server itself does not keep
        /// Malachi Mail inside the folder (Nextcloud, WebDAV).
        public var unrestricted = ""

        // The certificate.
        public var trustCertificate = "", certificatePinned = ""

        /// The line after the browser sign-in with the login name the server
        /// reported (cleaned by the caller).
        public func signedInAs(_ name: String) -> String {
            L10n.T("Signed in as %s", name)
        }

        /// The row that creates `suggestedFolder` in the root.
        public func createSuggested(_ name: String) -> String {
            L10n.T("Create the Folder “%s”", name)
        }
    }

    /// storagectl.Texts.
    public static func texts() -> Strings {
        var s = Strings()
        s.title = L10n.T("Add Web Storage")
        s.editTitle = L10n.T("Edit Web Storage")

        s.serverTitle = L10n.T("Server")
        s.serverLabel = L10n.T("Server Address")
        s.serverHint = L10n.T("The address of your Nextcloud, or of a folder on a WebDAV server")
        s.serverHTTPS = L10n.T("Use an address that starts with https://")
        s.next = L10n.T("Next")
        s.contacting = L10n.T("Contacting the server…")

        s.signInTitle = L10n.T("Sign In")
        s.signInWithBrowser = L10n.T("Sign In with Browser")
        s.signInHint = L10n.T("Nextcloud opens in your web browser and asks you to allow Malachi Mail.")
        s.useAppPassword = L10n.T("Enter an app password instead")
        s.useBrowser = L10n.T("Sign in with the browser instead")
        s.appPasswordHint = L10n.T("Create an app password in Nextcloud under Settings → Security.")
        s.usernameLabel = L10n.T("User Name")
        s.passwordLabel = L10n.T("Password")
        s.appPasswordLabel = L10n.T("App Password")
        s.keepPassword = L10n.T("Leave empty to keep the stored password")
        s.passwordPrompt = L10n.T("Enter the password for this user name.")
        s.nameLabel = L10n.T("Account Name")
        s.continueLabel = L10n.T("Continue")
        s.signingIn = L10n.T("Signing in…")
        s.waitingForBrowser = L10n.T("Waiting for the sign-in in the browser…")
        s.cancel = L10n.T("Cancel")
        s.signInAgain = L10n.T("Sign In Again")

        s.folderTitle = L10n.T("Choose a Folder")
        s.root = L10n.T("Files")
        s.up = L10n.T("Up One Level")
        s.newFolder = L10n.T("New Folder…")
        s.newFolderTitle = L10n.T("New Folder")
        s.newFolderName = L10n.T("Name")
        s.create = L10n.T("Create")
        s.noSubfolders = L10n.T("No folders here")
        s.loading = L10n.T("Loading folders…")
        s.creating = L10n.T("Creating the folder…")
        s.useFolder = L10n.T("Use This Folder")
        s.save = L10n.T("Save")
        s.testing = L10n.T("Testing the folder…")
        s.adding = L10n.T("Adding the account…")
        s.saving = L10n.T("Saving…")
        s.unrestricted = L10n.T("Malachi Mail writes only into this folder. The server itself does not restrict the access.")

        s.trustCertificate = L10n.T("Trust Certificate…")
        s.certificatePinned = L10n.T("The server's certificate is trusted by its fingerprint.")
        return s
    }

    /// storagectl.TruncatedText: the line under a folder list the daemon cut
    /// at `n` folders.
    public static func truncatedText(_ n: Int) -> String {
        L10n.N("Only the first %d folder is shown.", "Only the first %d folders are shown.", n)
    }

    // MARK: Failures

    /// storagectl.Step: what failed; the user's sentence depends on it.
    public enum Step: Sendable, Equatable {
        case detect
        /// The browser sign-in (storage.loginStart, storage.loginWait).
        case signIn
        /// storage.browse, also the check of a typed password.
        case browse
        /// storage.createFolder.
        case create
        /// storage.test.
        case test
        /// account.add, account.update.
        case save
    }

    /// storagectl.Field: a field the assistant flags.
    public enum Field: Sendable, Equatable {
        case none, server, username, password, newFolder
    }

    /// storagectl.Failure: the banner and the field to flag after a failed
    /// call. An empty `banner` means the client's general sentence
    /// (`rpcErrorText`) with `what`.
    public struct Failure: Sendable, Equatable {
        public var banner = ""
        public var field = Field.none
        public var what = ""
    }

    /// storagectl.FailureOf: a failed step worded by the error's code
    /// (docs/api.md §2, §4.24). Anything it does not know gets the general
    /// sentence. A call that timed out on this side (`ClientError.timeout`)
    /// is Go's context.DeadlineExceeded.
    public static func failureOf(_ step: Step, _ error: (any Error)?) -> Failure {
        var f = Failure(what: whatOf(step))
        if case .timeout? = error as? RPCClient.ClientError {
            f.banner = L10n.T("The server did not answer in time. Try again.")
            return f
        }
        guard let e = error as? RPCError else { return f }
        switch e.code {
        case .authFailed, .authRequired:
            if step == .signIn {
                f.banner = L10n.T("The server refused the sign-in.")
            } else {
                f.banner = L10n.T("The server refused the user name or password.")
                f.field = .password
            }
        case .remoteFolderNotFound:
            f.banner = L10n.T("The folder does not exist on the server. Choose another one.")
        case .remoteAccessDenied:
            f.banner = L10n.T("The server does not allow this account to use the folder.")
        case .remoteQuotaExceeded:
            f.banner = L10n.T("The storage on the server is full.")
        case .tlsError:
            f.field = .server
            if let p = CertTrust.details(e), p.category == .connection {
                f.banner = L10n.T("A secure connection to the server failed.")
            } else {
                f.banner = L10n.T("The server's certificate is not trusted.")
            }
        case .networkError, .offline:
            f.banner = L10n.T("The server cannot be reached. Check the address and your connection.")
            f.field = .server
        case .serverTimeout, .cancelled:
            if step == .signIn {
                f.banner = L10n.T("The sign-in in the browser expired. Start it again.")
            } else {
                f.banner = L10n.T("The server did not answer in time. Try again.")
            }
        case .serverError:
            f.banner = L10n.T("The server answered with an error. Try again later.")
        case .conflict:
            if step == .save {
                f.banner = L10n.T("This folder is already connected to Malachi Mail.")
            }
        case .invalidArgument:
            if step == .detect {
                f.banner = L10n.T("No Nextcloud or WebDAV server was found at this address.")
                f.field = .server
            }
        default:
            break
        }
        return f
    }

    /// storagectl.whatOf: the step's action for the general sentence.
    static func whatOf(_ step: Step) -> String {
        switch step {
        case .detect:
            return L10n.T("Contacting the server")
        case .signIn, .browse:
            return L10n.T("Signing in to the server")
        case .create:
            return L10n.T("Creating the folder")
        case .test:
            return L10n.T("Testing the folder")
        case .save:
            return L10n.T("Saving the account")
        }
    }

    /// storagectl.nameTexts: the problems of a new folder's name.
    static func nameTexts() -> (invalid: String, slash: String, long: String) {
        (L10n.T("This name cannot be used for a folder."),
         L10n.T("A folder name cannot contain / or \\."),
         L10n.T("This name is too long."))
    }

    // MARK: Folders

    /// storagectl.Folder: a folder of the list, its name as shown (cleaned)
    /// and its path relative to the file root as the daemon gave it.
    public struct Folder: Sendable, Equatable {
        public var name: String
        public var path: String

        public init(name: String, path: String) {
            self.name = name
            self.path = path
        }
    }

    /// storagectl.Crumb: a part of the path above the list, with the path
    /// that opens it.
    public struct Crumb: Sendable, Equatable {
        public var name: String
        public var path: String

        public init(name: String, path: String) {
            self.name = name
            self.path = path
        }
    }

    /// storagectl.CleanName: a name from the server as shown, one line of
    /// plain text without control, format or bidi characters, at most
    /// `maxStorageNameBytes`; "…" when nothing is left.
    public static func cleanName(_ s: String) -> String {
        let c = Board.cleanLine(s, max: API.Limits.maxStorageNameBytes)
        return c.isEmpty ? "…" : c
    }

    /// The segments of a path, empty ones kept (Go strings.Split).
    private static func segments(_ path: String) -> [String] {
        path.split(separator: "/", omittingEmptySubsequences: false).map(String.init)
    }

    /// storagectl.Crumbs: the parts of `path`, the root first.
    public static func crumbs(_ path: String, root: String) -> [Crumb] {
        var out = [Crumb(name: root, path: "")]
        if path.isEmpty {
            return out
        }
        let segs = segments(path)
        for i in segs.indices {
            out.append(Crumb(name: cleanName(segs[i]), path: segs[...i].joined(separator: "/")))
        }
        return out
    }

    /// storagectl.Parent: the folder above `path` ("" for a folder in the
    /// root and for the root).
    public static func parent(_ path: String) -> String {
        guard let i = path.lastIndex(of: "/") else { return "" }
        return String(path[..<i])
    }

    /// storagectl.Join: the path of `name` in `parent`.
    public static func join(_ parent: String, _ name: String) -> String {
        parent.isEmpty ? name : parent + "/" + name
    }

    /// storagectl.DisplayPath: "/" for the root, else the path with its
    /// names cleaned.
    public static func displayPath(_ path: String) -> String {
        if path.isEmpty {
            return "/"
        }
        return segments(path).map(cleanName).joined(separator: "/")
    }

    /// storagectl.CheckFolderName: a new folder's name typed in `parent`
    /// checked by the daemon's rules of a path segment. Empty (after
    /// trimming) is not ok without a problem; ".", "..", control and format
    /// characters, "/" and "\", a name over `maxStorageSegmentBytes` and a
    /// path over `maxStoragePathBytes` are refused. A Swift string is valid
    /// UTF-8 already (Go's check of it has nothing to find here).
    public static func checkFolderName(_ parent: String, _ raw: String) -> (path: String, ok: Bool, problem: String) {
        let t = nameTexts()
        let name = Jira.trimSpace(raw)
        if name.isEmpty {
            return ("", false, "")
        }
        if name == "." || name == ".." {
            return ("", false, t.invalid)
        }
        if name.contains("/") || name.contains("\\") {
            return ("", false, t.slash)
        }
        for r in name.unicodeScalars {
            let cat = r.properties.generalCategory
            if cat == .control || cat == .format {
                return ("", false, t.invalid)
            }
        }
        if name.utf8.count > API.Limits.maxStorageSegmentBytes {
            return ("", false, t.long)
        }
        let path = join(parent, name)
        if path.utf8.count > API.Limits.maxStoragePathBytes {
            return ("", false, t.long)
        }
        return (path, true, "")
    }

    /// storagectl.CheckServer: ok once something is typed; an http address
    /// outside this computer is refused with `serverHTTPS` (the daemon
    /// refuses it too: a password never goes unencrypted over the network).
    public static func checkServer(_ raw: String) -> (ok: Bool, problem: String) {
        let s = Jira.trimSpace(raw)
        if s.isEmpty {
            return (false, "")
        }
        if s.utf8.count >= 7, s.prefix(7).lowercased() == "http://" {
            guard let u = Jira.parseURL(s), loopback(u.hostname) else {
                return (false, L10n.T("Use an address that starts with https://"))
            }
        }
        return (true, "")
    }

    /// storagectl.loopback: "localhost" or a loopback IP address
    /// (net.ParseIP, IsLoopback).
    static func loopback(_ host: String) -> Bool {
        if host.lowercased() == "localhost" {
            return true
        }
        var v4 = in_addr()
        if inet_pton(AF_INET, host, &v4) == 1 {
            return withUnsafeBytes(of: &v4) { $0.first == 127 }
        }
        var v6 = in6_addr()
        if inet_pton(AF_INET6, host, &v6) == 1 {
            return withUnsafeBytes(of: &v6) { bytes -> Bool in
                let b = Array(bytes)
                if b == [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1] {
                    return true
                }
                // An IPv4-mapped address (::ffff:127.0.0.1) is its IPv4.
                return b[0..<10].allSatisfy { $0 == 0 } && b[10] == 0xFF && b[11] == 0xFF && b[12] == 127
            }
        }
        return false
    }

    /// storagectl.hostOf: the lowercase host of a server address, typed or
    /// normalised; "" when it is none.
    public static func hostOf(_ raw: String) -> String {
        var s = Jira.trimSpace(raw)
        if !s.contains("://") {
            s = "https://" + s
        }
        guard let u = Jira.parseURL(s) else { return "" }
        return u.hostname.lowercased()
    }

    /// storagectl.validPath: a path by the daemon's rules: segments that are
    /// not empty, "." or "..", none longer than `maxStorageSegmentBytes`,
    /// with no backslash or control character.
    static func validPath(_ p: String) -> Bool {
        if p.utf8.count > API.Limits.maxStoragePathBytes {
            return false
        }
        for s in segments(p) {
            if s.isEmpty || s == "." || s == ".." || s.utf8.count > API.Limits.maxStorageSegmentBytes || s.contains("\\") {
                return false
            }
            for r in s.unicodeScalars where r.value < 0x20 || r.value == 0x7F {
                return false
            }
        }
        return true
    }

    /// storagectl.openable: an address the browser may be sent to, http or
    /// https with a host.
    public static func openable(_ s: String) -> Bool {
        guard let u = Jira.parseURL(s), !u.host.isEmpty else { return false }
        return u.scheme == "https" || u.scheme == "http"
    }

    /// storagectl.product: "Nextcloud 30.0.2" of what storage.detect found,
    /// cleaned; "" when the server named nothing.
    static func product(_ d: StorageDetectResult) -> String {
        let p = Board.cleanLine(d.productName, max: 64)
        let v = Board.cleanLine(d.version, max: 32)
        if p.isEmpty {
            return ""
        }
        return v.isEmpty ? p : p + " " + v
    }
}
