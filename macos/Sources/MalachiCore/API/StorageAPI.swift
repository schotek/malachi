// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Web storage accounts (docs/api.md §4.24; backend/pkg/api/storage.go; the
// design is docs/plans/web-storage.md): one folder of a Nextcloud or of
// another WebDAV server that the daemon reads and writes only inside. Not
// to be confused with system.storage (`Storage.swift`), the disk space of
// the local store. Every name a server reports (folder names, the product
// and its version, the login name) is untrusted display text: show it with
// `stringValue` / plain text only.

import Foundation

// MARK: Account

/// api.StorageProvider: what kind of server a storage account is.
public struct StorageProvider: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    /// A Nextcloud: signs in in the browser (Login Flow v2) or with an app
    /// password.
    public static let nextcloud: StorageProvider = "nextcloud"
    /// Any other WebDAV server: a user name and password.
    public static let webdav: StorageProvider = "webdav"
}

/// api.StorageConfig: the `storage` block of an account of kind `storage`
/// (its password is in the daemon's keyring: `Credentials.password`, or
/// the app password of a `Credentials.storageSession`). Empty strings and
/// false stand for the fields Go leaves out.
public struct StorageConfig: Codable, Sendable, Equatable {
    public var provider: StorageProvider
    /// Normalised by `storage.detect`: https (http only for this
    /// computer), no user info, query or fragment, no trailing slash.
    public var serverUrl: String
    /// The login name the password belongs to.
    public var username: String
    /// Set by the daemon (a Nextcloud's user id, which may differ from the
    /// login name); clients leave it as they got it, "" for another user.
    public var userId: String
    /// The folder relative to the server's file root, "" the root itself.
    public var folder: String
    /// Set by the daemon when the password is an app password.
    public var appPassword: Bool
    /// The pinned SHA-256 of the server's certificate (64 lowercase hex);
    /// "" none.
    public var certificateSha256: String

    public init(
        provider: StorageProvider, serverUrl: String, username: String, userId: String = "", folder: String = "",
        appPassword: Bool = false, certificateSha256: String = ""
    ) {
        self.provider = provider
        self.serverUrl = serverUrl
        self.username = username
        self.userId = userId
        self.folder = folder
        self.appPassword = appPassword
        self.certificateSha256 = certificateSha256
    }

    private enum CodingKeys: String, CodingKey {
        case provider, serverUrl, username, userId, folder, appPassword, certificateSha256
    }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        provider = try c.decodeIfPresent(StorageProvider.self, forKey: .provider) ?? ""
        serverUrl = try c.decodeIfPresent(String.self, forKey: .serverUrl) ?? ""
        username = try c.decodeIfPresent(String.self, forKey: .username) ?? ""
        userId = try c.decodeIfPresent(String.self, forKey: .userId) ?? ""
        folder = try c.decodeIfPresent(String.self, forKey: .folder) ?? ""
        appPassword = try c.decodeIfPresent(Bool.self, forKey: .appPassword) ?? false
        certificateSha256 = try c.decodeIfPresent(String.self, forKey: .certificateSha256) ?? ""
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(provider, forKey: .provider)
        try c.encode(serverUrl, forKey: .serverUrl)
        try c.encode(username, forKey: .username)
        if !userId.isEmpty {
            try c.encode(userId, forKey: .userId)
        }
        try c.encode(folder, forKey: .folder)
        if appPassword {
            try c.encode(appPassword, forKey: .appPassword)
        }
        if !certificateSha256.isEmpty {
            try c.encode(certificateSha256, forKey: .certificateSha256)
        }
    }
}

// MARK: storage.detect

/// api.StorageDetectParams: an address as typed ("cloud.example.com" is
/// https://cloud.example.com).
public struct StorageDetectParams: Codable, Sendable, Equatable {
    public var serverUrl: String
    public var certificateSha256: String

    public init(serverUrl: String, certificateSha256: String = "") {
        self.serverUrl = serverUrl
        self.certificateSha256 = certificateSha256
    }

    private enum CodingKeys: String, CodingKey { case serverUrl, certificateSha256 }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        serverUrl = try c.decodeIfPresent(String.self, forKey: .serverUrl) ?? ""
        certificateSha256 = try c.decodeIfPresent(String.self, forKey: .certificateSha256) ?? ""
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(serverUrl, forKey: .serverUrl)
        if !certificateSha256.isEmpty {
            try c.encode(certificateSha256, forKey: .certificateSha256)
        }
    }
}

/// api.StorageDetectResult: what the server is. `productName` and
/// `version` are untrusted display text, "" when the server named none.
public struct StorageDetectResult: Codable, Sendable, Equatable {
    public var provider: StorageProvider
    /// Normalised, as `StorageConfig.serverUrl`.
    public var serverUrl: String
    /// The server signs in in the browser (`storage.loginStart`).
    public var loginFlow: Bool
    public var productName: String
    public var version: String

