// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/pendingdraft/pendingdraft.go (prefix, SnippetRunes,
// MessageID, DraftID, Is, Summary, Snippet, Thread, place, MergeMessages,
// MergeThreads, Message). No macOS counterpart yet.
//
// The drafts a Drafts folder's listing returns beside its rows
// (message.list and thread.list "drafts", docs/api.md §4.3): saved a moment
// ago, their copy not a row of the folder yet. Each is shown as a row of the
// list under an id no message has. The row is the draft, not a message: no
// message.* method takes its id; it opens with draft.get, goes with
// draft.delete and allows nothing else. Runes are Unicode scalar values.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using Malachi.Core.Api;

namespace Malachi.Core.Model;

/// <summary>ui/internal/pendingdraft: the rows of the drafts that have no copy in the Drafts folder yet.</summary>
public static partial class PendingDraft
{
    /// <summary>pendingdraft.SnippetRunes: caps the row's snippet.</summary>
    public const int SnippetRunes = 200;

    // pendingdraft.prefix: the daemon's message ids never contain a colon.
    private const string Prefix = "draft:";

    /// <summary>pendingdraft.MessageID: the id of the row of draft <paramref name="id"/>.</summary>
    public static MessageId RowId(DraftId id) => new(Prefix + id.Value);

    /// <summary>pendingdraft.DraftID: the draft whose row has the id; null for a message's id.</summary>
    public static DraftId? DraftOf(MessageId id) =>
        id.Value is { } v && v.Length > Prefix.Length && v.StartsWith(Prefix, StringComparison.Ordinal)
            ? new DraftId(v[Prefix.Length..])
            : (DraftId?)null;

    /// <summary>pendingdraft.Is: whether <paramref name="id"/> is a pending draft's row.</summary>
    public static bool Is(MessageId id) => DraftOf(id) is not null;

    /// <summary>
    /// pendingdraft.Summary: the row of draft <paramref name="d"/> in
    /// <paramref name="folder"/> (the listed Drafts folder): from the user
    /// (<paramref name="self"/>, null for an account without an address),
    /// read, dated by the last save. It has no thread: a pending draft is a
    /// row of its own in a list of conversations too.
    /// </summary>
    public static MessageSummary Summary(Draft d, FolderId folder, Address? self)
    {
        ArgumentNullException.ThrowIfNull(d);
        return new MessageSummary
        {
            Id = RowId(d.Id ?? new DraftId("")),
            AccountId = d.AccountId,
            FolderId = folder,
            From = self is { } a && (a.Email.Length > 0 || !string.IsNullOrEmpty(a.Name)) ? [a] : [],
            To = d.To,
            Subject = d.Subject,
            Date = d.UpdatedAt,
            Snippet = Snippet(d.TextBody),
            Flags = [Flag.Seen, Flag.Draft],
            Size = 0,
            HasAttachments = d.Attachments?.Any(x => x.Inline != true) == true,
        };
    }

    /// <summary>
    /// pendingdraft.Snippet: the start of <paramref name="text"/> on one
    /// line: runs of white space are one space, control characters are
    /// dropped, at most <see cref="SnippetRunes"/> runes.
    /// </summary>
    public static string Snippet(string text)
    {
        ArgumentNullException.ThrowIfNull(text);
        var b = new StringBuilder();
        var n = 0;
        var space = false;
        foreach (var r in text.EnumerateRunes())
        {
            if (Rune.IsWhiteSpace(r))
            {
                space = b.Length > 0;
                continue;
            }
            if (Rune.IsControl(r))
            {
                continue;
            }
            if (n >= SnippetRunes || (space && n + 1 >= SnippetRunes))
            {
                break;
            }
            if (space)
            {
                b.Append(' ');
                n++;
                space = false;
            }
            b.Append(r.ToString());
            n++;
        }
        return b.ToString();
    }

