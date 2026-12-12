// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/quickreply/controller.go. Swift:
// macos/Sources/MalachiCore/Controllers/QuickReplyController.swift.
//
// The quick-reply bar of Mail's reading pane without its view: what the
// bar shows (its target, modes and text, per conversation) and what its
// buttons do: Send through the daemon's usual way, Open in a Window and
// Forward… through the compose window. The bar stands under the pane's
// page of a single message and under a conversation shown as chat; which
// of them shows is the host's to say (setShown), and a single message
// comes as a model of one member (conversation::singleModel), so the
// rules are the same for both. A thread id is unique only within its
// account, so the state is kept per account and thread, never per thread
// alone.
//
// The rules of the bar's content are core/conversationreply.h's; this
// file has no text: the host says what happened (sent, failed) and the
// view says it in words.
//
// Unlike the Go controller, whose calls block on a goroutine and come
// back through Host.Post, the calls here are this client's: Host::call
// never blocks and answers from the event loop. Everything runs on the
// owner's thread.
#pragma once

#include "core/apicompose.h"
#include "core/conversationreply.h"
#include "core/rpcclient.h"

#include <QHash>
#include <QJsonObject>
#include <QPair>

#include <functional>
#include <memory>

namespace malachi {
namespace quickreply {

// Bounds each call of send (draft.create, draft.save, message.send,
// draft.delete): draft.create re-reads the original and copies its
// pictures, which can take longer than an ordinary call. The same bound
// as the compose window's draft.create.
inline constexpr int CallTimeoutMs = 30000;

// What the controller needs of the window.
class Host {
public:
    virtual ~Host() = default;
    // One JSON-RPC call to the daemon, bounded by CallTimeoutMs; `done` is
    // called exactly once, from the event loop, never from inside call().
    virtual void call(const QString &method, const QJsonObject &params,
                      std::function<void(const CallResult &)> done) = 0;
    // The line above the quote of a reply in mode to message id, as the
    // compose window computes it; empty for none.
    virtual QString attribution(conversation::QuickReplyMode mode, const QString &id) = 0;
    // Runs before draft.create of a reply (never of a comment): the window
    // downloads message id first when its compose window would, ignores
    // the outcome as the window does, and calls done. Without a reason to
    // download it calls done at once.
    virtual void beforeCreate(const QString &id, std::function<void()> done) = 0;
    // Opens the compose window with a reply, reply all or forward (mode)
    // of message id (a comment when the account comments) with ownHtml
    // (safe HTML: conversation::quickReplyHtml) in its editor as the
    // user's own text, marked as an edit. opened is called once a window
    // really opened, and never when none does.
    virtual void openCompose(conversation::QuickReplyMode mode, const QString &id, const QString &ownHtml,
                             std::function<void()> opened) = 0;
    // A quick reply went to the outbox (comment: a comment on an issue).
    virtual void sent(bool comment) = 0;
    // send did not go through (the error of draft.create, draft.save or
    // message.send). The text stays in the bar.
    virtual void failed(const CallError &error) = 0;
};

// What the bar shows, for the conversation shown (account, thread).
struct State {
    // The conversation shown; both empty for none.
    QString account;
    QString thread;
    // The host shows the bar's place, the conversation has a target and
    // its account answers it. The bar is hidden otherwise.
    bool visible = false;
    // The message a quick reply answers; a default Item without one.
    conversation::Item target;
    // The mode menu's entries; Forward among them opens the window.
    QList<conversation::QuickReplyMode> modes;
    // The chosen mode: Reply or ReplyAll, never Forward; on an issue
    // always Reply.
    conversation::QuickReplyMode mode = conversation::QuickReplyMode::Reply;
    // What was typed in this conversation's bar.
    QString text;
    // text has nothing to send; Send is disabled.
    bool blank = true;
    // A send of this conversation is on its way; the bar is disabled
    // until it ends.
    bool sending = false;
    // The reply is a comment on an issue.
    bool comment = false;
};

// The draft a quick reply saves with text typed in mode on d,
// draft.create's result: the shape of the compose window's own save: the
// template's identity, recipients and subject, the body
// conversation::quickReplyBody, the text as typed, the template's
// attachments by id (else the quote's pictures would be lost), and a
// comment always public (the bar has no visibility; the window has).
Draft saveDraft(ComposeMode mode, const QString &text, const Draft &d);

// The quick-reply bar of one main window.
class Controller {
public:
    explicit Controller(Host *host);
    ~Controller();
    Controller(const Controller &) = delete;
    Controller &operator=(const Controller &) = delete;

