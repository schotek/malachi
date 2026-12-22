// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The sync group (docs/api.md §4.25; backend/pkg/api/syncgroup.go; the
// design is docs/plans/instance-sync.md): the instances of the user share
// the board and the shared settings through a folder of a web storage
// account, encrypted with a password only the user knows. Device names,
// subjects and setting values come from other instances: plain text only.
// Passwords travel only in the params of the calls and are never logged.

import Foundation

// MARK: Enums

/// api.SyncGroupPhase.
public struct SyncGroupPhase: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    /// The instance is in no group.
    public static let none: SyncGroupPhase = "none"
    /// In a group without the key: syncGroup.unlock with the password.
    public static let locked: SyncGroupPhase = "locked"
    /// In a group and synchronising.
    public static let running: SyncGroupPhase = "running"
    /// The last round failed (`lastError`); the daemon tries again itself.
    public static let error: SyncGroupPhase = "error"
}

/// api.SyncGroupInitial: what joining does with what the instance has.
public struct SyncGroupInitial: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    /// The group's decisions win.
    public static let group: SyncGroupInitial = "group"
    /// Both are kept; differences become conflicts.
    public static let merge: SyncGroupInitial = "merge"
    /// This instance's decisions win.
    public static let local: SyncGroupInitial = "local"

    /// A known value.
    public var isValid: Bool { self == .group || self == .merge || self == .local }
}

/// api.SyncGroupEnded: why the instance is no longer in its group.
public struct SyncGroupEnded: WireEnum {
    public let rawValue: String
    public init(rawValue: String) { self.rawValue = rawValue }

    /// Another instance removed this one, or the folder is gone.
    public static let removed: SyncGroupEnded = "removed"
    /// The group got a new password (removeDevice with newPassword).
    public static let replaced: SyncGroupEnded = "replaced"
}

// MARK: Status

/// api.SyncGroupScopes: what this instance shares (board and settings
/// always). `tasks`, the local task list: absent in create and join = on,
/// absent in setScopes = unchanged; a daemon that shares tasks always
/// has it in the status.
public struct SyncGroupScopes: Codable, Sendable, Equatable, Hashable {
    public var board: Bool
    public var settings: Bool
    public var tasks: Bool?

    public init(board: Bool = false, settings: Bool = false, tasks: Bool? = nil) {
        self.board = board
        self.settings = settings
        self.tasks = tasks
    }

    /// api.SyncGroupScopes.TasksOn: the local task list is shared (absent: yes).
    public var tasksOn: Bool { tasks ?? true }

    private enum CodingKeys: String, CodingKey { case board, settings, tasks }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        board = try c.decodeIfPresent(Bool.self, forKey: .board) ?? false
        settings = try c.decodeIfPresent(Bool.self, forKey: .settings) ?? false
        tasks = try c.decodeIfPresent(Bool.self, forKey: .tasks)
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(board, forKey: .board)
        try c.encode(settings, forKey: .settings)
        try c.encodeIfPresent(tasks, forKey: .tasks)
    }
}

/// api.SyncGroupDevice: an instance of the group. `name` is foreign text.
public struct SyncGroupDevice: Codable, Sendable, Equatable {
    public var id: String
    public var name: String
    public var platform: String
    /// This instance.
    public var this: Bool
    /// When it last wrote its head; nil never.
    public var lastSeen: Date?

    public init(id: String, name: String, platform: String = "", this: Bool = false, lastSeen: Date? = nil) {
        self.id = id
        self.name = name
        self.platform = platform
        self.this = this
        self.lastSeen = lastSeen
    }

    private enum CodingKeys: String, CodingKey { case id, name, platform, this, lastSeen }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        id = try c.decodeIfPresent(String.self, forKey: .id) ?? ""
        name = try c.decodeIfPresent(String.self, forKey: .name) ?? ""
        platform = try c.decodeIfPresent(String.self, forKey: .platform) ?? ""
        this = try c.decodeIfPresent(Bool.self, forKey: .this) ?? false
        lastSeen = try c.decodeIfPresent(Date.self, forKey: .lastSeen)
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(id, forKey: .id)
        try c.encode(name, forKey: .name)
        if !platform.isEmpty { try c.encode(platform, forKey: .platform) }
        if this { try c.encode(this, forKey: .this) }
        try c.encodeIfPresent(lastSeen, forKey: .lastSeen)
    }
}

