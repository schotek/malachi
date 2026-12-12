// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The quick-reply bar of the reading pane for QML: a port of the glue of
// ui/internal/window/quick_reply.go (quickReplyHost, updateQuickReply for
// the page of a single message, singleQuickReplyInput) and of what
// quick_reply_bar.go renders from the controller's state (which controls
// are on, the labels of the modes). Its rules and state are
// quickreply::Controller's; this object is its Host over the daemon's
// client and the actions controller, and its face for the view.
//
// The bar stands under a single message (showMessage): not in the Outbox or
// Drafts, not under an event of an issue, only when the account can reply
// and the message has a thread id. The page of several rows and the empty
// page have none (showNothing). A conversation page (a later stage) feeds
// the controller itself (controller()).
//
// A send goes the daemon's ordinary way without a window: draft.create,
// draft.save, message.send, and draft.delete after a send that failed (the
// text stays). Open in a Window and Forward… go through the actions
// controller (ActionsController::composeRequested carries the text as
// ComposeParams::ownHtml); the bar lets its text go once a window holds it.
#pragma once

#include "core/actionscontroller.h"
#include "core/quickreply.h"

#include <QObject>
#include <QVariantList>

namespace malachi {

namespace quickreplybar {

// What the bar needs of single message s on the pane's page of one message
// (singleQuickReplyInput).
struct SingleInput {
    conversation::Model model;
    capabilities::Actions actions;
    Account account;
    // Whether the bar has a place under the message at all: false in the
    // Outbox, in Drafts, and for no message.
    bool shown = false;
};
SingleInput singleInput(const ListState &state, const MessageSummary &s);

// quickReplyKind: the compose window's kind for a mode.
ComposeKind kindOf(conversation::QuickReplyMode mode);

// quickReplyModeLabel, and "Comment" for an account that comments.
QString modeLabel(conversation::QuickReplyMode mode, bool comment, const Catalog &tr);

} // namespace quickreplybar

class QuickReplyBar : public QObject, private quickreply::Host {
    Q_OBJECT

    Q_PROPERTY(bool visible READ visible NOTIFY changed)
    Q_PROPERTY(QString placeholder READ placeholder NOTIFY changed)
    // The label of the mode button ("Reply", "Reply All", "Comment") and
    // its tooltip, which names who the reply goes to.
    Q_PROPERTY(QString modeLabel READ modeLabel NOTIFY changed)
    Q_PROPERTY(QString modeTooltip READ modeTooltip NOTIFY changed)
    // The modes of the button's menu, each {label, checked}; setMode takes
    // the index. Forward is not among them: the menu has it as an action
    // of its own (canForward, forwardLabel, forward()).
    Q_PROPERTY(QVariantList modes READ modes NOTIFY changed)
    Q_PROPERTY(int mode READ mode NOTIFY changed)
    // The mode answers everyone (Reply All), not the sender alone: the
    // glyph of the mode as an icon (Omarchy-only).
    Q_PROPERTY(bool replyAll READ replyAll NOTIFY changed)
    Q_PROPERTY(bool comment READ comment NOTIFY changed)
    Q_PROPERTY(QString text READ text WRITE setText NOTIFY changed)
    Q_PROPERTY(bool sending READ sending NOTIFY changed)
    Q_PROPERTY(bool canSend READ canSend NOTIFY changed)
    // Open in a Window, Forward… and the mode menu are off while sending.
    Q_PROPERTY(bool canOpen READ canOpen NOTIFY changed)
    Q_PROPERTY(bool canForward READ canForward NOTIFY changed)
    Q_PROPERTY(QString sendLabel READ sendLabel CONSTANT)
    Q_PROPERTY(QString openWindowLabel READ openWindowLabel CONSTANT)
    Q_PROPERTY(QString forwardLabel READ forwardLabel CONSTANT)

public:
    QuickReplyBar(ListController *list, ActionsController *actions, QObject *parent = nullptr);

    // The reading pane shows single message s, or nothing the bar stands
    // under (no message, several rows).
    void showMessage(const MessageSummary &s);
    void showNothing();
    // The reading pane shows conversation thread of account (the daemon's
    // thread id): the bar's target is the controller's (input, none while
    // the members are on their way: the bar hides until they are, so the
    // same thread shown a moment ago as one message does not lend it its
    // target), and it has a place only under the chat (shown)
    // (quick_reply.go updateQuickReply).
    void showConversation(const QString &account, const QString &thread, const conversation::Model &model,
                          const capabilities::Actions &actions, const Account &own, bool shown);
    // The accounts or folders changed: what is shown is read again.
    void refresh();

    quickreply::Controller &controller() { return m_ctrl; }
    quickreply::State state() const { return m_ctrl.state(); }

    bool visible() const { return m_state.visible; }
    QString placeholder() const;
    QString modeLabel() const;
    QString modeTooltip() const;
    QVariantList modes() const;
    int mode() const;
    bool replyAll() const { return m_state.mode == conversation::QuickReplyMode::ReplyAll; }
    bool comment() const { return m_state.comment; }
    QString text() const { return m_state.text; }
    void setText(const QString &text);
    bool sending() const { return m_state.sending; }
    // Sends on their way in any conversation, not only the one shown.
    int sendsInFlight() const { return m_ctrl.sendingCount(); }
    // On an issue the bar writes a public comment (quick_reply.go): the
    // daemon's draft.create of a reply on an account that comments.
    bool canSend() const { return m_state.visible && !m_state.blank && !m_state.sending; }
    bool canOpen() const { return m_state.visible && !m_state.sending; }
    bool canForward() const;
    QString sendLabel() const;
    QString openWindowLabel() const;
    QString forwardLabel() const;

    // Ctrl+Enter and the Send button: nothing for a blank text, a hidden
    // bar or a send on its way.
    Q_INVOKABLE void send();
    // The index of `modes`.
    Q_INVOKABLE void setMode(int index);
    Q_INVOKABLE void openInWindow();
    Q_INVOKABLE void forward();
    // Whether the bar, pane pixels wide (unscaled: it spans the reading
    // pane), shows its mode as the key alone, without the label
    // (quick_reply_bar.go followWidth, quickReplyIconOnly).
    Q_INVOKABLE bool iconOnly(double pane) const;

signals:
    void changed();
    // A short sentence to show for a few seconds: the reply was queued, or
    // why it was not.
    void toast(const QString &text);

private:
    // quickreply::Host
    void call(const QString &method, const QJsonObject &params, std::function<void(const CallResult &)> done) override;
    QString attribution(conversation::QuickReplyMode mode, const QString &id) override;
    void beforeCreate(const QString &id, std::function<void()> done) override;
    void openCompose(conversation::QuickReplyMode mode, const QString &id, const QString &ownHtml,
                     std::function<void()> opened) override;
    void sent(bool comment) override;
    void failed(const CallError &error) override;

    void feed();
    void render();
    QList<conversation::QuickReplyMode> menuModes() const;
    const Catalog &tr() const { return m_list->catalog(); }

    ListController *m_list;
    ActionsController *m_actions;
    quickreply::Controller m_ctrl;
    quickreply::State m_state;
    bool m_hasMessage = false;
    MessageSummary m_message;
    // A conversation on show (showConversation), what feed gives the
    // controller for it.
    bool m_hasConversation = false;
    QString m_convAccount, m_convThread;
    conversation::Model m_convModel;
    capabilities::Actions m_convActions;
    Account m_convOwn;
    bool m_convShown = false;
    bool m_holding = false;
    bool m_heldChange = false;
};

} // namespace malachi
