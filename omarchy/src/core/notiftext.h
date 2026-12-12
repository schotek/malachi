// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the pure part of ui/internal/window/notify.go (notificationText,
// issueNotificationLine, notificationBodyMax), of notified.go
// (notificationID) and of notify_open.go (notificationIDs, the check of a
// clicked notification's target).
//
// The texts of the desktop notification of a new message. Sender names,
// subjects and the texts of an issue are attacker-controlled: they are
// plain text, trimmed and capped here, and whoever shows them shows them
// as plain text (the sender of the notifications escapes them when the
// notification server reads markup, core/notifdbus.h).
#pragma once

#include "core/apimessages.h"
#include "core/apitypes.h"
#include "core/catalog.h"

#include <QString>

namespace malachi {
namespace notiftext {

// notificationBodyMax: the cap of the body in bytes of UTF-8; subjects are
// hostile input and notification servers do not need a novel.
inline constexpr int BodyMax = 200;

struct Text {
    QString title;
    QString body;
};

// notificationText: the title is the sender's display name ("New message"
// without one), the body the subject ("(No subject)" without one), or
// "KEY: summary" for a message of an issue. A body over BodyMax bytes is
// cut on a character boundary and ends with "…".
Text of(const Catalog &tr, const MessageSummary &message);

// issueNotificationLine: the key and the summary of an issue, cleaned to
// one line without invisible characters, or whichever of the two it has;
// empty when it has neither.
QString issueLine(const IssueInfo &issue);

// The text cut to maxBytes of UTF-8 on a character boundary, with "…"
// after the cut; the text itself when it fits.
QString capped(const QString &text, int maxBytes = BodyMax);

// notificationID: the key of a message's notification.
QString notificationId(const QString &messageId);

// The message of a clicked notification.
struct Target {
    QString account;
    QString message;

    bool operator==(const Target &o) const { return account == o.account && message == o.message; }
};

// The target as the notification carries it, and read back
// (NotificationTarget, ParseNotificationTarget): false for anything but
// two non-empty strings. The activation of a notification comes over the
// session bus, so its parameter is no more trusted than the click.
QStringList targetOf(const QString &accountId, const QString &messageId);
bool parseTarget(const QStringList &value, Target *out);

} // namespace notiftext
} // namespace malachi
