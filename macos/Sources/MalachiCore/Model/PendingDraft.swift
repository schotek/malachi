// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

// Port of ui/internal/pendingdraft (pendingdraft.go, waiting.go).

/// The drafts a Drafts folder's listing returns beside its rows
/// (`MessageListResult.drafts`, docs/api.md §4.3): saved a moment ago, their
/// copy not a row of the folder yet. Each is shown as a row of the list;
/// here the row gets its shape (a summary under an id no message has), its
/// place among the folder's rows and what the reading pane shows of it. The
/// row is the draft, not a message: no message.* method takes its id. It
/// opens with draft.get, goes with draft.delete and allows nothing else.
public enum PendingDraft {
    /// Starts the id of a pending draft's row. The daemon's message ids
    /// never contain a colon.
    private static let prefix = "draft:"

    /// pendingdraft.SnippetRunes: caps the row's snippet.
    public static let snippetRunes = 200

    /// pendingdraft.MessageID: the id of the row of draft `id`.
    public static func messageID(_ id: DraftID) -> MessageID {
        MessageID(prefix + id.rawValue)
    }

    /// pendingdraft.DraftID: the draft whose row has the id; nil for a
    /// message's id.
    public static func draftID(_ id: MessageID) -> DraftID? {
        guard id.rawValue.hasPrefix(prefix), id.rawValue.utf8.count > prefix.utf8.count else { return nil }
        return DraftID(String(id.rawValue.dropFirst(prefix.count)))
    }

    /// pendingdraft.Is: whether `id` is a pending draft's row.
    public static func isRow(_ id: MessageID) -> Bool {
        draftID(id) != nil
    }

    /// pendingdraft.Summary: the row of draft `d` in `folder` (the listed
    /// Drafts folder): from the user (`sender`, the account's address), read,
    /// dated by the last save, the snippet from the draft's text. It has no
    /// thread: a pending draft is a row of its own in a list of
    /// conversations too.
    public static func summary(_ d: Draft, folder: FolderID, sender: Address?) -> MessageSummary {
        MessageSummary(
            id: messageID(d.id ?? ""), accountId: d.accountId, folderId: folder, from: sender.map { [$0] } ?? [], to: d.to,
            subject: d.subject, date: d.updatedAt, snippet: snippet(d.textBody), flags: [.seen, .draft],
            hasAttachments: (d.attachments ?? []).contains { !$0.inline }, size: 0)
    }

    /// pendingdraft.Snippet: the start of `text` on one line: runs of white
    /// space are one space, control characters are dropped, at most
    /// `snippetRunes` scalars.
    public static func snippet(_ text: String) -> String {
        oneLine(text, max: snippetRunes, drop: { Assistant.isControl($0.value) }).text
    }

    /// pendingdraft.Thread: the row of summary `s` in a list of
    /// conversations: a conversation of one message under the row's own id,
    /// so that it is a plain row and nothing asks thread.get for it.
    public static func thread(_ s: MessageSummary) -> ThreadSummary {
        ThreadSummary(
            id: ThreadID(s.id.rawValue), accountId: s.accountId, subject: s.subject, participants: s.from, messageCount: 1,
            unreadCount: 0, latestDate: s.date, latest: s, snippet: s.snippet, flags: s.flags,
            hasAttachments: s.hasAttachments, folderIds: [s.folderId])
    }

    /// pendingdraft.MergeMessages: the folder's first page with the rows of
    /// the pending drafts (`summary` each) in it; `rows` keeps its order, a
    /// draft whose row is in the list already is skipped.
    public static func merge(messages rows: [MessageSummary], _ drafts: [MessageSummary]) -> [MessageSummary] {
        merge(rows, drafts, row: { $0 }, id: \.id) { (hasFlag($0.flags, .flagged), $0.date) }
    }

    /// pendingdraft.MergeThreads: the same for a list of conversations: each
    /// draft is a conversation of its own (`thread`).
    public static func merge(threads rows: [ThreadSummary], _ drafts: [MessageSummary]) -> [ThreadSummary] {
        merge(rows, drafts, row: thread, id: \.id) { (hasFlag($0.flags, .flagged), $0.latestDate) }
    }

