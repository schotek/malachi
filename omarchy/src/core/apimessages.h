// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The API types of the message list, transcribed from docs/api.md (§4.2
// folder.markRead and folder.empty, §4.3 message, §4.4 thread, §4.6 search,
// §4.7 sync.trigger, §5 notifications) and checked against
// backend/pkg/api/types.go. They follow core/apitypes.h: a plain struct per
// wire shape with a fromJson that reads through a JsonReader.
//
// Address and MessageSummary are defined here once for every part of the
// client: message.get's Message is a MessageSummary with more members.
//
// Every string here is a server's or a sender's (subjects, names, snippets):
// hostile input, shown as plain text only.
#pragma once

#include "core/apierror.h"
#include "core/apitypes.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace malachi {

// api.DefaultPageLimit, api.MaxPageLimit, api.MaxMessageIDsPerCall and the
// limits of threads and search.
inline constexpr int DefaultPageLimit = 50;
inline constexpr int MaxPageLimit = 500;
inline constexpr int MaxMessageIdsPerCall = 1000;
inline constexpr int MaxThreadMessages = 500;
inline constexpr int MaxThreadParticipants = 8;
inline constexpr int MaxThreadDrafts = 20;
inline constexpr int MaxSearchQueryBytes = 1024;
inline constexpr int MaxSearchTerms = 32;
inline constexpr int MaxSearchTotal = 1000;
inline constexpr int MaxServerSearchResults = 200;
inline constexpr int ServerSearchKeepDays = 30;
inline constexpr int MaxForwardMessages = 20;

// api.Flag names.
namespace flag {
inline constexpr char Seen[] = "seen";
inline constexpr char Answered[] = "answered";
inline constexpr char Flagged[] = "flagged";
inline constexpr char Draft[] = "draft";
inline constexpr char Deleted[] = "deleted";
inline constexpr char Junk[] = "junk";
inline constexpr char Forwarded[] = "forwarded";
} // namespace flag

// api.SortOrder and api.MessageFilter names.
namespace sortorder {
inline constexpr char DateDesc[] = "dateDesc";
inline constexpr char DateAsc[] = "dateAsc";
inline constexpr char FlaggedFirst[] = "flaggedFirst";
} // namespace sortorder

namespace messagefilter {
inline constexpr char All[] = "all";
inline constexpr char Unread[] = "unread";
inline constexpr char Flagged[] = "flagged";
} // namespace messagefilter

// api.PageInfo. total is -1 when the daemon cannot cheaply compute it.
struct PageInfo {
    QString nextCursor; // empty on the last page
    int total = 0;

