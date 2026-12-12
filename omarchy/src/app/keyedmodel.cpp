// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "keyedmodel.h"

#include <QSet>

namespace {
const QString keyName = QStringLiteral("key");
}

KeyedModel::KeyedModel(const QVariantMap &roles, QObject *parent)
    : QAbstractListModel(parent), m_roles(roles.keys()), m_defaults(roles) {
    if (!m_roles.contains(keyName)) {
        m_roles.prepend(keyName);
        m_defaults.insert(keyName, QString());
    }
}

int KeyedModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant KeyedModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return {};
    const int r = role - Qt::UserRole - 1;
    if (r < 0 || r >= m_roles.size())
        return {};
    const QString &name = m_roles.at(r);
    return m_rows.at(index.row()).value(name, m_defaults.value(name));
}

QHash<int, QByteArray> KeyedModel::roleNames() const {
    QHash<int, QByteArray> out;
    for (int i = 0; i < m_roles.size(); ++i)
        out.insert(Qt::UserRole + 1 + i, m_roles.at(i).toUtf8());
    return out;
}

int KeyedModel::indexOf(const QString &key) const {
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).value(keyName).toString() == key)
            return i;
    }
    return -1;
}

QVariantMap KeyedModel::get(int row) const {
    return row >= 0 && row < m_rows.size() ? m_rows.at(row) : QVariantMap();
}

void KeyedModel::setRows(const QList<QVariantMap> &given) {
    // The rows to end with: distinct, non-empty keys.
    QList<QVariantMap> wanted;
    QSet<QString> seen;
    for (const QVariantMap &r : given) {
        const QString k = r.value(keyName).toString();
        if (k.isEmpty() || seen.contains(k))
            continue;
        seen.insert(k);
        wanted.append(r);
    }
    const int before = int(m_rows.size());

    // What went.
    for (int i = int(m_rows.size()) - 1; i >= 0; --i) {
        if (!seen.contains(m_rows.at(i).value(keyName).toString())) {
            beginRemoveRows(QModelIndex(), i, i);
            m_rows.removeAt(i);
            endRemoveRows();
        }
    }
    // Then position by position: the row of the key moved here, or a new
    // one inserted, and what changed in a kept row announced.
    for (int i = 0; i < wanted.size(); ++i) {
        const QVariantMap &w = wanted.at(i);
        const QString k = w.value(keyName).toString();
        int at = -1;
        for (int j = i; j < m_rows.size(); ++j) {
            if (m_rows.at(j).value(keyName).toString() == k) {
                at = j;
                break;
            }
        }
        if (at < 0) {
            beginInsertRows(QModelIndex(), i, i);
            m_rows.insert(i, w);
            endInsertRows();
            continue;
        }
        if (at != i) {
            beginMoveRows(QModelIndex(), at, at, QModelIndex(), i);
            m_rows.move(at, i);
            endMoveRows();
        }
        const QVariantMap old = m_rows.at(i);
        if (old == w)
            continue;
        QList<int> changed;
        for (int r = 0; r < m_roles.size(); ++r) {
            if (old.value(m_roles.at(r)) != w.value(m_roles.at(r)))
                changed.append(Qt::UserRole + 1 + r);
        }
        m_rows[i] = w;
        const QModelIndex at_ = index(i);
        emit dataChanged(at_, at_, changed);
    }
    if (m_rows.size() != before)
        emit countChanged();
}
