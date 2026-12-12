// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/actionrules.h"

#include "core/jiratransitions.h"

namespace malachi {

bool ActionState::operator==(const ActionState &o) const {
    return count == o.count && open == o.open && mixed == o.mixed && on == o.on && outbox == o.outbox
           && flagged == o.flagged && reply == o.reply && replyAll == o.replyAll && forward == o.forward
           && star == o.star && trash == o.trash && archive == o.archive && junk == o.junk && move == o.move
           && markRead == o.markRead && markUnread == o.markUnread && toggleFlag == o.toggleFlag
           && loadImages == o.loadImages && trustSender == o.trustSender && changeStatus == o.changeStatus
           && comment == o.comment && supported == o.supported;
}

ActionState messageActionState(const ListState &m, const ListRow &row, bool on) {
    if (!on)
        return idleActionState(m);
    const MessageSummary &s = row.message;
    const bool outbox = m.inOutbox(s);
    bool flagged = hasFlag(s.flags, flag::Flagged);
    bool seen = hasFlag(s.flags, flag::Seen);
    bool unread = !seen;
    if (row.thread) {
        flagged = hasFlag(row.summary.flags, flag::Flagged);
        unread = row.summary.unreadCount > 0;
        seen = row.summary.unreadCount < row.summary.messageCount;
    }
    const Account acc = m.account(s.accountId).value_or(Account());
    capabilities::Situation sit;
    sit.account = acc;
    sit.selected = true;
    sit.outbox = outbox;
    sit.archive = m.canMoveToRole(s, FolderRole::Archive);
    sit.junk = m.canMoveToRole(s, FolderRole::Junk);
    sit.composeAccount = !capabilities::forwardAccounts(m.accounts).isEmpty();
    const capabilities::Actions sup = capabilities::supported(sit);
    const capabilities::Actions avail = capabilities::available(sit);
    ActionState st;
    st.count = 1;
    st.open = true;
    st.on = true;
    st.outbox = outbox;
    st.flagged = flagged;
    st.reply = avail.reply;
    st.replyAll = avail.replyAll;
    st.forward = avail.forward;
    st.star = !outbox;
    st.trash = avail.trash;
    st.archive = avail.archive;
    st.junk = avail.junk;
    st.move = avail.move;
    st.markRead = !outbox && unread;
    st.markUnread = !outbox && seen;
    st.toggleFlag = !outbox;
    st.loadImages = true;
    st.trustSender = !outbox;
    st.changeStatus = s.issue.has_value() && jira::canTransition(acc);
    st.comment = sup.comment;
    st.supported = sup;
    return st;
}

ActionState idleActionState(const ListState &m) {
    const FolderKey k = m.listFolder;
    capabilities::Situation sit;
    sit.account = m.account(k.account).value_or(Account());
    sit.outbox = !k.folder.isEmpty() && m.folderRole(k) == FolderRole::Outbox;
    sit.composeAccount = !capabilities::forwardAccounts(m.accounts).isEmpty();
    const capabilities::Actions sup = capabilities::supported(sit);
    ActionState st;
    st.comment = sup.comment;
    st.supported = sup;
    return st;
}

selection::Flags ActionState::flags() const {
    selection::Flags f;
    f.count = count;
    f.on = on;
    f.outbox = outbox;
    f.flagged = flagged;
    f.reply = reply;
    f.replyAll = replyAll;
    f.forward = forward;
    f.star = star;
    f.toggleFlag = toggleFlag;
    f.trash = trash;
    f.archive = archive;
    f.junk = junk;
    f.move = move;
    f.markRead = markRead;
    f.markUnread = markUnread;
    f.loadImages = loadImages;
    f.trustSender = trustSender;
    f.changeStatus = changeStatus;
    f.open = open;
    f.comment = comment;
    return f;
}

ActionState ActionState::with(const selection::Flags &f) const {
    ActionState s = *this;
    s.count = f.count;
    s.open = f.open;
    s.on = f.on;
    s.outbox = f.outbox;
    s.flagged = f.flagged;
    s.mixed = f.mixedAccounts;
    s.reply = f.reply;
    s.replyAll = f.replyAll;
    s.forward = f.forward;
    s.star = f.star;
    s.toggleFlag = f.toggleFlag;
    s.trash = f.trash;
    s.archive = f.archive;
    s.junk = f.junk;
    s.move = f.move;
    s.markRead = f.markRead;
    s.markUnread = f.markUnread;
    s.loadImages = f.loadImages;
    s.trustSender = f.trustSender;
    s.changeStatus = f.changeStatus;
    return s;
}

} // namespace malachi
