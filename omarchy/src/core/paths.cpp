// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/paths.h"

#include <QDir>

namespace malachi {
namespace paths {

QString socketBase(const QString &xdgRuntimeDir, const QString &flatpakId) {
    if (xdgRuntimeDir.isEmpty())
        return QString();
    if (!flatpakId.isEmpty())
        return xdgRuntimeDir + QStringLiteral("/app/") + flatpakId;
    return xdgRuntimeDir;
}

namespace {

// The path as it is when absolute, else below the directory, cleaned.
QString absolute(const QString &path, const QString &currentDirectory) {
    if (QDir::isAbsolutePath(path))
        return path;
    const QString directory = currentDirectory.isEmpty() ? QDir::currentPath() : currentDirectory;
    return QDir::cleanPath(directory + QLatin1Char('/') + path);
}

} // namespace

QString socketPath(const QProcessEnvironment &environment, const QString &home, const QString &currentDirectory) {
    const QString override = environment.value(QStringLiteral("MALACHI_SOCKET"));
    if (!override.isEmpty())
        return absolute(override, currentDirectory);
    const QString base =
        socketBase(environment.value(QStringLiteral("XDG_RUNTIME_DIR")), environment.value(QStringLiteral("FLATPAK_ID")));
    if (!base.isEmpty())
        return absolute(QDir::cleanPath(base + QLatin1Char('/') + QLatin1String(SocketRelPath)), currentDirectory);
    QString cache = environment.value(QStringLiteral("XDG_CACHE_HOME"));
    if (cache.isEmpty()) {
        QString h = home.isEmpty() ? environment.value(QStringLiteral("HOME")) : home;
        if (h.isEmpty())
            h = QStringLiteral(".");
        cache = h + QStringLiteral("/.cache");
    }
    return absolute(QDir::cleanPath(cache + QStringLiteral("/malachi/run/rpc.sock")), currentDirectory);
}

bool socketPathFits(const QString &socketPath) {
    return socketPath.toUtf8().size() <= MaxSocketPathBytes;
}

QString keyPath(const QString &socketPath) {
    return socketPath + QLatin1String(KeyFileSuffix);
}

} // namespace paths
} // namespace malachi
