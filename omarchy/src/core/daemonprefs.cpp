// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/daemonprefs.h"

#include "core/apimethods.h"
#include "core/apireading.h"
#include "core/readerformat.h"
#include "core/rpcclient.h"

#include <QTimer>

#include <cstdlib>

namespace malachi {

namespace daemonprefs {

const QList<int> &intervalChoices() {
    static const QList<int> c = {0, 300, 900, 1800};
    return c;
}

const QStringList &remoteChoices() {
    static const QStringList c = {QLatin1String(remotecontent::Block), QLatin1String(remotecontent::KnownSenders),
                                  QLatin1String(remotecontent::Allow)};
    return c;
}

const QList<int> &retentionChoices() {
    static const QList<int> c = {7, 30, 90, 365, 0};
    return c;
}

const QList<int> &attachmentChoices() {
    static const QList<int> c = {AttachmentOfflineNone, 7, 30, 90, 0};
    return c;
}

QStringList intervalLabels(const Catalog &tr) {
    return {tr.t(QStringLiteral("Manually")), tr.t(QStringLiteral("Every 5 minutes")),
            tr.t(QStringLiteral("Every 15 minutes")), tr.t(QStringLiteral("Every 30 minutes"))};
}

QStringList remoteLabels(const Catalog &tr) {
    return {tr.t(QStringLiteral("Never")), tr.t(QStringLiteral("From Known Senders")), tr.t(QStringLiteral("Always"))};
}

QStringList retentionLabels(const Catalog &tr) {
    return {tr.t(QStringLiteral("1 week")), tr.t(QStringLiteral("1 month")), tr.t(QStringLiteral("3 months")),
            tr.t(QStringLiteral("1 year")), tr.t(QStringLiteral("Everything"))};
}

QStringList attachmentLabels(const Catalog &tr) {
    return {tr.t(QStringLiteral("Small Attachments Only")), tr.t(QStringLiteral("1 week")),
            tr.t(QStringLiteral("1 month")), tr.t(QStringLiteral("3 months")), tr.t(QStringLiteral("Everything"))};
}

int nearestInterval(int seconds) {
    if (seconds <= 0)
        return 0;
    const QList<int> &c = intervalChoices();
    int best = 1;
    int bestDiff = -1;
    for (int i = 1; i < c.size(); ++i) {
        const int diff = std::abs(c.at(i) - seconds);
        if (bestDiff < 0 || diff < bestDiff) {
            best = i;
            bestDiff = diff;
        }
    }
    return best;
}

int indexOfRetention(int days) {
    const QList<int> &c = retentionChoices();
    if (days <= 0)
        return int(c.size()) - 1;
    int best = 0;
    int bestDiff = -1;
    for (int i = 0; i < c.size(); ++i) {
        if (c.at(i) == 0)
            continue;
        const int diff = std::abs(c.at(i) - days);
        if (bestDiff < 0 || diff < bestDiff) {
            best = i;
            bestDiff = diff;
        }
    }
    return best;
}

int indexOfAttachmentDays(int days) {
    const QList<int> &c = attachmentChoices();
    if (days < 0)
        return 0;
    if (days == 0)
        return int(c.size()) - 1;
    int best = 0;
    int bestDiff = -1;
    for (int i = 0; i < c.size(); ++i) {
        if (c.at(i) <= 0)
            continue;
        const int diff = std::abs(c.at(i) - days);
        if (bestDiff < 0 || diff < bestDiff) {
            best = i;
            bestDiff = diff;
        }
    }
    return best;
}

int attachmentDaysToSave(int current, int selected) {
    const QList<int> &c = attachmentChoices();
    if (selected == indexOfAttachmentDays(current) || selected < 0 || selected >= c.size())
        return current;
    return c.at(selected);
}

bool attachmentDaysApply(const ConfigPreferences &p) {
    return !p.neverStoreAttachments.has_value() || !*p.neverStoreAttachments;
}

int indexOfPolicy(const QString &policy) {
    const qsizetype i = remoteChoices().indexOf(policy);
    return i < 0 ? 0 : int(i);
}

StorageTexts storageTexts(const SystemStorage &r, const Catalog &tr) {
    QStringList lines;
    switch (r.conversion) {
    case StorageConversion::Running:
        lines << tr.t(QStringLiteral("Converting the stored mail in the background"));
        break;
    case StorageConversion::NoSpace:
        lines << tr.t(QStringLiteral("Converting stopped: the disk is full"));
        break;
    case StorageConversion::Idle:
    case StorageConversion::Unknown:
        break;
    }
    if (r.savedBytes > 0)
        lines << tr.t(QStringLiteral("Compression saves %s"), {reading::formatSize(r.savedBytes, tr)});
    if (r.remoteAttachmentBytes > 0)
        lines << tr.t(QStringLiteral("%s of attachments are on the server only"),
                      {reading::formatSize(r.remoteAttachmentBytes, tr)});
    return {reading::formatSize(r.totalBytes, tr), lines.join(QLatin1Char('\n'))};
}

} // namespace daemonprefs

using namespace daemonprefs;

DaemonPreferences::DaemonPreferences(RpcClient *client, const Catalog *catalog, QObject *parent)
    : QObject(parent), m_client(client), m_catalog(catalog) {
    m_poll = new QTimer(this);
    m_poll->setInterval(StoragePollMs);
    connect(m_poll, &QTimer::timeout, this, &DaemonPreferences::refreshStorage);
    connect(m_client, &RpcClient::ready, this, [this] {
        if (!m_loaded)
            load();
    });
    if (m_client->isReady())
        load();
}

DaemonPreferences::~DaemonPreferences() = default;

QString DaemonPreferences::errorText(const char *what, const CallError &error) const {
    return reading::rpcErrorText(m_catalog->t(QString::fromUtf8(what)), error, *m_catalog);
}

void DaemonPreferences::load() {
    if (m_loading)
        return;
    m_loading = true;
    m_client->call(this, QLatin1String(method::ConfigGet), QJsonObject(), [this](const CallResult &res) {
        m_loading = false;
        ConfigPreferencesResult r;
        if (!res.ok) {
            m_loadError = errorText("Loading mail settings", res.error);
            emit changed();
            return;
        }
        if (!ConfigPreferencesResult::fromJson(res.result, &r)) {
            CallError e;
            e.kind = CallError::Kind::Protocol;
            m_loadError = errorText("Loading mail settings", e);
            emit changed();
            return;
        }
        m_loadError.clear();
        m_loaded = true;
        apply(r.preferences);
    });
}

void DaemonPreferences::apply(const ConfigPreferences &p) {
    m_current = p;
    m_interval = nearestInterval(p.syncIntervalSeconds);
    m_remote = indexOfPolicy(p.remoteContent);
    m_offline = indexOfRetention(p.offlineDays);
    if (p.attachmentOfflineDays)
        m_attachment = indexOfAttachmentDays(*p.attachmentOfflineDays);
    m_neverStore = p.neverStoreAttachments.value_or(false);
    m_compress = p.compressStore.value_or(false);
    emit changed();
}

void DaemonPreferences::setSyncInterval(int index) {
    if (!editable() || index < 0 || index >= intervalChoices().size() || index == m_interval)
        return;
    m_interval = index;
    save();
}

void DaemonPreferences::setRemoteContent(int index) {
    if (!editable() || index < 0 || index >= remoteChoices().size() || index == m_remote)
        return;
    m_remote = index;
    save();
}

void DaemonPreferences::setOfflineDays(int index) {
    if (!editable() || index < 0 || index >= retentionChoices().size() || index == m_offline)
        return;
    m_offline = index;
    save();
}

void DaemonPreferences::setAttachmentDays(int index) {
    if (!editable() || !hasAttachmentDays() || !attachmentDaysApply() || index < 0 ||
        index >= attachmentChoices().size() || index == m_attachment)
        return;
    m_attachment = index;
    save();
}

void DaemonPreferences::setNeverStoreAttachments(bool on) {
    if (!editable() || !hasNeverStoreAttachments() || on == m_neverStore)
        return;
    m_neverStore = on;
    save();
}

void DaemonPreferences::setCompressStore(bool on) {
    if (!editable() || !hasCompressStore() || on == m_compress)
        return;
    m_compress = on;
    save();
}

void DaemonPreferences::save() {
    // The last confirmed set with the rows written over it; an optional
    // member the daemon does not report stays absent (left unchanged).
    ConfigPreferences want = m_current;
    want.syncIntervalSeconds = intervalChoices().at(m_interval);
    want.remoteContent = remoteChoices().at(m_remote);
    want.offlineDays = retentionChoices().at(m_offline);
    if (m_current.attachmentOfflineDays)
        want.attachmentOfflineDays = attachmentDaysToSave(*m_current.attachmentOfflineDays, m_attachment);
    if (m_current.neverStoreAttachments)
        want.neverStoreAttachments = m_neverStore;
    if (m_current.compressStore)
        want.compressStore = m_compress;
    m_saving = true;
    emit changed();
    m_client->call(this, QLatin1String(method::ConfigSet), configSetParams(want), [this](const CallResult &res) {
        m_saving = false;
        ConfigPreferencesResult r;
        if (!res.ok || !ConfigPreferencesResult::fromJson(res.result, &r)) {
            CallError e = res.error;
            if (res.ok)
                e.kind = CallError::Kind::Protocol;
            apply(m_current);
            emit failed(errorText("Saving mail settings", e));
            return;
        }
        apply(r.preferences);
        // Compression or the attachments changed what the store holds (or
        // is about to, in the background).
        refreshStorage();
    });
}

bool DaemonPreferences::polling() const {
    return m_poll->isActive();
}

void DaemonPreferences::setPolling(bool on) {
    if (on == polling())
        return;
    if (on && m_storageShown) {
        m_poll->start();
        refreshStorage();
    } else {
        m_poll->stop();
    }
    emit storageChanged();
}

void DaemonPreferences::refreshStorage() {
    if (!m_storageShown)
        return;
    if (m_storageInFlight) {
        m_storageAgain = true;
        return;
    }
    m_storageInFlight = true;
    m_client->call(this, QLatin1String(method::SystemStorage), QJsonObject(), [this](const CallResult &res) {
        m_storageInFlight = false;
        SystemStorage s;
        if (!res.ok && res.error.kind == CallError::Kind::Daemon &&
            (res.error.error.code == ErrorCode::MethodNotFound || res.error.error.code == ErrorCode::NotImplemented)) {
            m_storageShown = false;
            m_storageAgain = false;
            m_poll->stop();
            emit storageChanged();
            return;
        }
        if (!res.ok || !SystemStorage::fromJson(res.result, &s)) {
            CallError e = res.error;
            if (res.ok)
                e.kind = CallError::Kind::Protocol;
            m_storageDetails = errorText("Measuring the disk space", e);
        } else {
            const StorageTexts t = storageTexts(s, *m_catalog);
            m_storageValue = t.value;
            m_storageDetails = t.details;
        }
        emit storageChanged();
        if (m_storageAgain) {
            m_storageAgain = false;
            refreshStorage();
        }
    });
}

void DaemonPreferences::loadSenders() {
    m_client->call(this, QLatin1String(method::SenderList), QJsonObject(), [this](const CallResult &res) {
        SenderListResult r;
        if (!res.ok || !SenderListResult::fromJson(res.result, &r)) {
            CallError e = res.error;
            if (res.ok)
                e.kind = CallError::Kind::Protocol;
            // Omarchy catalog (omarchy/po): no other client lists the known senders.
            m_sendersError =
                reading::rpcErrorText(m_catalog->t(QStringLiteral("Loading the known senders")), e, *m_catalog);
            emit sendersChanged();
            return;
        }
        m_sendersError.clear();
        m_sendersLoaded = true;
        m_senders = r.senders;
        emit sendersChanged();
    });
}

void DaemonPreferences::removeSender(const QString &address) {
    qsizetype at = -1;
    for (qsizetype i = 0; i < m_senders.size(); ++i) {
        if (m_senders.at(i).address == address) {
            at = i;
            break;
        }
    }
    if (at < 0)
        return;
    m_senders.removeAt(at);
    emit sendersChanged();
    m_client->call(this, QLatin1String(method::SenderRemove), senderRemoveParams(address), [this](const CallResult &res) {
        if (!res.ok) {
            // Omarchy catalog (omarchy/po): no other client removes a known sender.
            emit failed(reading::rpcErrorText(m_catalog->t(QStringLiteral("Removing the sender")), res.error, *m_catalog));
        }
        loadSenders();
    });
}

} // namespace malachi
