// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Where the locked view's pictures come from. The view knows nothing of
// mail or of the daemon: a malachi-cid: request it accepted (see
// requestgate.h) is handed to the application's resolver, which answers it
// with the part's bytes and media type (message.part) or refuses it.
//
// The resolver decides what the URL names: it validates the path
// (<accountId>/<messageId>/<partId>, the rules of the GTK client's
// htmlview.ParsePath) and refuses anything else. The view then serves the
// answer only when its media type is a picture's (isPictureType): image/*
// but SVG, which is a document with scripts of its own.

#pragma once

#include <QByteArray>
#include <QUrl>

#include <functional>

namespace malachi::webview {

class PartResolver {
public:
    // The part: its bytes and its media type as the daemon gives it
    // ("image/png", parameters allowed).
    using Reply = std::function<void(const QByteArray &data, const QByteArray &mediaType)>;
    // No such part, not available, not allowed.
    using Fail = std::function<void()>;

    virtual ~PartResolver() = default;

    // Answers one request for url (malachi-cid:<account>/<message>/<part>)
    // by calling exactly one of reply and fail, once, now or later, on the
    // thread resolve() was called on (the application's main thread). Both
    // may be called after the view that asked is gone; the answer is then
    // dropped.
    virtual void resolve(const QUrl &url, Reply reply, Fail fail) = 0;
};

// Whether a part of mediaType may be shown as a picture: image/* except
// image/svg+xml. Parameters and case are ignored.
bool isPictureType(const QByteArray &mediaType);

} // namespace malachi::webview
