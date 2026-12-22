// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The client's preferences in step with the sync group's settings document
// (docs/api.md §4.25, Settings; docs/plans/instance-sync.md §4). A 1:1 port
// of ui/internal/settingsync, tests included.
//
// The client has no table of its own: it sends what it holds of the keys
// syncGroup.settingsGet names in `shared`, and the daemon decides what is
// shared. At start the document comes first: its values are written to
// the client's store (the daemon holds the newest state), then every shared
// key the client holds is put. A change by the user is put 300 ms after the
// last one, keys of a burst together; notify.syncSettingsChanged reads the
// document again and writes the keys it names. What a write of the syncer
// makes the store report is never put back, so two instances never echo a
// value. A daemon without the methods (methodNotFound) leaves the client as
// it is, without a word.

import Foundation
import os

/// The client's store of preferences by the gschema's key names, a value
/// as JSON in the daemon's words (a bool, an integer, a string — an enum's
/// nick —, a list of strings).
@MainActor
public protocol SettingSyncValues: AnyObject {
    /// A key's value; nil for a key the client does not hold.
    func syncValue(_ key: String) -> JSONValue?
    /// Writes a key's value; false when the client does not take it.
    @discardableResult
    func setSyncValue(_ key: String, _ value: JSONValue) -> Bool
    /// Calls `f` with a key whose value changed, by the user or by
    /// `setSyncValue`; the returned function stops it.
    func watchSyncValues(_ f: @escaping @MainActor (String) -> Void) -> @MainActor () -> Void
}

/// settingsync.Syncer: keeps one store in step with the daemon. Every
/// method runs on the main actor.
@MainActor
public final class SettingSync {
    /// settingsync.Debounce.
    public static let debounce: Duration = .milliseconds(300)

    /// Runs `f` after `d`; the returned function cancels it.
    public typealias After = @MainActor (Duration, @escaping @MainActor () -> Void) -> @MainActor () -> Void

    private let caller: any SyncGroupCaller
    private let values: any SettingSyncValues
    private let after: After
    private let log = Logger(subsystem: "io.github.schotek.Malachi", category: "settingsync")

    private var gen = 0
    private var watching: (@MainActor () -> Void)?
    private var stopped = false
    private var starting = false
    private var started = false
    private var refetch: [String] = []
    private var early: Set<String> = []
    private var shared: Set<String>?
    /// What the daemon holds.
    private var known: [String: JSONValue] = [:]
    /// Changed here, not put yet.
    private var pending: Set<String> = []
    private var timer: (@MainActor () -> Void)?
    private var putting = false
    private var again = false
    private var supported = true

    public init(caller: any SyncGroupCaller, values: any SettingSyncValues, after: After? = nil) {
        self.caller = caller
        self.values = values
        self.after = after ?? { d, f in
            let task = Task { @MainActor in
                try? await Task.sleep(for: d)
                if !Task.isCancelled { f() }
            }
            return { task.cancel() }
        }
    }

    /// Reads the document and puts the client's values; again after the
    /// connection to the daemon came back.
    public func start() {
        guard !stopped else { return }
        if watching == nil {
            watching = values.watchSyncValues { [weak self] key in self?.local(key) }
        }
        gen += 1
        cancelTimer()
        starting = true
        started = false
        putting = false
        again = false
        supported = true
        refetch = []
        early = []
        pending = []
        let g = gen
        call(g, API.SyncGroupSettingsGet.self, EmptyParams()) { [weak self] r in
            guard let self else { return }
            self.starting = false
            switch r {
            case .failure(let e): self.failed(e)
            case .success(let res): self.begin(g, res)
            }
        }
    }

    /// Ends it: no answer is taken and no change is put any more.
    public func stop() {
        guard !stopped else { return }
        stopped = true
        gen += 1
        cancelTimer()
        watching?()
        watching = nil
    }

    /// The document is read and changes are put.
    public var isActive: Bool { started && !stopped }

    /// notify.syncSettingsChanged; false for any other notification.
    @discardableResult
    public func notify(_ n: SyncGroupNotification) -> Bool {
        guard case .settingsChanged(let keys) = n else { return false }
        changed(keys)
        return true
    }

    /// Reads the keys another instance changed and writes them.
    public func changed(_ keys: [String]) {
        guard !stopped, supported, !keys.isEmpty else { return }
        if starting {
            refetch.append(contentsOf: keys)
            return
        }
        guard started else { return }
        fetch(keys)
    }

    private func fetch(_ keys: [String]) {
        let g = gen
        call(g, API.SyncGroupSettingsGet.self, EmptyParams()) { [weak self] r in
            guard let self else { return }
            switch r {
            case .failure(let e):
                self.failed(e)
            case .success(let res):
                self.takeShared(res.shared)
                for k in Set(keys).sorted() {
                    guard let v = res.values[k], self.shared?.contains(k) == true else { continue }
                    self.known[k] = v
                    if self.pending.contains(k) {
                        // Changed here meanwhile: this computer's newer value goes out.
                        continue
                    }
                    self.apply(k, v)
                }
            }
        }
    }