    static bool fromJson(const QJsonValue &value, PageInfo *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.Address: a parsed mailbox. Both members are attacker-controlled.
struct Address {
    QString name;
    QString address;

    bool operator==(const Address &o) const { return name == o.name && address == o.address; }
    bool operator!=(const Address &o) const { return !(*this == o); }

    static bool fromJson(const QJsonValue &value, Address *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.OutboxState.
enum class OutboxState { Unknown, Queued, Sending, Sent, Failed };

// api.OutboxInfo: the delivery state of a message in the outbox.
struct OutboxInfo {
    OutboxState state = OutboxState::Unknown;
    QString stateName; // as sent
    int attempts = 0;
    QDateTime nextAttemptAt;       // invalid when absent
    std::optional<ApiError> error; // the last failure

    static bool fromJson(const QJsonValue &value, OutboxInfo *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.IssueStatusCategory; an unknown value is None.
enum class IssueStatusCategory { None, Todo, InProgress, Done };

// api.IssueItemKind.
enum class IssueItemKind { Unknown, Description, Comment, Event };

// api.IssueInfo: an issue as the daemon last synchronised it.
struct IssueInfo {
    QString key;
    QString url;
    QString summary;
    QString status;
    IssueStatusCategory statusCategory = IssueStatusCategory::None;
    QString statusCategoryName; // as sent
    QString type;
    QString priority;
    QString assignee;
    QString reporter;
    bool assignedToMe = false;
    bool watching = false;
    QStringList commentVisibilities; // "public", "internal"

    static bool fromJson(const QJsonValue &value, IssueInfo *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.IssueChange: one change an event message stands for.
struct IssueChange {
    QString field; // "status", "assignee"; an open enumeration
    QString from;
    QString to;

    static bool fromJson(const QJsonValue &value, IssueChange *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.MessageIssue: the issue and what the message is of it.
struct MessageIssue : IssueInfo {
    IssueItemKind item = IssueItemKind::Unknown;
    QString itemName;   // as sent
    QString visibility; // "public", "internal" or empty
    QList<IssueChange> changes;
    QString via;
    bool edited = false;
    bool mine = false;

    static bool fromJson(const QJsonValue &value, MessageIssue *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.BulkInfo. kind is "newsletter", "list" or "automated".
struct BulkInfo {
    QString kind;
    QString listId;
    QString domain;

    static bool fromJson(const QJsonValue &value, BulkInfo *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.InvitationSummary: what a list pill shows of a calendar part. The
// enumerations (method, kind, state, replyResponse) stay as sent.
struct InvitationSummary {
    QString method;
    QString kind;
    QString state;
    QString title;
    QDateTime start; // invalid when absent
    QDateTime end;
    QString startDate; // "2026-01-31" of an all-day event
    bool allDay = false;
    std::optional<Address> organizer;
    std::optional<Address> replyFrom;
    QString replyResponse;
    bool ownEvent = false;
    // The object as the daemon sent it, for the calendar's Go code, which
    // reads api.InvitationSummary itself (listrows.h invitationLook); empty
    // for a summary not read from JSON.
    QJsonObject raw;

    static bool fromJson(const QJsonValue &value, InvitationSummary *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.MessageSignature: kind ("smime", "pgp") and status, as sent.
struct MessageSignature {
    QString kind;
    QString status;

    static bool fromJson(const QJsonValue &value, MessageSignature *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.MessageSummary: the list-view projection of a message.
struct MessageSummary {
    QString id;
    QString accountId;
    QString folderId;
    QString threadId;
    QList<Address> from;
    QList<Address> to;
    QString subject;
    QDateTime date; // UTC; invalid when absent
    QString snippet;
    QStringList flags;
    bool hasAttachments = false;
    qint64 size = 0;
    std::optional<OutboxInfo> outbox;
    std::optional<MessageIssue> issue;
    std::optional<BulkInfo> bulk;
    std::optional<InvitationSummary> invitation;
    bool crmSaved = false;
    // An open task is linked to the message (any copy of it).
    bool hasTask = false;
    std::optional<MessageSignature> signature;

    bool hasFlag(const char *name) const { return flags.contains(QLatin1String(name)); }
    bool isSeen() const { return hasFlag(flag::Seen); }
    bool isFlagged() const { return hasFlag(flag::Flagged); }

    // Reads the members of a summary from a reader, for a type that has
    // more of them in the same object (message.get's Message).
    static void read(class JsonReader &reader, MessageSummary *out);
    static bool fromJson(const QJsonValue &value, MessageSummary *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of message.list.
struct MessageListResult {
    QList<MessageSummary> messages;
    PageInfo page;
    // Of a Drafts folder's first page only: the drafts saved a moment ago
    // whose copy is not a row of the folder yet (api.Draft objects as
    // sent; core/pendingdraft.h).
    QJsonArray drafts;

    static bool fromJson(const QJsonValue &value, MessageListResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.ThreadSummary: a conversation in the scope it was listed for.
struct ThreadSummary {
    QString id;
    QString accountId;
    QString subject;
    QList<Address> participants;
    int messageCount = 0;
    int unreadCount = 0;
    QDateTime latestDate;
    MessageSummary latest;
    QString snippet;
    QStringList flags;
    bool hasAttachments = false;
    QStringList folderIds;
    std::optional<IssueInfo> issue;
    int sentCount = 0;
    int draftCount = 0;
    // Members in scope with an open linked task.
    int taskCount = 0;

    bool hasFlag(const char *name) const { return flags.contains(QLatin1String(name)); }

    static bool fromJson(const QJsonValue &value, ThreadSummary *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of thread.list.
struct ThreadListResult {
    QList<ThreadSummary> threads;
    PageInfo page;
    // As MessageListResult::drafts.
    QJsonArray drafts;

    static bool fromJson(const QJsonValue &value, ThreadListResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of thread.get. The drafts (api.Draft) are not typed here: they
// stay as sent.
struct ThreadGetResult {
    ThreadSummary thread;
    QList<MessageSummary> messages; // oldest first
    QList<MessageSummary> sent;     // only with withSent and a folder
    QJsonArray drafts;              // only with withDrafts and a folder

    static bool fromJson(const QJsonValue &value, ThreadGetResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.MatchRange: a byte range within SearchResult.snippet (UTF-8).
struct MatchRange {
    int start = 0;
    int end = 0;

    bool operator==(const MatchRange &o) const { return start == o.start && end == o.end; }

    static bool fromJson(const QJsonValue &value, MatchRange *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.SearchResult.
struct SearchResult {
    MessageSummary message;
    QString snippet; // plain text, never HTML
    QList<MatchRange> ranges;
    double score = 0;

    static bool fromJson(const QJsonValue &value, SearchResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of search.query.
struct SearchQueryResult {
    QList<SearchResult> results;
    PageInfo page;

    static bool fromJson(const QJsonValue &value, SearchQueryResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// api.SearchServerFailure.
struct SearchServerFailure {
    QString accountId;
    ErrorCode code = ErrorCode::InternalError;

    static bool fromJson(const QJsonValue &value, SearchServerFailure *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of search.server.
struct SearchServerResult {
    QList<SearchResult> results;
    bool truncated = false;
    QList<SearchServerFailure> failed;

    static bool fromJson(const QJsonValue &value, SearchServerResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of folder.markRead.
struct FolderMarkReadResult {
    int marked = 0;

    static bool fromJson(const QJsonValue &value, FolderMarkReadResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// The result of folder.empty.
struct FolderEmptyResult {
    int deleted = 0;

    static bool fromJson(const QJsonValue &value, FolderEmptyResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// --- params ------------------------------------------------------------------
// Members that are empty or zero are left out, as omitempty leaves them.

// api.Page.
QJsonObject pageParams(const QString &cursor, int limit);

// message.list and thread.list of a folder. `filter` and `sort` are names of
// messagefilter and sortorder, or empty.
QJsonObject messageListParams(const QString &accountId, const QString &folderId, const QString &cursor, int limit,
                              const QString &filter = QString(), const QString &sort = QString());
// The same of the unified listing (docs/api.md §4.3): `role` is "inbox".
QJsonObject unifiedListParams(const QString &role, const QString &cursor, int limit,
                              const QString &filter = QString(), const QString &sort = QString());
QJsonObject threadGetParams(const QString &accountId, const QString &threadId, const QString &folderId = QString(),
                            bool withSent = false, bool withDrafts = false);
QJsonObject searchQueryParams(const QString &accountId, const QString &folderId, const QString &query,
                              const QString &cursor, int limit, bool withSent = false);
QJsonObject searchServerParams(const QString &accountId, const QString &folderId, const QString &query);
QJsonObject messageFlagParams(const QString &accountId, const QStringList &messageIds, const QStringList &set,
                              const QStringList &clear);
QJsonObject messageMoveParams(const QString &accountId, const QStringList &messageIds,
                              const QString &targetFolderId);
QJsonObject messageDeleteParams(const QString &accountId, const QStringList &messageIds, bool permanent = false);
// folder.markRead and folder.empty.
QJsonObject folderParams(const QString &accountId, const QString &folderId);
QJsonObject syncTriggerParams(const QString &accountId = QString(), const QString &folderId = QString(),
                              bool full = false);

// --- notifications (docs/api.md §5) ------------------------------------------

// notify.newMessage with its message typed (core/apitypes.h keeps it as
// sent for the sidebar).
struct NewMessage {
    QString accountId;
    QString folderId;
    MessageSummary message;

    static bool fromJson(const QJsonValue &value, NewMessage *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// notify.draftsChanged. No thread ids = any thread of the account.
// listOnly: only the drafts a Drafts folder's listing returns changed, no
// conversation's.
struct DraftsChangedNotification {
    QString accountId;
    QStringList threadIds;
    bool listOnly = false;

    static bool fromJson(const QJsonValue &value, DraftsChangedNotification *out, QString *problem = nullptr,
                         const QString &path = QString());
};

} // namespace malachi
