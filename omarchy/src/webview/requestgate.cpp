// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "webview/requestgate.h"

#include "webview/documentstore.h"
#include "webview/lockdown.h"

#include <QWebEngineUrlRequestInfo>

namespace malachi::webview {

bool isDocumentUrl(const QUrl &url) {
    if (!url.isValid() || url.scheme() != QLatin1String(DocumentScheme))
        return false;
    if (url.hasQuery() || url.hasFragment() || !url.userInfo().isEmpty() || url.port() != -1)
        return false;
    if (url.path(QUrl::FullyEncoded) != QLatin1String("/"))
        return false;
    const QString token = url.host(QUrl::FullyEncoded);
    if (token.size() != 32)
        return false;
    for (const QChar c : token) {
        const bool hex = (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f'));
        if (!hex)
            return false;
    }
    return true;
}

GateDecision decide(const GateRequest &request, const DocumentStore &store) {
    if (request.method != "GET" || !request.url.isValid())
        return GateDecision::Refused;
    const QString scheme = request.url.scheme();
    if (scheme == QLatin1String(DocumentScheme)) {
        if (request.mainFrame && isDocumentUrl(request.url) && store.contains(request.url))
            return GateDecision::Document;
        return GateDecision::Refused;
    }
    if (scheme == QLatin1String(PartScheme)) {
        if (!request.image || request.url.hasQuery() || request.url.hasFragment())
            return GateDecision::Refused;
        // A sandboxed document has an opaque origin, and the engine then
        // names no first party (and no initiator, and the policy sends no
        // referrer): the request cannot be tied to its document here. The
        // picture must then be one some document on display may show; the
        // application's resolver ties it to the message on show.
        const bool allowed = request.firstParty.isEmpty() ? store.anyAllowsPart(request.url)
                                                           : store.allowsPart(request.firstParty, request.url);
        return allowed ? GateDecision::Part : GateDecision::Refused;
    }
    return GateDecision::Refused;
}

RequestGate::RequestGate(DocumentStore *store, QObject *parent)
    : QWebEngineUrlRequestInterceptor(parent), m_store(store) {}

void RequestGate::interceptRequest(QWebEngineUrlRequestInfo &info) {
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
    if (decide(request, *m_store) == GateDecision::Refused) {
        info.block(true);
        ++m_refused;
        emit requestRefused(request.url.scheme());
        return;
    }
    ++m_allowed;
}

} // namespace malachi::webview
