// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/quickreply.h"

#include "core/apimethods.h"

namespace malachi {
namespace quickreply {

using conversation::QuickReplyMode;

namespace {

CallError protocolError(const char *method) {
    CallError e;
    e.kind = CallError::Kind::Protocol;
    e.method = QString::fromLatin1(method);
    return e;
}

} // namespace

Draft saveDraft(ComposeMode mode, const QString &text, const Draft &d) {
    Draft out;
    out.id = d.id;
    out.accountId = d.accountId;
    out.version = d.version;
    out.to = d.to;
    out.cc = d.cc;
    out.bcc = d.bcc;
    out.subject = d.subject;
    out.textBody = text;
    out.htmlBody = conversation::quickReplyBody(mode, text, d);
    out.inReplyTo = d.inReplyTo;
    out.forwarding = d.forwarding;
    out.replaces = d.replaces;
    if (d.comment) {
        DraftComment c;
        c.issue = d.comment->issue;
        c.visibility = QString::fromLatin1(commentvisibility::Public);
        out.comment = c;
    }
    for (const DraftAttachment &a : d.attachments) {
        DraftAttachment only;
        only.id = a.id;
        out.attachments.append(only);
    }
    return out;
}

Controller::Controller(Host *host) : m_host(host) {}

Controller::~Controller() {
    *m_alive = false;
}

bool Controller::keeps(const QString &account, const QString &thread) const {
    return m_threads.contains(Key(account, thread));
}

void Controller::show(const QString &account, const QString &thread) {
    Key k(account, thread);
    if (thread.isEmpty())
        k = Key();
    if (k == m_shown)
        return;
    m_shown = k;
    m_target = conversation::Item();
    m_hasTarget = false;
    m_modes.clear();
    m_reply = false;
    m_comment = false;
    m_account = Account();
    changed();
}

void Controller::update(const conversation::Model &m, const capabilities::Actions &actions, const Account &account) {
    if (!m.thread.isEmpty() && m.thread != m_shown.second)
        m_shown = Key(account.id, m.thread);
    else if (!m_shown.second.isEmpty() && m_shown.first.isEmpty())
        m_shown.first = account.id;
    m_target = conversation::Item();
    m_hasTarget = conversation::quickReplyTarget(m, &m_target);
    m_modes = conversation::quickReplyModes(actions);
    m_reply = actions.reply;
    m_comment = actions.comment;
    m_account = account;
    changed();
}

void Controller::setShown(bool shown) {
    if (shown == m_paneShown)
        return;
    m_paneShown = shown;
    changed();
}

void Controller::setText(const QString &text) {
    if (m_shown.second.isEmpty())
        return;
    auto it = m_threads.find(m_shown);
    if (it == m_threads.end()) {
        if (text.isEmpty())
            return;
        it = m_threads.insert(m_shown, Thread());
    }
    if (it->text == text)
        return;
    it->text = text;
    prune(m_shown);
    changed();
}

void Controller::setMode(QuickReplyMode mode) {
    if (m_shown.second.isEmpty() || mode == QuickReplyMode::Forward || !m_modes.contains(mode))
        return;
    auto it = m_threads.find(m_shown);
    if (it == m_threads.end()) {
        if (mode == Thread().mode)
            return; // the zero state's mode: nothing to keep
        it = m_threads.insert(m_shown, Thread());
    }
    if (it->mode == mode)
        return;
    it->mode = mode;
    prune(m_shown);
    changed();
}

State Controller::state() const {
    State s;
    s.account = m_shown.first;
    s.thread = m_shown.second;
    s.target = m_target;
    s.modes = m_modes;
    s.comment = m_comment;
    s.mode = mode();
    const auto it = m_threads.constFind(m_shown);
    if (it != m_threads.constEnd() && !m_shown.second.isEmpty()) {
        s.text = it->text;
        s.sending = it->sending;
    }
    s.blank = conversation::quickReplyBlank(s.text);
    s.visible = visible();
    return s;
}

bool Controller::visible() const {
    return m_paneShown && !m_shown.second.isEmpty() && m_hasTarget && m_reply;
}

QuickReplyMode Controller::mode() const {
    if (m_comment)
        return QuickReplyMode::Reply;
    const auto it = m_threads.constFind(m_shown);
    if (it != m_threads.constEnd() && m_modes.contains(it->mode))
        return it->mode;
    for (const QuickReplyMode m : m_modes) {
        if (m != QuickReplyMode::Forward)
            return m;
    }
    return QuickReplyMode::Reply;
}

void Controller::send() {
    const auto it = m_threads.find(m_shown);
    if (!visible() || it == m_threads.end() || it->sending || conversation::quickReplyBlank(it->text))
        return;
    const Key k = m_shown;
    const conversation::Item target = m_target;
    const QString text = it->text;
    const bool comment = m_comment;
    const QuickReplyMode chosen = mode();
    QString acc = target.message.accountId;
    if (acc.isEmpty())
        acc = m_account.id;
    const QString id = target.message.id;
    it->sending = true;
    changed();

    const std::shared_ptr<bool> alive = m_alive;
    const auto start = [this, alive, k, acc, id, text, comment, chosen]() {
        if (!*alive)
            return;
        DraftCreateParams params;
        params.accountId = acc;
        params.mode = conversation::composeMode(chosen);
        params.messageId = id;
        if (!comment)
            params.attribution = m_host->attribution(chosen, id);
        deliver(params, text, [this, alive, k, text, comment](const CallError &error) {
            if (*alive)
                finish(k, text, comment, error);
        });
    };
    if (comment) {
        start();
        return;
    }
    m_host->beforeCreate(id, start);
}

// send's calls: draft.create, draft.save, message.send, and draft.delete
// after a failed message.send.
void Controller::deliver(const DraftCreateParams &params, const QString &text,
                         std::function<void(const CallError &)> done) {
    const std::shared_ptr<bool> alive = m_alive;
    Host *host = m_host;
    host->call(QString::fromLatin1(method::DraftCreate), params.toJson(),
               [host, alive, params, text, done](const CallResult &created) {
        if (!*alive)
            return;
        if (!created.ok) {
            done(created.error);
            return;
        }
        DraftCreateResult res;
        if (!DraftCreateResult::fromJson(created.result, &res)) {
            done(protocolError(method::DraftCreate));
            return;
        }
        Draft d = saveDraft(params.mode, text, res.draft);
        if (d.accountId.isEmpty())
            d.accountId = params.accountId;
        const QString account = d.accountId;
        host->call(QString::fromLatin1(method::DraftSave), draftSaveParams(d),
                   [host, alive, account, done](const CallResult &saved) {
            if (!*alive)
                return;
            if (!saved.ok) {
                done(saved.error);
                return;
            }
            DraftSaveResult res;
            if (!DraftSaveResult::fromJson(saved.result, &res)) {
                done(protocolError(method::DraftSave));
                return;
            }
            const QString draftId = res.draftId;
            host->call(QString::fromLatin1(method::MessageSend), messageSendParams(account, draftId, res.version),
                       [host, alive, account, draftId, done](const CallResult &sent) {
                if (!*alive)
                    return;
                if (sent.ok) {
                    done(CallError());
                    return;
                }
                // An unknown draft is no error of draft.delete, so a
                // message.send that queued the message and then timed out
                // leaves nothing; any other failure leaves a draft the
                // conversation shows.
                const CallError error = sent.error;
                host->call(QString::fromLatin1(method::DraftDelete), draftParams(account, draftId),
                           [alive, error, done](const CallResult &) {
                    if (*alive)
                        done(error);
                });
            });
        });
    });
}

void Controller::finish(const Key &k, const QString &text, bool comment, const CallError &error) {
    auto it = m_threads.find(k);
    if (it == m_threads.end())
        it = m_threads.insert(k, Thread());
    it->sending = false;
    if (error.kind == CallError::Kind::None) {
        // What was typed meanwhile (the field is disabled while sending,
        // but a view may still pass a change) stays.
        if (it->text == text)
            it->text.clear();
        m_host->sent(comment);
    } else {
        m_host->failed(error);
    }
    prune(k);
    changed();
}

void Controller::openWindow() {
    open(mode());
}

void Controller::forward() {
    if (!m_modes.contains(QuickReplyMode::Forward))
        return;
    open(QuickReplyMode::Forward);
}

void Controller::open(QuickReplyMode mode) {
    if (!visible())
        return;
    const Key k = m_shown;
    QString text;
    const auto it = m_threads.constFind(k);
    if (it != m_threads.constEnd()) {
        if (it->sending)
            return;
        text = it->text;
    }
    const std::shared_ptr<bool> alive = m_alive;
    m_host->openCompose(mode, m_target.message.id, conversation::quickReplyHtml(text), [this, alive, k, text]() {
        if (!*alive)
            return;
        const auto st = m_threads.find(k);
        if (st == m_threads.end() || st->text != text || text.isEmpty())
            return;
        st->text.clear();
        prune(k);
        changed();
    });
}

void Controller::prune(const Key &k) {
    const auto it = m_threads.constFind(k);
    if (it != m_threads.constEnd() && it->zero())
        m_threads.erase(it);
}

void Controller::changed() {
    if (onChange)
        onChange();
}

} // namespace quickreply
} // namespace malachi
