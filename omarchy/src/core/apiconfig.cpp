// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/apiconfig.h"

#include "core/jsondecode.h"

namespace malachi {

namespace {

template <typename T> bool finish(const JsonReader &reader, const T &value, T *out, QString *problem) {
    if (!reader.ok()) {
        if (problem)
            *problem = reader.problem();
        return false;
    }
    if (out)
        *out = value;
    return true;
}

} // namespace

bool ConfigPreferences::fromJson(const QJsonValue &value, ConfigPreferences *out, QString *problem,
                                 const QString &path) {
    JsonReader r(value, path);
    ConfigPreferences v;
    v.syncIntervalSeconds = r.integer("syncIntervalSeconds");
    v.remoteContent = r.string("remoteContent");
    v.offlineDays = r.integer("offlineDays");
    // A member that is absent or null is an older daemon's: nullopt.
    const auto present = [&](const char *key) {
        const QJsonValue m = r.value(key);
        return !m.isUndefined() && !m.isNull();
    };
    if (present("compressStore"))
        v.compressStore = r.boolean("compressStore");
    if (present("attachmentOfflineDays"))
        v.attachmentOfflineDays = r.integer("attachmentOfflineDays");
    if (present("neverStoreAttachments"))
        v.neverStoreAttachments = r.boolean("neverStoreAttachments");
    v.raw = r.object();
    return finish(r, v, out, problem);
}

QJsonObject ConfigPreferences::toJson() const {
    QJsonObject o = raw;
    o.insert(QStringLiteral("syncIntervalSeconds"), syncIntervalSeconds);
    o.insert(QStringLiteral("remoteContent"), remoteContent);
    o.insert(QStringLiteral("offlineDays"), offlineDays);
    const auto optional = [&o](const char *key, const QJsonValue &v, bool has) {
        if (has)
            o.insert(QLatin1String(key), v);
        else
            o.remove(QLatin1String(key));
    };
    optional("compressStore", compressStore.value_or(false), compressStore.has_value());
    optional("attachmentOfflineDays", attachmentOfflineDays.value_or(0), attachmentOfflineDays.has_value());
    optional("neverStoreAttachments", neverStoreAttachments.value_or(false), neverStoreAttachments.has_value());
    return o;
}

bool ConfigPreferences::operator==(const ConfigPreferences &other) const {
    return syncIntervalSeconds == other.syncIntervalSeconds && remoteContent == other.remoteContent &&
           offlineDays == other.offlineDays && compressStore == other.compressStore &&
           attachmentOfflineDays == other.attachmentOfflineDays &&
           neverStoreAttachments == other.neverStoreAttachments;
}

bool ConfigPreferencesResult::fromJson(const QJsonValue &value, ConfigPreferencesResult *out, QString *problem,
                                       const QString &path) {
    JsonReader r(value, path);
    ConfigPreferencesResult v;
    r.nested("preferences", &v.preferences, true);
    return finish(r, v, out, problem);
}

QJsonObject configSetParams(const ConfigPreferences &preferences) {
    return QJsonObject{{QStringLiteral("preferences"), preferences.toJson()}};
}

bool KnownSender::fromJson(const QJsonValue &value, KnownSender *out, QString *problem, const QString &path) {
    JsonReader r(value, path);
    KnownSender v;
    v.address = r.requiredString("address");
    v.source = r.string("source");
    v.addedAt = r.time("addedAt");
    return finish(r, v, out, problem);
}

bool SenderListResult::fromJson(const QJsonValue &value, SenderListResult *out, QString *problem,
                                const QString &path) {
    JsonReader r(value, path);
    SenderListResult v;
    v.senders = r.list<KnownSender>("senders");
    return finish(r, v, out, problem);
}

QJsonObject senderRemoveParams(const QString &address) {
    return QJsonObject{{QStringLiteral("address"), address}};
}

} // namespace malachi
