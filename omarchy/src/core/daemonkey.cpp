// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/daemonkey.h"

#include "core/handshake.h"

#include <QFile>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace malachi {

namespace {

QString errorText(int code) {
    return QString::fromLocal8Bit(std::strerror(code));
}

QByteArray refuse(QString *reason, const QString &text) {
    if (reason)
        *reason = text;
    return QByteArray();
}

} // namespace

QByteArray DaemonKey::parse(const QByteArray &content) {
    if (content.size() != FileSize || content.at(FileSize - 1) != '\n')
        return QByteArray();
    return rpcauth::decodeHex32(content.left(FileSize - 1));
}

QByteArray DaemonKey::read(const QString &path, QString *reason) {
    // O_NOFOLLOW refuses a symbolic link (ELOOP) instead of following it;
    // O_NONBLOCK keeps a FIFO from waiting for a writer (it is then refused
    // as not a regular file).
    const QByteArray native = QFile::encodeName(path);
    int fd;
    do {
        fd = ::open(native.constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    if (fd < 0) {
        const int err = errno;
        switch (err) {
        case ENOENT:
            return refuse(reason, QStringLiteral("%1 does not exist").arg(path));
        case ELOOP:
            return refuse(reason, QStringLiteral("%1 is a symbolic link").arg(path));
        default:
            return refuse(reason, QStringLiteral("cannot open %1: %2").arg(path, errorText(err)));
        }
    }
    struct Closer {
        int fd;
        ~Closer() { ::close(fd); }
    } closer{fd};

    struct stat st;
    if (::fstat(fd, &st) != 0)
        return refuse(reason, QStringLiteral("cannot inspect %1: %2").arg(path, errorText(errno)));
    if (!S_ISREG(st.st_mode))
        return refuse(reason, QStringLiteral("%1 is not a regular file").arg(path));
    if (st.st_uid != ::geteuid())
        return refuse(reason, QStringLiteral("%1 belongs to another user").arg(path));
    if ((st.st_mode & 077) != 0)
        return refuse(reason, QStringLiteral("%1 is accessible to other users").arg(path));
    if (st.st_size != FileSize)
        return refuse(reason, QStringLiteral("%1 is not %2 bytes").arg(path).arg(FileSize));

    // One byte more than a key file: a file that grew since fstat is
    // refused by parse() rather than cut short.
    char buffer[FileSize + 1];
    qsizetype filled = 0;
    while (filled < qsizetype(sizeof buffer)) {
        const ssize_t n = ::read(fd, buffer + filled, sizeof buffer - size_t(filled));
        if (n < 0) {
            const int err = errno;
            if (err == EINTR)
                continue;
            std::memset(buffer, 0, sizeof buffer);
            return refuse(reason, QStringLiteral("cannot read %1: %2").arg(path, errorText(err)));
        }
        if (n == 0)
            break;
        filled += n;
    }
    const QByteArray key = parse(QByteArray(buffer, filled));
    std::memset(buffer, 0, sizeof buffer);
    if (key.isEmpty())
        return refuse(reason, QStringLiteral("%1 is not a key file").arg(path));
    return key;
}

} // namespace malachi
