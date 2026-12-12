// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// How the API types (core/apitypes.h and the files that follow it) read
// JSON the daemon sent. The rules, the same for every type:
//
//   - a member the type does not know is ignored;
//   - a missing member, or one that is null, is its default (as
//     encoding/json leaves a field alone), unless the type asks for it with
//     a required*() reader: then it is an error;
//   - a member of the wrong JSON type is an error, required or not: the
//     value is never guessed;
//   - an integer must be a whole number in the range of int (or qint64);
//   - an enumeration's unknown string is not an error: the type keeps the
//     string and reports its Unknown value.
//
// A type's fromJson makes a JsonReader over its object, reads every member
// and returns reader.ok(). The first problem is kept with its path
// ("accounts[2].state.progress: not an integer"); the texts never quote a
// value. Nothing here throws.
#pragma once

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QString>
#include <QStringList>

namespace malachi {

class JsonReader {
public:
    // Reads `value`, which must be an object; `path` names it in problems.
    explicit JsonReader(const QJsonValue &value, const QString &path = QString());

    bool ok() const { return m_problem.isEmpty(); }
    // The first problem; empty when there is none.
    QString problem() const { return m_problem; }
    // Records a problem of member `key`, unless one is recorded already.
    void fail(const QString &key, const QString &what);
    // Takes over the problem of a nested reader.
    void adopt(const QString &problem);
    // The path of a member, for a nested reader.
    QString pathOf(const QString &key) const;

    bool has(const char *key) const;
    QJsonValue value(const char *key) const { return m_object.value(QLatin1String(key)); }
    QJsonObject object() const { return m_object; }

    QString string(const char *key, const QString &fallback = QString());
    QString requiredString(const char *key);
    bool boolean(const char *key, bool fallback = false);
    int integer(const char *key, int fallback = 0);
    int requiredInteger(const char *key);
    qint64 integer64(const char *key, qint64 fallback = 0);
    // An RFC 3339 time; an invalid QDateTime when absent.
    QDateTime time(const char *key);
    // An array of strings; *present says whether the member was there.
    QStringList strings(const char *key, bool *present = nullptr);
    // A nested object; an Undefined value when absent.
    QJsonValue objectValue(const char *key);
    QJsonValue requiredObjectValue(const char *key);
    // An array; empty when absent.
    QJsonArray array(const char *key);

    // An array of objects, each read by T::fromJson(value, &item, &problem,
    // path).
    template <typename T> QList<T> list(const char *key) {
        QList<T> out;
        const QJsonArray items = array(key);
        out.reserve(items.size());
        for (qsizetype i = 0; i < items.size() && ok(); ++i) {
            T item;
            QString problem;
            const QString path = QStringLiteral("%1[%2]").arg(pathOf(QLatin1String(key))).arg(i);
            if (T::fromJson(items.at(i), &item, &problem, path))
                out.append(item);
            else
                adopt(problem);
        }
        if (!ok())
            out.clear();
        return out;
    }

    // A nested object read by T::fromJson; false when absent or failed.
    template <typename T> bool nested(const char *key, T *out, bool required = false) {
        const QJsonValue v = required ? requiredObjectValue(key) : objectValue(key);
        if (v.isUndefined())
            return false;
        QString problem;
        if (T::fromJson(v, out, &problem, pathOf(QLatin1String(key))))
            return true;
        adopt(problem);
        return false;
    }

private:
    // The member when present and not null.
    bool present(const char *key, QJsonValue *out) const;

    QJsonObject m_object;
    QString m_path;
    QString m_problem;
};

} // namespace malachi
