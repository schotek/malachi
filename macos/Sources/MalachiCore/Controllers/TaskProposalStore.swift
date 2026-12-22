// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation
import os

/// Port of ui/internal/assistantpanel/task_proposals.go: the application's
/// copy of the task proposals its panels show (docs/api.md §4.18,
/// docs/plans/tasks.md U17). A card in a panel's transcript names a
/// proposal by id; the store reads it from the daemon
/// (assistant.taskProposalGet) when a card first shows, again on
/// notify.taskProposalChanged, and sends the user's Add, Dismiss and the
/// editor's save (assistant.taskProposalResolve). One per application;
/// `EventProposalStore` is its model and the phases are the same.
@MainActor
public final class TaskProposalStore {
    public typealias Phase = EventProposalStore.Phase

    private struct Entry {
        var phase = Phase.loading
        var proposal: TaskProposal?
        /// The user's choice on the card (nil = the proposal's).
        var list: TaskListID?
        var generation = 0
        var reading = false
    }

    /// A read waits this long; an accept this much more per task (the
    /// daemon creates them one by one, each server-first).
    static let readTimeout: Duration = .seconds(15)
    static let addTimeout: Duration = .seconds(30)

    private let client: RPCClient
    private var entries: [String: Entry] = [:]
    private let observers = BoardObservers()
    private let log = Logger(subsystem: "io.github.schotek.Malachi", category: "assistant")

    public init(client: RPCClient) {
        self.client = client
    }

    /// Calls `f` after every change of any proposal (read, resolved, its
    /// list chosen); Go's OnChange.
    public func observe(_ f: @escaping @MainActor () -> Void) -> BoardObserverToken {
        observers.add(f)
    }

    /// The proposal with `id` and its phase; one the store has not read
    /// yet is read now (`.loading` until it arrives).
    public func proposal(_ id: String) -> (proposal: TaskProposal?, phase: Phase) {
        let e = entries[id] ?? Entry()
        if entries[id] == nil {
            entries[id] = e
        }
        if e.phase == .loading && !e.reading {
            read(id)
        }
        return (e.proposal, e.phase)
    }

    /// The list the card shows chosen: the user's choice, else the
    /// proposal's.
    public func list(_ id: String) -> TaskListID? {
        entries[id]?.list ?? entries[id]?.proposal?.listId
    }

    /// The card's list popup.
    public func setList(_ id: String, _ list: TaskListID) {
        guard list != self.list(id) else { return }
        entries[id, default: Entry()].list = list
        observers.notify()
    }

    /// notify.taskProposalChanged: a proposal the store holds is read
    /// again.
    public func changed(_ id: String) {
        guard let e = entries[id], e.phase != .missing else { return }
        read(id)
    }

    /// The card's Add: the open items (all, or `items`) go into the chosen
    /// list. They show Adding… at once; `completion` gets the daemon's
    /// error (nil also when some tasks failed: their items say why).
    public func add(_ id: String, items: [Int]? = nil, completion: (@MainActor ((any Error)?) -> Void)? = nil) {
        guard var p = entries[id]?.proposal else {
            completion?(nil)
            return
        }
        var n = 0
        for i in p.items.indices where (items == nil || items!.contains(i)) && p.items[i].state.isOpen {
            p.items[i].state = .creating
            p.items[i].error = nil
            n += 1
        }
        guard n > 0 else {
            completion?(nil)
            return
        }
        entries[id]?.proposal = p
        observers.notify()
        resolve(id, AssistantTaskProposalResolveParams(id: id, action: .accept, items: items, listId: list(id)),
                timeout: Self.readTimeout + Self.addTimeout * n, completion)
    }

    /// The card's Dismiss: every open item goes.
    public func dismiss(_ id: String, completion: (@MainActor ((any Error)?) -> Void)? = nil) {
        resolve(id, AssistantTaskProposalResolveParams(id: id, action: .dismiss), timeout: Self.readTimeout, completion)
    }

    /// Item `index` was created in the task editor opened from the card's
    /// Edit….
    public func edited(_ id: String, index: Int, completion: (@MainActor ((any Error)?) -> Void)? = nil) {
        resolve(id, AssistantTaskProposalResolveParams(id: id, action: .edited, items: [index]), timeout: Self.readTimeout,
                completion)
    }

    private func read(_ id: String) {
        entries[id, default: Entry()].generation += 1
        entries[id]?.reading = true
        let my = entries[id]!.generation
        let client = client
        Task { [weak self] in
            let result: Result<AssistantTaskProposalResult, any Error>
            do {
                result = .success(try await client.call(
                    API.AssistantTaskProposalGet.self, AssistantTaskProposalGetParams(id: id), timeout: Self.readTimeout))
            } catch {
                result = .failure(error)
            }
            guard let self, my == self.entries[id]?.generation else { return }
            self.entries[id]?.reading = false
            switch result {
            case .success(let r):
                self.entries[id]?.phase = .ready
                self.entries[id]?.proposal = r.proposal
            case .failure(let error):
                if Self.gone(error) {
                    self.entries[id]?.phase = .missing
                } else {
                    // A transient failure keeps what was read; a card still
                    // loading tries again when it is drawn next.
                    self.log.info("assistant.taskProposalGet: \(String(describing: error), privacy: .public)")
                    return
                }
            }
            self.observers.notify()
        }
    }

    private func resolve(_ id: String, _ p: AssistantTaskProposalResolveParams, timeout: Duration,
                         _ completion: (@MainActor ((any Error)?) -> Void)?) {
        entries[id, default: Entry()].generation += 1
        let my = entries[id]!.generation
        let client = client
        Task { [weak self] in
            do {
                let r = try await client.call(API.AssistantTaskProposalResolve.self, p, timeout: timeout)
                guard let self else { return }
                if my == self.entries[id]?.generation {
                    self.entries[id]?.phase = .ready
                    self.entries[id]?.proposal = r.proposal
                    self.observers.notify()
                }
                completion?(nil)
            } catch {
                guard let self else { return }
                if Self.gone(error) {
                    self.entries[id]?.phase = .missing
                    self.observers.notify()
                } else {
                    // The daemon's state is unknown (a timeout, a lost
                    // connection): read it again rather than guess.
                    self.read(id)
                }
                completion?(error)
            }
        }
    }

    /// DEVELOPMENT AID: holds `p` as read, or `phase` without a proposal,
    /// so that a card shows without a daemon (the samples' assistant).
    public func developmentSet(_ id: String, _ p: TaskProposal?, phase: Phase = .ready) {
        entries[id] = Entry(phase: phase, proposal: p)
        observers.notify()
    }

    /// The error of a proposal the daemon does not have, or of a daemon
    /// without task proposals.
    static func gone(_ error: any Error) -> Bool {
        guard let e = error as? RPCError else { return false }
        return e.code == .taskProposalNotFound || e.code == .methodNotFound || e.code == .notImplemented
    }
}
