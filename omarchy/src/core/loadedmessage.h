// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of loadedMessage and its cache from
// ui/internal/window/message_view.go (and evictAccount of notify.go): what
// the client holds of one message it read (the full headers, the body on
// display, the other variant of the body) and the bounded cache of them.
#pragma once

#include "core/apireading.h"
#include "core/quoted.h"
#include "core/rpcclient.h"

#include <QHash>
#include <QString>
#include <QVariantMap>

#include <functional>
#include <memory>
#include <optional>

namespace malachi::reading {

// The caps of the cache: entries, and bytes of their bodies.
inline constexpr int MaxLoaded = 64;
inline constexpr int MaxLoadedBytes = 32 << 20;

struct LoadedMessage;
using LoadedPtr = std::shared_ptr<LoadedMessage>;
using BodyPtr = std::shared_ptr<const MessageBody>;
using MessagePtr = std::shared_ptr<const Message>;

// What was fetched of one message: the full header view, the body, or the
// error that prevented the body. A failed message.get keeps the summary's
// headers and is retried the next time the message is shown; a failed
// body is retried the same way.
struct LoadedMessage {
    MessagePtr msg;
    // The body on display: without the quoted history (message.body with
    // trimQuoted), or whole while quotedShown.
    BodyPtr body;
    std::optional<CallError> err; // message.body failure

    bool quotedShown = false;
    // The other variant of the body, kept for switching back without
    // asking the daemon again; dropped when body is replaced under another
    // remote-content policy.
    BodyPtr otherBody;
    bool fetchingOther = false;
    // The policy the variant switched to is asked with when it has to be
    // fetched: images the user loaded stay loaded.
    QString switchPolicy;

    quint64 seq = 0; // insertion order in the cache
    QString account; // "" for an entry made without one

    bool getting = false;
    bool fetching = false;
    QList<std::function<void(const LoadedPtr &)>> waiters;
    std::optional<CallError> getErr; // the last message.get's failure

    bool loadingImages = false;     // Load Images, until the daemon answered
    bool loadingPictures = false;   // Download Pictures, the same
    bool picturesRechecked = false; // a lost picture made the body be asked again

    // Whether nothing is left to fetch.
    bool complete() const { return msg && body; }
    // Whether the body half has an answer (content or error).
    bool bodySettled() const { return body || err; }
    // What the entry costs the cache: its body, both variants, in bytes of
    // UTF-8.
    qint64 size() const;
    // Shows the body with its quoted history (on) or without: the two
    // variants trade places, and a body error belongs to the variant left.
    // True when anything changed; body is then null when the variant has
    // yet to be fetched.
    bool showQuoted(bool on);
    // Keeps a message.body answer asked for the variant `quoted`: as body
    // when that variant is still shown, else as otherBody. `replacing` (an
    // answer under another remote-content policy) drops the other variant.
    void store(const BodyPtr &result, bool quoted, bool replacing);
    // Ends the in-flight request for the variant `quoted`; whether it is
    // the variant shown.
    bool bodyAnswered(bool quoted);
    // Whether the body on display has its quoted history folded in its
    // HTML, which the view opens in place.
    bool folded() const { return body && body->quotedFolded; }
};

// Whether the body is shown as HTML: fetched, with a sanitised document.
bool showsHtml(const MessageBody *body);
inline bool showsHtml(const BodyPtr &body) { return showsHtml(body.get()); }

// The policy message.body is asked with again for the body lm shows:
// "allow" once the user loaded its remote images, else "" (the
// preference).
QString picturesPolicy(const LoadedMessage &lm);

// The "•••" under a body for what lm shows; None for null.
QuotedOffer quotedOffer(const LoadedMessage *lm);
// The variant of the body a view asks for when the user revealed its
// quoted history.
bool quotedVariantOf(const LoadedMessage *lm, bool revealed);

// bulk.go bulkMessage: what the strip of bulk mail above message s is
// decided from, as lm holds it (null: message.get has not answered) —
// {accountId, messageId, folderId, loaded (message.get answered), message:
// {bulk: api.BulkInfo, unsubscribe: api.UnsubscribeOffer} as the API
// writes them}. The full message's classification, else the summary's
// (the strip shows at once, the button follows with the offer); empty
// for a message that is no bulk mail. What the window's bulk-mail bridge
// (app/bulkbridge.h) reads.
QVariantMap bulkRef(const MessageSummary &s, const LoadedMessage *lm);

// The message.body parameters for the variant `quoted` of a body: without
// trimQuoted only for the whole body; the HTML always comes with its
// quoted history folded.
QJsonObject bodyParams(const QString &accountId, const QString &messageId, bool quoted, const QString &policy);

// The cache: keyed by message id, entries shared with the requests in
// flight (an evicted entry is put back when its answer arrives).
class MessageCache {
public:
    explicit MessageCache(int limit = MaxLoaded, qint64 maxBytes = MaxLoadedBytes)
        : m_limit(limit), m_maxBytes(maxBytes) {}

    // The entry of id; null when there is none.
    LoadedPtr find(const QString &id) const { return m_loaded.value(id); }
    // The entry of id, created empty when there is none.
    LoadedPtr loadedFor(const QString &id);
    // Caches lm for id as the newest entry and prunes.
    void store(const QString &id, const LoadedPtr &lm);
    // Evicts the entries with the lowest seq until at most the limit
    // remain and their bodies fit; the newest entry always stays.
    void prune();
    // Drops the entries of an account, and those made without one: the
    // daemon rebuilt its messages (notify.messagesChanged).
    void evictAccount(const QString &accountId);
    void clear() { m_loaded.clear(); }

    int count() const { return int(m_loaded.size()); }
    bool contains(const QString &id) const { return m_loaded.contains(id); }
    QStringList ids() const { return m_loaded.keys(); }

private:
    QHash<QString, LoadedPtr> m_loaded;
    quint64 m_seq = 0;
    int m_limit;
    qint64 m_maxBytes;
};

} // namespace malachi::reading
