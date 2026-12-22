// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/contextmenu (contextmenu.go, rules.go, text.go).

#include "core/contextmenu.h"

#include <algorithm>
#include <initializer_list>

namespace malachi {
namespace contextmenu {

namespace {

struct Named {
    ItemId id;
    const char *name;
};

const Named Names[] = {
    {ItemId::OpenMessage, "open"},
    {ItemId::EditDraft, "edit"},
    {ItemId::Print, "print"},
    {ItemId::Reply, "reply"},
    {ItemId::ReplyAll, "replyAll"},
    {ItemId::Forward, "forward"},
    {ItemId::MarkRead, "markRead"},
    {ItemId::MarkUnread, "markUnread"},
    {ItemId::ToggleFlag, "toggleFlag"},
    {ItemId::ChangeStatus, "changeStatus"},
    {ItemId::Archive, "archive"},
    {ItemId::MoveTo, "moveTo"},
    {ItemId::Junk, "junk"},
    {ItemId::Trash, "trash"},
    {ItemId::Assistant, "assistant"},
    {ItemId::CrmSave, "crmSave"},
    {ItemId::CrmOpen, "crmOpen"},
    {ItemId::CrmEditLinks, "crmEditLinks"},
    {ItemId::CrmRemove, "crmRemove"},
    {ItemId::CreateRule, "createRule"},
    {ItemId::CreateTask, "createTask"},
    {ItemId::CheckMail, "checkMail"},
    {ItemId::MarkAllRead, "markAllRead"},
    {ItemId::EmptyFolder, "empty"},
    {ItemId::Favourite, "favourite"},
    {ItemId::Fold, "fold"},
    {ItemId::ApplyRules, "applyRules"},
};

// Keeps the non-empty groups.
QList<QList<Item>> groups(std::initializer_list<QList<Item>> gs) {
    QList<QList<Item>> out;
    for (const QList<Item> &g : gs) {
        if (!g.isEmpty())
            out.append(g);
    }
    return out;
}

} // namespace

const char *name(ItemId id) {
    for (const Named &n : Names) {
        if (n.id == id)
            return n.name;
    }
    return "";
}

ItemId itemFromName(const QString &name) {
    for (const Named &n : Names) {
        if (name == QLatin1String(n.name))
            return n.id;
    }
    return ItemId::None;
}

QList<QList<Item>> messageItems(MessageState s) {
    const bool several = s.count > 1;
    if (several && s.mixedAccounts) {
        s.forward = false;
        s.move = false;
        s.crm = false;
    }
    Item open{ItemId::OpenMessage, !several || s.open};
    if (s.draft && !several)
        open.id = ItemId::EditDraft;
    QList<Item> opening{open};
    if (s.offerPrint)
        opening.append({ItemId::Print, s.print});
    QList<Item> answer;
    if (s.offerReply && !several)
        answer.append({ItemId::Reply, s.reply});
    if (s.offerReplyAll && !several)
        answer.append({ItemId::ReplyAll, s.replyAll});
    if (s.offerForward)
        answer.append({ItemId::Forward, s.forward});
    QList<Item> crmItems;
    if (!s.offerCrm) {
    } else if (s.crmSaved && !several) {
        crmItems = {{ItemId::CrmOpen, true}, {ItemId::CrmEditLinks, true}, {ItemId::CrmRemove, true}};
    } else {
        crmItems = {{ItemId::CrmSave, s.crm}};
    }
    QList<Item> mark;
    if (s.markRead)
        mark.append({ItemId::MarkRead, true});
    if (s.markUnread)
        mark.append({ItemId::MarkUnread, true});
    mark.append({ItemId::ToggleFlag, s.toggleFlag});
    if (s.changeStatus && !several)
        mark.append({ItemId::ChangeStatus, true});
    QList<Item> task;
    if (s.offerTask && !several && !s.outbox && !s.draft)
        task = {{ItemId::CreateTask, true}};
    QList<Item> move;
    if (s.offerArchive)
        move.append({ItemId::Archive, s.archive});
    if (s.offerMove)
        move.append({ItemId::MoveTo, s.move});
    if (s.offerJunk)
        move.append({ItemId::Junk, s.junk});
    if (s.offerTrash || s.outbox)
        move.append({ItemId::Trash, s.trash});
    QList<Item> rule;
    if (s.offerRule && !several && !s.outbox && !s.draft)
        rule = {{ItemId::CreateRule, true}};
    QList<Item> assistant;
    if (s.assistant)
        assistant = {{ItemId::Assistant, true}};
    return groups({opening, answer, crmItems, mark, task, move, rule, assistant});
}

QList<QList<Item>> folderItems(const FolderState &f) {
    const bool holds = f.selectable && f.role != FolderRole::Outbox;
    QList<Item> check, act, place;
    if (holds) {
        check.append({ItemId::CheckMail, true});
        act.append({ItemId::MarkAllRead, f.unread > 0});
    }
    if (f.selectable && (f.role == FolderRole::Trash || f.role == FolderRole::Junk) && f.canDelete)
        act.append({ItemId::EmptyFolder, f.total > 0});
    if (holds && f.offerRules && f.role != FolderRole::Drafts)
        act.append({ItemId::ApplyRules, f.rules && f.total > 0});
    if (f.selectable)
        place.append({ItemId::Favourite, true});
    if (f.foldable)
        place.append({ItemId::Fold, true});
    return groups({check, act, place});
}

QList<QList<Item>> accountItems(bool foldable) {
    QList<Item> fold;
    if (foldable)
        fold = {{ItemId::Fold, true}};
    const QList<Item> check{{ItemId::CheckMail, true}};
    return groups({check, fold});
}

QList<QList<Item>> favouritesItems() {
    const QList<Item> fold{{ItemId::Fold, true}};
    return groups({fold});
}

QList<Target> moveTargets(const QList<Entry> &entries, const QString &current) {
    QList<Target> kept;
    for (const Entry &e : entries) {
        const Folder &f = e.folder;
        // A view by its decoded value or by a name this client does not
        // know: the Go asks for any non-empty Virtual.
        if (f.id.isEmpty() || f.virtualFolder != VirtualFolder::None || !f.virtualName.isEmpty())
            continue;
        if (f.role == FolderRole::Outbox || f.role == FolderRole::Drafts || f.role == FolderRole::All)
            continue;
        kept.append(Target{f, e.depth, f.selectable && f.id != current});
    }
    // From the end: a container stays only when the next entry kept after
    // it is deeper, one of its subfolders.
    QList<Target> out;
    out.reserve(kept.size());
    int next = -1;
    for (qsizetype i = kept.size() - 1; i >= 0; --i) {
        const Target &t = kept.at(i);
        if (!t.folder.selectable && next <= t.depth)
            continue;
        out.append(t);
        next = t.depth;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

QString label(const Catalog &tr, ItemId id, const Labels &l) {
    switch (id) {
    case ItemId::None:
        break;
    case ItemId::OpenMessage:
        if (l.count > 1) {
            // TRANSLATORS: In the menu of several selected messages: opens each in a window of its own; %d is their number.
            return tr.n(QStringLiteral("Open %d Message in a New Window"),
                        QStringLiteral("Open %d Messages in New Windows"), l.count);
        }
        // TRANSLATORS: In the menu of a message in the list: opens it in a window of its own.
        return tr.t(QStringLiteral("Open in New Window"));
    case ItemId::EditDraft:
        return tr.t(QStringLiteral("Edit"));
    case ItemId::Print:
        // printing.MenuTitle (ui/internal/printing/printing.go).
        return tr.t(QStringLiteral("_Print…"));
    case ItemId::Reply:
        return l.comment ? tr.t(QStringLiteral("Comment")) : tr.t(QStringLiteral("Reply"));
    case ItemId::ReplyAll:
        return tr.t(QStringLiteral("Reply All"));
    case ItemId::Forward:
        return tr.t(QStringLiteral("Forward"));
    case ItemId::MarkRead:
        return tr.t(QStringLiteral("Mark as _Read"));
    case ItemId::MarkUnread:
        return tr.t(QStringLiteral("Mark as _Unread"));
    case ItemId::ToggleFlag:
        return l.flagged ? tr.t(QStringLiteral("Unstar")) : tr.t(QStringLiteral("Star"));
    case ItemId::ChangeStatus:
        return tr.t(QStringLiteral("Change Status"));
    case ItemId::Archive:
        return tr.t(QStringLiteral("Archive"));
    case ItemId::MoveTo:
        return tr.t(QStringLiteral("Move To"));
    case ItemId::Junk:
        return tr.t(QStringLiteral("Mark as Junk"));
    case ItemId::Trash:
        return l.outbox ? tr.t(QStringLiteral("Cancel Sending")) : tr.t(QStringLiteral("Move to Trash"));
    case ItemId::Assistant:
        return tr.t(QStringLiteral("Assistant"));
    case ItemId::CrmSave:
        // crm.SaveMenuLabel (ui/internal/crm/text.go).
        if (l.count > 1) {
            return tr.n(QStringLiteral("Save %d Message to eWay-CRM…"),
                        QStringLiteral("Save %d Messages to eWay-CRM…"), l.count);
        }
        return tr.t(QStringLiteral("Save to eWay-CRM…"));
    case ItemId::CrmOpen:
        // crm.MenuLabel(crm.MenuOpen) (ui/internal/crm/text.go).
        return tr.t(QStringLiteral("Open in eWay-CRM"));
    case ItemId::CrmEditLinks:
        // crm.MenuLabel(crm.MenuEditLinks).
        return tr.t(QStringLiteral("Edit Links…"));
    case ItemId::CrmRemove:
        // crm.MenuLabel(crm.MenuRemove).
        return tr.t(QStringLiteral("Remove from eWay-CRM"));
    case ItemId::CheckMail:
        return tr.t(QStringLiteral("Check for New Mail"));
    case ItemId::MarkAllRead:
        // TRANSLATORS: In the menu of a folder in the sidebar.
        return tr.t(QStringLiteral("Mark All as Read"));
    case ItemId::EmptyFolder:
        // TRANSLATORS: In the menu of the Junk or the Trash folder: deletes its messages for good.
        return l.junk ? tr.t(QStringLiteral("Empty Junk")) : tr.t(QStringLiteral("Empty Trash"));
    case ItemId::Favourite:
        return l.favourite ? tr.t(QStringLiteral("Remove from Favourites")) : tr.t(QStringLiteral("Add to Favourites"));
    case ItemId::Fold:
        return l.collapsed ? tr.t(QStringLiteral("Expand")) : tr.t(QStringLiteral("Collapse"));
    case ItemId::CreateRule:
        // rules.CreateFromMessageLabel (ui/internal/rules/text.go), through
        // rulesLabel of rules.go.
        return tr.t(QStringLiteral("Create Rule from Message…"));
    case ItemId::CreateTask:
        // tasks.CreateTaskFromMessage (ui/internal/tasks/text.go).
        return tr.t(QStringLiteral("Create Task…"));
    case ItemId::ApplyRules:
        // rules.ApplyLabel (ui/internal/rules/text.go).
        return tr.t(QStringLiteral("Apply Rules…"));
    }
    return QString();
}

Question emptyQuestion(const Catalog &tr, bool junk, int n) {
    Question q;
    // TRANSLATORS: The heading of the question before the Trash is emptied.
    q.heading = tr.t(QStringLiteral("Empty the Trash?"));
    // TRANSLATORS: The button that empties the Trash or the Junk folder.
    q.confirm = tr.t(QStringLiteral("_Empty"));
    if (junk) {
        // TRANSLATORS: The heading of the question before the Junk folder is emptied.
        q.heading = tr.t(QStringLiteral("Empty the Junk Folder?"));
    }
    // TRANSLATORS: %d is the number of messages the folder shows.
    q.body = tr.n(
        QStringLiteral(
            "%d message will be deleted for good. Older messages that are only on the mail server stay there."),
        QStringLiteral(
            "%d messages will be deleted for good. Older messages that are only on the mail server stay there."),
        n);
    return q;
}

QString movingText(const Catalog &tr, int n) {
    if (n == 1) {
        // TRANSLATORS: What failed when a message could not be moved to another folder.
        return tr.t(QStringLiteral("Moving the message"));
    }
    // TRANSLATORS: What failed when messages could not be moved to another folder; %d is their number.
    return tr.n(QStringLiteral("Moving %d message"), QStringLiteral("Moving %d messages"), n);
}

QString markingReadText(const Catalog &tr) {
    // TRANSLATORS: What failed when a folder could not be marked read.
    return tr.t(QStringLiteral("Marking the folder as read"));
}

QString emptyingText(const Catalog &tr, bool junk) {
    if (junk) {
        // TRANSLATORS: What failed when the Junk folder could not be emptied.
        return tr.t(QStringLiteral("Emptying the Junk folder"));
    }
    // TRANSLATORS: What failed when the Trash could not be emptied.
    return tr.t(QStringLiteral("Emptying the Trash"));
}

} // namespace contextmenu
} // namespace malachi
