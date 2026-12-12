// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/jsonrpc.h"

#include <QJsonDocument>

#include <cmath>

namespace malachi {
namespace jsonrpc {

namespace {

bool fail(QString *problem, const char *text) {
    if (problem)
        *problem = QString::fromLatin1(text);
    return false;
}

} // namespace

QByteArray encodeRequest(qint64 id, const QString &method, const QJsonObject &params) {
    QJsonObject request;
    request.insert(QLatin1String("jsonrpc"), QLatin1String(Version));
    request.insert(QLatin1String("id"), id);
    request.insert(QLatin1String("method"), method);
    request.insert(QLatin1String("params"), params);
    // Compact JSON never holds a raw newline: the encoder escapes them.
    QByteArray line = QJsonDocument(request).toJson(QJsonDocument::Compact);
    line.append('\n');
    return line;
}

bool decode(const QByteArray &line, Envelope *out, QString *problem) {
    QJsonParseError parse;
    const QJsonDocument document = QJsonDocument::fromJson(line, &parse);
    if (parse.error != QJsonParseError::NoError)
        return fail(problem, "the line is not JSON");
    if (!document.isObject())
        return fail(problem, "the line is not a JSON object");
    const QJsonObject o = document.object();
    if (o.value(QLatin1String("jsonrpc")).toString() != QLatin1String(Version))
        return fail(problem, "the line is not a JSON-RPC 2.0 message");

    const QJsonValue id = o.value(QLatin1String("id"));
    const QJsonValue method = o.value(QLatin1String("method"));
    const QJsonValue error = o.value(QLatin1String("error"));
    const bool hasId = !id.isUndefined() && !id.isNull();
    const bool hasResult = o.contains(QLatin1String("result"));
    const bool hasError = !error.isUndefined() && !error.isNull();
    if (!method.isUndefined() && !method.isNull() && !method.isString())
        return fail(problem, "the method is not a string");
    const QString name = method.toString();

    Envelope e;
    if (!name.isEmpty()) {
        if (hasId)
            return fail(problem, "a request instead of an answer or a notification");
        if (hasResult || hasError)
            return fail(problem, "a notification with a result or an error");
        const QJsonValue params = o.value(QLatin1String("params"));
        if (!params.isUndefined() && !params.isNull() && !params.isObject())
            return fail(problem, "the params are not an object");
        e.kind = Envelope::Kind::Notification;
        e.method = name;
        e.params = params.toObject();
    } else {
        if (!hasResult && !hasError)
            return fail(problem, "neither an answer nor a notification");
        if (hasResult && hasError)
            return fail(problem, "an answer with both a result and an error");
        if (!hasId)
            return fail(problem, "an answer without an id");
        e.kind = Envelope::Kind::Response;
        if (id.isDouble()) {
            const double n = id.toDouble();
            if (std::floor(n) == n && std::fabs(n) < 9007199254740992.0) {
                e.hasNumericId = true;
                e.id = static_cast<qint64>(n);
            }
        }
        if (hasError) {
            if (!ApiError::fromJson(error, &e.error)) {
                if (!e.hasNumericId)
                    return fail(problem, "the error is not an error object");
                e.error = ApiError();
                e.malformedError = true;
            }
            e.isError = true;
        } else {
            e.result = o.value(QLatin1String("result"));
        }
    }
    if (out)
        *out = e;
    return true;
}

} // namespace jsonrpc
} // namespace malachi