/// api.SyncGroupStatus. Empty strings, 0, false and nil stand for the
/// fields Go leaves out.
public struct SyncGroupStatus: Codable, Sendable, Equatable {
    public var phase: SyncGroupPhase
    public var storageAccountId: AccountID?
    public var groupId: String
    public var deviceId: String
    public var deviceName: String
    public var devices: [SyncGroupDevice]
    /// The group key is in the keyring until `keyExpires`.
    public var keyRemembered: Bool
    public var keyExpires: Date?
    public var lastSync: Date?
    /// The last round's failure: an error code name and a technical
    /// message, never shown as such (`SyncGroup.errorText`).
    public var lastError: String
    public var conflicts: Int
    /// Changes of other instances that wait for mail this one lacks.
    public var waiting: Int
    /// Why the instance left its group without Leave (phase none).
    public var ended: SyncGroupEnded?
    /// What this instance shares; nil out of a group or from an older
    /// daemon.
    public var scopes: SyncGroupScopes?

    public init(
        phase: SyncGroupPhase, storageAccountId: AccountID? = nil, groupId: String = "", deviceId: String = "",
        deviceName: String = "", devices: [SyncGroupDevice] = [], keyRemembered: Bool = false,
        keyExpires: Date? = nil, lastSync: Date? = nil, lastError: String = "", conflicts: Int = 0,
        waiting: Int = 0, ended: SyncGroupEnded? = nil, scopes: SyncGroupScopes? = nil
    ) {
        self.phase = phase
        self.storageAccountId = storageAccountId
        self.groupId = groupId
        self.deviceId = deviceId
        self.deviceName = deviceName
        self.devices = devices
        self.keyRemembered = keyRemembered
        self.keyExpires = keyExpires
        self.lastSync = lastSync
        self.lastError = lastError
        self.conflicts = conflicts
        self.waiting = waiting
        self.ended = ended
        self.scopes = scopes
    }

    private enum CodingKeys: String, CodingKey {
        case phase, storageAccountId, groupId, deviceId, deviceName, devices, keyRemembered, keyExpires
        case lastSync, lastError, conflicts, waiting, ended, scopes
    }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        phase = try c.decodeIfPresent(SyncGroupPhase.self, forKey: .phase) ?? SyncGroupPhase.none
        storageAccountId = try c.decodeIfPresent(AccountID.self, forKey: .storageAccountId)
        if storageAccountId?.rawValue.isEmpty == true { storageAccountId = nil }
        groupId = try c.decodeIfPresent(String.self, forKey: .groupId) ?? ""
        deviceId = try c.decodeIfPresent(String.self, forKey: .deviceId) ?? ""
        deviceName = try c.decodeIfPresent(String.self, forKey: .deviceName) ?? ""
        devices = try c.decodeIfPresent([SyncGroupDevice].self, forKey: .devices) ?? []
        keyRemembered = try c.decodeIfPresent(Bool.self, forKey: .keyRemembered) ?? false
        keyExpires = try c.decodeIfPresent(Date.self, forKey: .keyExpires)
        lastSync = try c.decodeIfPresent(Date.self, forKey: .lastSync)
        lastError = try c.decodeIfPresent(String.self, forKey: .lastError) ?? ""
        conflicts = try c.decodeIfPresent(Int.self, forKey: .conflicts) ?? 0
        waiting = try c.decodeIfPresent(Int.self, forKey: .waiting) ?? 0
        ended = try c.decodeIfPresent(SyncGroupEnded.self, forKey: .ended)
        if ended?.rawValue.isEmpty == true { ended = nil }
        scopes = try c.decodeIfPresent(SyncGroupScopes.self, forKey: .scopes)
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(phase, forKey: .phase)
        try c.encodeIfPresent(storageAccountId, forKey: .storageAccountId)
        if !groupId.isEmpty { try c.encode(groupId, forKey: .groupId) }
        if !deviceId.isEmpty { try c.encode(deviceId, forKey: .deviceId) }
        if !deviceName.isEmpty { try c.encode(deviceName, forKey: .deviceName) }
        if !devices.isEmpty { try c.encode(devices, forKey: .devices) }
        if keyRemembered { try c.encode(keyRemembered, forKey: .keyRemembered) }
        try c.encodeIfPresent(keyExpires, forKey: .keyExpires)
        try c.encodeIfPresent(lastSync, forKey: .lastSync)
        if !lastError.isEmpty { try c.encode(lastError, forKey: .lastError) }
        if conflicts != 0 { try c.encode(conflicts, forKey: .conflicts) }
        if waiting != 0 { try c.encode(waiting, forKey: .waiting) }
        try c.encodeIfPresent(ended, forKey: .ended)
        try c.encodeIfPresent(scopes, forKey: .scopes)
    }
}

