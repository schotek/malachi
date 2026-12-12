// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/jsondecode.h"

#include <cmath>

namespace malachi {

JsonReader::JsonReader(const QJsonValue &value, const QString &path) : m_path(path) {
    if (value.isObject())
        m_object = value.toObject();
    else
        m_problem = path.isEmpty() ? QStringLiteral("not an object") : path + QStringLiteral(": not an object");
}

QString JsonReader::pathOf(const QString &key) const {
    return m_path.isEmpty() ? key : m_path + QLatin1Char('.') + key;
}

void JsonReader::fail(const QString &key, const QString &what) {
    if (m_problem.isEmpty())
        m_problem = pathOf(key) + QStringLiteral(": ") + what;
}

void JsonReader::adopt(const QString &problem) {
    if (m_problem.isEmpty())
        m_problem = problem.isEmpty() ? QStringLiteral("does not decode") : problem;
}

bool JsonReader::has(const char *key) const {
    QJsonValue v;
    return present(key, &v);
}

bool JsonReader::present(const char *key, QJsonValue *out) const {
    const QJsonValue v = m_object.value(QLatin1String(key));
    if (v.isUndefined() || v.isNull())
        return false;
    *out = v;
    return true;
}

QString JsonReader::string(const char *key, const QString &fallback) {
    QJsonValue v;
    if (!present(key, &v))
        return fallback;
    if (!v.isString()) {
        fail(QLatin1String(key), QStringLiteral("not a string"));
        return fallback;
    }
    return v.toString();
}

QString JsonReader::requiredString(const char *key) {
    if (!has(key)) {
        fail(QLatin1String(key), QStringLiteral("missing"));
        return QString();
    }
    return string(key);
}

bool JsonReader::boolean(const char *key, bool fallback) {
    QJsonValue v;
    if (!present(key, &v))
        return fallback;
    if (!v.isBool()) {
        fail(QLatin1String(key), QStringLiteral("not a boolean"));
        return fallback;
    }
    return v.toBool();
}

qint64 JsonReader::integer64(const char *key, qint64 fallback) {
    QJsonValue v;
    if (!present(key, &v))
        return fallback;
    const double n = v.toDouble();
    // 2^53: every whole number below it is exact in a JSON number.
    if (!v.isDouble() || std::floor(n) != n || std::fabs(n) > 9007199254740992.0) {
        fail(QLatin1String(key), QStringLiteral("not an integer"));
        return fallback;
    }
    return static_cast<qint64>(n);
}

int JsonReader::integer(const char *key, int fallback) {
    const qint64 n = integer64(key, fallback);
    if (n < -2147483648LL || n > 2147483647LL) {
        fail(QLatin1String(key), QStringLiteral("not an integer"));
        return fallback;
    }
    return static_cast<int>(n);
}

int JsonReader::requiredInteger(const char *key) {
    if (!has(key)) {
        fail(QLatin1String(key), QStringLiteral("missing"));
        return 0;
    }
    return integer(key);
}

QDateTime JsonReader::time(const char *key) {
    QJsonValue v;
    if (!present(key, &v))
        return QDateTime();
    const QDateTime t = v.isString() ? QDateTime::fromString(v.toString(), Qt::ISODateWithMs) : QDateTime();
    if (!t.isValid()) {
        fail(QLatin1String(key), QStringLiteral("not a time"));
        return QDateTime();
    }
    return t.toUTC();
}

QJsonArray JsonReader::array(const char *key) {
    QJsonValue v;
    if (!present(key, &v))
        return QJsonArray();
    if (!v.isArray()) {
        fail(QLatin1String(key), QStringLiteral("not an array"));
        return QJsonArray();
    }
    return v.toArray();
}

QStringList JsonReader::strings(const char *key, bool *isPresent) {
    if (isPresent)
        *isPresent = has(key);
    QStringList out;
    const QJsonArray items = array(key);
    for (const QJsonValue &item : items) {
        if (!item.isString()) {
            fail(QLatin1String(key), QStringLiteral("not an array of strings"));
            return QStringList();
        }
        out.append(item.toString());
    }
    return out;
}

QJsonValue JsonReader::objectValue(const char *key) {
    QJsonValue v;
    if (!present(key, &v))
        return QJsonValue(QJsonValue::Undefined);
    if (!v.isObject()) {
        fail(QLatin1String(key), QStringLiteral("not an object"));
        return QJsonValue(QJsonValue::Undefined);
    }
    return v;
}

QJsonValue JsonReader::requiredObjectValue(const char *key) {
    if (!has(key)) {
        fail(QLatin1String(key), QStringLiteral("missing"));
        return QJsonValue(QJsonValue::Undefined);
    }
    return objectValue(key);
}

} // namespace malachi
