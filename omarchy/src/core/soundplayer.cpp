// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/soundplayer.h"

#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>

namespace malachi {

ProcessSoundPlayer::Command ProcessSoundPlayer::command(const Finder &find, const Exists &exists, const QStringList &dataDirs) {
    const QString sound = QString::fromLatin1(SoundName);
    // The sound theme's own player finds the theme's file itself.
    if (const QString canberra = find(QStringLiteral("canberra-gtk-play")); !canberra.isEmpty())
        return {canberra, {QStringLiteral("-i"), sound}};
    QString file;
    for (const QString &dir : dataDirs) {
        if (!dir.startsWith(QLatin1Char('/')))
            continue;
        for (const char *extension : {"oga", "ogg", "wav"}) {
            const QString path = dir + QStringLiteral("/sounds/freedesktop/stereo/") + sound + QLatin1Char('.')
                                 + QLatin1String(extension);
            if (exists(path)) {
                file = path;
                break;
            }
        }
        if (!file.isEmpty())
            break;
    }
    if (file.isEmpty())
        return {};
    for (const char *player : {"pw-play", "paplay"}) {
        if (const QString found = find(QLatin1String(player)); !found.isEmpty())
            return {found, {QStringLiteral("--"), file}};
    }
    return {};
}

bool ProcessSoundPlayer::playNewMail() {
    QStringList dirs{QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)};
    dirs += QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation);
    dirs.removeDuplicates();
    const Command c = command([](const QString &program) { return QStandardPaths::findExecutable(program); },
                              [](const QString &path) { return QFileInfo(path).isFile(); }, dirs);
    if (c.isEmpty())
        return false;
    // A fixed list of arguments, no shell; the process is not waited for.
    return QProcess::startDetached(c.program, c.arguments);
}

} // namespace malachi
