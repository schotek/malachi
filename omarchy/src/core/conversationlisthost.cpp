// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/conversationlisthost.h"

#include "core/apimethods.h"
#include "core/apireading.h"
#include "core/readerrules.h"

#include <QTimer>

namespace malachi {
namespace convview {

using reading::LoadedPtr;

namespace {

template <typename T> bool decode(const CallResult &r, T *out, CallError *error) {
    if (!r.ok) {
        *error = r.error;
        return false;
    }
    if (!T::fromJson(r.result, out)) {
        error->kind = CallError::Kind::Protocol;
        error->method = r.error.method;
        return false;
    }
    return true;
}

} // namespace

ListConversationHost::ListConversationHost(ListController *list, RpcClient *client, reading::MessageCache *cache,
                                           QObject *parent)
    : QObject(parent), m_list(list), m_client(client), m_cache(cache) {}

void ListConversationHost::attach(ConversationController *ctrl) {
    m_ctrl = ctrl;
    if (!m_list)
        return;
    const auto changed = [this] {
        if (m_ctrl)
            m_ctrl->membersChanged();
    };
    connect(m_list, &ListController::itemsChanged, this, changed);
    connect(m_list, &ListController::stateChanged, this, changed);
    // Emitted before the list forgets the members of the conversation
    // shown (refreshShown) and asks thread.get again.
    connect(m_list, &ListController::messagesChanged, this, [this](const QString &accountId) {
        ++m_epoch;
        if (m_ctrl && m_ctrl->account() == accountId)
            m_ctrl->refresh(m_ctrl->thread());
    });
}

bool ListConversationHost::showSelection() {
    if (!m_ctrl)
        return false;
    const std::optional<ListRow> row = m_list ? m_list->selectedRow() : std::nullopt;
    if (!row) {
        m_ctrl->clear();
        return false;
    }
    return m_ctrl->show(*row);
}

const ThreadMembers *ListConversationHost::members(const QString &tid, quint64 *token) const {
    if (!m_list)
        return nullptr;
    const ListState &st = m_list->state();
    if (token)
        *token = (st.listGen << 20) ^ m_epoch;
    return st.membersOf(tid);
}

std::optional<ThreadSummary> ListConversationHost::summary(const QString &tid) const {
    if (!m_list)
        return std::nullopt;
    const ListState &st = m_list->state();
    const int i = st.tindex.value(tid, -1);
    if (i < 0 || i >= st.threads.size())
        return std::nullopt;
    return st.threads.at(i);
}

void ListConversationHost::ensureMembers(const QString &tid, std::function<void()> then) {
    if (m_list)
        m_list->ensureMembers(tid, std::move(then));
}

std::optional<Account> ListConversationHost::account(const QString &id) const {
    if (!m_list)
        return std::nullopt;
    return m_list->state().account(id);
}

bool ListConversationHost::composeAccount() const {
    return m_list && !capabilities::forwardAccounts(m_list->state().accounts).isEmpty();
}

void ListConversationHost::fetch(const MessageSummary &s, bool full, bool quoted,
                                 std::function<void(const LoadedPtr &)> then) {
    const QString id = s.id;
    LoadedPtr lm = m_cache->find(id);
    if (!lm) {
        lm = m_cache->loadedFor(id);
    }
    if (lm->account.isEmpty())
        lm->account = s.accountId;
    // switchQuoted: a variant held shows at once wherever the message is
    // (the controller follows it through adopt).
    if (lm->showQuoted(quoted)) {
        m_cache->prune(); // the entry grew by the variant it keeps aside
        if (lm->body) {
            if (m_ctrl)
                m_ctrl->adopt(id, lm);
            emit variantSwitched(id);
        }
    }
    if (lm->body && (!full || lm->msg)) {
        then(lm);
        return;
    }
    lm->waiters.append(std::move(then));
    if (full && !lm->msg && !lm->getting) {
        lm->getting = true;
        const QString name = QString::fromLatin1(method::MessageGet);
        const auto answer = [this, id, lm](const CallResult &r) {
            lm->getting = false;
            MessageResult res;
            CallError error;
            if (decode(r, &res, &error)) {
                lm->msg = std::make_shared<const Message>(res.message);
                lm->getErr.reset();
            } else {
                lm->getErr = error; // the summary's headers stay
            }
            settle(id, lm);
        };
        if (m_client) {
            m_client->call(this, name, messageParams(s.accountId, id), answer, reading::RpcTimeoutMs);
        } else {
            QTimer::singleShot(0, this, [answer, name] {
                CallResult r;
                r.error.kind = CallError::Kind::NotConnected;
                r.error.method = name;
                answer(r);
            });
        }
    }
    if (!lm->body && !lm->fetching)
        startBody(s, lm);
}

void ListConversationHost::startBody(const MessageSummary &s, const LoadedPtr &lm) {
    const QString id = s.id;
    const bool quoted = lm->quotedShown;
    const QJsonObject params = reading::bodyParams(s.accountId, id, quoted, lm->switchPolicy);
    lm->fetching = true;
    lm->err.reset(); // a retry after a failure
    const QString name = QString::fromLatin1(method::MessageBody);
    const auto answer = [this, id, lm, quoted](const CallResult &r) {
        const bool current = lm->bodyAnswered(quoted);
        MessageBody res;
        CallError error;
        if (decode(r, &res, &error))
            lm->store(std::make_shared<const MessageBody>(res), quoted, false);
        else if (current)
            lm->err = error;
        settle(id, lm);
    };
    if (m_client) {
        // The stored policy may let the daemon fetch remote images first.
        m_client->call(this, name, params, answer, reading::RemoteTimeoutMs);
    } else {
        QTimer::singleShot(0, this, [answer, name] {
            CallResult r;
            r.error.kind = CallError::Kind::NotConnected;
            r.error.method = name;
            answer(r);
        });
    }
}

void ListConversationHost::settle(const QString &id, const LoadedPtr &lm) {
    if (!m_cache->contains(id))
        m_cache->store(id, lm); // evicted meanwhile
    const auto waiters = lm->waiters;
    if (!lm->getting && !lm->fetching)
        lm->waiters.clear();
    for (const auto &done : waiters)
        done(lm);
}

void ListConversationHost::openMessage(const MessageSummary &s) {
    if (onOpenMessage)
        onOpenMessage(s);
}

void ListConversationHost::editDraft(const Draft &d) {
    if (onEditDraft)
        onEditDraft(d);
}

} // namespace convview
} // namespace malachi