// MARK: Params and results

/// api.SyncGroupProbeParams.
public struct SyncGroupProbeParams: Codable, Sendable, Equatable {
    public var storageAccountId: AccountID

    public init(storageAccountId: AccountID) { self.storageAccountId = storageAccountId }
}

/// api.SyncGroupProbeResult.
public struct SyncGroupProbeResult: Codable, Sendable, Equatable {
    /// The folder holds a group (join it); false: create one.
    public var hasGroup: Bool
    /// This daemon reads the group's format.
    public var supported: Bool
    public var devices: Int

    public init(hasGroup: Bool = false, supported: Bool = false, devices: Int = 0) {
        self.hasGroup = hasGroup
        self.supported = supported
        self.devices = devices
    }

    private enum CodingKeys: String, CodingKey { case hasGroup, supported, devices }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        hasGroup = try c.decodeIfPresent(Bool.self, forKey: .hasGroup) ?? false
        supported = try c.decodeIfPresent(Bool.self, forKey: .supported) ?? false
        devices = try c.decodeIfPresent(Int.self, forKey: .devices) ?? 0
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(hasGroup, forKey: .hasGroup)
        try c.encode(supported, forKey: .supported)
        if devices != 0 { try c.encode(devices, forKey: .devices) }
    }
}

/// api.SyncGroupCreateParams. `description` never shows the password.
public struct SyncGroupCreateParams: Codable, Sendable, Equatable, CustomStringConvertible {
    public var storageAccountId: AccountID
    public var password: String
    public var deviceName: String
    /// Keeps the group key in the keyring for 30 days.
    public var remember: Bool
    /// What to share; nil: everything.
    public var scopes: SyncGroupScopes?

    public init(
        storageAccountId: AccountID, password: String, deviceName: String, remember: Bool = false,
        scopes: SyncGroupScopes? = nil
    ) {
        self.storageAccountId = storageAccountId
        self.password = password
        self.deviceName = deviceName
        self.remember = remember
        self.scopes = scopes
    }

    private enum CodingKeys: String, CodingKey { case storageAccountId, password, deviceName, remember, scopes }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        storageAccountId = try c.decodeIfPresent(AccountID.self, forKey: .storageAccountId) ?? ""
        password = try c.decodeIfPresent(String.self, forKey: .password) ?? ""
        deviceName = try c.decodeIfPresent(String.self, forKey: .deviceName) ?? ""
        remember = try c.decodeIfPresent(Bool.self, forKey: .remember) ?? false
        scopes = try c.decodeIfPresent(SyncGroupScopes.self, forKey: .scopes)
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(storageAccountId, forKey: .storageAccountId)
        try c.encode(password, forKey: .password)
        try c.encode(deviceName, forKey: .deviceName)
        if remember { try c.encode(remember, forKey: .remember) }
        try c.encodeIfPresent(scopes, forKey: .scopes)
    }

    public var description: String { "SyncGroupCreateParams(\(storageAccountId.rawValue), password: <set>)" }
}

/// api.SyncGroupJoinParams. `description` never shows the password.
public struct SyncGroupJoinParams: Codable, Sendable, Equatable, CustomStringConvertible {
    public var storageAccountId: AccountID
    public var password: String
    public var deviceName: String
    public var initial: SyncGroupInitial
    public var remember: Bool
    public var scopes: SyncGroupScopes?

    public init(
        storageAccountId: AccountID, password: String, deviceName: String, initial: SyncGroupInitial = .group,
        remember: Bool = false, scopes: SyncGroupScopes? = nil
    ) {
        self.storageAccountId = storageAccountId
        self.password = password
        self.deviceName = deviceName
        self.initial = initial
        self.remember = remember
        self.scopes = scopes
    }

