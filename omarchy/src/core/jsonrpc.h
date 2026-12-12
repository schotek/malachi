// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Wire shapes of the daemon's JSON-RPC 2.0 contract (docs/api.md §1–§2,
// backend/pkg/api/jsonrpc.go). A message is one JSON object on one line.
// Decoding is done in two passes: decode() classifies a line (a response
// has an id, a notification a method and no id), and the caller decodes the
// result or the params once it knows the type (core/apitypes.h).
#pragma once

#include "core/apierror.h"

#include <QByteArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

namespace malachi {
namespace jsonrpc {

// The only accepted value of the "jsonrpc" member.
inline constexpr char Version[] = "2.0";

// One request line, newline included. Params are always by name; an empty
// object is sent as {}.
QByteArray encodeRequest(qint64 id, const QString &method, const QJsonObject &params = QJsonObject());

// A line from the daemon.
struct Envelope {
    enum class Kind {
        Response,     // an answer to a call: an id and a result or an error
        Notification, // a method and no id
    };
    Kind kind = Kind::Notification;

    // Response: the id of the call it answers. hasNumericId is false for an
    // id that is not an integer (this client only sends integers, so such
    // an answer matches no call).
    bool hasNumericId = false;
    qint64 id = 0;
    bool isError = false;
    // Response with an `error` member that is not an error object. The
    // call it answers has ended all the same; `error` is not set.
    bool malformedError = false;
    QJsonValue result; // Response without an error; may be null
    ApiError error;    // Response with an error

    // Notification.
    QString method;
    QJsonObject params; // empty when the daemon sent none
};

// Decodes one line (without its newline). False, with a fixed text in
// *problem that never quotes the line, for anything that is not a response
// or a notification of JSON-RPC 2.0: not JSON, not an object, another
// version, both a result and an error, a request (an id and a method),
// params that are not an object, or an object that is neither. An answer
// whose error is not an error object is still an answer (isError and
// malformedError), so that its call can be ended; without an integer id it
// answers nothing and is refused like the rest.
bool decode(const QByteArray &line, Envelope *out, QString *problem = nullptr);

} // namespace jsonrpc
} // namespace malachi
