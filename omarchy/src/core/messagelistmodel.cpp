// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/messagelistmodel.h"

#include "core/listformat.h"
#include "core/listjira.h"
#include "core/listrows.h"

#include <QVariantMap>

namespace malachi {

namespace {

// message_view.go subjectText
QString subjectText(const Catalog &tr, const QString &subject) {
    const QString s = subject.trimmed();
    return s.isEmpty() ? tr.t(QStringLiteral("(No subject)")) : s;
}

QVariantList rangeList(const QList<listformat::Utf16Range> &ranges) {
    QVariantList out;
    out.reserve(ranges.size());
    for (const listformat::Utf16Range &r : ranges)
        out.append(QVariantMap{{QStringLiteral("start"), int(r.start)}, {QStringLiteral("length"), int(r.length)}});
    return out;
}

// A row of an issue shows the issue's summary for the subject: the
// synthesised subject is "KEY: Summary", and the key has its own label
// (message_row.go applyIssue). A summary the site left empty keeps the
// subject.
QString rowSubject(const Catalog &tr, const QString &subject, const std::optional<listjira::IssueRow> &issue) {
    if (issue && !issue->summary.isEmpty())
        return issue->summary;
    return subjectText(tr, subject);
}

QString internalBadge(const std::optional<listjira::IssueRow> &issue) {
    return issue && issue->internal ? issue->internalLabel : QString();
}

QString statusStyle(const std::optional<listjira::IssueRow> &issue) {
    if (!issue || issue->status.isEmpty())
        return QString();
    return listjira::styleName(issue->statusStyle);
}

} // namespace

MessageListModel::MessageListModel(ListController *controller, QObject *parent)
    : QAbstractListModel(parent), m_controller(controller), m_items(controller->items()) {
    connect(controller, &ListController::itemsChanged, this, &MessageListModel::itemsChanged);
    connect(controller, &ListController::selectedItemsChanged, this, [this](const QList<int> &items) {
        for (const int item : items) {
            if (item >= 0 && item < m_items.size())
                emit dataChanged(index(item), index(item), {SelectedRole});
        }
    });
}

QString MessageListModel::kindName(ListController::ItemKind kind) {
    switch (kind) {
    case ListController::ItemKind::DateHeader:
        return QStringLiteral("dateHeader");
    case ListController::ItemKind::Message:
        return QStringLiteral("message");
    case ListController::ItemKind::Thread:
        return QStringLiteral("thread");
    case ListController::ItemKind::Member:
        return QStringLiteral("member");
    case ListController::ItemKind::LoadMore:
        return QStringLiteral("loadMore");
    }
    return QString();
}

void MessageListModel::setLocale(const QLocale &locale) {
    m_locale = locale;
    if (!m_items.isEmpty())
        emit dataChanged(index(0), index(int(m_items.size()) - 1), {DateTextRole});
}

int MessageListModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : int(m_items.size());
}

// The lines the old and the new list share at both ends stay; what is
// between them is taken out and put in. A page appended, a row gone, a
// conversation unfolded: each is one such span, so a view keeps its place.
void MessageListModel::itemsChanged() {
    const QList<ListController::Item> next = m_controller->items();
    const qsizetype oldN = m_items.size(), newN = next.size();
    qsizetype head = 0;
    while (head < oldN && head < newN && m_items.at(head).sameAs(next.at(head)))
        ++head;
    qsizetype tail = 0;
    while (tail < oldN - head && tail < newN - head && m_items.at(oldN - 1 - tail).sameAs(next.at(newN - 1 - tail)))
        ++tail;
    const qsizetype removed = oldN - head - tail, added = newN - head - tail;
    if (removed > 0) {
        beginRemoveRows(QModelIndex(), int(head), int(head + removed - 1));
        m_items.remove(head, removed);
        endRemoveRows();
    }
    if (added > 0) {
        beginInsertRows(QModelIndex(), int(head), int(head + added - 1));
        m_items = next;
        endInsertRows();
    } else {
        m_items = next;
    }
    if (head > 0)
        emit dataChanged(index(0), index(int(head) - 1));
    if (tail > 0)
        emit dataChanged(index(int(newN - tail)), index(int(newN) - 1));
    if (oldN != newN)
        emit countChanged();
}

