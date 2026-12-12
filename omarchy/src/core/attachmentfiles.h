// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the file handling of ui/internal/window/attachments.go: the
// private directory an attachment is written to before the desktop opens
// it, and saving attachments where the user said.
//
// The names come from core/attachmentrules.h's fileName (never a path);
// this layer refuses what is left of a hostile name once more: a name with
// a separator or a NUL byte, "." and "..".
#pragma once

#include <QByteArray>
#include <QString>

#include <memory>

namespace malachi::reading {

// The directory of this run for opened attachments
// (attachmentrules.h openDirFor over XDG_RUNTIME_DIR, the cache directory
// and FLATPAK_ID of the environment).
QString openDir();

// Whether `name` may be the name of a file in a directory: not empty, not
// "." or "..", no '/' and no NUL.
bool safeFileName(const QString &name);

// Writes data under `name` in a fresh subdirectory of `dir` (0700; the
// file 0600 and created exclusively) after sweeping entries of dir older
// than OpenMaxAgeMs. The path, or "" with *error set.
QString writeOpenFile(const QString &dir, const QString &name, const QByteArray &data, QString *error = nullptr);

// Removes the entries of dir whose modification time is older than
// maxAgeMs; a missing directory is no error.
void sweepOpenDir(const QString &dir, qint64 maxAgeMs);

// Removes the directory for opened attachments with everything in it, at
// the start and the end of a run. Only a path openDirFor can name is
// taken (absolute, ending in malachi/open); a symbolic link in its place
// is removed and not followed; a missing directory is no error.
bool purgeOpenDir(const QString &dir, QString *error = nullptr);

// The directory of one process for opened attachments, under a parent the
// processes of a client share: <parent>/run-XXXXXX/malachi/open. The run
// directory holds a lock file the process keeps locked (flock) for as
// long as it lives, so the kernel says whose owner is gone, also after a
// crash. Two instances never clear each other's files.
class OpenRun {
public:
    // A run directory without a lock is one being made; older than this
    // its maker is taken for gone.
    static constexpr qint64 UnlockedMaxAgeMs = 60 * 1000;

    // Removes under `parent` every run directory whose owner is gone and
    // makes this process's. Null with *error set when it cannot be made.
    static std::unique_ptr<OpenRun> claim(const QString &parent, QString *error = nullptr);
    // Only the first half: the run directories of owners that are gone.
    static void sweepDead(const QString &parent);

    // <run>/malachi/open; made by the first file written (writeOpenFile).
    QString directory() const;
    QString runDirectory() const { return m_run; }

    // Removes the run directory and lets the lock go.
    ~OpenRun();
    OpenRun(const OpenRun &) = delete;
    OpenRun &operator=(const OpenRun &) = delete;

private:
    OpenRun() = default;
    QString m_run;
    int m_lock = -1;
};

// Save As: writes data to the path the user chose, replacing a file that
// is there.
bool replaceFile(const QString &path, const QByteArray &data, QString *error = nullptr);

// Save All: writes data into `folder` under `name`, or under
// uniqueName(name) when the name is taken; never over an existing file.
// The file has the permissions the user's umask leaves, as Save As's.
// The path written, or "" with *error set.
QString saveInto(const QString &folder, const QString &name, const QByteArray &data, QString *error = nullptr);

} // namespace malachi::reading