    // Called after every change of state() (the view reads it again).
    std::function<void()> onChange;

    // Which conversation the pane shows now: thread of account (for a
    // single message its thread and account; both empty for none, and an
    // empty thread is none whatever the account). Its target is unknown
    // until the next update; the text and mode of every conversation stay.
    void show(const QString &account, const QString &thread);
    // Takes the shown conversation's model, the actions of its target's
    // card and its account. A model of another conversation shows that
    // one, of account, first; a conversation shown without its account
    // takes account's. A model without a target hides the bar until the
    // next one and keeps the text.
    void update(const conversation::Model &m, const capabilities::Actions &actions, const Account &account);
    // Whether the pane shows a place of the bar. Hiding keeps the text and
    // mode of every conversation, and a send on its way ends as usual.
    void setShown(bool shown);
    // What the field holds now, for the conversation shown.
    void setText(const QString &text);
    // Chooses Reply or ReplyAll among the modes offered; anything else
    // (Forward, a mode not offered) is ignored.
    void setMode(conversation::QuickReplyMode mode);
    State state() const;

    // Sends the text of the conversation shown as a reply (or comment) to
    // its target: draft.create (after Host::beforeCreate, never for a
    // comment) with the attribution the window would use, one draft.save,
    // and message.send. Success clears the text and says Host::sent; a
    // failure says Host::failed and keeps the text, and a failed
    // message.send first deletes the saved draft. The outcome goes to the
    // conversation send started in. Nothing happens when the bar is
    // hidden, the text is blank or a send of this conversation is on its
    // way.
    void send();
    // Moves the text of the conversation shown into the compose window: a
    // reply in the chosen mode to the target. The bar's text is cleared
    // once the window opened, and only if it is unchanged by then.
    void openWindow();
    // The mode menu's Forward…: the compose window with a forward of the
    // target and the text above it. Nothing happens when the account does
    // not forward.
    void forward();

    // How many conversations have a state kept, and whether this one has.
    int keptCount() const { return int(m_threads.size()); }
    // How many sends are on their way, of any conversation (the reference
    // has no such count: this client's window waits for them when it closes).
    int sendingCount() const {
        int n = 0;
        for (const Thread &t : m_threads)
            n += t.sending ? 1 : 0;
        return n;
    }
    bool keeps(const QString &account, const QString &thread) const;

private:
    using Key = QPair<QString, QString>; // account, thread
    struct Thread {
        QString text;
        conversation::QuickReplyMode mode = conversation::QuickReplyMode::Reply;
        bool sending = false;
        bool zero() const { return text.isEmpty() && mode == conversation::QuickReplyMode::Reply && !sending; }
    };

    bool visible() const;
    conversation::QuickReplyMode mode() const;
    void deliver(const DraftCreateParams &params, const QString &text, std::function<void(const CallError &)> done);
    void finish(const Key &k, const QString &text, bool comment, const CallError &error);
    void open(conversation::QuickReplyMode mode);
    void prune(const Key &k);
    void changed();

    Host *m_host;
    Key m_shown;
    bool m_paneShown = false;
    conversation::Item m_target;
    bool m_hasTarget = false;
    QList<conversation::QuickReplyMode> m_modes;
    bool m_reply = false;
    bool m_comment = false;
    Account m_account;
    QHash<Key, Thread> m_threads;
    // Answers that arrive after the controller is gone do nothing.
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};

} // namespace quickreply
} // namespace malachi
