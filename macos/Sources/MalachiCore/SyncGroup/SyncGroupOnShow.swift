// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

/// The rounds of the sync group on demand of a device whose daemon runs no
/// round on its own (MALACHI_SYNC_GROUP_ROUNDS=on-demand; a phone,
/// docs/plans/instance-sync.md S15): the app asks for one (`shown()`,
/// syncGroup.now) when the Board or Tasks is shown, when it comes back with
/// one of them shown and when the Sync page opens; the rounds after a
/// change the daemon runs itself.
///
/// Only in a group whose key is known (the last status, `status(_:)`, from
/// notify.syncGroupState and the page; before any, syncGroup.status is
/// asked first), at most one call per `minInterval` and never two at once.
/// A failed call is only handed to `onFailure`: the Sync page and its
/// status say what went wrong.
@MainActor
public final class SyncGroupOnShow {
    /// Rapid switching between the screens asks for at most one round in this time.
    public static let defaultMinInterval: Duration = .seconds(10)

    /// A status this hook asked the daemon for.
    public var onStatus: (@MainActor (SyncGroupStatus) -> Void)?
    /// A call failed (for the log).
    public var onFailure: (@MainActor (any Error) -> Void)?

    private let caller: any SyncGroupCaller
    private let clock: () -> ContinuousClock.Instant
    private let minInterval: Duration
    private var last: SyncGroupStatus?
    private var lastAt: ContinuousClock.Instant?
    private var running = false

    public init(
        caller: any SyncGroupCaller, minInterval: Duration = SyncGroupOnShow.defaultMinInterval,
        clock: @escaping () -> ContinuousClock.Instant = { ContinuousClock.now }
    ) {
        self.caller = caller
        self.minInterval = minInterval
        self.clock = clock
    }

    /// The last status the app knows.
    public func status(_ st: SyncGroupStatus) {
        last = st
    }

    /// Whether a round runs now (for the tests).
    public var isRunning: Bool { running }

    /// A screen that shares through the group was shown: a round, unless
    /// one ran shortly before or one runs now.
    public func shown() {
        guard !running else { return }
        let t = clock()
        if let at = lastAt, t - at < minInterval { return }
        let known = last
        if let known, !Self.unlocked(known) { return }
        lastAt = t
        running = true
        let caller = caller
        Task { [weak self] in
            do {
                var st: SyncGroupStatus
                if let known {
                    st = known
                } else {
                    st = try await caller.call(API.SyncGroupStatusMethod.self, EmptyParams(), timeout: nil)
                    if self?.last == nil { self?.last = st }
                    self?.onStatus?(st)
                }
                if Self.unlocked(st) {
                    st = try await caller.call(API.SyncGroupNow.self, EmptyParams(), timeout: nil)
                    self?.last = st
                    self?.onStatus?(st)
                }
            } catch {
                self?.onFailure?(error)
            }
            self?.running = false
        }
    }

    private static func unlocked(_ st: SyncGroupStatus) -> Bool {
        st.phase == .running || st.phase == .error
    }
}