    public init(
        provider: StorageProvider, serverUrl: String, loginFlow: Bool, productName: String = "", version: String = ""
    ) {
        self.provider = provider
        self.serverUrl = serverUrl
        self.loginFlow = loginFlow
        self.productName = productName
        self.version = version
    }

    private enum CodingKeys: String, CodingKey { case provider, serverUrl, loginFlow, productName, version }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        provider = try c.decodeIfPresent(StorageProvider.self, forKey: .provider) ?? ""
        serverUrl = try c.decodeIfPresent(String.self, forKey: .serverUrl) ?? ""
        loginFlow = try c.decodeIfPresent(Bool.self, forKey: .loginFlow) ?? false
        productName = try c.decodeIfPresent(String.self, forKey: .productName) ?? ""
        version = try c.decodeIfPresent(String.self, forKey: .version) ?? ""
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(provider, forKey: .provider)
        try c.encode(serverUrl, forKey: .serverUrl)
        try c.encode(loginFlow, forKey: .loginFlow)
        if !productName.isEmpty {
            try c.encode(productName, forKey: .productName)
        }
        if !version.isEmpty {
            try c.encode(version, forKey: .version)
        }
    }
}

// MARK: The browser sign-in

/// api.StorageLoginStartParams: a server that `storage.detect` found with
/// `loginFlow`.
public typealias StorageLoginStartParams = StorageDetectParams

/// api.StorageLoginStartResult: the session and the address the client
/// opens in the web browser (http or https on the server's origin).
public struct StorageLoginStartResult: Codable, Sendable, Equatable {
    public var sessionId: String
    public var loginUrl: String

    public init(sessionId: String, loginUrl: String) {
        self.sessionId = sessionId
        self.loginUrl = loginUrl
    }

    private enum CodingKeys: String, CodingKey { case sessionId, loginUrl }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        sessionId = try c.decodeIfPresent(String.self, forKey: .sessionId) ?? ""
        loginUrl = try c.decodeIfPresent(String.self, forKey: .loginUrl) ?? ""
    }
}

/// api.StorageLoginWaitParams, api.StorageLoginCancelParams: one session.
public struct StorageSessionParams: Codable, Sendable, Equatable {
    public var sessionId: String

    public init(sessionId: String) {
        self.sessionId = sessionId
    }
}

/// api.StorageLoginWaitResult: `done` false after at most 60 seconds (the
/// client waits again); `username` is the login name of a complete
/// session (untrusted display text).
public struct StorageLoginWaitResult: Codable, Sendable, Equatable {
    public var done: Bool
    public var username: String

    public init(done: Bool, username: String = "") {
        self.done = done
        self.username = username
    }

    private enum CodingKeys: String, CodingKey { case done, username }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        done = try c.decodeIfPresent(Bool.self, forKey: .done) ?? false
        username = try c.decodeIfPresent(String.self, forKey: .username) ?? ""
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(done, forKey: .done)
        if !username.isEmpty {
            try c.encode(username, forKey: .username)
        }
    }
}

// MARK: The folder

/// api.StorageTarget: the server of `storage.browse`, `storage.createFolder`
/// and `storage.test`, in one of three forms: `accountId` alone (the stored
/// account); `config` with `credentials` (not stored yet); `accountId` with
/// `config` (the edited configuration of a stored account; without
/// credentials the stored password, only while the provider, server, user
/// name and pin are the account's). Its fields are those of the params it
/// is part of (Go embeds it).
public struct StorageTarget: Codable, Sendable, Equatable {
    /// "" none.
    public var accountId: String
    public var config: StorageConfig?
    public var credentials: Credentials?

    public init(accountId: String = "", config: StorageConfig? = nil, credentials: Credentials? = nil) {
        self.accountId = accountId
        self.config = config
        self.credentials = credentials
    }

    private enum CodingKeys: String, CodingKey { case accountId, config, credentials }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        accountId = try c.decodeIfPresent(String.self, forKey: .accountId) ?? ""
        config = try c.decodeIfPresent(StorageConfig.self, forKey: .config)
        credentials = try c.decodeIfPresent(Credentials.self, forKey: .credentials)
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        if !accountId.isEmpty {
            try c.encode(accountId, forKey: .accountId)
        }
        try c.encodeIfPresent(config, forKey: .config)
        try c.encodeIfPresent(credentials, forKey: .credentials)
    }
}

/// api.StorageBrowseParams and api.StorageCreateFolderParams: the target
/// and a path relative to the file root (not to `StorageConfig.folder`).
/// The target's fields sit beside `path` in one object.
public struct StoragePathParams: Codable, Sendable, Equatable {
    public var target: StorageTarget
    public var path: String

    public init(target: StorageTarget, path: String) {
        self.target = target
        self.path = path
    }

    private enum CodingKeys: String, CodingKey { case path }

    public init(from decoder: any Decoder) throws {
        target = try StorageTarget(from: decoder)
        let c = try decoder.container(keyedBy: CodingKeys.self)
        path = try c.decodeIfPresent(String.self, forKey: .path) ?? ""
    }