QVariant MessageListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_items.size())
        return QVariant();
    const ListController::Item &item = m_items.at(index.row());
    const Catalog &tr = m_controller->catalog();
    const ListState &state = m_controller->state();

    switch (role) {
    case KindRole:
        return kindName(item.kind);
    case ThreadKeyRole:
        return item.key.thread;
    case MessageIdRole:
        return item.key.message;
    case SelectedRole:
        return item.isRow() && m_controller->isSelected(item.key);
    case FlaggedSectionRole:
        return item.flaggedSection;
    case HeaderTitleRole:
        return item.kind == ListController::ItemKind::DateHeader ? item.group.title(tr) : QString();
    case CollapsedRole:
        return item.collapsed;
    default:
        break;
    }
    if (item.kind == ListController::ItemKind::LoadMore)
        return role == LoadingRole ? QVariant(m_controller->isLoadingMore()) : QVariant();
    if (!item.isRow())
        return QVariant();
    const std::optional<ListRow> row = state.rowAt(state.rowIndexOf(item.key));
    if (!row)
        return QVariant();

    if (row->thread) {
        const RowThread t = summaryThread(tr, row->summary, row->expanded, row->loading);
        switch (role) {
        case SenderRole:
            return listformat::formatParticipants(tr, t.participants);
        case SenderTooltipRole: {
            QStringList lines;
            for (const Address &a : t.participants)
                lines.append(listformat::formatAddress(a));
            return lines.join(QLatin1Char('\n'));
        }
        case AvatarNameRole:
            return t.participants.isEmpty() ? QString() : listformat::displayName(t.participants.first());
        case SubjectRole:
            return rowSubject(tr, t.subject, t.issue);
        case SnippetRole:
            // A conversation whose latest member is an event shows the
            // change as its preview.
            if (t.issue && t.issue->event && !t.issue->eventText.isEmpty())
                return t.issue->eventText;
            return t.snippet;
        case DateRole:
            return t.date;
        case DateTextRole:
            return listformat::formatDate(tr, m_locale, t.date, m_controller->now());
        case UnreadRole:
            return t.unread > 0;
        case UnreadCountRole:
            return t.unread;
        case StarredRole:
            return t.flagged;
        case AttachmentRole:
            return t.hasAttachments;
        case CountRole:
            return t.count;
        case CountTextRole:
            return listformat::threadCountText(t.count);
        case DraftPillRole:
            return t.draft;
        case TaskPillRole:
            return t.task;
        case TagRole:
            // A row of an issue has no bulk pill.
            return t.issue ? QString() : t.tag;
        case HighlightsRole:
            return QVariantList();
        case ExpandedRole:
            return t.expanded;
        case LoadingRole:
            return t.loading;
        case IssueKeyRole:
            return t.issue ? t.issue->key : QString();
        case IssueStatusRole:
            return t.issue ? t.issue->status : QString();
        case IssueStatusStyleRole:
            return statusStyle(t.issue);
        case IssueEventRole:
            return false;
        case IssueEventTextRole:
            return QString();
        case IssueInternalRole:
            return internalBadge(t.issue);
        case InvitationPillRole:
            return t.invitationPill;
        case InvitationKindRole:
            return t.invitationKind;
        case InvitationStrikeRole:
            return t.invitationStrike;
        case OriginRole:
        case OriginTooltipRole:
        case OutboxStateRole:
            return QString();
        default:
            return QVariant();
        }
    }

    // A member shows as it is; a row of the flat list (a search hit, an
    // All Inboxes row) also says where it is and what matched.
    const RowMessage m = row->member ? summaryMessage(tr, row->message) : state.rowMessage(tr, row->message);
    const Address from = m.from.isEmpty() ? Address{} : m.from.first();
    switch (role) {
    case SenderRole:
    case AvatarNameRole:
        return listformat::displayName(from);
    case SenderTooltipRole:
        return listformat::formatAddress(from);
    case SubjectRole:
        return rowSubject(tr, m.subject, m.issue);
    case SnippetRole:
        return m.snippet;
    case DateRole:
        return m.date;
    case DateTextRole:
        return listformat::formatDate(tr, m_locale, m.date, m_controller->now());
    case UnreadRole:
        return m.unread;
    case UnreadCountRole:
        return m.unread ? 1 : 0;
    case StarredRole:
        return m.flagged;
    case AttachmentRole:
        return m.hasAttachments;
    case CountRole:
        return 1;
    case CountTextRole:
    case DraftPillRole:
        return QString();
    case TaskPillRole:
        return m.task;
    case OriginRole:
        return m.origin;
    case OriginTooltipRole:
        return m.originTooltip;
    case TagRole:
        return m.issue ? QString() : m.tag;
    case HighlightsRole:
        return rangeList(m.highlightRanges());
    case ExpandedRole:
    case LoadingRole:
        return false;
    case IssueKeyRole:
        return m.issue ? m.issue->key : QString();
    case IssueStatusRole:
        return m.issue ? m.issue->status : QString();
    case IssueStatusStyleRole:
        return statusStyle(m.issue);
    case IssueEventRole:
        return m.issue && m.issue->event;
    case IssueEventTextRole:
        return m.issue && m.issue->event ? m.issue->eventText : QString();
    case IssueInternalRole:
        return internalBadge(m.issue);
    case InvitationPillRole:
        return m.invitationPill;
    case InvitationKindRole:
        return m.invitationKind;
    case InvitationStrikeRole:
        return m.invitationStrike;
    case OutboxStateRole:
        return row->message.outbox ? row->message.outbox->stateName : QString();
    default:
        return QVariant();
    }
}

