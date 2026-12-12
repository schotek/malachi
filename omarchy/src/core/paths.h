// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Where the daemon's socket and its key file are (docs/api.md §1), resolved
// exactly as the daemon and the other clients do: backend/pkg/api
// SocketBase and KeyPath, backend/internal/config ResolvePaths, and the
// MALACHI_SOCKET override every client honours.
//
// Pure functions of an environment, so a test can ask for any session.
#pragma once

#include <QProcessEnvironment>
#include <QString>

namespace malachi {
namespace paths {

// api.SocketRelPath: the socket below the runtime base directory.
inline constexpr char SocketRelPath[] = "malachi/rpc.sock";
// api.KeyFileSuffix.
inline constexpr char KeyFileSuffix[] = ".key";
// The longest socket path the system accepts (sun_path less its NUL).
inline constexpr int MaxSocketPathBytes = 107;

// api.SocketBase: the directory the socket path is relative to. The
// session's runtime directory, inside Flatpak the application's own
// <runtime>/app/<id>; empty without a runtime directory.
QString socketBase(const QString &xdgRuntimeDir, const QString &flatpakId);

// The socket path: MALACHI_SOCKET when set, else
// <socketBase>/malachi/rpc.sock, else, without XDG_RUNTIME_DIR,
// <XDG_CACHE_HOME or home/.cache>/malachi/run/rpc.sock. `home` is the
// user's home directory (HOME of the environment when empty).
//
// The path is always absolute: a relative MALACHI_SOCKET (or the fallback
// without a home directory) is resolved against currentDirectory, the
// process's own when empty, and cleaned. The other clients hand a relative
// path to the system as it is, which resolves it against the directory the
// client and the daemon it starts share; resolving it once gives the dial,
// the key file and the daemon's --socket the same place whatever resolves
// a relative name later (QLocalSocket looks for one in the temporary
// directory). An absolute MALACHI_SOCKET is used as it is written.
QString socketPath(const QProcessEnvironment &environment, const QString &home = QString(),
                   const QString &currentDirectory = QString());

// Whether a socket can be bound and dialled at the path: at most
// MaxSocketPathBytes bytes of UTF-8.
bool socketPathFits(const QString &socketPath);

// api.KeyPath: the key file of the socket at socketPath.
QString keyPath(const QString &socketPath);

} // namespace paths
} // namespace malachi
