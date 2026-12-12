// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/attachmentfiles.h"

#include "core/attachmentrules.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimeZone>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace malachi::reading {

namespace {

void setError(QString *error, const QString &text) {
    if (error)
        *error = text;
}

// Creates the file exclusively (never over an existing one, never through
// a link) and writes data: for its owner alone when `ownerOnly`, with the
// permissions the user's umask leaves otherwise. *exists says the name
// was taken.
bool writeNew(const QString &path, const QByteArray &data, bool ownerOnly, bool *exists, QString *error) {
    if (exists)
        *exists = false;
    QFile f(path);
    const bool opened = ownerOnly ? f.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFileDevice::ReadOwner | QFileDevice::WriteOwner)
                                  : f.open(QIODevice::WriteOnly | QIODevice::NewOnly);
    if (!opened) {
        if (exists)
            *exists = QFileInfo::exists(path) || QFileInfo(path).isSymLink();
        setError(error, f.errorString());
        return false;
    }
    if (f.write(data) != data.size() || !f.flush()) {
        setError(error, f.errorString());
        f.close();
        QFile::remove(path);
        return false;
    }
    f.close();
    return true;
}

// Removes a directory entry of any kind without following a link.
void removeEntry(const QString &path) {
    const QFileInfo info(path);
    if (info.isSymLink() || !info.isDir())
        QFile::remove(path);
    else
        QDir(path).removeRecursively();
}

} // namespace

QString openDir() {
    const QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    return openDirFor(env.value(QStringLiteral("XDG_RUNTIME_DIR")),
                      QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation),
                      env.value(QStringLiteral("FLATPAK_ID")));
}

bool safeFileName(const QString &name) {
    return !name.isEmpty() && name != QLatin1String(".") && name != QLatin1String("..") &&
           !name.contains(QLatin1Char('/')) && !name.contains(QChar(0));
}

QString writeOpenFile(const QString &dir, const QString &name, const QByteArray &data, QString *error) {
    if (!safeFileName(name)) {
        setError(error, QStringLiteral("not a file name"));
        return QString();
    }
    sweepOpenDir(dir, OpenMaxAgeMs);
    if (!QDir().mkpath(dir)) {
        setError(error, QStringLiteral("the directory could not be made"));
        return QString();
    }
    QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    QTemporaryDir sub(dir + QStringLiteral("/XXXXXX"));
    sub.setAutoRemove(false);
    if (!sub.isValid()) {
        setError(error, sub.errorString());
        return QString();
    }
    const QString path = sub.path() + QLatin1Char('/') + name;
    if (!writeNew(path, data, true, nullptr, error)) {
        QDir(sub.path()).removeRecursively();
        return QString();
    }
    return path;
}

void sweepOpenDir(const QString &dir, qint64 maxAgeMs) {
    const QDir d(dir);
    if (!d.exists())
        return;
    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addMSecs(-maxAgeMs);
    const QFileInfoList entries = d.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QFileInfo &e : entries) {
        // The entry's own time: a link's, not its target's.
        const QString path = e.absoluteFilePath();
        struct stat st;
        if (::lstat(QFile::encodeName(path).constData(), &st) != 0)
            continue;
        if (QDateTime::fromSecsSinceEpoch(st.st_mtime, QTimeZone::UTC) < cutoff)
            removeEntry(path);
    }
}

bool purgeOpenDir(const QString &dir, QString *error) {
    const QString clean = dir.isEmpty() ? QStringLiteral(".") : QDir::cleanPath(dir);
    const QFileInfo info(clean);
    const bool named = QDir::isAbsolutePath(clean) && info.fileName() == QLatin1String("open") &&
                       QFileInfo(info.path()).fileName() == QLatin1String("malachi");
    if (!named) {
        setError(error, QStringLiteral("not the directory for opened attachments"));
        return false;
    }
    if (info.isSymLink()) {
        if (!QFile::remove(clean)) {
            setError(error, QStringLiteral("the link could not be removed"));
            return false;
        }
        return true;
    }
    if (!info.exists())
        return true;
    if (info.isDir() ? !QDir(clean).removeRecursively() : !QFile::remove(clean)) {
        setError(error, QStringLiteral("the directory could not be removed"));
        return false;
    }
    return true;
}

// --- the run directory ----------------------------------------------------------

