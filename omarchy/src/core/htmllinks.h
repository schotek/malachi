// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/htmlview/links.go and the pure part of scheme.go,
// and of the decision in ui/internal/window/remote.go (openLink): what may
// be done with a link the user activated in a message, and which
// message.part call a malachi-cid: URL of the document stands for.
#pragma once

#include "core/catalog.h"

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace malachi::htmlview {

// Whether a link target may be handed to the desktop or the composer:
// http, https or mailto, nothing else. The sanitiser only lets those
// through, so this is a second look, not the first.
bool allowedLink(const QString &uri);

// Whether a link's visible text reads as a web address of a different site
// than the link really leads to: the shape of a phishing link. Text that is
// not an address ("click here") is never masked.
bool masked(const QString &text, const QString &href);

// The host name of a URL as Go's url.Parse(...).Hostname() gives it for the
// inputs these rules meet; "" when the URL has none or cannot be parsed.
QString hostnameOf(const QString &url);

// The scheme of the documents' part references.
extern const QString cidScheme; // "malachi-cid"

// The part a malachi-cid: URL names.
struct PartReference {
    QString accountId;
    QString messageId;
    QString partId;

    bool operator==(const PartReference &o) const {
        return accountId == o.accountId && messageId == o.messageId && partId == o.partId;
    }
};

// Splits the path of a malachi-cid: URL ("<account>/<message>/<part>").
// Every segment is a generated id or a part number; anything else is
// refused before it reaches the daemon.
bool parsePath(const QString &path, PartReference *out);

// The whole URL ("malachi-cid:<account>/<message>/<part>"): false, with the
// Go handler's error text, for anything else. The view's scheme handler
// answers a refused URL with a failure and never asks the daemon.
bool resolveCidUrl(const QString &url, PartReference *out, QString *error = nullptr);

// Whether a part's media type may be shown as a picture: image/* except
// SVG, which is a document with scripts of its own.
bool imageType(const QString &contentType);

// The time message.part of a picture may take (scheme.go).
inline constexpr int CidTimeoutMs = 30000;

// What the scheme handler answers after message.part: the bytes and the
// type only when the part is a picture; otherwise false and the error text
// ("part is not a picture").
bool pictureAnswer(const QString &contentType, QString *error = nullptr);

// --- activating a link ------------------------------------------------------

// A link's target as it is shown, asked about and opened: ASCII only, so
// nothing of it can change the direction of the text around it or hide in
// it. A target that is printable ASCII already is taken as it is (what a
// browser engine reports); anything else is encoded (a host as punycode,
// "xn--…", every other character as a percent escape, never decoded). ""
// for what is no URL.
QString encodedLink(const QString &uri);

// The host of an encoded link, lower case, "" without one.
QString linkHost(const QString &encoded);

// A link's visible text as a question quotes it: without control, format
// (the bidirectional controls, zero-width characters) and private-use
// characters, white space folded to single spaces, at most
// MaxQuotedLinkText characters, the rest an ellipsis.
inline constexpr int MaxQuotedLinkText = 120;
QString quotedLinkText(const QString &text);

// One link of message.body's `links`.
struct BodyLink {
    QString text;
    QString href;
};

struct LinkDecision {
    enum class Kind {
        Refuse,  // not http, https or mailto: nothing happens
        Compose, // mailto: the composer's
        Open,    // hand the URI to the desktop
        Ask,     // the text reads as another site: ask with the texts below
    };
    Kind kind = Kind::Refuse;
    // The target, encoded (encodedLink); as given for a refused one.
    QString uri;
    // Open, Ask: the target's host.
    QString host;
    // Ask: the question. The default answer is cancel.
    QString heading;
    QString body;
    QString cancelLabel; // "_Cancel"
    QString openLabel;   // "_Open Link"
};

// The visible text of the first link whose href is `uri`, as written or
// encoded (a view reports the encoded form of what the document wrote);
// "" when the document has none.
QString linkTextFor(const QString &uri, const QList<BodyLink> &links);

// What to do with a link the user activated (window.openLink).
LinkDecision decideLink(const QString &uri, const QList<BodyLink> &links, const Catalog &catalog);

// The text when the desktop could not open a link; `reason` is the
// launcher's own text.
QString linkFailedText(const QString &reason, const Catalog &catalog);

} // namespace malachi::htmlview
