// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The API types of the daemon's preferences, transcribed from docs/api.md
// §4.8 (config) and §4.9 (sender) and checked against
// backend/pkg/api/types.go (Preferences, KnownSender). The reading pane's
// narrower Preferences (core/apireading.h) stays for what it does; this is
// the whole set the Preferences window shows and changes.
#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>

#include <optional>

namespace malachi {

// api.AttachmentOfflineNone: no large attachment is stored.
inline constexpr int AttachmentOfflineNone = -1;

// api.Preferences. The three members added later (compressStore,
// attachmentOfflineDays, neverStoreAttachments) are absent from an older
// daemon's answer: nullopt here. `raw` is the object as sent, so members
// this client does not know survive a config.set.
struct ConfigPreferences {
    int syncIntervalSeconds = 0;
    QString remoteContent; // a name of remotecontent (core/apireading.h), as sent
    int offlineDays = 0;
    std::optional<bool> compressStore;
    std::optional<int> attachmentOfflineDays;
    std::optional<bool> neverStoreAttachments;
    QJsonObject raw;

    static bool fromJson(const QJsonValue &value, ConfigPreferences *out, QString *problem = nullptr,
                         const QString &path = QString());
    // The object config.set gets: `raw` with every member of this set
    // written over it; an optional member that is nullopt is left out (the
    // daemon leaves it unchanged), also when raw had it.
    QJsonObject toJson() const;

    bool operator==(const ConfigPreferences &other) const;
};

// The result of config.get and of config.set.
struct ConfigPreferencesResult {
    ConfigPreferences preferences;

    static bool fromJson(const QJsonValue &value, ConfigPreferencesResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// config.set: { "preferences": p.toJson() }.
QJsonObject configSetParams(const ConfigPreferences &preferences);

// api.KnownSender: an address of the knownSenders allow-list. `source` is
// "sent" (a recipient of mail the user sent) or "user" (trusted by hand),
// as sent; the address is the daemon's, shown as plain text.
struct KnownSender {
    QString address;
    QString source;
    QDateTime addedAt;

    static bool fromJson(const QJsonValue &value, KnownSender *out, QString *problem = nullptr,
                         const QString &path = QString());
};

namespace sendersource {
inline constexpr char Sent[] = "sent";
inline constexpr char User[] = "user";
} // namespace sendersource

// The result of sender.list.
struct SenderListResult {
    QList<KnownSender> senders;

    static bool fromJson(const QJsonValue &value, SenderListResult *out, QString *problem = nullptr,
                         const QString &path = QString());
};

// sender.remove.
QJsonObject senderRemoveParams(const QString &address);

} // namespace malachi
