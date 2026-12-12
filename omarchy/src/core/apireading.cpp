// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/apireading.h"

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

template <typename T> void optional(JsonReader &r, const char *key, std::optional<T> *out) {
    T value;
    if (r.nested(key, &value))
        *out = value;
}

int count(int value) {
    return value < 0 ? 0 : value;
}

// A member that is an object of strings; a value that is not a string is
// an error.
template <typename Map> void stringMap(JsonReader &r, const char *key, Map *out) {
    const QJsonValue v = r.objectValue(key);
    if (v.isUndefined())
        return;
    const QJsonObject o = v.toObject();
    for (auto it = o.constBegin(); it != o.constEnd(); ++it) {
        if (!it.value().isString()) {
            r.fail(QLatin1String(key), QStringLiteral("a value is not a string"));
            return;
        }
        out->insert(it.key(), it.value().toString());
    }
}

} // namespace

bool Attachment::fromJson(const QJsonValue &value, Attachment *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    Attachment v;
    v.partId = r.string("partId");
    v.filename = r.string("filename");
    v.contentType = r.string("contentType");
    v.size = r.integer64("size");
    if (v.size < 0)
        v.size = 0;
    v.isInline = r.boolean("inline");
    v.contentId = r.string("contentId");
    v.remote = r.boolean("remote");
    return finish(r, v, out, problem);
}

bool UnsubscribeOffer::fromJson(const QJsonValue &value, UnsubscribeOffer *out, QString *problem,
                                const QString &path) {
    JsonReader r(value, path);
    UnsubscribeOffer v;
    v.method = r.string("method");
    v.target = r.string("target");
    v.url = r.string("url");
    v.unsubscribedAt = r.time("unsubscribedAt");
    return finish(r, v, out, problem);
}

bool SignatureSigner::fromJson(const QJsonValue &value, SignatureSigner *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    SignatureSigner v;
    v.name = r.string("name");
    v.email = r.string("email");
    v.fingerprint = r.string("fingerprint");
    return finish(r, v, out, problem);
}

bool SignatureSummary::fromJson(const QJsonValue &value, SignatureSummary *out, QString *problem,
                                const QString &path) {
    JsonReader r(value, path);
    SignatureSummary v;
    v.kind = r.string("kind");
    v.status = r.string("status");
    optional(r, "signer", &v.signer);
    v.notes = r.array("notes");
    v.partId = r.string("partId");
    return finish(r, v, out, problem);
}

QJsonObject SignatureSummary::toJson() const {
    QJsonObject o{{QStringLiteral("kind"), kind}, {QStringLiteral("status"), status}};
    if (signer) {
        QJsonObject sg;
        if (!signer->name.isEmpty())
            sg.insert(QStringLiteral("name"), signer->name);
        if (!signer->email.isEmpty())
            sg.insert(QStringLiteral("email"), signer->email);
        if (!signer->fingerprint.isEmpty())
            sg.insert(QStringLiteral("fingerprint"), signer->fingerprint);
        o.insert(QStringLiteral("signer"), sg);
    }
    if (!notes.isEmpty())
        o.insert(QStringLiteral("notes"), notes);
    if (!partId.isEmpty())
        o.insert(QStringLiteral("partId"), partId);
    return o;
}

bool CrmRecord::fromJson(const QJsonValue &value, CrmRecord *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    CrmRecord v;
    v.accountId = r.string("accountId");
    v.itemGuid = r.string("itemGuid");
    v.savedAt = r.time("savedAt");
    v.checkedAt = r.time("checkedAt");
    v.isPrivate = r.boolean("private");
    v.automatic = r.boolean("auto");
    v.items = r.array("items");
    v.url = r.string("url");
    return finish(r, v, out, problem);
}

bool Message::fromJson(const QJsonValue &value, Message *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    Message v;
    MessageSummary::read(r, &v);
    v.cc = r.list<Address>("cc");
    v.bcc = r.list<Address>("bcc");
    v.replyTo = r.list<Address>("replyTo");
    v.rfcMessageId = r.string("rfcMessageId");
    v.inReplyTo = r.string("inReplyTo");
    v.references = r.strings("references");
    v.attachments = r.list<Attachment>("attachments");
    stringMap(r, "headers", &v.headers);
    optional(r, "unsubscribe", &v.unsubscribe);
    const QJsonValue card = r.objectValue("invitation");
    if (card.isObject()) {
        v.invitationCard = card.toObject();
        const QJsonValue part = v.invitationCard.value(QLatin1String("partId"));
        if (part.isString())
            v.invitationPartId = part.toString();
        else if (!part.isUndefined() && !part.isNull())
            r.fail(QStringLiteral("invitation.partId"), QStringLiteral("not a string"));
    }
    v.crm = r.list<CrmRecord>("crm");
    optional(r, "signature", &v.signatureSummary);
    return finish(r, v, out, problem);
}

bool MessageResult::fromJson(const QJsonValue &value, MessageResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    MessageResult v;
    r.nested("message", &v.message, true);
    return finish(r, v, out, problem);
}