    /// The place of a row in a list ordered newest first, or flagged first
    /// and then newest first: a pending draft is never flagged, so it goes
    /// before the first unflagged row that is older, at the end when there
    /// is none.
    private static func merge<Row, ID: Hashable>(
        _ rows: [Row], _ drafts: [MessageSummary], row: (MessageSummary) -> Row, id: KeyPath<Row, ID>,
        place: (Row) -> (flagged: Bool, date: Date)
    ) -> [Row] {
        guard !drafts.isEmpty else { return rows }
        var out = rows
        var seen = Set(rows.map { $0[keyPath: id] })
        for d in drafts {
            let r = row(d)
            guard seen.insert(r[keyPath: id]).inserted else { continue }
            let at = out.firstIndex { other in
                let o = place(other)
                return !o.flagged && o.date < d.date
            }
            out.insert(r, at: at ?? out.count)
        }
        return out
    }

    /// pendingdraft.Message: what the reading pane shows of draft `d` under
    /// its row `s`: the headers of the draft and its plain text. Nothing of
    /// it is fetched (the daemon has no message of that id), no HTML is
    /// shown and the attachments are not listed (their parts cannot be asked
    /// for); the user sees the whole draft in the compose window.
    public static func content(_ d: Draft, _ s: MessageSummary) -> (Message, MessageBodyResult) {
        (Message(summary: s, cc: d.cc, bcc: d.bcc),
         MessageBodyResult(
            messageId: s.id, bodyState: .fetched, hasHtml: false, text: d.textBody, remoteContent: .block,
            sanitizerVersion: ""))
    }

    // MARK: The status bar's hint (waiting.go)

    /// pendingdraft.WaitingSubjectRunes: caps the subject the hint names.
    public static let waitingSubjectRunes = 60

    /// pendingdraft.WaitingText: the hint at the end of the main window's
    /// status bar for the drafts an assistant left (draft.list with
    /// `assistant`, newest first as the daemon lists them): one names its
    /// subject, several are counted; "" when there are none.
    public static func waitingText(_ drafts: [Draft]) -> String {
        switch drafts.count {
        case 0:
            return ""
        case 1:
            let subject = waitingSubject(drafts[0].subject)
            return subject.isEmpty
                ? L10n.T("A draft from the assistant is waiting")
                : L10n.T("A draft from the assistant is waiting: %s", subject)
        default:
            return L10n.N(
                "%d draft from the assistant is waiting", "%d drafts from the assistant are waiting", drafts.count)
        }
    }

    /// pendingdraft.WaitingTooltip: what a click on the hint does.
    public static func waitingTooltip(_ drafts: [Draft]) -> String {
        drafts.count == 1 ? L10n.T("Open Draft") : L10n.T("Show the Drafts Folder")
    }

    /// What a click on the hint does.
    public enum WaitingOpen: Sendable, Equatable {
        /// The one draft opens in the compose window.
        case draft(Draft)
        /// The Drafts folder of the account (the newest draft's) is shown.
        case folder(AccountID)
    }

    /// pendingdraft.WaitingOpens; nil when there are no drafts.
    public static func waitingOpens(_ drafts: [Draft]) -> WaitingOpen? {
        guard let first = drafts.first else { return nil }
        return drafts.count == 1 ? .draft(first) : .folder(first.accountId)
    }

    /// pendingdraft.waitingSubject: a draft's subject for the hint: one line
    /// without control and direction characters, at most
    /// `waitingSubjectRunes` scalars (an ellipsis says that it was cut).
    static func waitingSubject(_ subject: String) -> String {
        let (text, cut) = oneLine(
            subject, max: waitingSubjectRunes,
            drop: { Assistant.isControl($0.value) || $0.properties.generalCategory == .format })
        return cut ? text + "…" : text
    }

    /// `text` on one line: white space runs are one space, the characters
    /// `drop` names are left out, at most `max` scalars; `cut` says that
    /// there was more.
    private static func oneLine(_ text: String, max: Int, drop: (Unicode.Scalar) -> Bool) -> (text: String, cut: Bool) {
        var out = String.UnicodeScalarView()
        var space = false
        for r in text.unicodeScalars {
            if Assistant.isSpace(r.value) {
                space = !out.isEmpty
                continue
            }
            if drop(r) {
                continue
            }
            if out.count + (space ? 1 : 0) >= max {
                return (String(out), true)
            }
            if space {
                out.append(" ")
                space = false
            }
            out.append(r)
        }
        return (String(out), false)
    }
}
