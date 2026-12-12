// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QList>
#include <QStringList>
#include <QVariantMap>

// A list model of rows that each carry a "key", kept in step with a new
// list by its keys: a row whose key stays keeps its delegate (it is moved,
// and only what changed in it is announced), a new key is inserted, a key
// that went is removed. The conversation view needs that: a card's web
// view must not be made again because a flag of another card changed, and
// the engine must not make or let go of several web views at once.
//
// The roles are the names given at construction, each with the value a
// row without it has (a delegate's required property must get a value of
// its type); a row's value of a role is its map's value of that name.
class KeyedModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    explicit KeyedModel(const QVariantMap &roles, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // Makes the model hold rows (each with a distinct non-empty "key"; a
    // row without one, or with the key of an earlier row, is left out).
    void setRows(const QList<QVariantMap> &rows);
    const QList<QVariantMap> &rows() const { return m_rows; }
    int count() const { return int(m_rows.size()); }
    int indexOf(const QString &key) const;
    Q_INVOKABLE QVariantMap get(int row) const;

signals:
    void countChanged();

private:
    QStringList m_roles;
    QVariantMap m_defaults;
    QList<QVariantMap> m_rows;
};
