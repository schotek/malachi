// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The message list as a model for a view: the items of ListController
// (date headings, messages, conversations, their members, the load-more
// row) with what a row shows. Everything is plain text: a subject, a
// sender or a snippet is hostile input, and a view shows it with
// textFormat: Text.PlainText. The matches of a search are ranges over the
// snippet (UTF-16 start and length), never markup.
//
// The data of a row is that of widget/message_row.go (SetMessage,
// SetThread) through summaryMessage and summaryThread; the model adds
// only the formatting a label needs (the date, the sender line). The
// snippet of a row with an invitation is its preview line, and the pill
// and the struck subject are the calendar's (listrows.h invitationLook,
// cached there, so data() does not ask the calendar for every role).
#pragma once

#include "core/listcontroller.h"

#include <QAbstractListModel>
#include <QLocale>

namespace malachi {

class MessageListModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role {
        KindRole = Qt::UserRole + 1, // "dateHeader", "message", "thread", "member", "loadMore"
        ThreadKeyRole,               // the conversation's key (ListController::toggleThread), "" for a plain message
        MessageIdRole,               // "" for a conversation row
        SenderRole,                  // the sender, or the participants of a conversation
        SenderTooltipRole,
        AvatarNameRole,     // the name an avatar stands for
        SubjectRole,        // "(No subject)" when empty; an issue's summary on a row of an issue
        SnippetRole,
        DateRole,           // QDateTime
        DateTextRole,       // relative to now
        UnreadRole,
        UnreadCountRole,    // conversations: unread members; 0 or 1 otherwise
        StarredRole,
        AttachmentRole,
        CountRole,          // conversations: members in the folder
        CountTextRole,      // the badge, "" below two
        DraftPillRole,      // "Draft" on a conversation with unsent replies
        TaskPillRole,       // "Task" on a row with an open linked task
        OriginRole,         // search and All Inboxes: where the message is
        OriginTooltipRole,
        TagRole,            // "Newsletter", …
        HighlightsRole,     // list of {start, length} over the snippet
        SelectedRole,
        ExpandedRole,
        LoadingRole,        // a conversation waiting for its members; the load-more row while loading
        IssueKeyRole,       // rows of an issue tracker
        IssueStatusRole,
        IssueStatusStyleRole, // "status-todo", …; "" without a status
        IssueEventRole,       // the row is an event of an issue (no body)
        HeaderTitleRole,      // date headings
        CollapsedRole,
        FlaggedSectionRole,   // the row stands in the Flagged section
        OutboxStateRole,      // as sent by the daemon; "" outside the outbox
        IssueEventTextRole,   // an event's changes on one line ("" for none)
        IssueInternalRole,    // the Internal badge of a service-desk comment ("" for none)
        InvitationPillRole,   // the invitation's pill: "Invitation", "Update", … ("" for none)
        InvitationKindRole,   // its colour: "invitation", "update", "cancelled", "reply" ("" for none)
        InvitationStrikeRole, // the subject struck through (a cancelled event)
    };

    explicit MessageListModel(ListController *controller, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_items.size()); }

    // The locale of the dates; the system's by default.
    void setLocale(const QLocale &locale);

    static QString kindName(ListController::ItemKind kind);

signals:
    void countChanged();

private:
    void itemsChanged();

    ListController *m_controller;
    QList<ListController::Item> m_items;
    QLocale m_locale;
};

} // namespace malachi
