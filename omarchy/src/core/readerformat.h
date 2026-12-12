// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of the parts of ui/internal/widget/format.go and rpc.go the reading
// pane shows: addresses, the full date, sizes, the line over the
// attachments and the sentence for a failed call. Everything returned is
// plain text; the inputs are a server's or a sender's.
#pragma once

#include "core/apimessages.h"
#include "core/catalog.h"
#include "core/rpcclient.h"

#include <QDateTime>
#include <QString>

namespace malachi::reading {

// The short form of an address: the name if the backend parsed one,
// otherwise the bare address.
QString displayName(const Address &address);
// The long form: "Name <addr>", or just the address.
QString formatAddress(const Address &address);

// A byte count in decimal units: B, kB, MB or GB, one decimal below 100,
// with the translated decimal separator.
QString formatSize(qint64 bytes, const Catalog &catalog);

// The line over the attachment tiles: "2 attachments · 255 kB".
QString attachmentSummary(int count, qint64 total, const Catalog &catalog);

// A wall-clock time with a strftime format, as the catalogs' date msgids
// are: %a %A %b %B %d %-d %e %H %I %M %S %p %Y %y %m %-m %j %%; day and
// month names are those of the catalog's language. A directive this does
// not know is written as it is.
QString strftime(const QDateTime &local, const QString &format, const Catalog &catalog);

// A full date with time in the local zone ("Wed, 2 Sep 2026 at 15:04");
// "" for an invalid time.
QString formatDateTime(const QDateTime &time, const Catalog &catalog);

// A short sentence for a call that failed. `what` is the translated action
// in progressive form ("Opening the attachment"). The daemon's own message
// is technical English and only ever a trailing detail of invalidArgument.
QString rpcErrorText(const QString &what, const CallError &error, const Catalog &catalog);

// Whether the error is the daemon's with this code.
bool isCode(const CallError &error, ErrorCode code);

} // namespace malachi::reading
