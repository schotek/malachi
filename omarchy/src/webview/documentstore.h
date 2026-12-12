// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The documents the locked views show, and the scheme handler that serves
// them. A view publishes its document and gets an address
// (malachi-doc://<token>/, the token 128 random bits); it navigates there
// and the handler answers with the bytes and the response headers of the
// lock (the Content-Security-Policy first of all). The address stays valid
// until the view retires it: a renderer that died is shown the same
// document again.
//
// Loading from a scheme of the application's own, instead of setHtml(),
// gives the document an origin that is not file:, data: or about:blank and
// lets the policy travel as a response header, which a <meta> cannot
// replace: the sandbox directive exists in a header only, and a header
// holds for a document that carries no <meta> at all.

#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QWebEngineUrlSchemeHandler>

namespace malachi::webview {

// The Content-Security-Policy of the other clients' documents
// (ui/internal/htmlview.CSP): no network at all, pictures only from the
// application's own scheme and data: URIs (what the daemon inlined),
// styles only inline. The application's document carries it as a <meta>.
inline constexpr char DocumentPolicy[] = "default-src 'none'; img-src malachi-cid: data:; style-src 'unsafe-inline'";

// The policy as the response header carries it: DocumentPolicy and what
// only a header can say or default-src does not cover. No form may be
// submitted, no <base> may rewrite relative addresses, nothing may frame
// the document, and the document is sandboxed: a unique origin, no script
// (not even the application's user scripts), no forms, no top navigation
// by script, no pointer lock, no downloads, no modal dialogs. The one
// allowance is allow-popups: without it a click on a link with
// target="_blank" is dropped inside the renderer and the view could never
// report it; with it the click reaches the view, which reports the link
// and opens no window.
QByteArray documentPolicyHeader();

class DocumentStore : public QObject {
    Q_OBJECT

public:
    explicit DocumentStore(QObject *parent = nullptr);

    // Keeps html and returns its address. partPrefix limits the document's
    // pictures to malachi-cid: URLs whose path starts with it
    // ("<accountId>/<messageId>/"); a document without one has none.
    QUrl publish(const QByteArray &html, const QString &partPrefix = QString());

    // Forgets the document at url; nothing if there is none.
    void retire(const QUrl &url);

    bool contains(const QUrl &url) const;
    // The document's bytes; null when there is none.
    QByteArray html(const QUrl &url) const;
    // Whether the document at documentUrl may show the picture at partUrl.
    bool allowsPart(const QUrl &documentUrl, const QUrl &partUrl) const;
    // Whether any document on display may show the picture at partUrl
    // (for a request whose document the engine does not name).
    bool anyAllowsPart(const QUrl &partUrl) const;
    int count() const { return int(m_documents.size()); }
    // How many documents were published since the start.
    int published() const { return m_published; }

private:
    struct Entry {
        QByteArray html;
        QString partPrefix;
    };
    static bool allows(const Entry &entry, const QUrl &partUrl);
    QHash<QString, Entry> m_documents; // by token
    int m_published = 0;
};

class DocumentHandler : public QWebEngineUrlSchemeHandler {
    Q_OBJECT

public:
    explicit DocumentHandler(DocumentStore *store, QObject *parent = nullptr);

    void requestStarted(QWebEngineUrlRequestJob *job) override;

#ifdef MALACHI_WEBVIEW_TESTING
    // For the canary's control run only: serve without the lock's headers.
    // Compiled into the tests' copy of this library, never into the
    // application's.
    void setBareForTesting(bool bare) { m_bare = bare; }
#endif

private:
    DocumentStore *m_store;
#ifdef MALACHI_WEBVIEW_TESTING
    bool m_bare = false;
#endif
};

} // namespace malachi::webview