    private enum CodingKeys: String, CodingKey {
        case storageAccountId, password, deviceName, initial, remember, scopes
    }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        storageAccountId = try c.decodeIfPresent(AccountID.self, forKey: .storageAccountId) ?? ""
        password = try c.decodeIfPresent(String.self, forKey: .password) ?? ""
        deviceName = try c.decodeIfPresent(String.self, forKey: .deviceName) ?? ""
        initial = try c.decodeIfPresent(SyncGroupInitial.self, forKey: .initial) ?? ""
        remember = try c.decodeIfPresent(Bool.self, forKey: .remember) ?? false
        scopes = try c.decodeIfPresent(SyncGroupScopes.self, forKey: .scopes)
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(storageAccountId, forKey: .storageAccountId)
        try c.encode(password, forKey: .password)
        try c.encode(deviceName, forKey: .deviceName)
        try c.encode(initial, forKey: .initial)
        if remember { try c.encode(remember, forKey: .remember) }
        try c.encodeIfPresent(scopes, forKey: .scopes)
    }

    public var description: String { "SyncGroupJoinParams(\(storageAccountId.rawValue), password: <set>)" }
}

/// api.SyncGroupUnlockParams.
public struct SyncGroupUnlockParams: Codable, Sendable, Equatable, CustomStringConvertible {
    public var password: String
    public var remember: Bool

    public init(password: String, remember: Bool = false) {
        self.password = password
        self.remember = remember
    }

    private enum CodingKeys: String, CodingKey { case password, remember }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        password = try c.decodeIfPresent(String.self, forKey: .password) ?? ""
        remember = try c.decodeIfPresent(Bool.self, forKey: .remember) ?? false
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(password, forKey: .password)
        if remember { try c.encode(remember, forKey: .remember) }
    }

    public var description: String { "SyncGroupUnlockParams(password: <set>)" }
}

/// api.SyncGroupLeaveParams.
public struct SyncGroupLeaveParams: Codable, Sendable, Equatable {
    /// Removes this instance's journal from the storage.
    public var deleteMyFiles: Bool

    public init(deleteMyFiles: Bool = false) { self.deleteMyFiles = deleteMyFiles }

    private enum CodingKeys: String, CodingKey { case deleteMyFiles }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        deleteMyFiles = try c.decodeIfPresent(Bool.self, forKey: .deleteMyFiles) ?? false
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        if deleteMyFiles { try c.encode(deleteMyFiles, forKey: .deleteMyFiles) }
    }
}

/// api.SyncGroupChangePasswordParams.
public struct SyncGroupChangePasswordParams: Codable, Sendable, Equatable, CustomStringConvertible {
    public var oldPassword: String
    public var newPassword: String

    public init(oldPassword: String, newPassword: String) {
        self.oldPassword = oldPassword
        self.newPassword = newPassword
    }

    public var description: String { "SyncGroupChangePasswordParams(<set>)" }
}

/// api.SyncGroupRemoveDeviceParams: with `newPassword` (and the current
/// `password`) the group is made anew with a new key.
public struct SyncGroupRemoveDeviceParams: Codable, Sendable, Equatable, CustomStringConvertible {
    public var deviceId: String
    public var password: String
    public var newPassword: String

    public init(deviceId: String, password: String = "", newPassword: String = "") {
        self.deviceId = deviceId
        self.password = password
        self.newPassword = newPassword
    }

    private enum CodingKeys: String, CodingKey { case deviceId, password, newPassword }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        deviceId = try c.decodeIfPresent(String.self, forKey: .deviceId) ?? ""
        password = try c.decodeIfPresent(String.self, forKey: .password) ?? ""
        newPassword = try c.decodeIfPresent(String.self, forKey: .newPassword) ?? ""
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(deviceId, forKey: .deviceId)
        if !password.isEmpty { try c.encode(password, forKey: .password) }
        if !newPassword.isEmpty { try c.encode(newPassword, forKey: .newPassword) }
    }

    public var description: String { "SyncGroupRemoveDeviceParams(\(deviceId))" }
}

/// api.SyncConflictSetting and the kinds of a case's conflict.
public enum SyncConflictKind {
    public static let state = "state"
    public static let done = "done"
    public static let remind = "remind"
    /// A shared setting (`SyncConflict.key`).
    public static let setting = "setting"
    /// The key of the board's preferences in a setting conflict.
    public static let boardPrefs = "board.prefs"
}

/// api.SyncConflictVersion: one side of a conflict.
public struct SyncConflictVersion: Codable, Sendable, Equatable {
    /// A setting's value; nil when this side does not have the setting
    /// (`.null` is a value, a list nobody filled).
    public var value: JSONValue?
    public var state: BoardState?
    public var done: Bool
    /// When the case comes back; nil with kind remind: none.
    public var remind: Date?
    /// When it was decided.
    public var at: Date?

