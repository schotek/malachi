// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "webview/editorgate.h"

#include "core/editordocument.h"
#include "webview/documentstore.h"
#include "webview/lockdown.h"

#include <QBuffer>
#include <QMultiMap>
#include <QPointer>
#include <QTimer>
#include <QWebEngineUrlRequestInfo>
#include <QWebEngineUrlRequestJob>

#include <memory>

namespace malachi::webview {

EditorGateDecision decideEditor(const GateRequest &request, const DocumentStore &store,
                                const editor::CidRegistry &pictures) {
    if (request.method != "GET" || !request.url.isValid())
        return EditorGateDecision::Refused;
    const QString scheme = request.url.scheme();
    if (scheme == QLatin1String(DocumentScheme)) {
        if (request.mainFrame && isDocumentUrl(request.url) && store.contains(request.url))
            return EditorGateDecision::Document;
        return EditorGateDecision::Refused;
    }
    if (scheme == QLatin1String(EditorPictureScheme)) {
        if (!request.image)
            return EditorGateDecision::Refused;
        const QString id = editor::cidOfUrl(request.url);
        if (id.isEmpty() || !pictures.registered(id))
            return EditorGateDecision::Refused;
        return EditorGateDecision::Picture;
    }
    return EditorGateDecision::Refused;
}

QByteArray editorPolicyHeader() {
    return editor::CSP.toLatin1() + "; form-action 'none'; base-uri 'none'; frame-ancestors 'none'; sandbox";
}

EditorGate::EditorGate(DocumentStore *store, editor::CidRegistry *pictures, QObject *parent)
    : QWebEngineUrlRequestInterceptor(parent), m_store(store), m_pictures(pictures) {}

void EditorGate::interceptRequest(QWebEngineUrlRequestInfo &info) {
#ifdef MALACHI_WEBVIEW_TESTING
    if (m_open)
        return;
#endif
    GateRequest request;
    request.url = info.requestUrl();
    request.method = info.requestMethod();
    request.mainFrame = info.resourceType() == QWebEngineUrlRequestInfo::ResourceTypeMainFrame;
    request.image = info.resourceType() == QWebEngineUrlRequestInfo::ResourceTypeImage;
    request.firstParty = info.firstPartyUrl();
    if (decideEditor(request, *m_store, *m_pictures) == EditorGateDecision::Refused) {
        info.block(true);
        ++m_refused;
        emit requestRefused(request.url.scheme());
        return;
    }
    ++m_allowed;
}

EditorDocumentHandler::EditorDocumentHandler(DocumentStore *store, QObject *parent)
    : QWebEngineUrlSchemeHandler(parent), m_store(store) {}

void EditorDocumentHandler::requestStarted(QWebEngineUrlRequestJob *job) {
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
        headers.insert("Content-Security-Policy", editorPolicyHeader());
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

EditorPictureHandler::EditorPictureHandler(editor::CidRegistry *pictures, QObject *parent)
    : QWebEngineUrlSchemeHandler(parent), m_pictures(pictures) {}

namespace {

void servePicture(QWebEngineUrlRequestJob *job, const QByteArray &data, const QString &contentType) {
    QMultiMap<QByteArray, QByteArray> headers;
    headers.insert("X-Content-Type-Options", "nosniff");
    headers.insert("Cache-Control", "no-store");
    job->setAdditionalResponseHeaders(headers);
    auto *body = new QBuffer(job);
    body->setData(data);
    body->open(QIODevice::ReadOnly);
    job->reply(editor::inlineMediaType(contentType).toLatin1(), body);
}

} // namespace

void EditorPictureHandler::requestStarted(QWebEngineUrlRequestJob *job) {
    const std::optional<editor::CidRegistry::Entry> entry =
        job->requestMethod() == "GET" ? m_pictures->lookup(editor::cidOfUrl(job->requestUrl())) : std::nullopt;
    if (!entry) {
        ++m_failed;
        job->fail(QWebEngineUrlRequestJob::UrlNotFound);
        return;
    }
    if (!entry->fetch) {
        const std::optional<QByteArray> data = editor::readInlineFile(entry->path);
        // The same rule as a fetcher's answer: a picture, not empty,
        // within the cap, and no vector picture.
        if (!data || !editor::checkInline(*data, entry->contentType).isEmpty()) {
            ++m_failed;
            job->fail(QWebEngineUrlRequestJob::UrlNotFound);
            return;
        }
        ++m_served;
        servePicture(job, *data, entry->contentType);
        return;
    }
    // The job is the engine's and goes when the request is cancelled; the
    // handler may go before the fetcher answers. Whichever comes first of
    // the fetcher's two callbacks and the timeout is the answer.
    const QPointer<QWebEngineUrlRequestJob> request(job);
    const QPointer<EditorPictureHandler> self(this);
    const auto answered = std::make_shared<bool>(false);
    auto fail = [request, self, answered] {
        if (*answered)
            return;
        *answered = true;
        if (self)
            ++self->m_failed;
        if (request)
            request->fail(QWebEngineUrlRequestJob::UrlNotFound);
    };
    auto reply = [request, self, answered, fail](const QByteArray &data, const QString &contentType) {
        if (*answered)
            return;
        if (!editor::checkInline(data, contentType).isEmpty()) {
            fail();
            return;
        }
        *answered = true;
        if (!request)
            return;
        if (self)
            ++self->m_served;
        servePicture(request, data, contentType);
    };
    QTimer::singleShot(editor::FetchTimeoutMs, job, fail);
    entry->fetch(std::move(reply), fail);
}

} // namespace malachi::webview
