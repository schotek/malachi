// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "webview/parthandler.h"

#include "webview/partresolver.h"

#include <QBuffer>
#include <QMultiMap>
#include <QPointer>
#include <QWebEngineUrlRequestJob>

#include <memory>

namespace malachi::webview {

bool isPictureType(const QByteArray &mediaType) {
    QByteArray type = mediaType.toLower();
    const qsizetype parameters = type.indexOf(';');
    if (parameters >= 0)
        type.truncate(parameters);
    type = type.trimmed();
    return type.startsWith("image/") && type.size() > 6 && type != "image/svg+xml";
}

PartHandler::PartHandler(QObject *parent) : QWebEngineUrlSchemeHandler(parent) {}

void PartHandler::requestStarted(QWebEngineUrlRequestJob *job) {
    const QUrl url = job->requestUrl();
    if (!m_resolver || job->requestMethod() != "GET") {
        job->fail(QWebEngineUrlRequestJob::RequestDenied);
        emit partRefused(url);
        return;
    }
    // The job is the engine's and goes when the request is cancelled; the
    // handler may go before a slow resolver answers. Whichever of the two
    // callbacks comes first is the answer.
    const QPointer<QWebEngineUrlRequestJob> request(job);
    const QPointer<PartHandler> self(this);
    const auto answered = std::make_shared<bool>(false);
    auto reply = [request, self, url, answered](const QByteArray &data, const QByteArray &mediaType) {
        if (*answered)
            return;
        *answered = true;
        if (!request)
            return;
        if (!isPictureType(mediaType)) {
            request->fail(QWebEngineUrlRequestJob::RequestDenied);
            if (self)
                emit self->partRefused(url);
            return;
        }
        QByteArray type = mediaType.toLower();
        const qsizetype parameters = type.indexOf(';');
        if (parameters >= 0)
            type.truncate(parameters);
        QMultiMap<QByteArray, QByteArray> headers;
        headers.insert("X-Content-Type-Options", "nosniff");
        headers.insert("Cache-Control", "no-store");
        request->setAdditionalResponseHeaders(headers);
        auto *body = new QBuffer(request);
        body->setData(data);
        body->open(QIODevice::ReadOnly);
        request->reply(type.trimmed(), body);
        if (self)
            emit self->partServed(url);
    };
    auto fail = [request, self, url, answered] {
        if (*answered)
            return;
        *answered = true;
        if (request)
            request->fail(QWebEngineUrlRequestJob::UrlNotFound);
        if (self)
            emit self->partRefused(url);
    };
    m_resolver->resolve(url, std::move(reply), std::move(fail));
}

} // namespace malachi::webview
