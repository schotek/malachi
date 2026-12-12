// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/composeattachments.h"

#include "core/attachmentrules.h"
#include "core/listformat.h"

#include <QFileInfo>
#include <QSet>

namespace malachi {

namespace composeattachments {

QString localPath(const QUrl &url)
{
    if (!url.isValid() || !url.isLocalFile())
        return QString();
    // file://server/share names another machine: Qt would hand back
    // "//server/share", which this system reads as a local path.
    if (!url.host().isEmpty() && url.host().compare(QLatin1String("localhost"), Qt::CaseInsensitive) != 0)
        return QString();
    const QString path = url.path(QUrl::FullyDecoded);
    return path.startsWith(QLatin1Char('/')) ? path : QString();
}

QString baseName(const QString &path)
{
    return QFileInfo(path).fileName();
}

QString attachingStatus(const QString &name, const Catalog &tr)
{
    return tr.t(QStringLiteral("Attaching %s…"), {name});
}

QString attachingWhat(const QString &name, const Catalog &tr)
{
    return tr.t(QStringLiteral("Attaching %s"), {name});
}

QString notLocalText(bool image, const Catalog &tr)
{
    if (image)
        return tr.t(QStringLiteral("Only local images can be inserted"));
    return tr.t(QStringLiteral("Only local files can be attached"));
}

bool take(QList<DraftAttachment> *list, const QString &id, DraftAttachment *removed)
{
    for (qsizetype i = 0; i < list->size(); ++i) {
        if (list->at(i).id != id)
            continue;
        if (removed)
            *removed = list->at(i);
        list->removeAt(i);
        return true;
    }
    return false;
}

QStringList droppedInline(const QList<DraftAttachment> &before, const QList<DraftAttachment> &after)
{
    QSet<QString> kept;
    for (const DraftAttachment &a : after) {
        if (a.isInline)
            kept.insert(a.contentId);
    }
    QStringList out;
    for (const DraftAttachment &a : before) {
        if (a.isInline && !kept.contains(a.contentId))
            out.append(a.contentId);
    }
    return out;
}

} // namespace composeattachments

ComposeAttachmentsModel::ComposeAttachmentsModel(const Catalog *catalog, QObject *parent)
    : QAbstractListModel(parent), m_catalog(catalog)
{
}

int ComposeAttachmentsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant ComposeAttachmentsModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= count())
        return QVariant();
    const DraftAttachment &a = m_list.at(index.row());
    switch (role) {
    case IdRole:
        return a.id;
    case Qt::DisplayRole:
    case NameRole:
        return a.filename;
    case SizeRole:
        return a.size;
    case SizeTextRole: {
        const Catalog fallback;
        return listformat::formatSize(m_catalog ? *m_catalog : fallback, a.size);
    }
    case ContentTypeRole:
        return reading::fileContentType(a.filename, a.contentType);
    case InlineRole:
        return a.isInline;
    }
    return QVariant();
}

QHash<int, QByteArray> ComposeAttachmentsModel::roleNames() const
{
    return {{IdRole, "attachmentId"}, {NameRole, "name"},       {SizeRole, "size"},
            {SizeTextRole, "sizeText"}, {ContentTypeRole, "contentType"}, {InlineRole, "inline"}};
}

void ComposeAttachmentsModel::set(const QList<DraftAttachment> &list)
{
    beginResetModel();
    m_list = list;
    endResetModel();
    emit countChanged();
}

void ComposeAttachmentsModel::append(const DraftAttachment &attachment)
{
    beginInsertRows(QModelIndex(), count(), count());
    m_list.append(attachment);
    endInsertRows();
    emit countChanged();
}

bool ComposeAttachmentsModel::remove(const QString &id, DraftAttachment *removed)
{
    for (int i = 0; i < count(); ++i) {
        if (m_list.at(i).id != id)
            continue;
        if (removed)
            *removed = m_list.at(i);
        beginRemoveRows(QModelIndex(), i, i);
        m_list.removeAt(i);
        endRemoveRows();
        emit countChanged();
        return true;
    }
    return false;
}

} // namespace malachi
