// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of Locate of ui/internal/daemon/daemon.go.
//
// Where the malachid executable is: $MALACHI_DAEMON when set (a path, or
// "none" or an empty value for nothing), otherwise malachid beside the
// client's own binary (build/ in a source tree, the install prefix
// otherwise), otherwise on $PATH. A pure function of the application's
// directory, the environment and a predicate that says whether a path is an
// executable file, so that it is tested without touching either.
#pragma once

#include <QProcessEnvironment>
#include <QString>

#include <functional>

namespace malachi {

struct DaemonLocation {
    // The executable; empty when spawning is switched off or nothing was found.
    QString path;
    // Why nothing was found; empty with a path and when spawning is
    // switched off on purpose.
    QString error;

    bool found() const { return !path.isEmpty(); }
    // Switched off on purpose: MALACHI_DAEMON is "none" or empty.
    bool disabled() const { return path.isEmpty() && error.isEmpty(); }
};

class DaemonLocator {
public:
    // Names the daemon executable, or "none" to never start one.
    static constexpr const char *PathEnv = "MALACHI_DAEMON";
    static constexpr const char *Executable = "malachid";

    using IsExecutable = std::function<bool(const QString &path)>;

    static DaemonLocation locate(const QString &applicationDir, const QProcessEnvironment &environment,
                                 const IsExecutable &isExecutable);

    // Over the running application, the process's environment and the file
    // system. Needs a QCoreApplication.
    static DaemonLocation locate();

    // A regular file with an execute bit.
    static bool isExecutableFile(const QString &path);
};

} // namespace malachi
