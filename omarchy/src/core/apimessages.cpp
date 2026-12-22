// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/apimessages.h"

#include "core/jsondecode.h"

namespace malachi {

namespace {

int count(int value) {
    return value < 0 ? 0 : value;
}

template <typename T> bool finish(const JsonReader &reader, const T &value, T *out, QString *problem) {
    if (!reader.ok()) {
        if (problem)
            *problem = reader.problem();
        return false;
    }
    if (out)
        *out = value;
    return true;
}

// An optional nested object read by T::fromJson.
template <typename T> void optional(JsonReader &r, const char *key, std::optional<T> *out) {
    T item;
    if (r.nested(key, &item))
        *out = item;
}

void optionalError(JsonReader &r, const char *key, std::optional<ApiError> *out) {
    const QJsonValue error = r.objectValue(key);
    if (error.isUndefined())
        return;
    ApiError e;
    if (ApiError::fromJson(error, &e))
        *out = e;
    else
        r.fail(QLatin1String(key), QStringLiteral("not an error object"));
}

void readIssue(JsonReader &r, IssueInfo *v) {
    v->key = r.string("key");
    v->url = r.string("url");
    v->summary = r.string("summary");
    v->status = r.string("status");
    v->statusCategoryName = r.string("statusCategory");
    if (v->statusCategoryName == QLatin1String("todo"))
        v->statusCategory = IssueStatusCategory::Todo;
    else if (v->statusCategoryName == QLatin1String("inProgress"))
        v->statusCategory = IssueStatusCategory::InProgress;
    else if (v->statusCategoryName == QLatin1String("done"))
        v->statusCategory = IssueStatusCategory::Done;
    v->type = r.string("type");
    v->priority = r.string("priority");
    v->assignee = r.string("assignee");
    v->reporter = r.string("reporter");
    v->assignedToMe = r.boolean("assignedToMe");
    v->watching = r.boolean("watching");
    v->commentVisibilities = r.strings("commentVisibilities");
}

void put(QJsonObject *o, const char *key, const QString &value) {
    if (!value.isEmpty())
        o->insert(QLatin1String(key), value);
}

QJsonArray array(const QStringList &items) {
    QJsonArray out;
    for (const QString &item : items)
        out.append(item);
    return out;
}

} // namespace

bool PageInfo::fromJson(const QJsonValue &value, PageInfo *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    PageInfo v;
    v.nextCursor = r.string("nextCursor");
    v.total = r.integer("total");
    if (v.total < -1)
        v.total = -1;
    return finish(r, v, out, problem);
}

bool Address::fromJson(const QJsonValue &value, Address *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    Address v;
    v.name = r.string("name");
    v.address = r.string("address");
    return finish(r, v, out, problem);
}

bool OutboxInfo::fromJson(const QJsonValue &value, OutboxInfo *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    OutboxInfo v;
    v.stateName = r.string("state");
    if (v.stateName == QLatin1String("queued"))
        v.state = OutboxState::Queued;
    else if (v.stateName == QLatin1String("sending"))
        v.state = OutboxState::Sending;
    else if (v.stateName == QLatin1String("sent"))
        v.state = OutboxState::Sent;
    else if (v.stateName == QLatin1String("failed"))
        v.state = OutboxState::Failed;
    v.attempts = count(r.integer("attempts"));
    v.nextAttemptAt = r.time("nextAttemptAt");
    optionalError(r, "error", &v.error);
    return finish(r, v, out, problem);
}

bool IssueInfo::fromJson(const QJsonValue &value, IssueInfo *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    IssueInfo v;
    readIssue(r, &v);
    return finish(r, v, out, problem);
}

bool IssueChange::fromJson(const QJsonValue &value, IssueChange *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    IssueChange v;
    v.field = r.string("field");
    v.from = r.string("from");
    v.to = r.string("to");
    return finish(r, v, out, problem);
}

bool MessageIssue::fromJson(const QJsonValue &value, MessageIssue *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    MessageIssue v;
    readIssue(r, &v);
    v.itemName = r.string("item");
    if (v.itemName == QLatin1String("description"))
        v.item = IssueItemKind::Description;
    else if (v.itemName == QLatin1String("comment"))
        v.item = IssueItemKind::Comment;
    else if (v.itemName == QLatin1String("event"))
        v.item = IssueItemKind::Event;
    v.visibility = r.string("visibility");
    v.changes = r.list<IssueChange>("changes");
    v.via = r.string("via");
    v.edited = r.boolean("edited");
    v.mine = r.boolean("mine");
    return finish(r, v, out, problem);
}

bool BulkInfo::fromJson(const QJsonValue &value, BulkInfo *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    BulkInfo v;
    v.kind = r.string("kind");
    v.listId = r.string("listId");
    v.domain = r.string("domain");
    return finish(r, v, out, problem);
}

bool InvitationSummary::fromJson(const QJsonValue &value, InvitationSummary *out, QString *problem,
                                 const QString &path) {
    JsonReader r(value, path);
    InvitationSummary v;
    v.method = r.string("method");
    v.kind = r.string("kind");
    v.state = r.string("state");
    v.title = r.string("title");
    v.start = r.time("start");
    v.end = r.time("end");
    v.startDate = r.string("startDate");
    v.allDay = r.boolean("allDay");
    optional(r, "organizer", &v.organizer);
    optional(r, "replyFrom", &v.replyFrom);
    v.replyResponse = r.string("replyResponse");
    v.ownEvent = r.boolean("ownEvent");
    v.raw = value.toObject();
    return finish(r, v, out, problem);
}

bool MessageSignature::fromJson(const QJsonValue &value, MessageSignature *out, QString *problem,
                                const QString &path) {
    JsonReader r(value, path);
    MessageSignature v;
    v.kind = r.string("kind");
    v.status = r.string("status");
    return finish(r, v, out, problem);
}

void MessageSummary::read(JsonReader &r, MessageSummary *v) {
    v->id = r.string("id");
    v->accountId = r.string("accountId");
    v->folderId = r.string("folderId");
    v->threadId = r.string("threadId");
    v->from = r.list<Address>("from");
    v->to = r.list<Address>("to");
    v->subject = r.string("subject");
    v->date = r.time("date");
    v->snippet = r.string("snippet");
    v->flags = r.strings("flags");
    v->hasAttachments = r.boolean("hasAttachments");
    v->size = r.integer64("size");
    if (v->size < 0)
        v->size = 0;
    optional(r, "outbox", &v->outbox);
    optional(r, "issue", &v->issue);
    optional(r, "bulk", &v->bulk);
    optional(r, "invitation", &v->invitation);
    v->crmSaved = r.boolean("crmSaved");
    v->hasTask = r.boolean("hasTask");
    optional(r, "signature", &v->signature);
}

bool MessageSummary::fromJson(const QJsonValue &value, MessageSummary *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    MessageSummary v;
    read(r, &v);
    return finish(r, v, out, problem);
}

bool MessageListResult::fromJson(const QJsonValue &value, MessageListResult *out, QString *problem,
                                 const QString &path) {
    JsonReader r(value, path);
    MessageListResult v;
    v.messages = r.list<MessageSummary>("messages");
    r.nested("page", &v.page);
    v.drafts = r.array("drafts");
    return finish(r, v, out, problem);
}

bool ThreadSummary::fromJson(const QJsonValue &value, ThreadSummary *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    ThreadSummary v;
    v.id = r.string("id");
    v.accountId = r.string("accountId");
    v.subject = r.string("subject");
    v.participants = r.list<Address>("participants");
    v.messageCount = count(r.integer("messageCount"));
    v.unreadCount = count(r.integer("unreadCount"));
    v.latestDate = r.time("latestDate");
    r.nested("latest", &v.latest);
    v.snippet = r.string("snippet");
    v.flags = r.strings("flags");
    v.hasAttachments = r.boolean("hasAttachments");
    v.folderIds = r.strings("folderIds");
    optional(r, "issue", &v.issue);
    v.sentCount = count(r.integer("sentCount"));
    v.draftCount = count(r.integer("draftCount"));
    v.taskCount = count(r.integer("taskCount"));
    return finish(r, v, out, problem);
}

bool ThreadListResult::fromJson(const QJsonValue &value, ThreadListResult *out, QString *problem,
                                const QString &path) {
    JsonReader r(value, path);
    ThreadListResult v;
    v.threads = r.list<ThreadSummary>("threads");
    r.nested("page", &v.page);
    v.drafts = r.array("drafts");
    return finish(r, v, out, problem);
}

bool ThreadGetResult::fromJson(const QJsonValue &value, ThreadGetResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    ThreadGetResult v;
    r.nested("thread", &v.thread);
    v.messages = r.list<MessageSummary>("messages");
    v.sent = r.list<MessageSummary>("sent");
    v.drafts = r.array("drafts");
    return finish(r, v, out, problem);
}

bool MatchRange::fromJson(const QJsonValue &value, MatchRange *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    MatchRange v;
    v.start = r.integer("start");
    v.end = r.integer("end");
    return finish(r, v, out, problem);
}

bool SearchResult::fromJson(const QJsonValue &value, SearchResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    SearchResult v;
    r.nested("message", &v.message);
    v.snippet = r.string("snippet");
    v.ranges = r.list<MatchRange>("ranges");
    const QJsonValue score = r.value("score");
    if (score.isDouble())
        v.score = score.toDouble();
    else if (!score.isUndefined() && !score.isNull())
        r.fail(QStringLiteral("score"), QStringLiteral("not a number"));
    return finish(r, v, out, problem);
}

bool SearchQueryResult::fromJson(const QJsonValue &value, SearchQueryResult *out, QString *problem,
                                 const QString &path) {
    JsonReader r(value, path);
    SearchQueryResult v;
    v.results = r.list<SearchResult>("results");
    r.nested("page", &v.page);
    return finish(r, v, out, problem);
}

bool SearchServerFailure::fromJson(const QJsonValue &value, SearchServerFailure *out, QString *problem,
                                   const QString &path) {
    JsonReader r(value, path);
    SearchServerFailure v;
    v.accountId = r.string("accountId");
    v.code = static_cast<ErrorCode>(r.integer("code", static_cast<int>(ErrorCode::InternalError)));
    return finish(r, v, out, problem);
}

bool SearchServerResult::fromJson(const QJsonValue &value, SearchServerResult *out, QString *problem,
                                  const QString &path) {
    JsonReader r(value, path);
    SearchServerResult v;
    v.results = r.list<SearchResult>("results");
    v.truncated = r.boolean("truncated");
    v.failed = r.list<SearchServerFailure>("failed");
    return finish(r, v, out, problem);
}

bool FolderMarkReadResult::fromJson(const QJsonValue &value, FolderMarkReadResult *out, QString *problem,
                                    const QString &path) {
    JsonReader r(value, path);
    FolderMarkReadResult v;
    v.marked = count(r.integer("marked"));
    return finish(r, v, out, problem);
}

bool FolderEmptyResult::fromJson(const QJsonValue &value, FolderEmptyResult *out, QString *problem,
                                 const QString &path) {
    JsonReader r(value, path);
    FolderEmptyResult v;
    v.deleted = count(r.integer("deleted"));
    return finish(r, v, out, problem);
}

// --- params ------------------------------------------------------------------

QJsonObject pageParams(const QString &cursor, int limit) {
    QJsonObject page;
    put(&page, "cursor", cursor);
    if (limit > 0)
        page.insert(QLatin1String("limit"), limit);
    return page;
}

QJsonObject messageListParams(const QString &accountId, const QString &folderId, const QString &cursor, int limit,
                              const QString &filter, const QString &sort) {
    QJsonObject params;
    params.insert(QLatin1String("accountId"), accountId);
    params.insert(QLatin1String("folderId"), folderId);
    params.insert(QLatin1String("page"), pageParams(cursor, limit));
    put(&params, "sort", sort);
    put(&params, "filter", filter);
    return params;
}

QJsonObject unifiedListParams(const QString &role, const QString &cursor, int limit, const QString &filter,
                              const QString &sort) {
    QJsonObject params;
    // Both ids travel empty, as the Go client's struct sends them.
    params.insert(QLatin1String("accountId"), QString());
    params.insert(QLatin1String("folderId"), QString());
    params.insert(QLatin1String("page"), pageParams(cursor, limit));
    put(&params, "sort", sort);
    put(&params, "filter", filter);
    params.insert(QLatin1String("unified"), role);
    return params;
}

QJsonObject threadGetParams(const QString &accountId, const QString &threadId, const QString &folderId, bool withSent,
                            bool withDrafts) {
    QJsonObject params;
    params.insert(QLatin1String("accountId"), accountId);
    params.insert(QLatin1String("threadId"), threadId);
    put(&params, "folderId", folderId);
    if (withSent)
        params.insert(QLatin1String("withSent"), true);
    if (withDrafts)
        params.insert(QLatin1String("withDrafts"), true);
    return params;
}

QJsonObject searchQueryParams(const QString &accountId, const QString &folderId, const QString &query,
                              const QString &cursor, int limit, bool withSent) {
    QJsonObject params;
    put(&params, "accountId", accountId);
    put(&params, "folderId", folderId);
    params.insert(QLatin1String("query"), query);
    params.insert(QLatin1String("page"), pageParams(cursor, limit));
    if (withSent)
        params.insert(QLatin1String("withSent"), true);
    return params;
}

QJsonObject searchServerParams(const QString &accountId, const QString &folderId, const QString &query) {
    QJsonObject params;
    put(&params, "accountId", accountId);
    put(&params, "folderId", folderId);
    params.insert(QLatin1String("query"), query);
    return params;
}

QJsonObject messageFlagParams(const QString &accountId, const QStringList &messageIds, const QStringList &set,
                              const QStringList &clear) {
    QJsonObject params;
    params.insert(QLatin1String("accountId"), accountId);
    params.insert(QLatin1String("messageIds"), array(messageIds));
    if (!set.isEmpty())
        params.insert(QLatin1String("set"), array(set));
    if (!clear.isEmpty())
        params.insert(QLatin1String("clear"), array(clear));
    return params;
}

QJsonObject messageMoveParams(const QString &accountId, const QStringList &messageIds,
                              const QString &targetFolderId) {
    QJsonObject params;
    params.insert(QLatin1String("accountId"), accountId);
    params.insert(QLatin1String("messageIds"), array(messageIds));
    params.insert(QLatin1String("targetFolderId"), targetFolderId);
    return params;
}

QJsonObject messageDeleteParams(const QString &accountId, const QStringList &messageIds, bool permanent) {
    QJsonObject params;
    params.insert(QLatin1String("accountId"), accountId);
    params.insert(QLatin1String("messageIds"), array(messageIds));
    if (permanent)
        params.insert(QLatin1String("permanent"), true);
    return params;
}

QJsonObject folderParams(const QString &accountId, const QString &folderId) {
    QJsonObject params;
    params.insert(QLatin1String("accountId"), accountId);
    params.insert(QLatin1String("folderId"), folderId);
    return params;
}

QJsonObject syncTriggerParams(const QString &accountId, const QString &folderId, bool full) {
    QJsonObject params;
    put(&params, "accountId", accountId);
    put(&params, "folderId", folderId);
    if (full)
        params.insert(QLatin1String("full"), true);
    return params;
}

// --- notifications -----------------------------------------------------------

bool NewMessage::fromJson(const QJsonValue &value, NewMessage *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    NewMessage v;
    v.accountId = r.requiredString("accountId");
    v.folderId = r.requiredString("folderId");
    r.nested("message", &v.message);
    return finish(r, v, out, problem);
}

bool DraftsChangedNotification::fromJson(const QJsonValue &value, DraftsChangedNotification *out, QString *problem,
                                         const QString &path) {
    JsonReader r(value, path);
    DraftsChangedNotification v;
    v.accountId = r.requiredString("accountId");
    v.threadIds = r.strings("threadIds");
    v.listOnly = r.boolean("listOnly");
    return finish(r, v, out, problem);
}

} // namespace malachi
