// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of withDownload, partNotDownloaded, methodUnsupported and
// errPartNotFound of ui/internal/window/download.go, in the callback form
// this client's calls have: a part that is on the mail server only is
// fetched after one message.download, never more than one download and one
// retry.
#pragma once

#include "core/attachmentrules.h"
#include "core/loadedmessage.h"
#include "core/rpcclient.h"

#include <functional>

namespace malachi::reading {

// A call's outcome without a result: kind None is success.
inline bool failed(const CallError &error) {
    return error.kind != CallError::Kind::None;
}

// Whether the daemon said the part is not on this computer (1504).
inline bool partNotDownloaded(const CallError &error) {
    return error.kind == CallError::Kind::Daemon && error.error.code == ErrorCode::PartNotDownloaded;
}

// Whether an older daemon lacks the method.
inline bool methodUnsupported(const CallError &error) {
    return error.kind == CallError::Kind::Daemon &&
           (error.error.code == ErrorCode::MethodNotFound || error.error.code == ErrorCode::NotImplemented);
}

// The error of a part the downloaded message no longer lists: said like a
// part the daemon does not have.
inline CallError errPartNotFound() {
    CallError e;
    e.kind = CallError::Kind::Daemon;
    e.error.code = ErrorCode::PartNotFound;
    e.error.message = QStringLiteral("the downloaded message no longer lists the part");
    return e;
}

// Fetches something of attachment `a`: a remote part downloads the
// message first, a local one only when the daemon says it is not on this
// computer. After a download the part is asked for as the downloaded
// message lists it (partAfterDownload), and not at all when it lists no
// such part. `done` is called exactly once.
template <typename T>
void withDownload(const Attachment &a, bool remote,
                  const std::function<void(const Attachment &, std::function<void(const T &, const CallError &)>)> &fetch,
                  const std::function<void(std::function<void(const MessagePtr &, const CallError &)>)> &download,
                  const std::function<void(const T &, const CallError &)> &done) {
    const auto afterDownload = [a, fetch, download, done]() {
        download([a, fetch, done](const MessagePtr &m, const CallError &error) {
            if (failed(error)) {
                done(T(), error);
                return;
            }
            Attachment now;
            if (!partAfterDownload(a, m.get(), &now)) {
                done(T(), errPartNotFound());
                return;
            }
            fetch(now, [done](const T &value, const CallError &fetchError) {
                done(failed(fetchError) ? T() : value, fetchError);
            });
        });
    };
    if (remote) {
        afterDownload();
        return;
    }
    fetch(a, [afterDownload, done](const T &value, const CallError &error) {
        if (!partNotDownloaded(error)) {
            done(failed(error) ? T() : value, error);
            return;
        }
        afterDownload();
    });
}

} // namespace malachi::reading
