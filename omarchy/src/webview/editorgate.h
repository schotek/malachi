// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The request gate and the two scheme handlers of the editor's profile
// (README.md, "The editor"). Every request a view of that profile makes is
// refused unless it is one of the two the application answers itself:
//
// - the document an editor was just given (malachi-doc://<token>/), as the
//   top-level document, by GET;
// - an inline picture of a message being written (cid:<id>), as an image,
//   by GET, under an id a compose window registered (core/editorcid.h).
//
// Everything else is blocked before the network stack sees it, whatever
// the scheme, the locked view's malachi-cid: included: nothing the user
// pastes and no quoted original reaches a part of a received message, a
// file or the network through the editor. The decision is a pure function
// (decideEditor) so that it is tested without a browser.
#pragma once

#include "core/editorcid.h"
#include "webview/requestgate.h"

#include <QWebEngineUrlRequestInterceptor>
#include <QWebEngineUrlSchemeHandler>

namespace malachi::webview {

class DocumentStore;

enum class EditorGateDecision {
    Document, // the editor's own document
    Picture,  // an inline picture of a draft
    Refused,
};

EditorGateDecision decideEditor(const GateRequest &request, const DocumentStore &store,
                                const editor::CidRegistry &pictures);

// The policy of the editor's document as the response header carries it:
// the one of its <meta> (editor::CSP) and what only a header can say or
// default-src does not cover. No form may be submitted, no <base> may
// rewrite addresses, nothing may frame the document, and the document is
// sandboxed: a unique origin, no script of its own, no forms, no popups, no
// downloads, no modal dialogs.
QByteArray editorPolicyHeader();

class EditorGate : public QWebEngineUrlRequestInterceptor {
    Q_OBJECT

public:
    EditorGate(DocumentStore *store, editor::CidRegistry *pictures, QObject *parent = nullptr);

    void interceptRequest(QWebEngineUrlRequestInfo &info) override;

#ifdef MALACHI_WEBVIEW_TESTING
    // For the canary's control run only: a gate that lets everything
    // through. Never compiled into the application's copy of this library.
    void setOpenForTesting(bool open) { m_open = open; }
#endif

    int allowed() const { return m_allowed; }
    int refused() const { return m_refused; }

signals:
    // A request was refused; the scheme only (an address is mail's text).
    void requestRefused(const QString &scheme);

private:
    DocumentStore *m_store;
    editor::CidRegistry *m_pictures;
#ifdef MALACHI_WEBVIEW_TESTING
    bool m_open = false;
#endif
    int m_allowed = 0;
    int m_refused = 0;
};

// Serves the editors' documents with the headers of the editor's policy.
class EditorDocumentHandler : public QWebEngineUrlSchemeHandler {
    Q_OBJECT

public:
    explicit EditorDocumentHandler(DocumentStore *store, QObject *parent = nullptr);

    void requestStarted(QWebEngineUrlRequestJob *job) override;

#ifdef MALACHI_WEBVIEW_TESTING
    // For the canary's control run only: serve without the headers.
    void setBareForTesting(bool bare) { m_bare = bare; }
#endif

private:
    DocumentStore *m_store;
#ifdef MALACHI_WEBVIEW_TESTING
    bool m_bare = false;
#endif
};

// Serves cid: (serveCID of ui/internal/editor/cid.go): a registered file at
// once, a registered fetcher's answer when it comes and only when it is a
// picture within the cap (checkInline); an error for everything else.
class EditorPictureHandler : public QWebEngineUrlSchemeHandler {
    Q_OBJECT

public:
    explicit EditorPictureHandler(editor::CidRegistry *pictures, QObject *parent = nullptr);

    void requestStarted(QWebEngineUrlRequestJob *job) override;

    int served() const { return m_served; }
    int failed() const { return m_failed; }

private:
    editor::CidRegistry *m_pictures;
    int m_served = 0;
    int m_failed = 0;
};

} // namespace malachi::webview
