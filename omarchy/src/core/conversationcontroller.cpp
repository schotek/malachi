// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/conversationcontroller.h"

#include <QPointer>

#include "core/conversationchatlayout.h"
#include "core/conversationreply.h"
#include "core/listjira.h"

#include <algorithm>
#include <utility>

namespace malachi {
namespace convview {

using reading::LoadedPtr;

QString rowAccount(const ListRow &row) {
    if (!row.message.accountId.isEmpty())
        return row.message.accountId;
    return row.summary.accountId;
}

std::optional<IssueInfo> issueOf(const ThreadSummary &t, const QList<MessageSummary> &members) {
    if (t.issue)
        return *t.issue;
    for (int i = int(members.size()) - 1; i >= 0; --i) {
        if (members.at(i).issue)
            return static_cast<const IssueInfo &>(*members.at(i).issue);
    }
    return std::nullopt;
}

bool wantsOffer(const MessageSummary &s) {
    return s.bulk && (s.bulk->kind == QLatin1String("newsletter") || s.bulk->kind == QLatin1String("list"));
}

ConversationController::ConversationController(ConversationHost *host, const Catalog *tr, QObject *parent)
    : QObject(parent), m_host(host), m_tr(tr) {}

bool ConversationController::show(const ListRow &row) {
    if (!rowShowsConversation(row)) {
        clear();
        return false;
    }
    const QString tid = row.key.thread;
    const QString acc = rowAccount(row);
    if (tid == m_thread && acc == m_account) {
        m_summary = row.summary;
        return true;
    }
    reset();
    m_thread = tid;
    m_account = acc;
    m_quoted.show(tid);
    m_summary = row.summary;
    emit changed(Loading);
    requestMembers();
    return true;
}

void ConversationController::clear() {
    const bool had = !m_thread.isEmpty();
    reset();
    if (had)
        emit changed(Cleared);
}

void ConversationController::reset() {
    ++m_gen;
    m_thread.clear();
    m_account.clear();
    m_model.reset();
    m_issue.reset();
    m_members.clear();
    m_sent.clear();
    m_drafts.clear();
    m_quoted.clear();
    m_loaded.clear();
    m_pending.clear();
    m_noGet.clear();
    m_summary = ThreadSummary();
    m_asked.reset();
    m_failed.reset();
    m_listing = false;
    m_markTaken = false;
}

void ConversationController::requestMembers() {
    const QString tid = m_thread;
    quint64 token = 0;
    if (!m_host->members(tid, &token))
        return;
    m_asked = token;
    const quint64 g = m_gen;
    // The list (and the message cache below) outlive the controller: an
    // answer after it went is dropped.
    QPointer<ConversationController> self(this);
    m_host->ensureMembers(tid, [self, g, tid] {
        if (self && self->m_gen == g && self->m_thread == tid)
            self->membersChanged();
    });
}

Account ConversationController::ownAccount() const {
    return m_host->account(m_summary.accountId).value_or(Account());
}

void ConversationController::membersChanged() {
    if (m_thread.isEmpty())
        return;
    const QString tid = m_thread;
    quint64 token = 0;
    const ThreadMembers *mem = m_host->members(tid, &token);
    if (!mem)
        return; // no longer listed: the selection moves, and clears this
    if (!mem->complete) {
        if (mem->fetching) {
            // the answer comes
        } else if (m_asked && token == *m_asked) {
            if (!m_failed || *m_failed != token) {
                m_failed = token;
                if (!m_model)
                    buildFromListing(*mem);
            }
        } else {
            requestMembers();
        }
        return;
    }
    if (const std::optional<ThreadSummary> t = m_host->summary(tid))
        m_summary = *t;
    // The account tells the user's own mail (Item::mine).
    const Account own = ownAccount();
    // Copies: the list may change while this runs (it does not, but the
    // members are the list's).
    const QList<MessageSummary> list = mem->list;
    const QList<MessageSummary> sent = mem->sent;
    const QJsonArray draftJson = mem->drafts;
    if (!m_model || m_listing) {
        m_listing = false;
        open(list, sent, draftJson, own);
        return;
    }
    const conversation::Model current = *m_model;
    conversation::Model m = current;
    std::optional<IssueInfo> issue = m_issue;
    QHash<QString, MessageSummary> before;
    for (const MessageSummary &s : std::as_const(m_members)) {
        if (!before.contains(s.id))
            before.insert(s.id, s);
    }
    QSet<QString> now;
    for (const MessageSummary &s : list) {
        now.insert(s.id);
        const auto b = before.constFind(s.id);
        if (b != before.constEnd() && conversation::sameSummary(*b, s))
            continue;
        m = conversation::merge(m, s, own, *m_tr);
        if (s.issue)
            issue = static_cast<const IssueInfo &>(*s.issue);
    }
    for (const MessageSummary &s : std::as_const(m_members)) {
        if (now.contains(s.id))
            continue;
        m = conversation::remove(m, s.id);
        m_loaded.remove(s.id);
        m_pending.remove(s.id);
    }
    // The replies after the members: a member that took a reply's place
    // (merge) is not merged back as a reply.
    QHash<QString, MessageSummary> sentBefore;
    for (const MessageSummary &s : std::as_const(m_sent)) {
        if (!sentBefore.contains(s.id))
            sentBefore.insert(s.id, s);
    }
    QSet<QString> sentNow;
    for (const MessageSummary &s : sent)
        sentNow.insert(s.id);
    for (const MessageSummary &s : std::as_const(m_sent)) {
        if (sentNow.contains(s.id) || now.contains(s.id))
            continue;
        m = conversation::remove(m, s.id);
        m_loaded.remove(s.id);
        m_pending.remove(s.id);
    }
    for (const MessageSummary &s : sent) {
        const auto b = sentBefore.constFind(s.id);
        if (b != sentBefore.constEnd() && conversation::sameSummary(*b, s))
            continue;
        m = conversation::mergeSent(m, s, own, *m_tr);
    }
    m_members = list;
    m_sent = sent;
    if (m.items.isEmpty() && m.earlier > 0) {
        // Every shown member went while older ones are left out: what the
        // list holds now is the conversation.
        open(list, sent, draftJson, own);
        return;
    }
    const QList<conversation::DraftCard> drafts =
        conversation::drafts(conversation::draftsOf(draftJson), own, *m_tr);
    const bool sameDrafts = conversation::sameDrafts(drafts, m_drafts);
    m_drafts = drafts;
    if (conversation::sameModel(m, current) && sameDrafts)
        return;
    m_model = m;
    m_issue = issue;
    emit changed(Updated);
}

void ConversationController::open(const QList<MessageSummary> &members, const QList<MessageSummary> &sent,
                                  const QJsonArray &drafts, const Account &own) {
    m_members = members;
    m_sent = sent;
    m_drafts = conversation::drafts(conversation::draftsOf(drafts), own, *m_tr);
    m_model = conversation::build(m_summary, m_members, m_sent, own, *m_tr);
    m_issue = issueOf(m_summary, m_members);
    emit changed(Opened);
}

void ConversationController::buildFromListing(const ThreadMembers &mem) {
    QList<MessageSummary> known = mem.list;
    if (known.isEmpty())
        known = {m_summary.latest};
    const Account own = ownAccount();
    m_listing = true;
    open(known, mem.sent, mem.drafts, own);
}

void ConversationController::refresh(const QString &tid) {
    if (tid.isEmpty() || tid != m_thread)
        return;
    m_loaded.clear();
    m_pending.clear();
    m_noGet.clear();
    ++m_bodyGen;
    if (m_model)
        emit changed(Updated);
}

QStringList ConversationController::takeMarkRead() {
    if (!m_model || m_listing || m_markTaken)
        return {};
    m_markTaken = true;
    return m_model->markRead;
}

void ConversationController::needsBody(const QString &id, bool details) {
    const std::optional<MessageSummary> s = member(id);
    if (!s || listjira::isEvent(s->issue ? &*s->issue : nullptr))
        return;
    const bool full = (details || s->hasAttachments || wantsOffer(*s) || s->invitation || s->signature)
                      && !m_noGet.contains(id);
    const LoadedPtr held = m_loaded.value(id);
    const bool reveal = reading::quotedVariantOf(held.get(), m_quoted.isRevealed(id));
    if (held && held->quotedShown == reveal && held->bodySettled() && (!full || held->msg))
        return;
    // Asked already (the pane asks on every scroll): the answer comes.
    const auto asked = m_pending.constFind(id);
    if (asked != m_pending.constEnd() && (*asked || !full))
        return;
    m_pending.insert(id, full);
    const quint64 g = m_gen;
    const quint64 bg = m_bodyGen;
    // The waiter is kept in the shared cache's entry, which outlives the
    // controller (the reading pane may settle it later).
    QPointer<ConversationController> self(this);
    m_host->fetch(*s, full, reveal, [self, g, bg, id, full](const LoadedPtr &lm) {
        if (!self)
            return;
        self->fetched(g, bg, id, full, lm);
    });
}

void ConversationController::fetched(quint64 g, quint64 bg, const QString &id, bool full, const LoadedPtr &lm) {
    {
        if (m_gen != g || m_bodyGen != bg || !lm)
            return;
        if (!member(id))
            return;
        if (!lm->getting && !lm->fetching) {
            m_pending.remove(id);
            if (full && !lm->msg)
                m_noGet.insert(id); // the summary serves
        }
        m_loaded.insert(id, lm);
        emit loadedChanged(id);
    }
}

bool ConversationController::quotedRevealed(const QString &id) const {
    return m_quoted.isRevealed(id);
}

void ConversationController::setFoldOpen(const QString &id, bool on) {
    if (member(id))
        m_quoted.set(id, on);
}

void ConversationController::setQuoted(const QString &id, bool on, bool details) {
    if (!member(id))
        return;
    m_quoted.set(id, on);
    // A request for the other variant is in flight: this one is asked for
    // beside it.
    m_pending.remove(id);
    needsBody(id, details);
}

void ConversationController::adopt(const QString &id, const LoadedPtr &lm) {
    if (member(id) && lm) {
        m_loaded.insert(id, lm);
        if (!lm->folded()) // a folded body's reveal is the card's own fold
            followQuoted(id, lm->quotedShown);
    }
}

void ConversationController::followQuoted(const QString &id, bool on) {
    if (member(id))
        m_quoted.set(id, on);
}

void ConversationController::trim(const QSet<QString> &near, qint64 budget) {
    qint64 total = 0;
    for (const LoadedPtr &lm : std::as_const(m_loaded))
        total += lm->size();
    if (total <= budget)
        return;
    struct Entry {
        QString id;
        qint64 size;
    };
    QList<Entry> far;
    for (auto it = m_loaded.cbegin(); it != m_loaded.cend(); ++it) {
        if (!near.contains(it.key()))
            far.append(Entry{it.key(), it.value()->size()});
    }
    // The largest first, then by id, so that the order is the same every
    // time.
    std::sort(far.begin(), far.end(), [](const Entry &a, const Entry &b) {
        if (a.size != b.size)
            return a.size > b.size;
        return a.id < b.id;
    });
    for (const Entry &e : std::as_const(far)) {
        if (total <= budget)
            break;
        total -= e.size;
        m_loaded.remove(e.id);
    }
}

std::optional<MessageSummary> ConversationController::member(const QString &id) const {
    if (!m_model)
        return std::nullopt;
    const int i = m_model->index(id);
    if (i < 0)
        return std::nullopt;
    return m_model->items.at(i).message;
}

capabilities::Actions ConversationController::actions(const MessageSummary &s) const {
    const std::optional<Account> a = m_host->account(s.accountId);
    if (!a)
        return {};
    return conversation::cardActions(*a, s, m_host->composeAccount());
}

std::optional<ConversationController::QuickReplyInput> ConversationController::quickReplyInput() const {
    if (!m_model)
        return std::nullopt;
    QuickReplyInput in;
    in.model = *m_model;
    conversation::Item target;
    if (!conversation::quickReplyTarget(in.model, &target))
        return in;
    in.account = m_host->account(target.message.accountId).value_or(Account());
    in.actions = actions(target.message);
    return in;
}

// --- the fan-out --------------------------------------------------------------

ConversationFanout::ConversationFanout(ConversationController *ctrl, ConversationLayout *timeline,
                                       ConversationLayout *chat)
    : m_ctrl(ctrl), m_timeline(timeline), m_chat(chat) {}

void ConversationFanout::attach() {
    QObject::connect(m_ctrl, &ConversationController::changed, m_ctrl,
                     [this](ConversationController::Change ch) { changed(ch); });
    QObject::connect(m_ctrl, &ConversationController::loadedChanged, m_ctrl,
                     [this](const QString &id) { loaded(id); });
}

ConversationLayout *ConversationFanout::shown() const {
    return m_chatShown ? m_chat : m_timeline;
}

void ConversationFanout::changed(ConversationController::Change change) {
    if (onChange)
        onChange(change);
    m_timeline->changed(change);
    m_chat->changed(change);
    if (change == ConversationController::Opened) {
        const QStringList ids = m_ctrl->takeMarkRead();
        if (!ids.isEmpty() && markRead)
            markRead(ids);
    }
}

void ConversationFanout::loaded(const QString &id) {
    shown()->loaded(id, m_ctrl->loaded(id));
}

bool ConversationFanout::showLayout(bool chat) {
    if (m_started && chat == m_chatShown)
        return false;
    m_started = true;
    m_chatShown = chat;
    if (chat) {
        m_timeline->setShown(false);
        m_chat->setShown(true);
    } else {
        m_chat->setShown(false);
        m_timeline->setShown(true);
    }
    return true;
}

void ConversationFanout::near(ConversationLayout *from, const QSet<QString> &near) {
    if (!m_started || from != shown())
        return;
    m_ctrl->trim(near, heldBytes > 0 ? heldBytes : HeldBytes);
}

bool ConversationFanout::pageBy(bool up) {
    return shown()->pageBy(up);
}

// --- the chat's controller rules ----------------------------------------------

ChatLiveSet chatLive(ConversationController *ctrl, const QStringList &ids, const QList<Span> &frames,
                     const QList<bool> &html, const Span &visible) {
    const Live live = chatLiveRows(frames, html, visible, MaxLiveWebViews);
    ChatLiveSet out;
    for (int i = 0; i < ids.size(); ++i) {
        if (!live.near.contains(i))
            continue;
        const QString &id = ids.at(i);
        out.near.insert(id);
        if (live.web.contains(i))
            out.web.insert(id);
        const std::optional<MessageSummary> s = ctrl->member(id);
        ctrl->needsBody(id, s && s->hasAttachments);
    }
    return out;
}

QSet<QString> chatNear(ConversationController *ctrl, const QStringList &ids, const QList<Span> &frames,
                       const Span &visible) {
    return chatLive(ctrl, ids, frames, {}, visible).near;
}

Activation chatActivation(const ConversationController &ctrl, const conversation::ChatRow &row) {
    Activation a;
    switch (row.kind) {
    case conversation::ChatRowKind::Bubble:
        if (const std::optional<MessageSummary> s = ctrl.member(row.item.message.id)) {
            a.kind = Activation::OpenMessage;
            a.message = *s;
        }
        break;
    case conversation::ChatRowKind::Draft:
        if (!row.draft.draft.id.isEmpty()) {
            a.kind = Activation::EditDraft;
            a.draft = row.draft.draft;
        }
        break;
    default:
        break;
    }
    return a;
}

Activation cardActivation(const ConversationController &ctrl, const QString &id) {
    Activation a;
    const conversation::Model *m = ctrl.model();
    const int i = m ? m->index(id) : -1;
    // Only a message card has a header; an event is a compact row.
    if (i >= 0 && m->items.at(i).kind == conversation::ItemKind::Message) {
        a.kind = Activation::OpenMessage;
        a.message = m->items.at(i).message;
    }
    return a;
}

void activate(ConversationController &ctrl, const Activation &a) {
    switch (a.kind) {
    case Activation::OpenMessage:
        ctrl.host()->openMessage(a.message);
        break;
    case Activation::EditDraft:
        ctrl.host()->editDraft(a.draft);
        break;
    case Activation::None:
        break;
    }
}

void chatActivate(ConversationController &ctrl, const conversation::ChatRow &row) {
    activate(ctrl, chatActivation(ctrl, row));
}

} // namespace convview
} // namespace malachi
