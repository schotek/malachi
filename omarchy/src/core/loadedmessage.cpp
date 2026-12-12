// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/loadedmessage.h"

#include <QJsonObject>

namespace malachi::reading {

qint64 LoadedMessage::size() const {
    qint64 n = 0;
    for (const BodyPtr &b : {body, otherBody}) {
        if (b)
            n += b->html.toUtf8().size() + b->text.toUtf8().size();
    }
    return n;
}

bool LoadedMessage::showQuoted(bool on) {
    if (on == quotedShown)
        return false;
    if (!otherBody)
        switchPolicy = picturesPolicy(*this);
    quotedShown = on;
    std::swap(body, otherBody);
    std::swap(fetching, fetchingOther);
    err.reset();
    return true;
}

void LoadedMessage::store(const BodyPtr &result, bool quoted, bool replacing) {
    if (quoted != quotedShown) {
        otherBody = result;
        return;
    }
    body = result;
    err.reset();
    if (replacing)
        otherBody.reset();
}

bool LoadedMessage::bodyAnswered(bool quoted) {
    if (quoted == quotedShown) {
        fetching = false;
        return true;
    }
    fetchingOther = false;
    return false;
}

bool showsHtml(const MessageBody *body) {
    return body && body->bodyState == BodyState::Fetched && !body->html.isEmpty();
}

QVariantMap bulkRef(const MessageSummary &s, const LoadedMessage *lm) {
    const Message *m = lm && lm->msg ? lm->msg.get() : nullptr;
    const std::optional<BulkInfo> &bulk = m && m->bulk ? m->bulk : s.bulk;
    if (!bulk)
        return QVariantMap();
    QJsonObject message{{QStringLiteral("bulk"), QJsonObject{{QStringLiteral("kind"), bulk->kind},
                                                             {QStringLiteral("listId"), bulk->listId},
                                                             {QStringLiteral("domain"), bulk->domain}}}};
    if (m && m->unsubscribe) {
        const UnsubscribeOffer &o = *m->unsubscribe;
        QJsonObject offer{{QStringLiteral("method"), o.method}, {QStringLiteral("target"), o.target}};
        if (!o.url.isEmpty())
            offer.insert(QStringLiteral("url"), o.url);
        if (o.unsubscribedAt.isValid())
            offer.insert(QStringLiteral("unsubscribedAt"), o.unsubscribedAt.toUTC().toString(Qt::ISODate));
        message.insert(QStringLiteral("unsubscribe"), offer);
    }
    return QVariantMap{{QStringLiteral("accountId"), s.accountId},
                       {QStringLiteral("messageId"), s.id},
                       {QStringLiteral("folderId"), s.folderId},
                       {QStringLiteral("loaded"), m != nullptr},
                       {QStringLiteral("message"), message.toVariantMap()}};
}

QString picturesPolicy(const LoadedMessage &lm) {
    if (lm.loadingImages || (lm.body && lm.body->remoteContent == QLatin1String(remotecontent::Allow)))
        return QString::fromLatin1(remotecontent::Allow);
    return QString();
}

QuotedOffer quotedOffer(const LoadedMessage *lm) {
    if (!lm)
        return QuotedOffer::None;
    if (lm->folded())
        return QuotedOffer::None; // the HTML has its own toggle
    return offerQuoted(lm->quotedShown, lm->err.has_value(), lm->body && lm->body->quotedTrimmed);
}

bool quotedVariantOf(const LoadedMessage *lm, bool revealed) {
    return quotedVariant(lm && lm->folded(), revealed);
}

QJsonObject bodyParams(const QString &accountId, const QString &messageId, bool quoted, const QString &policy) {
    return messageBodyParams(accountId, messageId, policy, !quoted, true);
}

LoadedPtr MessageCache::loadedFor(const QString &id) {
    LoadedPtr lm = m_loaded.value(id);
    if (!lm) {
        lm = std::make_shared<LoadedMessage>();
        store(id, lm);
    }
    return lm;
}

void MessageCache::store(const QString &id, const LoadedPtr &lm) {
    lm->seq = ++m_seq;
    m_loaded.insert(id, lm);
    prune();
}

void MessageCache::prune() {
    qint64 total = 0;
    for (const LoadedPtr &lm : std::as_const(m_loaded))
        total += lm->size();
    while (m_loaded.size() > 1 && (m_loaded.size() > m_limit || total > m_maxBytes)) {
        auto oldest = m_loaded.begin();
        for (auto it = m_loaded.begin(); it != m_loaded.end(); ++it) {
            if (it.value()->seq < oldest.value()->seq)
                oldest = it;
        }
        total -= oldest.value()->size();
        m_loaded.erase(oldest);
    }
}

void MessageCache::evictAccount(const QString &accountId) {
    for (auto it = m_loaded.begin(); it != m_loaded.end();) {
        if (it.value()->account.isEmpty() || it.value()->account == accountId)
            it = m_loaded.erase(it);
        else
            ++it;
    }
}

} // namespace malachi::reading