    public init(value: JSONValue? = nil, state: BoardState? = nil, done: Bool = false, remind: Date? = nil, at: Date? = nil) {
        self.value = value
        self.state = state
        self.done = done
        self.remind = remind
        self.at = at
    }

    private enum CodingKeys: String, CodingKey { case value, state, done, remind, at }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        value = c.contains(.value) ? try c.decode(JSONValue.self, forKey: .value) : nil
        state = try c.decodeIfPresent(BoardState.self, forKey: .state)
        if state?.rawValue.isEmpty == true { state = nil }
        done = try c.decodeIfPresent(Bool.self, forKey: .done) ?? false
        remind = try c.decodeIfPresent(Date.self, forKey: .remind)
        at = try c.decodeIfPresent(Date.self, forKey: .at)
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encodeIfPresent(value, forKey: .value)
        try c.encodeIfPresent(state, forKey: .state)
        if done { try c.encode(done, forKey: .done) }
        try c.encodeIfPresent(remind, forKey: .remind)
        try c.encodeIfPresent(at, forKey: .at)
    }
}

/// api.SyncConflict: a decision two instances made differently. Subject
/// and the remote name are foreign text.
public struct SyncConflict: Codable, Sendable, Equatable {
    public var id: String
    /// `SyncConflictKind`.
    public var kind: String
    public var caseId: BoardCaseID?
    public var accountId: AccountID?
    /// The setting's key (kind setting), or "board.prefs".
    public var key: String
    public var subject: String
    public var local: SyncConflictVersion
    public var remote: SyncConflictVersion
    public var remoteDevice: String
    public var remoteName: String

    public init(
        id: String, kind: String, caseId: BoardCaseID? = nil, accountId: AccountID? = nil, key: String = "",
        subject: String = "", local: SyncConflictVersion = SyncConflictVersion(),
        remote: SyncConflictVersion = SyncConflictVersion(), remoteDevice: String, remoteName: String = ""
    ) {
        self.id = id
        self.kind = kind
        self.caseId = caseId
        self.accountId = accountId
        self.key = key
        self.subject = subject
        self.local = local
        self.remote = remote
        self.remoteDevice = remoteDevice
        self.remoteName = remoteName
    }

    private enum CodingKeys: String, CodingKey {
        case id, kind, caseId, accountId, key, subject, local, remote, remoteDevice, remoteName
    }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        id = try c.decodeIfPresent(String.self, forKey: .id) ?? ""
        kind = try c.decodeIfPresent(String.self, forKey: .kind) ?? ""
        caseId = try c.decodeIfPresent(BoardCaseID.self, forKey: .caseId)
        accountId = try c.decodeIfPresent(AccountID.self, forKey: .accountId)
        key = try c.decodeIfPresent(String.self, forKey: .key) ?? ""
        subject = try c.decodeIfPresent(String.self, forKey: .subject) ?? ""
        local = try c.decodeIfPresent(SyncConflictVersion.self, forKey: .local) ?? SyncConflictVersion()
        remote = try c.decodeIfPresent(SyncConflictVersion.self, forKey: .remote) ?? SyncConflictVersion()
        remoteDevice = try c.decodeIfPresent(String.self, forKey: .remoteDevice) ?? ""
        remoteName = try c.decodeIfPresent(String.self, forKey: .remoteName) ?? ""
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(id, forKey: .id)
        try c.encode(kind, forKey: .kind)
        try c.encodeIfPresent(caseId, forKey: .caseId)
        try c.encodeIfPresent(accountId, forKey: .accountId)
        if !key.isEmpty { try c.encode(key, forKey: .key) }
        if !subject.isEmpty { try c.encode(subject, forKey: .subject) }
        try c.encode(local, forKey: .local)
        try c.encode(remote, forKey: .remote)
        try c.encode(remoteDevice, forKey: .remoteDevice)
        if !remoteName.isEmpty { try c.encode(remoteName, forKey: .remoteName) }
    }
}

/// api.SyncGroupConflictsResult.
public struct SyncGroupConflictsResult: Codable, Sendable, Equatable {
    @NullAsEmpty public var conflicts: [SyncConflict]

    public init(conflicts: [SyncConflict] = []) { self.conflicts = conflicts }
}