    /// <summary>
    /// pendingdraft.Thread: the row of summary <paramref name="s"/> in a list
    /// of conversations: a conversation of one message under the row's own
    /// id, so that it is a plain row and nothing asks thread.get for it.
    /// </summary>
    public static ThreadSummary Thread(MessageSummary s)
    {
        ArgumentNullException.ThrowIfNull(s);
        return new ThreadSummary
        {
            Id = new ThreadId(s.Id.Value),
            AccountId = s.AccountId,
            Subject = s.Subject,
            Participants = s.From,
            MessageCount = 1,
            UnreadCount = 0,
            LatestDate = s.Date,
            Latest = s,
            Snippet = s.Snippet,
            Flags = s.Flags,
            HasAttachments = s.HasAttachments,
            FolderIds = [s.FolderId],
        };
    }

    /// <summary>
    /// pendingdraft.MergeMessages: the rows of the pending drafts
    /// (<see cref="Summary"/> each) among the first page of the folder's
    /// messages; <paramref name="rows"/> keeps its order, a draft whose row
    /// is in the list already is skipped. The result is a new list.
    /// </summary>
    public static IReadOnlyList<MessageSummary> MergeMessages(IReadOnlyList<MessageSummary> rows, IReadOnlyList<MessageSummary> drafts) =>
        Merge(rows, drafts, static d => d, static r => r.Id.Value, static r => r.Flags, static r => r.Date);

    /// <summary>
    /// pendingdraft.MergeThreads: <see cref="MergeMessages"/> for a list of
    /// conversations: each draft is a conversation of its own
    /// (<see cref="Thread"/>), placed by the date of its row.
    /// </summary>
    public static IReadOnlyList<ThreadSummary> MergeThreads(IReadOnlyList<ThreadSummary> rows, IReadOnlyList<MessageSummary> drafts) =>
        Merge(rows, drafts, Thread, static r => r.Id.Value, static r => r.Flags, static r => r.LatestDate);

    // MergeMessages and MergeThreads, and place: a list ordered newest first,
    // or flagged first and then newest first. A pending draft is never
    // flagged, so it goes before the first unflagged row that is older, at
    // the end when there is none.
    private static List<T> Merge<T>(
        IReadOnlyList<T> rows,
        IReadOnlyList<MessageSummary> drafts,
        Func<MessageSummary, T> make,
        Func<T, string> id,
        Func<T, IReadOnlyList<Flag>> flags,
        Func<T, DateTimeOffset> date)
    {
        ArgumentNullException.ThrowIfNull(rows);
        ArgumentNullException.ThrowIfNull(drafts);
        List<T> output = [.. rows];
        var seen = new HashSet<string>(output.Select(id), StringComparer.Ordinal);
        foreach (var d in drafts)
        {
            var row = make(d);
            if (!seen.Add(id(row)))
            {
                continue;
            }
            var at = output.FindIndex(r => !flags(r).Contains(Flag.Flagged) && date(r) < d.Date);
            output.Insert(at < 0 ? output.Count : at, row);
        }
        return output;
    }

    /// <summary>
    /// pendingdraft.Message: what the reading pane shows of draft
    /// <paramref name="d"/> under its row <paramref name="s"/>: the headers of
    /// the draft and its plain text. Nothing of it is fetched (the daemon has
    /// no message of that id), no HTML is shown and the attachments are not
    /// listed (their parts cannot be asked for); the user sees the whole
    /// draft in the compose window.
    /// </summary>
    public static (Message Message, MessageBodyResult Body) Message(Draft d, MessageSummary s)
    {
        ArgumentNullException.ThrowIfNull(d);
        ArgumentNullException.ThrowIfNull(s);
        return (
            new Message { Summary = s, Cc = d.Cc, Bcc = d.Bcc },
            new MessageBodyResult
            {
                MessageId = s.Id,
                BodyState = BodyState.Fetched,
                HasHtml = false,
                Text = d.TextBody,
                RemoteContent = RemoteContentPolicy.Block,
                SanitizerVersion = "",
            });
    }
}
