// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/daemonlocator.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

namespace malachi {

DaemonLocation DaemonLocator::locate(const QString &applicationDir, const QProcessEnvironment &environment,
                                     const IsExecutable &isExecutable) {
    const QString pathEnv = QString::fromLatin1(PathEnv);
    if (environment.contains(pathEnv)) {
        const QString value = environment.value(pathEnv);
        if (value.isEmpty() || value == QLatin1String("none"))
            return {};
        // A named path is taken as it is: a wrong one fails at the start.
        return {value, QString()};
    }

    const QString name = QString::fromLatin1(Executable);
    if (!applicationDir.isEmpty()) {
        const QString beside = QDir(applicationDir).filePath(name);
        if (isExecutable(beside))
            return {beside, QString()};
    }

    // A PATH search as the shell's, without its relative entries: an empty
    // entry or a relative one would find a malachid of the directory the
    // client happened to be started in.
    const QStringList directories = environment.value(QStringLiteral("PATH")).split(QLatin1Char(':'));
    for (const QString &directory : directories) {
        if (!QDir::isAbsolutePath(directory))
            continue;
        const QString candidate = QDir(directory).filePath(name);
        if (isExecutable(candidate))
            return {candidate, QString()};
    }

    return {QString(), QStringLiteral("malachid not found beside the application (%1) or on PATH (%2=none switches this off)")
                           .arg(applicationDir.isEmpty() ? QStringLiteral("?") : applicationDir, pathEnv)};
}

DaemonLocation DaemonLocator::locate() {
    return locate(QCoreApplication::applicationDirPath(), QProcessEnvironment::systemEnvironment(), isExecutableFile);
}

bool DaemonLocator::isExecutableFile(const QString &path) {
    const QFileInfo info(path);
    if (!info.isFile())
        return false;
    return (info.permissions() & (QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther)) != 0;
}

} // namespace malachi