/// api.SyncConflictChoice: `take` is "local" or "remote".
public struct SyncConflictChoice: Codable, Sendable, Equatable, Hashable {
    public var id: String
    public var take: String

    public init(id: String, take: String) {
        self.id = id
        self.take = take
    }

    public static let local = "local"
    public static let remote = "remote"
}

/// api.SyncGroupResolveParams.
public struct SyncGroupResolveParams: Codable, Sendable, Equatable {
    public var choices: [SyncConflictChoice]
    public var preferDevice: String

    public init(choices: [SyncConflictChoice] = [], preferDevice: String = "") {
        self.choices = choices
        self.preferDevice = preferDevice
    }

    private enum CodingKeys: String, CodingKey { case choices, preferDevice }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        choices = try c.decodeIfPresent([SyncConflictChoice].self, forKey: .choices) ?? []
        preferDevice = try c.decodeIfPresent(String.self, forKey: .preferDevice) ?? ""
    }

    public func encode(to encoder: any Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        if !choices.isEmpty { try c.encode(choices, forKey: .choices) }
        if !preferDevice.isEmpty { try c.encode(preferDevice, forKey: .preferDevice) }
    }
}

/// api.SyncGroupSetScopesParams.
public typealias SyncGroupSetScopesParams = SyncGroupScopes

/// api.SyncGroupSettingsGetResult: the settings document. `values` are
/// the client's words (a bool, an integer, a string, a list of strings).
public struct SyncGroupSettingsGetResult: Codable, Sendable, Equatable {
    public var values: [String: JSONValue]
    public var shared: [String]?

    public init(values: [String: JSONValue] = [:], shared: [String]? = []) {
        self.values = values
        self.shared = shared
    }

    private enum CodingKeys: String, CodingKey { case values, shared }

    public init(from decoder: any Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        values = try c.decodeIfPresent([String: JSONValue].self, forKey: .values) ?? [:]
        // null (an older daemon's nil) is kept apart from [] (nothing shared).
        shared = try c.decodeIfPresent([String].self, forKey: .shared)
    }
}

/// api.SyncGroupSettingsPutParams.
public struct SyncGroupSettingsPutParams: Codable, Sendable, Equatable {
    public var values: [String: JSONValue]

    public init(values: [String: JSONValue]) { self.values = values }
}

/// api.SyncGroupSettingsPutResult: the keys the daemon did not take.
public struct SyncGroupSettingsPutResult: Codable, Sendable, Equatable {
    @NullAsEmpty public var ignored: [String]

    public init(ignored: [String] = []) { self.ignored = ignored }
}

// MARK: Notifications

/// api.SyncGroupStateNotification.
public struct SyncGroupStateNotification: Codable, Sendable, Equatable {
    public var status: SyncGroupStatus

    public init(status: SyncGroupStatus) { self.status = status }
}

/// api.SyncSettingsChangedNotification: the shared keys another instance
/// changed.
public struct SyncSettingsChangedNotification: Codable, Sendable, Equatable {
    @NullAsEmpty public var keys: [String]

    public init(keys: [String] = []) { self.keys = keys }
}

/// The sync group's notifications, decoded.
public enum SyncGroupNotification: Sendable, Equatable {
    case state(SyncGroupStatus)
    case settingsChanged([String])

    /// nil for a method that is not the sync group's; throws on params of
    /// the wrong shape.
    public init?(_ raw: RPCNotification) throws {
        switch raw.method {
        case API.Notify.syncGroupState:
            self = .state(try raw.params(SyncGroupStateNotification.self).status)
        case API.Notify.syncSettingsChanged:
            self = .settingsChanged(try raw.params(SyncSettingsChangedNotification.self).keys)
        default:
            return nil
        }
    }
}

// MARK: Methods

extension API {
    // Quick questions answer within 20 s; the rest derive the key from the
    // password (Argon2id) or write to the web storage: 90 s.

    public enum SyncGroupStatusMethod: RPCMethod {
        public typealias Params = EmptyParams
        public typealias Result = SyncGroupStatus
        public static let name = "syncGroup.status"
        public static let timeout: Duration = .seconds(20)
    }

    public enum SyncGroupProbe: RPCMethod {
        public typealias Params = SyncGroupProbeParams
        public typealias Result = SyncGroupProbeResult
        public static let name = "syncGroup.probe"
        public static let timeout: Duration = .seconds(20)
    }