namespace {

constexpr char RunPrefix[] = "run-";
constexpr char LockName[] = "lock";

} // namespace

void OpenRun::sweepDead(const QString &parent) {
    const QDir d(parent);
    if (!d.exists())
        return;
    const QFileInfoList entries =
        d.entryInfoList({QLatin1String(RunPrefix) + QLatin1Char('*')}, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QFileInfo &e : entries) {
        const QString path = e.absoluteFilePath();
        struct stat st;
        if (::lstat(QFile::encodeName(path).constData(), &st) != 0)
            continue;
        if (!S_ISDIR(st.st_mode)) {
            removeEntry(path); // nothing of ours has this name: a link, a file
            continue;
        }
        const QByteArray lock = QFile::encodeName(path + QLatin1Char('/') + QLatin1String(LockName));
        const int fd = ::open(lock.constData(), O_RDWR | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) {
            // No lock (yet): a directory that is being made, unless it is
            // old.
            const qint64 age = QDateTime::currentSecsSinceEpoch() - qint64(st.st_mtime);
            if (age * 1000 > UnlockedMaxAgeMs)
                removeEntry(path);
            continue;
        }
        // The lock can be taken: nobody holds it, the owner is gone.
        if (::flock(fd, LOCK_EX | LOCK_NB) == 0)
            removeEntry(path);
        ::close(fd);
    }
}

std::unique_ptr<OpenRun> OpenRun::claim(const QString &parent, QString *error) {
    if (parent.isEmpty() || !QDir::isAbsolutePath(parent) || !QDir().mkpath(parent)) {
        setError(error, QStringLiteral("the directory could not be made"));
        return nullptr;
    }
    QFile::setPermissions(parent, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    sweepDead(parent);
    QTemporaryDir run(QDir(parent).filePath(QLatin1String(RunPrefix) + QStringLiteral("XXXXXX")));
    run.setAutoRemove(false);
    if (!run.isValid()) {
        setError(error, run.errorString());
        return nullptr;
    }
    // Locked before it has the name others look for: nobody finds a lock
    // of this directory that is not held.
    const QString fresh = run.path() + QStringLiteral("/lock.new");
    const int fd = ::open(QFile::encodeName(fresh).constData(), O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0 || ::flock(fd, LOCK_EX | LOCK_NB) != 0 ||
        ::rename(QFile::encodeName(fresh).constData(), QFile::encodeName(run.path() + QLatin1Char('/') + QLatin1String(LockName)).constData()) != 0) {
        if (fd >= 0)
            ::close(fd);
        QDir(run.path()).removeRecursively();
        setError(error, QStringLiteral("the directory could not be locked"));
        return nullptr;
    }
    std::unique_ptr<OpenRun> out(new OpenRun);
    out->m_run = run.path();
    out->m_lock = fd;
    return out;
}

QString OpenRun::directory() const {
    return m_run + QStringLiteral("/malachi/open");
}

OpenRun::~OpenRun() {
    if (!m_run.isEmpty())
        QDir(m_run).removeRecursively();
    if (m_lock >= 0)
        ::close(m_lock);
}

bool replaceFile(const QString &path, const QByteArray &data, QString *error) {
    if (path.isEmpty() || path.contains(QChar(0))) {
        setError(error, QStringLiteral("not a file name"));
        return false;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
        setError(error, f.errorString());
        f.cancelWriting();
        return false;
    }
    return true;
}

QString saveInto(const QString &folder, const QString &name, const QByteArray &data, QString *error) {
    if (!safeFileName(name) || folder.isEmpty() || folder.contains(QChar(0))) {
        setError(error, QStringLiteral("not a file name"));
        return QString();
    }
    const QDir dir(folder);
    QString candidate = name;
    QString problem;
    for (int attempt = 0; attempt < 8; ++attempt) {
        candidate = uniqueName(candidate, [&](const QString &n) {
            const QFileInfo info(dir.filePath(n));
            return info.exists() || info.isSymLink();
        });
        bool exists = false;
        const QString path = dir.filePath(candidate);
        // The user's file in the user's folder: the mode Save As gives it.
        if (writeNew(path, data, false, &exists, &problem))
            return path;
        if (!exists)
            break;
    }
    setError(error, problem);
    return QString();
}

} // namespace malachi::reading