    public func encode(to encoder: any Encoder) throws {
        try target.encode(to: encoder)
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(path, forKey: .path)
    }
}

public typealias StorageBrowseParams = StoragePathParams
public typealias StorageCreateFolderParams = StoragePathParams

/// api.StorageTestParams: the target alone.
public typealias StorageTestParams = StorageTarget

/// api.StorageFolder: a folder `storage.browse` found. `name` is untrusted
/// display text; `path` (relative to the file root) goes back in the calls.
public struct StorageFolder: Codable, Sendable, Equatable {
    public var name: String
    public var path: String

    public init(name: String, path: String) {
        self.name = name
        self.path = path
    }

    private enum CodingKeys: String, CodingKey { case name, path }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        name = try c.decodeIfPresent(String.self, forKey: .name) ?? ""
        path = try c.decodeIfPresent(String.self, forKey: .path) ?? ""
    }
}

/// api.StorageBrowseResult: the folders directly in `path`, sorted by name;
/// `truncated` when there were more than `API.Limits.maxStorageFolders`.
public struct StorageBrowseResult: Codable, Sendable, Equatable {
    public var path: String
    public var folders: [StorageFolder]
    public var truncated: Bool

    public init(path: String, folders: [StorageFolder] = [], truncated: Bool = false) {
        self.path = path
        self.folders = folders
        self.truncated = truncated
    }

    private enum CodingKeys: String, CodingKey { case path, folders, truncated }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        path = try c.decodeIfPresent(String.self, forKey: .path) ?? ""
        folders = try c.decodeIfPresent([StorageFolder].self, forKey: .folders) ?? []
        truncated = try c.decodeIfPresent(Bool.self, forKey: .truncated) ?? false
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(path, forKey: .path)
        try c.encode(folders, forKey: .folders)
        if truncated {
            try c.encode(truncated, forKey: .truncated)
        }
    }
}

/// api.StorageCreateFolderResult: the folder made (or found).
public struct StorageCreateFolderResult: Codable, Sendable, Equatable {
    public var path: String

    public init(path: String) {
        self.path = path
    }

    private enum CodingKeys: String, CodingKey { case path }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        path = try c.decodeIfPresent(String.self, forKey: .path) ?? ""
    }
}

// MARK: Methods

extension API {
    /// What a server is (one anonymous question; 20 s).
    public enum StorageDetect: RPCMethod {
        public typealias Params = StorageDetectParams
        public typealias Result = StorageDetectResult
        public static let name = "storage.detect"
        public static let timeout: Duration = .seconds(20)
    }

    /// Starts the browser sign-in of a Nextcloud.
    public enum StorageLoginStart: RPCMethod {
        public typealias Params = StorageLoginStartParams
        public typealias Result = StorageLoginStartResult
        public static let name = "storage.loginStart"
        public static let timeout: Duration = .seconds(20)
    }

    /// Waits for the browser sign-in; the daemon answers within 60 s.
    public enum StorageLoginWait: RPCMethod {
        public typealias Params = StorageSessionParams
        public typealias Result = StorageLoginWaitResult
        public static let name = "storage.loginWait"
        public static let timeout: Duration = .seconds(75)
    }

    /// Ends a login session; an unknown one is no error.
    public enum StorageLoginCancel: RPCMethod {
        public typealias Params = StorageSessionParams
        public typealias Result = EmptyResult
        public static let name = "storage.loginCancel"
        public static let timeout: Duration = .seconds(10)
    }

    public enum StorageBrowse: RPCMethod {
        public typealias Params = StorageBrowseParams
        public typealias Result = StorageBrowseResult
        public static let name = "storage.browse"
        public static let timeout: Duration = .seconds(30)
    }

    public enum StorageCreateFolder: RPCMethod {
        public typealias Params = StorageCreateFolderParams
        public typealias Result = StorageCreateFolderResult
        public static let name = "storage.createFolder"
        public static let timeout: Duration = .seconds(30)
    }

    /// Writes a small file into the folder, reads it back and deletes it.
    public enum StorageTest: RPCMethod {
        public typealias Params = StorageTestParams
        public typealias Result = EmptyResult
        public static let name = "storage.test"
        public static let timeout: Duration = .seconds(45)
    }

    /// The web storage's methods, in the order of methods.go.
    static let storageMethods: [any RPCMethod.Type] = [
        StorageDetect.self, StorageLoginStart.self, StorageLoginWait.self, StorageLoginCancel.self,
        StorageBrowse.self, StorageCreateFolder.self, StorageTest.self,
    ]
}

// MARK: Limits

extension API.Limits {
    /// pkg/api/storage.go.
    public static let maxStoragePathBytes = 1024
    public static let maxStorageSegmentBytes = 255
    public static let maxStorageFolders = 1000
    public static let maxStorageNameBytes = 255
}
