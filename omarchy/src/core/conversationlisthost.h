// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The production host of the conversation controller: what
// convWindowHost (ui/internal/window/conversation_view.go) and the
// window's fetchMessage (message_view.go) give the GTK controller, over
// this client's ListController (the grouped list's members, thread.get
// once for the row, the toolbar and the conversation), the accounts it
// holds, and the reading pane's message cache (ReaderController::cache),
// with message.get and message.body over RpcClient.
//
// A message the conversation fetches lands in the same cache the reading
// pane and the message window use, so a body fetched once is shown
// everywhere without asking the daemon again.
#pragma once

#include "core/conversationcontroller.h"
#include "core/listcontroller.h"
#include "core/loadedmessage.h"
#include "core/rpcclient.h"

#include <QHash>
#include <QObject>
#include <QPointer>

#include <functional>

namespace malachi {
namespace convview {

class ListConversationHost : public QObject, public ConversationHost {
    Q_OBJECT

public:
    // A host over list, client and cache, none of them owned; they must
    // outlive the host (the client may be null: every fetch then fails as
    // not connected).
    ListConversationHost(ListController *list, RpcClient *client, reading::MessageCache *cache,
                         QObject *parent = nullptr);

    // Connects controller ctrl to the list: every change of the list
    // (itemsChanged, stateChanged) is ctrl's membersChanged, and the
    // daemon rebuilding the messages of ctrl's account
    // (ListController::messagesChanged) is its refresh. The selection is
    // the caller's: showSelection.
    void attach(ConversationController *ctrl);
    // Has the controller show the list's selection: one row selected, a
    // conversation row (rowShowsConversation), is shown; anything else
    // clears it. True when the conversation shows.
    bool showSelection();

    // What a double click opens is the window's: these run for
    // openMessage and editDraft (nothing happens without them).
    std::function<void(const MessageSummary &)> onOpenMessage;
    std::function<void(const Draft &)> onEditDraft;

    // ConversationHost
    const ThreadMembers *members(const QString &tid, quint64 *token) const override;
    std::optional<ThreadSummary> summary(const QString &tid) const override;
    void ensureMembers(const QString &tid, std::function<void()> then) override;
    std::optional<Account> account(const QString &id) const override;
    bool composeAccount() const override;
    void fetch(const MessageSummary &s, bool full, bool quoted,
               std::function<void(const reading::LoadedPtr &)> then) override;
    void openMessage(const MessageSummary &s) override;
    void editDraft(const Draft &d) override;

signals:
    // A variant of message id held in the cache shows now (the card's Show
    // Quoted Text switched the shared entry): another view of the message
    // (the reading pane, its window) shows the same entry and may render
    // it again.
    void variantSwitched(const QString &id);

private:
    void startBody(const MessageSummary &s, const reading::LoadedPtr &lm);
    void settle(const QString &id, const reading::LoadedPtr &lm);

    QPointer<ListController> m_list;
    QPointer<RpcClient> m_client;
    reading::MessageCache *m_cache;
    QPointer<ConversationController> m_ctrl;
    // Bumped whenever the list forgets the members of the conversations of
    // an account (notify.messagesChanged): a members object the controller
    // asked for is then another one, as a new pointer is in Go.
    quint64 m_epoch = 0;
};

} // namespace convview
} // namespace malachi
