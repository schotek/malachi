// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/quickreplybar.h"

#include "core/capabilities.h"
#include "core/composeopen.h"
#include "core/conversationchatlayout.h"
#include "core/conversationreply.h"
#include "core/jiratexts.h"

#include <QLoggingCategory>
#include <QTimer>
#include <QVariantMap>

namespace malachi {

namespace {

Q_LOGGING_CATEGORY(lcQuickReply, "malachi.quickreply")

QString T(const char *msgid) {
    return QString::fromUtf8(msgid);
}

} // namespace

namespace quickreplybar {

SingleInput singleInput(const ListState &state, const MessageSummary &s) {
    SingleInput in;
    const std::optional<Account> acc = state.account(s.accountId);
    const bool sent = state.folderRole(FolderKey{s.accountId, s.folderId}) == FolderRole::Sent;
    in.model = conversation::singleModel(s, conversation::isMine(s, acc.value_or(Account())) || sent);
    if (acc) {
        in.account = *acc;
        in.actions = conversation::cardActions(*acc, s, !capabilities::forwardAccounts(state.accounts).isEmpty());
    }
    in.shown = !s.id.isEmpty() && !state.inOutbox(s) && !state.inDrafts(s);
    return in;
}

ComposeKind kindOf(conversation::QuickReplyMode mode) {
    switch (mode) {
    case conversation::QuickReplyMode::ReplyAll:
        return ComposeKind::ReplyAll;
    case conversation::QuickReplyMode::Forward:
        return ComposeKind::Forward;
    case conversation::QuickReplyMode::Reply:
        break;
    }
    return ComposeKind::Reply;
}

QString modeLabel(conversation::QuickReplyMode mode, bool comment, const Catalog &tr) {
    if (comment)
        return jira::replyLabel(true, tr);
    if (mode == conversation::QuickReplyMode::ReplyAll)
        return tr.t(T("Reply All"));
    return tr.t(T("Reply"));
}

} // namespace quickreplybar

QuickReplyBar::QuickReplyBar(ListController *list, ActionsController *actions, QObject *parent)
    : QObject(parent), m_list(list), m_actions(actions), m_ctrl(this) {
    m_ctrl.onChange = [this] { render(); };
    m_state = m_ctrl.state();
}

void QuickReplyBar::showConversation(const QString &account, const QString &thread, const conversation::Model &model,
                                     const capabilities::Actions &actions, const Account &own, bool shown) {
    m_hasMessage = false;
    m_message = MessageSummary();
    m_hasConversation = true;
    m_convAccount = account;
    m_convThread = thread;
    m_convModel = model;
    m_convActions = actions;
    m_convOwn = own;
    m_convShown = shown;
    feed();
}

void QuickReplyBar::showMessage(const MessageSummary &s) {
    m_hasConversation = false;
    m_hasMessage = true;
    m_message = s;
    feed();
}

void QuickReplyBar::showNothing() {
    m_hasConversation = false;
    m_hasMessage = false;
    m_message = MessageSummary();
    feed();
}

void QuickReplyBar::refresh() {
    feed();
}

// updateQuickReply: the view hears of the change once, after all of it, so
// that a step in between never hides a bar that stays.
void QuickReplyBar::feed() {
    m_holding = true;
    m_heldChange = false;
    if (m_hasMessage) {
        const quickreplybar::SingleInput in = quickreplybar::singleInput(m_list->state(), m_message);
        m_ctrl.show(m_message.accountId, m_message.threadId);
        m_ctrl.update(in.model, in.actions, in.account);
        m_ctrl.setShown(in.shown);
    } else if (m_hasConversation) {
        m_ctrl.show(m_convAccount, m_convThread);
        m_ctrl.update(m_convModel, m_convActions, m_convOwn);
        m_ctrl.setShown(m_convShown);
    } else {
        m_ctrl.show(QString(), QString());
        m_ctrl.setShown(false);
    }
    m_holding = false;
    if (m_heldChange)
        render();
}

void QuickReplyBar::render() {
    if (m_holding) {
        m_heldChange = true;
        return;
    }
    m_state = m_ctrl.state();
    emit changed();
}

QString QuickReplyBar::placeholder() const {
    return conversation::quickReplyPlaceholder(m_state.comment, tr());
}

QString QuickReplyBar::modeLabel() const {
    return quickreplybar::modeLabel(m_state.mode, m_state.comment, tr());
}

QString QuickReplyBar::modeTooltip() const {
    QString sender;
    if (m_state.target.kind == conversation::ItemKind::Message)
        sender = m_state.target.sender;
    return conversation::quickReplyTargetTooltip(m_state.mode, sender, tr());
}

QList<conversation::QuickReplyMode> QuickReplyBar::menuModes() const {
    QList<conversation::QuickReplyMode> out;
    for (const conversation::QuickReplyMode m : m_state.modes) {
        if (m != conversation::QuickReplyMode::Forward)
            out.append(m);
    }
    return out;
}

QVariantList QuickReplyBar::modes() const {
    QVariantList out;
    for (const conversation::QuickReplyMode m : menuModes()) {
        out.append(QVariantMap{{QStringLiteral("label"), quickreplybar::modeLabel(m, m_state.comment, tr())},
                               {QStringLiteral("checked"), m == m_state.mode}});
    }
    return out;
}

int QuickReplyBar::mode() const {
    return int(menuModes().indexOf(m_state.mode));
}

bool QuickReplyBar::canForward() const {
    return canOpen() && m_state.modes.contains(conversation::QuickReplyMode::Forward);
}

QString QuickReplyBar::sendLabel() const {
    return tr().t(T("_Send")).remove(QLatin1Char('_'));
}

QString QuickReplyBar::openWindowLabel() const {
    return conversation::quickReplyOpenWindowLabel(tr());
}

QString QuickReplyBar::forwardLabel() const {
    return conversation::quickReplyForwardLabel(tr());
}

void QuickReplyBar::setText(const QString &text) {
    // The field keeps the keyboard while sending, but what it holds is on
    // its way: an edit is refused, and the view is told to show the text
    // again.
    if (m_state.sending && text != m_state.text) {
        emit changed();
        return;
    }
    m_ctrl.setText(text);
}

void QuickReplyBar::send() {
    if (canSend())
        m_ctrl.send();
}

void QuickReplyBar::setMode(int index) {
    const QList<conversation::QuickReplyMode> list = menuModes();
    if (index >= 0 && index < list.size() && !m_state.sending)
        m_ctrl.setMode(list.at(index));
}

void QuickReplyBar::openInWindow() {
    m_ctrl.openWindow();
}

void QuickReplyBar::forward() {
    m_ctrl.forward();
}

// --- quickreply::Host

void QuickReplyBar::call(const QString &method, const QJsonObject &params, std::function<void(const CallResult &)> done) {
    RpcClient *client = m_list->client();
    if (!client) {
        CallResult r;
        r.error.kind = CallError::Kind::NotConnected;
        r.error.method = method;
        // Never from inside call(): the controller expects the answer later.
        QTimer::singleShot(0, this, [done = std::move(done), r] { done(r); });
        return;
    }
    client->call(this, method, params, std::move(done), quickreply::CallTimeoutMs);
}

QString QuickReplyBar::attribution(conversation::QuickReplyMode mode, const QString &id) {
    return m_actions->replyAttribution(quickreplybar::kindOf(mode), id);
}

void QuickReplyBar::beforeCreate(const QString &id, std::function<void()> done) {
    m_actions->prepareReply(id, std::move(done));
}

void QuickReplyBar::openCompose(conversation::QuickReplyMode mode, const QString &id, const QString &ownHtml,
                                std::function<void()> opened) {
    m_actions->openCompose(quickreplybar::kindOf(mode), id, ownHtml, std::move(opened));
}

void QuickReplyBar::sent(bool comment) {
    emit toast(composeopen::queuedText(comment, tr()));
}

void QuickReplyBar::failed(const CallError &error) {
    // The kind only: the daemon's words may quote the server, an address
    // or a subject.
    qCWarning(lcQuickReply) << "quick reply failed, kind" << int(error.kind) << "code" << error.error.number();
    emit toast(composeopen::sendFailedText(error, tr()));
}

bool QuickReplyBar::iconOnly(double pane) const {
    // A bar without a width yet changes nothing.
    return pane > 0 && convview::quickReplyIconOnly(pane);
}

} // namespace malachi