bool BlockedContent::fromJson(const QJsonValue &value, BlockedContent *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    BlockedContent v;
    v.remoteImages = count(r.integer("remoteImages"));
    v.remoteStyles = count(r.integer("remoteStyles"));
    v.remoteFonts = count(r.integer("remoteFonts"));
    v.scripts = count(r.integer("scripts"));
    v.forms = count(r.integer("forms"));
    v.eventHandlers = count(r.integer("eventHandlers"));
    v.dangerousUrls = count(r.integer("dangerousUrls"));
    v.embeddedFrames = count(r.integer("embeddedFrames"));
    v.trackingPixels = count(r.integer("trackingPixels"));
    return finish(r, v, out, problem);
}

bool Link::fromJson(const QJsonValue &value, Link *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    Link v;
    v.text = r.string("text");
    v.href = r.string("href");
    return finish(r, v, out, problem);
}

bool MessageBody::fromJson(const QJsonValue &value, MessageBody *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    MessageBody v;
    v.messageId = r.string("messageId");
    v.bodyStateName = r.string("bodyState");
    if (v.bodyStateName == QLatin1String("fetched"))
        v.bodyState = BodyState::Fetched;
    else if (v.bodyStateName == QLatin1String("pending"))
        v.bodyState = BodyState::Pending;
    else if (v.bodyStateName == QLatin1String("tooBig"))
        v.bodyState = BodyState::TooBig;
    else if (v.bodyStateName == QLatin1String("failed"))
        v.bodyState = BodyState::Failed;
    v.hasHtml = r.boolean("hasHtml");
    v.html = r.string("html");
    v.htmlWithheld = r.boolean("htmlWithheld");
    v.text = r.string("text");
    r.nested("blocked", &v.blocked);
    v.links = r.list<Link>("links");
    stringMap(r, "inlineParts", &v.inlineParts);
    v.remotePictures = count(r.integer("remotePictures"));
    v.remoteContent = r.string("remoteContent");
    v.sanitizerVersion = r.string("sanitizerVersion");
    v.quotedTrimmed = r.boolean("quotedTrimmed");
    v.quotedFolded = r.boolean("quotedFolded");
    v.quotedText = r.string("quotedText");
    return finish(r, v, out, problem);
}

bool MessagePart::fromJson(const QJsonValue &value, MessagePart *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    MessagePart v;
    v.partId = r.string("partId");
    v.contentType = r.string("contentType");
    v.filename = r.string("filename");
    v.size = r.integer64("size");
    if (v.size < 0)
        v.size = 0;
    const QString data = r.string("data");
    if (!data.isEmpty()) {
        const auto decoded = QByteArray::fromBase64Encoding(data.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (decoded.decodingStatus != QByteArray::Base64DecodingStatus::Ok ||
            data.toLatin1().size() != data.size())
            r.fail(QStringLiteral("data"), QStringLiteral("not base64"));
        else
            v.data = decoded.decoded;
    }
    return finish(r, v, out, problem);
}

bool MessageEmbedded::fromJson(const QJsonValue &value, MessageEmbedded *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    MessageEmbedded v;
    v.partId = r.string("partId");
    r.nested("message", &v.message, true);
    r.nested("body", &v.body, true);
    return finish(r, v, out, problem);
}

bool Preferences::fromJson(const QJsonValue &value, Preferences *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    Preferences v;
    v.syncIntervalSeconds = r.integer("syncIntervalSeconds");
    v.remoteContent = r.string("remoteContent");
    v.offlineDays = r.integer("offlineDays");
    v.raw = r.object();
    return finish(r, v, out, problem);
}

bool ConfigResult::fromJson(const QJsonValue &value, ConfigResult *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    ConfigResult v;
    r.nested("preferences", &v.preferences, true);
    return finish(r, v, out, problem);
}

// --- params ------------------------------------------------------------------

QJsonObject messageParams(const QString &accountId, const QString &messageId) {
    return QJsonObject{{QStringLiteral("accountId"), accountId}, {QStringLiteral("messageId"), messageId}};
}

QJsonObject messageBodyParams(const QString &accountId, const QString &messageId, const QString &remoteContent,
                              bool trimQuoted, bool foldQuoted) {
    QJsonObject o = messageParams(accountId, messageId);
    if (!remoteContent.isEmpty())
        o.insert(QStringLiteral("remoteContent"), remoteContent);
    if (trimQuoted)
        o.insert(QStringLiteral("trimQuoted"), true);
    if (foldQuoted)
        o.insert(QStringLiteral("foldQuoted"), true);
    return o;
}

QJsonObject messagePartParams(const QString &accountId, const QString &messageId, const QString &partId) {
    QJsonObject o = messageParams(accountId, messageId);
    o.insert(QStringLiteral("partId"), partId);
    return o;
}

QJsonObject messageEmbeddedParams(const QString &accountId, const QString &messageId, const QString &partId,
                                  const QString &remoteContent) {
    QJsonObject o = messagePartParams(accountId, messageId, partId);
    if (!remoteContent.isEmpty())
        o.insert(QStringLiteral("remoteContent"), remoteContent);
    return o;
}

QJsonObject senderAddParams(const QString &address) {
    return QJsonObject{{QStringLiteral("address"), address}};
}

QJsonObject configSetRemoteContentParams(const Preferences &preferences, const QString &remoteContent) {
    QJsonObject p = preferences.raw;
    p.insert(QStringLiteral("remoteContent"), remoteContent);
    return QJsonObject{{QStringLiteral("preferences"), p}};
}

} // namespace malachi
