// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/syncstatus.h"

#include "core/gettextformat.h"
#include "core/jiratexts.h"
#include "core/listformat.h"

#include <QJsonObject>

namespace malachi {
namespace syncstatus {

Certificate certificateOf(const SyncState &state) {
    if (state.status != SyncStatus::Offline && state.status != SyncStatus::Error)
        return Certificate::None;
    if (!state.error || state.error->code != ErrorCode::TLSError || !state.error->data.isObject())
        return Certificate::None;
    const QJsonValue reason = state.error->data.toObject().value(QLatin1String("reason"));
    if (!reason.isString() || reason.toString().isEmpty())
        return Certificate::None;
    const QString r = reason.toString();
    if (r == QLatin1String("handshake") || r == QLatin1String("starttlsUnavailable") ||
        r == QLatin1String("tlsRequired"))
        return Certificate::None;
    if (r == QLatin1String("pinMismatch"))
        return Certificate::Changed;
    // Every other reason, one this client does not know included
    // (certtrust.NormalizeReason: other), is the certificate's.
    return Certificate::Problem;
}

QString accountTitle(const Account &account) {
    if (!account.config.name.isEmpty())
        return account.config.name;
    const QString host = jira::siteHost(account.config);
    if (!host.isEmpty())
        return host;
    return account.config.email;
}

bool inStatusLine(const Account &account, const SyncState &state) {
    return account.config.kind != AccountKind::Ai || state.status == SyncStatus::AuthRequired;
}

QString sendingText(const Catalog &tr, int n) {
    return GettextFormat::format(tr.n("Sending %d message…", "Sending %d messages…", n), {n});
}

QString notSentText(const Catalog &tr, int n) {
    return GettextFormat::format(tr.n("%d message not sent", "%d messages not sent", n), {n});
}

Line text(const Catalog &tr, const QLocale &locale, const QHash<QString, SyncState> &states,
          const QList<Account> &accounts, const FolderName &folderName, const QDateTime &now) {
    bool haveSyncing = false;
    SyncState syncing;
    QString syncingName;
    QList<Account> authRequired, syncError, offline;
    bool certProblem = false, certChanged = false;
    int listed = 0, enabled = 0;
    qint64 pending = 0, failed = 0;
    QDateTime lastSync;

    for (const Account &a : accounts) {
        const auto it = states.constFind(a.id);
        const SyncState s = it != states.constEnd() ? *it : a.state;
        if (a.config.kind == AccountKind::Ai && (!a.enabled || !inStatusLine(a, s)))
            continue;
        listed++;
        if (!a.enabled)
            continue;
        enabled++;
        pending += qMax(0, s.pendingOutbox);
        failed += qMax(0, s.failedOutbox);
        if (s.lastSync.isValid() && (!lastSync.isValid() || s.lastSync > lastSync))
            lastSync = s.lastSync;
        switch (s.status) {
        case SyncStatus::Syncing:
            if (!haveSyncing) {
                haveSyncing = true;
                syncing = s;
                if (!s.folderId.isEmpty() && folderName)
                    syncingName = folderName(a.id, s.folderId);
                if (syncingName.isEmpty())
                    syncingName = accountTitle(a);
            }
            break;
        case SyncStatus::AuthRequired:
            authRequired.append(a);
            break;
        case SyncStatus::Error:
            syncError.append(a);
            break;
        case SyncStatus::Offline:
            offline.append(a);
            break;
        default:
            break;
        }
        switch (certificateOf(s)) {
        case Certificate::Changed:
            certChanged = true;
            break;
        case Certificate::Problem:
            certProblem = true;
            break;
        case Certificate::None:
            break;
        }
    }

    // The one account in a state, when naming it helps.
    const auto named = [&](const QList<Account> &in, QString *name) {
        if (in.size() != 1 || enabled < 2)
            return false;
        *name = accountTitle(in.first());
        return true;
    };
    const auto f = [](const QString &pattern, const QVariantList &args) {
        return GettextFormat::format(pattern, args);
    };
    const int cap = std::numeric_limits<int>::max();
    QString name;

    if (enabled == 0)
        return {listed > 0 ? tr.t("Paused") : QString(), false};
    if (haveSyncing) {
        if (syncing.progress >= 0)
            return {f(tr.t("Syncing %s… %d %%"), {syncingName, syncing.progress}), true};
        return {f(tr.t("Syncing %s…"), {syncingName}), true};
    }
    if (!authRequired.isEmpty()) {
        if (named(authRequired, &name))
            return {f(tr.t("Sign-in required: %s"), {name}), false};
        return {tr.t("Sign-in required"), false};
    }
    if (certChanged)
        return {tr.t("Certificate changed"), false};
    if (certProblem)
        return {tr.t("Certificate problem"), false};
    if (pending > 0) {
        const int n = int(qMin<qint64>(pending, cap));
        return {sendingText(tr, n), true};
    }
    if (failed > 0) {
        const int n = int(qMin<qint64>(failed, cap));
        return {notSentText(tr, n), false};
    }
    if (!syncError.isEmpty()) {
        if (named(syncError, &name))
            return {f(tr.t("Sync error: %s"), {name}), false};
        return {tr.t("Sync error"), false};
    }
    if (!offline.isEmpty()) {
        if (named(offline, &name))
            return {f(tr.t("Offline: %s"), {name}), false};
        return {tr.t("Offline, retrying"), false};
    }
    if (lastSync.isValid())
        return {f(tr.t("Up to date · %s"), {listformat::formatDate(tr, locale, lastSync, now)}), false};
    return {tr.t("Up to date"), false};
}

Line windowLine(const Catalog &tr, const ConnectionView &connection, bool syncFailed, const Line &sync) {
    int backend = 0;
    const bool mismatch = connection.backendProtocol(&backend);
    if (mismatch)
        return {GettextFormat::format(tr.t("Protocol mismatch: UI %d, backend %d"), {ProtocolVersion, backend}), false};
    if (connection.state == ConnectionView::State::Connecting)
        return {tr.t("Connecting to backend…"), false};
    if (connection.state == ConnectionView::State::Disconnected)
        return {tr.t("Backend unavailable"), false};
    if (syncFailed)
        return {tr.t("Not syncing"), false};
    return sync;
}

} // namespace syncstatus
} // namespace malachi