QHash<int, QByteArray> MessageListModel::roleNames() const {
    return {
        {KindRole, "kind"},
        {ThreadKeyRole, "threadKey"},
        {MessageIdRole, "messageId"},
        {SenderRole, "sender"},
        {SenderTooltipRole, "senderTooltip"},
        {AvatarNameRole, "avatarName"},
        {SubjectRole, "subject"},
        {SnippetRole, "snippet"},
        {DateRole, "date"},
        {DateTextRole, "dateText"},
        {UnreadRole, "unread"},
        {UnreadCountRole, "unreadCount"},
        {StarredRole, "starred"},
        {AttachmentRole, "hasAttachments"},
        {CountRole, "count"},
        {CountTextRole, "countText"},
        {DraftPillRole, "draftPill"},
        {TaskPillRole, "taskPill"},
        {OriginRole, "origin"},
        {OriginTooltipRole, "originTooltip"},
        {TagRole, "tag"},
        {HighlightsRole, "highlights"},
        {SelectedRole, "selected"},
        {ExpandedRole, "expanded"},
        {LoadingRole, "loading"},
        {IssueKeyRole, "issueKey"},
        {IssueStatusRole, "issueStatus"},
        {IssueStatusStyleRole, "issueStatusStyle"},
        {IssueEventRole, "issueEvent"},
        {HeaderTitleRole, "headerTitle"},
        {CollapsedRole, "collapsed"},
        {FlaggedSectionRole, "flaggedSection"},
        {OutboxStateRole, "outboxState"},
        {IssueEventTextRole, "issueEventText"},
        {IssueInternalRole, "issueInternal"},
        {InvitationPillRole, "invitationPill"},
        {InvitationKindRole, "invitationKind"},
        {InvitationStrikeRole, "invitationStrike"},
    };
}

} // namespace malachi
