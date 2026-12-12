// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The attachments of the New Message window: the list the pane holds
// (attachmentList of ui/internal/compose/pane.go) as a model of tiles, and
// the rules of attaching that are not a dialog (attachGioFiles, importFile,
// removeAttachment, setAttachments).
//
// A file's name is the daemon's sanitised one and still plain text.
#pragma once

#include "core/apicompose.h"
#include "core/catalog.h"

#include <QAbstractListModel>
#include <QUrl>

namespace malachi {

namespace composeattachments {

// The path of a file that can be attached; "" for anything that is not a
// local file (only local files can be).
QString localPath(const QUrl &url);
// The name the tile and the status line show for path.
QString baseName(const QString &path);
// "Attaching %s…", the status line while the daemon imports name.
QString attachingStatus(const QString &name, const Catalog &tr);
// "Attaching %s", what a failed import is named by.
QString attachingWhat(const QString &name, const Catalog &tr);
// What a file that is not local says: an attachment's or a picture's.
QString notLocalText(bool image, const Catalog &tr);
// The attachment with id out of list; false when it is not there.
bool take(QList<DraftAttachment> *list, const QString &id, DraftAttachment *removed);
// The content ids of the inline pictures of before that after no longer
// has (their cid: registrations are forgotten).
QStringList droppedInline(const QList<DraftAttachment> &before, const QList<DraftAttachment> &after);

} // namespace composeattachments

class ComposeAttachmentsModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role { IdRole = Qt::UserRole + 1, NameRole, SizeRole, SizeTextRole, ContentTypeRole, InlineRole };

    explicit ComposeAttachmentsModel(const Catalog *catalog, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_list.size()); }
    const QList<DraftAttachment> &list() const { return m_list; }
    void set(const QList<DraftAttachment> &list);
    void append(const DraftAttachment &attachment);
    bool remove(const QString &id, DraftAttachment *removed);

signals:
    void countChanged();

private:
    const Catalog *m_catalog;
    QList<DraftAttachment> m_list;
};

} // namespace malachi
