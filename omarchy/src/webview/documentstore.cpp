// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "webview/documentstore.h"

#include "webview/lockdown.h"
#include "webview/requestgate.h"

#include <QBuffer>
#include <QMultiMap>
#include <QRandomGenerator>
#include <QWebEngineUrlRequestJob>

namespace malachi::webview {

QByteArray documentPolicyHeader() {
    return QByteArray(DocumentPolicy) + "; form-action 'none'; base-uri 'none'; frame-ancestors 'none'; sandbox allow-popups";
}

DocumentStore::DocumentStore(QObject *parent) : QObject(parent) {}

QUrl DocumentStore::publish(const QByteArray &html, const QString &partPrefix) {
    quint32 words[4];
    QRandomGenerator::system()->fillRange(words);
    const QString token =
        QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(words), sizeof words).toHex());
    m_documents.insert(token, Entry{html, partPrefix});
    ++m_published;
    QUrl url;
    url.setScheme(QLatin1String(DocumentScheme));
    url.setHost(token);
    url.setPath(QStringLiteral("/"));
    return url;
}

void DocumentStore::retire(const QUrl &url) {
    if (isDocumentUrl(url))
        m_documents.remove(url.host(QUrl::FullyEncoded));
}

bool DocumentStore::contains(const QUrl &url) const {
    return isDocumentUrl(url) && m_documents.contains(url.host(QUrl::FullyEncoded));
}

QByteArray DocumentStore::html(const QUrl &url) const {
    if (!isDocumentUrl(url))
        return QByteArray();
    const auto it = m_documents.constFind(url.host(QUrl::FullyEncoded));
    if (it == m_documents.constEnd())
        return QByteArray();
    // Never null for a document there is, an empty one included.
    return it->html.isNull() ? QByteArray("") : it->html;
}

bool DocumentStore::allows(const Entry &entry, const QUrl &partUrl) {
    if (partUrl.scheme() != QLatin1String(PartScheme))
        return false;
    // No prefix, no pictures: a caller that forgot it shows none rather
    // than any message's.
    return !entry.partPrefix.isEmpty() && partUrl.path(QUrl::FullyEncoded).startsWith(entry.partPrefix);
}

bool DocumentStore::allowsPart(const QUrl &documentUrl, const QUrl &partUrl) const {
    if (!isDocumentUrl(documentUrl))
        return false;
    const auto it = m_documents.constFind(documentUrl.host(QUrl::FullyEncoded));
    return it != m_documents.constEnd() && allows(*it, partUrl);
}

bool DocumentStore::anyAllowsPart(const QUrl &partUrl) const {
    for (const Entry &entry : m_documents) {
        if (allows(entry, partUrl))
            return true;
    }
    return false;
}

DocumentHandler::DocumentHandler(DocumentStore *store, QObject *parent)
    : QWebEngineUrlSchemeHandler(parent), m_store(store) {}

void DocumentHandler::requestStarted(QWebEngineUrlRequestJob *job) {
    if (job->requestMethod() != "GET") {
        job->fail(QWebEngineUrlRequestJob::RequestDenied);
        return;
    }
    const QByteArray html = m_store->html(job->requestUrl());
    if (html.isNull()) {
        job->fail(QWebEngineUrlRequestJob::UrlNotFound);
        return;
    }
    bool bare = false;
#ifdef MALACHI_WEBVIEW_TESTING
    bare = m_bare;
#endif
    if (!bare) {
        QMultiMap<QByteArray, QByteArray> headers;
        headers.insert("Content-Security-Policy", documentPolicyHeader());
        headers.insert("X-Content-Type-Options", "nosniff");
        headers.insert("Referrer-Policy", "no-referrer");
        headers.insert("Cache-Control", "no-store");
        headers.insert("Cross-Origin-Opener-Policy", "same-origin");
        headers.insert("Permissions-Policy",
                       "accelerometer=(), autoplay=(), camera=(), clipboard-read=(), clipboard-write=(), "
                       "display-capture=(), encrypted-media=(), fullscreen=(), geolocation=(), gyroscope=(), "
                       "magnetometer=(), microphone=(), midi=(), picture-in-picture=(), "
                       "publickey-credentials-get=(), screen-wake-lock=(), serial=(), xr-spatial-tracking=()");
        job->setAdditionalResponseHeaders(headers);
    }
    auto *body = new QBuffer(job);
    body->setData(html);
    body->open(QIODevice::ReadOnly);
    job->reply("text/html;charset=utf-8", body);
}

} // namespace malachi::webview
