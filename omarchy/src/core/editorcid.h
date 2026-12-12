// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/editor/cid.go without its web engine: which inline
// pictures of drafts being composed the editor's cid: scheme serves, and
// the gate every served picture passes.
//
// The pictures are files the user picked and copies the daemon made of a
// quoted original's pictures, which it hands over through attachment.get.
// Only ids registered here are served, so a pasted
// <img src="cid:../../etc/passwd"> yields an error. The message viewer uses
// another scheme (malachi-cid:), so a displayed message can never address
// what a compose window registered.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QUrl>

#include <functional>
#include <optional>

namespace malachi::editor {

// The cap of what the cid: handler serves; inline pictures are attachments
// and share their limit.
inline constexpr qint64 MaxCidBytes = 25 << 20;

// One call of a fetcher may take this long, in milliseconds: the daemon
// reads a file of the attachment store, which is quick, but a picture must
// not wait for a daemon that is gone.
inline constexpr int FetchTimeoutMs = 60 * 1000;

// checkInline: "" for bytes that may be served (present, within the cap,
// of a picture type the view may render, never SVG, which can script);
// otherwise why not, a text that starts with "inline image".
QString checkInline(const QByteArray &data, const QString &contentType);

// Whether contentType is one a view may render as an inline picture:
// image/*, never SVG. The type half of checkInline.
bool isInlinePictureType(const QString &contentType);

// The media type of contentType: lower case, without parameters.
QString inlineMediaType(const QString &contentType);

// The id a cid: address names; "" for an address that is not one (another
// scheme, a query, a fragment, no id).
QString cidOfUrl(const QUrl &url);

// The file of a registered id (serveCID's local route): its bytes, or
// nothing when it is not a regular file within the cap or cannot be read.
std::optional<QByteArray> readInlineFile(const QString &path);

class CidRegistry {
public:
    using Reply = std::function<void(const QByteArray &data, const QString &contentType)>;
    using Fail = std::function<void()>;
    // Produces the bytes and the media type of one picture the daemon
    // holds, by calling exactly one of the two, once, now or later, on the
    // thread it was called on.
    using Fetcher = std::function<void(Reply reply, Fail fail)>;

    // One registered id: a local file, or a fetcher.
    struct Entry {
        QString path;
        QString contentType;
        Fetcher fetch;
    };

    // RegisterCID: cid:<id> is the file at path.
    void registerFile(const QString &id, const QString &path, const QString &contentType);
    // RegisterCIDFetcher: cid:<id> is what fetch returns.
    void registerFetcher(const QString &id, Fetcher fetch);
    // CIDRegistered.
    bool registered(const QString &id) const;
    // UnregisterCID.
    void unregister(const QString &id);
    std::optional<Entry> lookup(const QString &id) const;
    int count() const { return int(m_entries.size()); }
    // Every id at once (this client's: the window that registered them is
    // gone).
    void clear() { m_entries.clear(); }

private:
    QHash<QString, Entry> m_entries;
};

} // namespace malachi::editor
