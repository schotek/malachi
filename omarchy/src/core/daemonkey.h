// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of macos/Sources/MalachiCore/Transport/DaemonKey.swift; Go:
// api.ReadKeyFile.
//
// Reads malachid's connection key (docs/api.md §1.4): the file beside the
// socket (paths::keyPath) that the daemon writes anew at every start. The
// client reads it on every connection, only after the daemon answered
// system.hello in this client's protocol, and never keeps it.
//
// The file must be a regular file (no symbolic link, directory, pipe or
// device) of exactly 65 bytes in the key format, as api.ReadKeyFile asks.
// As the Swift reader, this one is stricter than the Go clients: the file
// must also belong to this user and grant nothing to group or others,
// which is how the daemon writes it (0600).
//
// Nothing here logs, and no text of a failure holds anything of the file's
// content.
#pragma once

#include <QByteArray>
#include <QString>

namespace malachi {

class DaemonKey {
public:
    // The exact size of a key file: 64 lowercase hex digits and "\n".
    static constexpr int FileSize = 65;
    // The size of a key.
    static constexpr int KeySize = 32;

    // The key in the file at `path`, 32 bytes; empty when the file cannot
    // be used, with the reason in *reason (fixed text around the path). The
    // file is opened once, without following a link, and everything is
    // checked on the open descriptor, so a path replaced in between cannot
    // slip another file in. It never waits: a named pipe is refused.
    static QByteArray read(const QString &path, QString *reason = nullptr);

    // api.ParseKeyFile: the key of a key file's content, exactly 64
    // lowercase hex digits and one "\n", nothing before, between or after;
    // empty for anything else.
    static QByteArray parse(const QByteArray &content);
};

} // namespace malachi
