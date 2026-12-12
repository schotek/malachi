// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The scheme handler of malachi-cid: one request, already let through by
// the request gate, is handed to the application's PartResolver; its answer
// is served when it is a picture and refused otherwise. Stateless: the URL
// names the message, so switching messages while pictures still load
// cannot hand one message another one's part.

#pragma once

#include <QObject>
#include <QStringList>
#include <QWebEngineUrlSchemeHandler>

namespace malachi::webview {

class PartResolver;

class PartHandler : public QWebEngineUrlSchemeHandler {
    Q_OBJECT

public:
    explicit PartHandler(QObject *parent = nullptr);

    // The resolver, not owned; null (the default) refuses every request.
    void setResolver(PartResolver *resolver) { m_resolver = resolver; }
    PartResolver *resolver() const { return m_resolver; }

    void requestStarted(QWebEngineUrlRequestJob *job) override;

signals:
    // A request was answered with a picture / refused (no resolver, the
    // resolver failed it, or its answer was not a picture).
    void partServed(const QUrl &url);
    void partRefused(const QUrl &url);

private:
    PartResolver *m_resolver = nullptr;
};

} // namespace malachi::webview
