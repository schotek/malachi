// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The sound of new mail without a notification: what the GTK client's
// window.go playNewMailSound does with gsound ("message-new-email" of the
// sound theme). With notifications on, the notification server plays it
// (the sound-name hint of core/notifdbus.h); with them off and the sound
// on, NewMailNotifier asks a SoundPlayer.
//
// ProcessSoundPlayer starts the first of these the system has, detached,
// with a fixed list of arguments and no shell:
//
//   canberra-gtk-play -i message-new-email        the sound theme's own player
//   pw-play <file>  or  paplay <file>            the theme's file, found under
//                                                 $XDG_DATA_DIRS/sounds/freedesktop/
//                                                 stereo/message-new-email.{oga,ogg,wav}
//
// and with none of them plays nothing. No text of mail ever reaches the
// command line.
#pragma once

#include <QString>
#include <QStringList>

#include <functional>

namespace malachi {

class SoundPlayer {
public:
    virtual ~SoundPlayer() = default;
    // The sound of new mail; false when nothing could play it.
    virtual bool playNewMail() = 0;
};

class ProcessSoundPlayer : public SoundPlayer {
public:
    // The sound theme's name of the sound.
    static constexpr char SoundName[] = "message-new-email";

    // Where an executable is (empty when it is not there), and whether a
    // file exists: the system's by default, a test's in tests.
    using Finder = std::function<QString(const QString &program)>;
    using Exists = std::function<bool(const QString &path)>;

    struct Command {
        QString program;
        QStringList arguments;
        bool isEmpty() const { return program.isEmpty(); }
    };
    // The command that plays the sound, empty for none. dataDirs are the
    // XDG data directories in order.
    static Command command(const Finder &find, const Exists &exists, const QStringList &dataDirs);

    bool playNewMail() override;
};

} // namespace malachi