    /// The document at start: its values into the store, then every shared
    /// key the client holds to the daemon.
    private func begin(_ g: Int, _ res: SyncGroupSettingsGetResult) {
        takeShared(res.shared)
        known = [:]
        var refused: Set<String> = []
        let keys = (shared ?? []).sorted()
        for k in keys {
            guard let v = res.values[k] else { continue }
            known[k] = v
            if early.contains(k) { continue }
            if !apply(k, v) {
                refused.insert(k)
            }
        }
        started = true
        early = []
        var put: [String: JSONValue] = [:]
        for k in keys where !refused.contains(k) {
            if let v = values.syncValue(k) {
                put[k] = v
            }
        }
        let names = refetch
        refetch = []
        self.put(g, put) { [weak self] in
            if !names.isEmpty {
                self?.fetch(names)
            }
        }
    }

    /// Writes the daemon's value of `k` unless the store holds it already;
    /// false when the store holds `k` and could not take the value.
    @discardableResult
    private func apply(_ k: String, _ v: JSONValue) -> Bool {
        guard let cur = values.syncValue(k) else { return true }
        if Self.same(cur, v) { return true }
        values.setSyncValue(k, v)
        if let now = values.syncValue(k), !Self.same(now, v) {
            log.info("settingsync: the client did not take a shared value: \(k, privacy: .public)")
            return false
        }
        return true
    }

    private func takeShared(_ keys: [String]?) {
        if keys == nil && shared != nil { return }
        shared = Set(keys ?? [])
    }

    /// The store's report of a changed key.
    private func local(_ key: String) {
        guard !stopped, supported else { return }
        if starting {
            early.insert(key)
            return
        }
        guard started, shared?.contains(key) == true, let v = values.syncValue(key) else { return }
        if let k = known[key], Self.same(v, k) {
            // A value the daemon holds: a write of the syncer, or the
            // user's change taken back.
            pending.remove(key)
            return
        }
        pending.insert(key)
        cancelTimer()
        let g = gen
        timer = after(Self.debounce) { [weak self] in
            guard let self, g == self.gen else { return }
            self.timer = nil
            self.flush()
        }
    }

    /// Puts what changed here.
    private func flush() {
        guard !stopped, started, !pending.isEmpty else { return }
        if putting {
            again = true
            return
        }
        var put: [String: JSONValue] = [:]
        for k in pending.sorted() {
            guard let v = values.syncValue(k) else { continue }
            if let held = known[k], Self.same(v, held) { continue }
            put[k] = v
        }
        pending = []
        self.put(gen, put, then: nil)
    }

    /// Sends `put` (none: nothing) and notes what the daemon took.
    private func put(_ g: Int, _ put: [String: JSONValue], then: (@MainActor () -> Void)?) {
        if put.isEmpty {
            then?()
            return
        }
        putting = true
        call(g, API.SyncGroupSettingsPut.self, SyncGroupSettingsPutParams(values: put)) { [weak self] r in
            guard let self else { return }
            self.putting = false
            switch r {
            case .failure(let e):
                self.failed(e)
            case .success(let res):
                for (k, v) in put where !res.ignored.contains(k) {
                    self.known[k] = v
                }
                if !res.ignored.isEmpty {
                    self.log.info("settingsync: the daemon did not take \(res.ignored.count) keys")
                }
            }
            then?()
            if self.again {
                self.again = false
                self.flush()
            }
        }
    }

    /// A daemon without the methods ends it quietly; any other failure
    /// waits for the next start or change.
    private func failed(_ error: any Error) {
        if let e = error as? RPCError, e.code == .methodNotFound {
            supported = false
            started = false
            cancelTimer()
            return
        }
        log.info("settingsync: a call failed")
    }

    private func cancelTimer() {
        timer?()
        timer = nil
    }

    /// Calls `method` and runs `done` on the main actor, unless start or
    /// stop came since.
    private func call<M: RPCMethod>(
        _ g: Int, _ method: M.Type, _ params: M.Params,
        _ done: @escaping @MainActor (Result<M.Result, any Error>) -> Void
    ) {
        let caller = caller
        Task { [weak self] in
            let result: Result<M.Result, any Error>
            do {
                result = .success(try await caller.call(method, params, timeout: nil))
            } catch {
                result = .failure(error)
            }
            guard let self, g == self.gen, !self.stopped else { return }
            done(result)
        }
    }

    /// settingsync.Same: equal JSON, lists of strings as sets (the daemon
    /// keeps them sorted, a client in its own order), null as an empty list.
    public static func same(_ a: JSONValue, _ b: JSONValue) -> Bool {
        if let x = stringSet(a), let y = stringSet(b) {
            return x == y
        }
        return a == b
    }

    private static func stringSet(_ v: JSONValue) -> [String]? {
        switch v {
        case .null:
            return []
        case .array(let list):
            var out: [String] = []
            for e in list {
                guard case .string(let s) = e else { return nil }
                out.append(s)
            }
            return Array(Set(out)).sorted()
        default:
            return nil
        }
    }
}