    public enum SyncGroupCreate: RPCMethod {
        public typealias Params = SyncGroupCreateParams
        public typealias Result = SyncGroupStatus
        public static let name = "syncGroup.create"
        public static let timeout: Duration = .seconds(90)
    }

    public enum SyncGroupJoin: RPCMethod {
        public typealias Params = SyncGroupJoinParams
        public typealias Result = SyncGroupStatus
        public static let name = "syncGroup.join"
        public static let timeout: Duration = .seconds(90)
    }

    public enum SyncGroupUnlock: RPCMethod {
        public typealias Params = SyncGroupUnlockParams
        public typealias Result = SyncGroupStatus
        public static let name = "syncGroup.unlock"
        public static let timeout: Duration = .seconds(90)
    }

    public enum SyncGroupLock: RPCMethod {
        public typealias Params = EmptyParams
        public typealias Result = SyncGroupStatus
        public static let name = "syncGroup.lock"
        public static let timeout: Duration = .seconds(20)
    }

    public enum SyncGroupLeave: RPCMethod {
        public typealias Params = SyncGroupLeaveParams
        public typealias Result = EmptyResult
        public static let name = "syncGroup.leave"
        public static let timeout: Duration = .seconds(90)
    }

    public enum SyncGroupChangePassword: RPCMethod {
        public typealias Params = SyncGroupChangePasswordParams
        public typealias Result = SyncGroupStatus
        public static let name = "syncGroup.changePassword"
        public static let timeout: Duration = .seconds(90)
    }

    public enum SyncGroupNow: RPCMethod {
        public typealias Params = EmptyParams
        public typealias Result = SyncGroupStatus
        public static let name = "syncGroup.now"
        public static let timeout: Duration = .seconds(90)
    }

    public enum SyncGroupConflicts: RPCMethod {
        public typealias Params = EmptyParams
        public typealias Result = SyncGroupConflictsResult
        public static let name = "syncGroup.conflicts"
        public static let timeout: Duration = .seconds(20)
    }

    public enum SyncGroupResolve: RPCMethod {
        public typealias Params = SyncGroupResolveParams
        public typealias Result = SyncGroupStatus
        public static let name = "syncGroup.resolve"
        public static let timeout: Duration = .seconds(90)
    }

    public enum SyncGroupRemoveDevice: RPCMethod {
        public typealias Params = SyncGroupRemoveDeviceParams
        public typealias Result = SyncGroupStatus
        public static let name = "syncGroup.removeDevice"
        public static let timeout: Duration = .seconds(90)
    }

    public enum SyncGroupSetScopes: RPCMethod {
        public typealias Params = SyncGroupSetScopesParams
        public typealias Result = SyncGroupStatus
        public static let name = "syncGroup.setScopes"
        public static let timeout: Duration = .seconds(90)
    }

    public enum SyncGroupSettingsGet: RPCMethod {
        public typealias Params = EmptyParams
        public typealias Result = SyncGroupSettingsGetResult
        public static let name = "syncGroup.settingsGet"
        public static let timeout: Duration = .seconds(20)
    }

    public enum SyncGroupSettingsPut: RPCMethod {
        public typealias Params = SyncGroupSettingsPutParams
        public typealias Result = SyncGroupSettingsPutResult
        public static let name = "syncGroup.settingsPut"
        public static let timeout: Duration = .seconds(20)
    }

    /// The sync group's methods, in the order of methods.go.
    static let syncGroupMethods: [any RPCMethod.Type] = [
        SyncGroupStatusMethod.self, SyncGroupProbe.self, SyncGroupCreate.self, SyncGroupJoin.self,
        SyncGroupUnlock.self, SyncGroupLock.self, SyncGroupLeave.self, SyncGroupChangePassword.self,
        SyncGroupNow.self, SyncGroupConflicts.self, SyncGroupResolve.self, SyncGroupRemoveDevice.self,
        SyncGroupSetScopes.self, SyncGroupSettingsGet.self, SyncGroupSettingsPut.self,
    ]
}

// MARK: Limits

extension API.Limits {
    /// pkg/api/syncgroup.go.
    public static let maxSyncGroupPasswordBytes = 1024
    public static let minSyncGroupPasswordRunes = 12
    public static let maxSyncGroupDeviceName = 200
    public static let maxSyncGroupChoices = 1000
    public static let maxSyncGroupSettingsKeys = 200
    public static let maxSyncGroupSettingBytes = 64 << 10
    public static let maxSyncGroupSettingItems = 500
}
