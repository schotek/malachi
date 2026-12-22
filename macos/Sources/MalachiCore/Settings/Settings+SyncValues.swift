// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The preferences as the sync group's settings document sees them
// (ui/internal/settings/values.go, `SettingSyncValues`): a value as JSON
// by its type in the gschema, a written value checked against the
// gschema's enums and ranges first.

import Foundation

extension Settings: SettingSyncValues {
    /// The gschema's enums and ranges of the keys (GSettings checks them
    /// itself; values.go memoryChecks).
    private static let syncChecks: [String: @Sendable (Any) -> Bool] = {
        func between(_ lo: Int, _ hi: Int) -> @Sendable (Any) -> Bool {
            { v in (v as? Int).map { $0 >= lo && $0 <= hi } ?? false }
        }
        func oneOf(_ nicks: [String]) -> @Sendable (Any) -> Bool {
            { v in (v as? String).map { nicks.contains($0) } ?? false }
        }
        let models = ["sonnet", "haiku", "opus"]
        return [
            Key.markReadDelay.rawValue: between(0, Settings.markReadDelayMax),
            Key.textZoom.rawValue: between(Settings.textZoomMin, Settings.textZoomMax),
            Key.tasksHideDoneDays.rawValue: between(0, Settings.tasksHideDoneDaysMax),
            Key.assistantChatGPTConsentVersion.rawValue: between(0, Int(Int32.max)),
            Key.boardTriageChatGPTConsentVersion.rawValue: between(0, Int(Int32.max)),
            Key.colorScheme.rawValue: oneOf(["system", "light", "dark"]),
            Key.density.rawValue: oneOf(["comfortable", "compact"]),
            Key.searchScope.rawValue: oneOf(["folder", "account", "all"]),
            Key.assistantTarget.rawValue: oneOf(["desktop", "code", "app"]),
            Key.assistantModel.rawValue: oneOf(models),
            Key.boardTriageModel.rawValue: oneOf(models),
            Key.boardDefaultStyle.rawValue: oneOf(["last", "list", "columns", "today"]),
            Key.boardStartMode.rawValue: oneOf(["mail", "board", "last", "calendar"]),
            Key.calendarView.rawValue: oneOf(["day", "week", "month", "agenda"]),
            Key.contactsSuggestScope.rawValue: oneOf(["account", "all"]),
        ]
    }()

    /// The gschema's type of a key, by its registered default.
    private enum SyncType { case bool, int, string, list }

    private static func syncType(_ key: String) -> SyncType? {
        guard Key(rawValue: key) != nil, let like = registrationDefaults()[key] else { return nil }
        switch like {
        case is Bool: return .bool
        case is Int: return .int
        case is String: return .string
        case is [String]: return .list
        default: return nil
        }
    }

    public func syncValue(_ key: String) -> JSONValue? {
        switch Self.syncType(key) {
        case .bool?:
            return .bool(defaults.bool(forKey: key))
        case .int?:
            return .number(Double(defaults.integer(forKey: key)))
        case .string?:
            return .string(defaults.string(forKey: key) ?? "")
        case .list?:
            return .array((defaults.stringArray(forKey: key) ?? []).map { .string($0) })
        case nil:
            return nil
        }
    }

    @discardableResult
    public func setSyncValue(_ key: String, _ value: JSONValue) -> Bool {
        guard let type = Self.syncType(key) else { return false }
        let v: Any
        switch (type, value) {
        case (.bool, .bool(let b)):
            v = b
        case (.int, .number(let d)):
            guard d.rounded() == d, d >= Double(Int32.min), d <= Double(Int32.max) else { return false }
            v = Int(d)
        case (.string, .string(let s)):
            v = s
        case (.list, .null):
            v = [String]()
        case (.list, .array(let items)):
            var out: [String] = []
            for e in items {
                guard case .string(let s) = e else { return false }
                out.append(s)
            }
            v = out
        default:
            return false
        }
        if let valid = Self.syncChecks[key], !valid(v) {
            return false
        }
        // An unchanged write is no change and fires no handler.
        if syncValue(key) == value {
            return true
        }
        defaults.set(v, forKey: key)
        return true
    }

    public func watchSyncValues(_ f: @escaping @MainActor (String) -> Void) -> @MainActor () -> Void {
        let tokens = Key.allCases.map { key in onChange(key) { f(key.rawValue) } }
        return {
            for t in tokens {
                t.cancel()
            }
        }
    }
}
