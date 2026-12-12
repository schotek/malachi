// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/apicompose.h"

#include "core/jsondecode.h"

namespace malachi {

namespace {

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

void put(QJsonObject *o, const char *key, const QString &value) {
    if (!value.isEmpty())
        o->insert(QLatin1String(key), value);
}

void put(QJsonObject *o, const char *key, bool value) {
    if (value)
        o->insert(QLatin1String(key), true);
}

QJsonArray strings(const QStringList &items) {
    QJsonArray out;
    for (const QString &item : items)
        out.append(item);
    return out;
}

// The base64 member `key` of a result; a member that is not base64 is an
// error. Padded, as Go's encoding/json writes and reads a []byte.
QByteArray base64(JsonReader &r, const char *key) {
    const QString data = r.string(key);
    if (data.isEmpty())
        return QByteArray();
    const QByteArray latin = data.toLatin1();
    const auto decoded = QByteArray::fromBase64Encoding(latin, QByteArray::AbortOnBase64DecodingErrors);
    if (decoded.decodingStatus != QByteArray::Base64DecodingStatus::Ok || latin.size() != data.size() ||
        latin.size() % 4 != 0) {
        r.fail(QLatin1String(key), QStringLiteral("not base64"));
        return QByteArray();
    }
    return decoded.decoded;
}

qint64 size(qint64 value) {
    return value < 0 ? 0 : value;
}

} // namespace

// api.IssueInfo as the Go client's struct sends it back in a comment
// draft; draft.save reads none of it.
QJsonObject issueInfoToJson(const IssueInfo &issue) {
    QJsonObject o;
    o.insert(QLatin1String("key"), issue.key);
    put(&o, "url", issue.url);
    o.insert(QLatin1String("summary"), issue.summary);
    o.insert(QLatin1String("status"), issue.status);
    put(&o, "statusCategory", issue.statusCategoryName);
    put(&o, "type", issue.type);
    put(&o, "priority", issue.priority);
    put(&o, "assignee", issue.assignee);
    put(&o, "reporter", issue.reporter);
    put(&o, "assignedToMe", issue.assignedToMe);
    put(&o, "watching", issue.watching);
    if (!issue.commentVisibilities.isEmpty())
        o.insert(QLatin1String("commentVisibilities"), strings(issue.commentVisibilities));
    return o;
}

ComposeMode composeModeFromName(const QString &name) {
    if (name == QLatin1String("new"))
        return ComposeMode::New;
    if (name == QLatin1String("reply"))
        return ComposeMode::Reply;
    if (name == QLatin1String("replyAll"))
        return ComposeMode::ReplyAll;
    if (name == QLatin1String("forward"))
        return ComposeMode::Forward;
    return ComposeMode::Unknown;
}

QString composeModeName(ComposeMode mode) {
    switch (mode) {
    case ComposeMode::New:
        return QStringLiteral("new");
    case ComposeMode::Reply:
        return QStringLiteral("reply");
    case ComposeMode::ReplyAll:
        return QStringLiteral("replyAll");
    case ComposeMode::Forward:
        return QStringLiteral("forward");
    case ComposeMode::Unknown:
        break;
    }
    return QString();
}

QJsonObject addressToJson(const Address &address) {
    QJsonObject o;
    put(&o, "name", address.name);
    o.insert(QLatin1String("address"), address.address);
    return o;
}

QJsonArray addressesToJson(const QList<Address> &addresses) {
    QJsonArray out;
    for (const Address &a : addresses)
        out.append(addressToJson(a));
    return out;
}

QJsonObject DraftAttachment::toJson() const {
    QJsonObject o;
    o.insert(QLatin1String("id"), id);
    o.insert(QLatin1String("filename"), filename);
    o.insert(QLatin1String("contentType"), contentType);
    o.insert(QLatin1String("size"), size);
    o.insert(QLatin1String("inline"), isInline);
    put(&o, "contentId", contentId);
    return o;
}

bool DraftAttachment::fromJson(const QJsonValue &value, DraftAttachment *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    DraftAttachment v;
    v.id = r.string("id");
    v.filename = r.string("filename");
    v.contentType = r.string("contentType");
    v.size = malachi::size(r.integer64("size"));
    v.isInline = r.boolean("inline");
    v.contentId = r.string("contentId");
    return finish(r, v, out, problem);
}

QJsonObject DraftComment::toJson() const {
    QJsonObject o;
    o.insert(QLatin1String("issue"), issueInfoToJson(issue));
    o.insert(QLatin1String("visibility"), visibility);
    return o;
}

bool DraftComment::fromJson(const QJsonValue &value, DraftComment *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    DraftComment v;
    r.nested("issue", &v.issue);
    v.visibility = r.string("visibility");
    return finish(r, v, out, problem);
}

QJsonObject Draft::toJson() const {
    QJsonObject o;
    put(&o, "id", id);
    o.insert(QLatin1String("accountId"), accountId);
    o.insert(QLatin1String("version"), version);
    o.insert(QLatin1String("to"), addressesToJson(to));
    if (!cc.isEmpty())
        o.insert(QLatin1String("cc"), addressesToJson(cc));
    if (!bcc.isEmpty())
        o.insert(QLatin1String("bcc"), addressesToJson(bcc));
    o.insert(QLatin1String("subject"), subject);
    o.insert(QLatin1String("textBody"), textBody);
    put(&o, "htmlBody", htmlBody);
    put(&o, "inReplyTo", inReplyTo);
    put(&o, "forwarding", forwarding);
    if (!attachments.isEmpty()) {
        QJsonArray items;
        for (const DraftAttachment &a : attachments)
            items.append(a.toJson());
        o.insert(QLatin1String("attachments"), items);
    }
    put(&o, "replaces", replaces);
    if (comment)
        o.insert(QLatin1String("comment"), comment->toJson());
    put(&o, "local", local);
    return o;
}

bool Draft::fromJson(const QJsonValue &value, Draft *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    Draft v;
    v.id = r.string("id");
    v.accountId = r.string("accountId");
    v.version = r.integer("version");
    v.to = r.list<Address>("to");
    v.cc = r.list<Address>("cc");
    v.bcc = r.list<Address>("bcc");
    v.subject = r.string("subject");
    v.textBody = r.string("textBody");
    v.htmlBody = r.string("htmlBody");
    v.inReplyTo = r.string("inReplyTo");
    v.forwarding = r.string("forwarding");
    v.attachments = r.list<DraftAttachment>("attachments");
    v.replaces = r.string("replaces");
    DraftComment comment;
    if (r.nested("comment", &comment))
        v.comment = comment;
    v.local = r.boolean("local");
    v.updatedAt = r.time("updatedAt");
    return finish(r, v, out, problem);
}

bool DraftSaveResult::fromJson(const QJsonValue &value, DraftSaveResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    DraftSaveResult v;
    v.draftId = r.requiredString("draftId");
    v.version = r.integer("version");
    v.textBody = r.string("textBody");
    v.htmlBody = r.string("htmlBody");
    r.nested("blocked", &v.blocked);
    v.attachments = r.list<DraftAttachment>("attachments");
    return finish(r, v, out, problem);
}

bool DraftListResult::fromJson(const QJsonValue &value, DraftListResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    DraftListResult v;
    v.drafts = r.list<Draft>("drafts");
    r.nested("page", &v.page);
    return finish(r, v, out, problem);
}

bool DraftGetResult::fromJson(const QJsonValue &value, DraftGetResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    DraftGetResult v;
    r.nested("draft", &v.draft, true);
    return finish(r, v, out, problem);
}

QJsonObject DraftCreateParams::toJson() const {
    QJsonObject o;
    o.insert(QLatin1String("accountId"), accountId);
    o.insert(QLatin1String("mode"), composeModeName(mode));
    put(&o, "messageId", messageId);
    put(&o, "mailto", mailto);
    put(&o, "attribution", attribution);
    put(&o, "messageAccountId", messageAccountId);
    if (!messageIds.isEmpty())
        o.insert(QLatin1String("messageIds"), strings(messageIds));
    return o;
}

bool DraftCreateResult::fromJson(const QJsonValue &value, DraftCreateResult *out, QString *problem,
                                 const QString &path) {
    JsonReader r(value, path);
    DraftCreateResult v;
    r.nested("draft", &v.draft, true);
    v.quoted = r.string("quoted");
    r.nested("blocked", &v.blocked);
    v.skipped = r.list<Attachment>("skipped");
    return finish(r, v, out, problem);
}

bool DraftOpenResult::fromJson(const QJsonValue &value, DraftOpenResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    DraftOpenResult v;
    r.nested("draft", &v.draft, true);
    r.nested("blocked", &v.blocked);
    v.skipped = r.list<Attachment>("skipped");
    return finish(r, v, out, problem);
}

bool DraftMarkdownResult::fromJson(const QJsonValue &value, DraftMarkdownResult *out, QString *problem,
                                   const QString &path) {
    JsonReader r(value, path);
    DraftMarkdownResult v;
    v.markdown = r.boolean("markdown");
    v.html = r.string("html");
    return finish(r, v, out, problem);
}

bool MessageSendResult::fromJson(const QJsonValue &value, MessageSendResult *out, QString *problem,
                                 const QString &path) {
    JsonReader r(value, path);
    MessageSendResult v;
    v.outboxId = r.string("outboxId");
    return finish(r, v, out, problem);
}

bool AttachmentImportResult::fromJson(const QJsonValue &value, AttachmentImportResult *out, QString *problem,
                                      const QString &path) {
    JsonReader r(value, path);
    AttachmentImportResult v;
    r.nested("attachment", &v.attachment, true);
    return finish(r, v, out, problem);
}

bool AttachmentGetResult::fromJson(const QJsonValue &value, AttachmentGetResult *out, QString *problem,
                                   const QString &path) {
    JsonReader r(value, path);
    AttachmentGetResult v;
    v.attachmentId = r.string("attachmentId");
    v.filename = r.string("filename");
    v.contentType = r.string("contentType");
    v.size = malachi::size(r.integer64("size"));
    v.data = base64(r, "data");
    return finish(r, v, out, problem);
}

bool Contact::fromJson(const QJsonValue &value, Contact *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    Contact v;
    v.name = r.string("name");
    v.address = r.string("address");
    v.source = r.string("source");
    v.book = r.string("book");
    v.contactId = r.string("contactId");
    return finish(r, v, out, problem);
}

bool ContactSearchResult::fromJson(const QJsonValue &value, ContactSearchResult *out, QString *problem,
                                   const QString &path) {
    JsonReader r(value, path);
    ContactSearchResult v;
    v.contacts = r.list<Contact>("contacts");
    return finish(r, v, out, problem);
}

QJsonObject draftSaveParams(const Draft &draft) {
    return QJsonObject{{QLatin1String("draft"), draft.toJson()}};
}

QJsonObject draftListParams(const QString &accountId, const QString &cursor, int limit) {
    QJsonObject params;
    params.insert(QLatin1String("accountId"), accountId);
    params.insert(QLatin1String("page"), pageParams(cursor, limit));
    return params;
}

QJsonObject draftParams(const QString &accountId, const QString &draftId) {
    return QJsonObject{{QLatin1String("accountId"), accountId}, {QLatin1String("draftId"), draftId}};
}

QJsonObject draftOpenParams(const QString &accountId, const QString &messageId) {
    return QJsonObject{{QLatin1String("accountId"), accountId}, {QLatin1String("messageId"), messageId}};
}

QJsonObject draftMarkdownParams(const QString &text) {
    return QJsonObject{{QLatin1String("text"), text}};
}

QJsonObject messageSendParams(const QString &accountId, const QString &draftId, int version) {
    return QJsonObject{{QLatin1String("accountId"), accountId},
                       {QLatin1String("draftId"), draftId},
                       {QLatin1String("version"), version}};
}

QJsonObject outboxRetryParams(const QString &accountId, const QString &messageId) {
    return QJsonObject{{QLatin1String("accountId"), accountId}, {QLatin1String("messageId"), messageId}};
}

QJsonObject attachmentImportPathParams(const QString &accountId, const QString &path, bool isInline,
                                       const QString &filename) {
    QJsonObject params;
    params.insert(QLatin1String("accountId"), accountId);
    params.insert(QLatin1String("path"), path);
    put(&params, "filename", filename);
    put(&params, "inline", isInline);
    return params;
}

QJsonObject attachmentImportDataParams(const QString &accountId, const QByteArray &data, const QString &filename,
                                       bool isInline) {
    QJsonObject params;
    params.insert(QLatin1String("accountId"), accountId);
    params.insert(QLatin1String("data"), QString::fromLatin1(data.toBase64()));
    params.insert(QLatin1String("filename"), filename);
    put(&params, "inline", isInline);
    return params;
}

QJsonObject attachmentParams(const QString &accountId, const QString &attachmentId) {
    return QJsonObject{{QLatin1String("accountId"), accountId}, {QLatin1String("attachmentId"), attachmentId}};
}

QJsonObject contactSearchParams(const QString &accountId, const QString &query, int limit, const QString &scope) {
    QJsonObject params;
    params.insert(QLatin1String("accountId"), accountId);
    params.insert(QLatin1String("query"), query);
    if (limit > 0)
        params.insert(QLatin1String("limit"), limit);
    put(&params, "scope", scope);
    return params;
}

} // namespace malachi
