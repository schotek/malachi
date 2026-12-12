// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the pure part of ui/internal/window/sync.go (syncStatusText,
// inStatusLine, sendingText, notSentText, certStatusText) and of what it
// uses of ui/internal/certtrust (FromSyncState, CategoryOf) and
// ui/internal/integrations (the title of an account's row).
//
// The status line of the window for the accounts' sync states. Only
// enabled accounts count (an ai account only with a refused key); an
// account missing from the states uses the state of its account.list
// entry. The most pressing state wins: syncing (with the folder or account
// name and the progress when known), sign-in required, a changed server
// certificate, a refused one, sending (the pending outbox messages of every
// account added up), messages that were not sent, error, offline, and
// finally "Up to date" with the time of the newest last check. Sign-in
// required, error and offline name the account when exactly one is in that
// state and more than one is enabled. With every account paused the line
// says so; with no account at all it is empty.
#pragma once

#include "core/apitypes.h"
#include "core/catalog.h"
#include "core/connection.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QLocale>
#include <QString>

#include <functional>

namespace malachi {
namespace syncstatus {

// certtrust.Category of a state: None when the account has no problem with
// its server's certificate (not offline or in error, no tlsError, no
// details, or a reason that is the connection's: handshake,
// starttlsUnavailable, tlsRequired).
enum class Certificate { None, Problem, Changed };
Certificate certificateOf(const SyncState &state);

// integrations.RowFor(a).Title of an account that syncs: its configured
// name, the host of a Jira site, the address.
QString accountTitle(const Account &account);

// sync.go inStatusLine: whether account a in state s counts for the status
// line and the status popover. An ai account synchronises nothing and only
// counts with a refused key (authRequired); every other account counts.
bool inStatusLine(const Account &account, const SyncState &state);

// sync.go sendingText: n messages waiting in the outbox.
QString sendingText(const Catalog &tr, int n);
// sync.go notSentText: n messages of the outbox whose delivery failed.
QString notSentText(const Catalog &tr, int n);

struct Line {
    QString text;
    bool spinning = false;
};

// The display name of a folder, empty when unknown.
using FolderName = std::function<QString(const QString &accountId, const QString &folderId)>;

Line text(const Catalog &tr, const QLocale &locale, const QHash<QString, SyncState> &states,
          const QList<Account> &accounts, const FolderName &folderName, const QDateTime &now);

// status.go statusLineFor, its text and spinner: the connection over the
// sync state. Connecting, unavailable and a daemon of another protocol
// version take the line over; a failed sync.status only replaces the text.
Line windowLine(const Catalog &tr, const ConnectionView &connection, bool syncFailed, const Line &sync);

} // namespace syncstatus
} // namespace malachi
