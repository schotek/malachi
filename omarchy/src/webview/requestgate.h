// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The request gate of the locked view's profile: every request any view of
// the profile makes is refused unless it is one of the two the application
// answers itself:
//
// - the document a view was just given (malachi-doc://<token>/), as the
//   top-level document, by GET;
// - a picture of that document (malachi-cid:…), as an image, by GET, asked
//   for by a document that is on display, and inside the part prefix that
//   document was published with (so a document cannot name another
//   message's parts). A document published without a prefix has no
//   pictures at all.
//
// Everything else is blocked before the network stack sees it: http(s),
// ws(s), ftp, file, qrc, blob, filesystem, chrome and any other scheme,
// frames, scripts, style sheets, fonts, media, pings, prefetches, workers,
// CSP reports, redirects. The decision is a pure function (decide) so that
// it is tested without a browser.

#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QWebEngineUrlRequestInterceptor>

namespace malachi::webview {

class DocumentStore;

// What a request is, as far as the gate cares.
struct GateRequest {
    QUrl url;
    QByteArray method;
    // The request is for the top-level document / for an image.
    bool mainFrame = false;
    bool image = false;
    // The top-level document the request was made in; empty when the
    // engine does not say.
    QUrl firstParty;
};

enum class GateDecision {
    Document, // the view's own document
    Part,     // a picture of it
    Refused,
};

// Whether url is a document address of the form the store hands out:
// malachi-doc://<token>/ and nothing more.
bool isDocumentUrl(const QUrl &url);

// The gate's decision for request over the documents of store.
GateDecision decide(const GateRequest &request, const DocumentStore &store);

class RequestGate : public QWebEngineUrlRequestInterceptor {
    Q_OBJECT

public:
    explicit RequestGate(DocumentStore *store, QObject *parent = nullptr);

    void interceptRequest(QWebEngineUrlRequestInfo &info) override;

#ifdef MALACHI_WEBVIEW_TESTING
    // For the canary's control run only: a gate that lets everything
    // through. Compiled into the tests' copy of this library, never into
    // the application's.
    void setOpenForTesting(bool open) { m_open = open; }
#endif

    // How many requests were let through and refused since the start.
    int allowed() const { return m_allowed; }
    int refused() const { return m_refused; }

signals:
    // A request was refused; the scheme only (a URL is mail's text).
    void requestRefused(const QString &scheme);

private:
    DocumentStore *m_store;
#ifdef MALACHI_WEBVIEW_TESTING
    bool m_open = false;
#endif
    int m_allowed = 0;
    int m_refused = 0;
};

} // namespace malachi::webview
