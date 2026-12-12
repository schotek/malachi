// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/composedraftcontroller.h"

#include "core/composeopen.h"
#include "core/readerformat.h"

#include <QLoggingCategory>
#include <QPointer>
#include <QTimer>

namespace malachi {

namespace {

Q_LOGGING_CATEGORY(lcDraft, "malachi.compose.draft")

using composerules::Owner;
using composerules::SaveReason;

bool failed(const CallError &e)
{
    return e.kind != CallError::Kind::None;
}

CallError protocolError(const QString &method)
{
    CallError e;
    e.kind = CallError::Kind::Protocol;
    e.method = method;
    return e;
}

// Answers a pendingAfterSave callback the cleanup cancels (errFormClosed).
CallError formClosed()
{
    CallError e;
    e.kind = CallError::Kind::Disconnected;
    e.method = QStringLiteral("draft.save");
    return e;
}

// draft.delete of id in the background, also once the pane and its
// controller are gone; a failure is only logged. Never the error's text:
// it may quote the draft.
void forgetDraft(RpcClient *client, const QString &accountId, const QString &draftId)
{
    if (!client)
        return;
    client->call(QStringLiteral("draft.delete"), draftParams(accountId, draftId),
                 [](const CallResult &r) {
                     if (!r.ok)
                         qCDebug(lcDraft) << "draft.delete failed, kind" << int(r.error.kind);
                 });
}

} // namespace

ComposeForm::~ComposeForm() = default;

// What a save that answers after the controller is gone still needs.
struct ComposeDraftController::Life {
    bool closed = false;
    bool forgetLate = false;
};

ComposeDraftController::ComposeDraftController(Owner owner, RpcClient *client, const Catalog *catalog, QObject *parent)
    : QObject(parent), m_owner(owner), m_client(client), m_catalog(catalog), m_life(std::make_shared<Life>())
{
}

ComposeDraftController::~ComposeDraftController() = default;

QString ComposeDraftController::t(const char *msgid) const
{
    const QString id = QString::fromUtf8(msgid);
    return m_catalog ? m_catalog->t(id) : id;
}

bool ComposeDraftController::isComment() const
{
    if (m_form)
        return m_form->isComment();
    return m_draft.comment.has_value();
}

void ComposeDraftController::setOriginal(const QString &inReplyTo, const QString &forwarding,
                                         const std::optional<DraftComment> &comment)
{
    m_draft.inReplyTo = inReplyTo;
    m_draft.forwarding = forwarding;
    m_draft.comment = comment;
}

void ComposeDraftController::setOpened(const QString &draftId, int version, const QString &replaces, bool fromDrafts)
{
    m_draft.draftId = draftId;
    m_draft.version = version;
    m_draft.replaces = replaces;
    m_draft.explicitSave = fromDrafts;
}

bool ComposeDraftController::canCloseWithoutAsking() const
{
    const QString text = m_form ? m_form->editorText() : QString();
    return composerules::closesUnasked(m_draft, m_owner, isComment(), text);
}

// --- dirty state and status -------------------------------------------------

void ComposeDraftController::markDirty()
{
    if (m_draft.closed)
        return;
    m_draft.dirty = true;
    refreshStatus();
    if (m_autosavePending)
        return;
    m_autosavePending = true;
    const int gen = m_autosaveGen;
    QTimer::singleShot(delayMs, this, [this, gen] {
        if (gen != m_autosaveGen || !m_autosavePending)
            return;
        m_autosavePending = false;
        if (m_draft.dirty && !m_draft.saving)
            save(SaveReason::Autosave);
    });
}

void ComposeDraftController::cancelAutosave()
{
    ++m_autosaveGen;
    m_autosavePending = false;
}

void ComposeDraftController::refreshStatus()
{
    if (!m_form)
        return;
    const Catalog fallback;
    m_form->setStatus(composerules::draftStatus(m_draft, isComment(), placeholder ? placeholder() : false,
                                                m_catalog ? *m_catalog : fallback));
}

// --- building and saving ----------------------------------------------------

Draft ComposeDraftController::build() const
{
    Draft d;
    if (!m_form)
        return d;
    const FormRecipients r = m_form->recipients();
    d.id = m_draft.draftId;
    d.accountId = m_form->account().id;
    d.version = m_draft.version;
    d.to = r.to;
    d.cc = r.cc;
    d.bcc = r.bcc;
    d.subject = m_form->subject();
    d.textBody = m_form->editorText();
    d.htmlBody = m_form->editorHtml();
    d.inReplyTo = m_draft.inReplyTo;
    d.forwarding = m_draft.forwarding;
    d.replaces = m_draft.replaces;
    // Of a comment draft.save reads only the visibility; the issue goes
    // back as it came.
    if (isComment())
        d.comment = composerules::wireComment(m_draft.comment, m_form->commentVisibility());
    const QList<DraftAttachment> attachments = m_form->attachments();
    for (const DraftAttachment &a : attachments) {
        DraftAttachment ref;
        ref.id = a.id;
        d.attachments.append(ref);
    }
    return d;
}

void ComposeDraftController::save(SaveReason reason, SaveDone done)
{
    if (done)
        m_pendingAfterSave.append(std::move(done));
    if (m_draft.saving)
        return;
    cancelAutosave();
    m_draft.saving = true;
    m_draft.dirty = false; // edits during the call set it again
    refreshStatus();
    QPointer<ComposeDraftController> self(this);
    // Nothing to save with (the daemon's client or the form is gone): the
    // save ends as one that failed, on the next turn of the loop like any
    // answer. Left as "saving" it would swallow every later save and keep
    // Send off for good. (Go's controller always has its client.)
    const auto unsavable = [this, self, reason] {
        QMetaObject::invokeMethod(
            this,
            [this, self, reason] {
                if (!self || m_draft.closed || !m_draft.saving)
                    return;
                CallError failure;
                failure.kind = CallError::Kind::NotConnected;
                failure.method = QStringLiteral("draft.save");
                saved(reason, DraftSaveResult(), failure);
            },
            Qt::QueuedConnection);
    };
    if (!m_form || !m_client) {
        unsavable();
        return;
    }
    m_form->flushEditor([this, self, reason, unsavable] {
        if (!self || m_draft.closed)
            return;
        if (!m_form || !m_client) {
            unsavable();
            return;
        }
        const Draft wire = build();
        const Owner owner = m_owner;
        const std::shared_ptr<Life> life = m_life;
        RpcClient *client = m_client;
        // No context but the client's life: a save that answers after the
        // pane and this controller went may still have a copy to delete.
        m_client->call(QStringLiteral("draft.save"), draftSaveParams(wire),
                       [this, self, reason, wire, owner, life, client](const CallResult &r) {
                           DraftSaveResult res;
                           CallError failure = r.error;
                           bool ok = r.ok;
                           if (ok && !DraftSaveResult::fromJson(r.result, &res)) {
                               ok = false;
                               failure = protocolError(QStringLiteral("draft.save"));
                           }
                           if (!self || life->closed) {
                               // The pane went while a comment was being
                               // saved, and what it saved is not to be
                               // kept: the copy goes too. The board's copy
                               // is the case's suggested reply: it stays.
                               if (life->closed && owner == Owner::Window && wire.comment && ok && life->forgetLate)
                                   forgetDraft(client, wire.accountId, res.draftId);
                               return;
                           }
                           if (ok) {
                               m_lastSavedBody = composerules::bodyOf(wire);
                               m_hasLastSavedBody = true;
                               failure = CallError();
                           }
                           saved(reason, res, failure);
                       });
    });
}

void ComposeDraftController::saved(SaveReason reason, const DraftSaveResult &res, const CallError &failure)
{
    m_draft.saving = false;
    const bool ok = !failed(failure);
    if (!ok) {
        m_draft.dirty = true;
        saveFailed(reason, failure);
    } else {
        m_draft.draftId = res.draftId;
        m_draft.version = res.version;
        m_draft.replaces.clear();
        m_draft.explicitSave = m_draft.explicitSave || reason == SaveReason::Explicit;
        m_draft.lastSaved = now ? now() : QDateTime::currentDateTime();
        m_draft.lastError.clear();
        if (m_form) {
            if (res.attachments.size() != m_form->attachments().size())
                m_form->setAttachments(res.attachments);
            const Catalog fallback;
            const QString msg = composerules::blockedSummary(res.blocked, m_catalog ? *m_catalog : fallback);
            if (!msg.isEmpty())
                m_form->toast(msg);
        }
    }
    refreshStatus();
    if (m_draft.dirty && !m_autosavePending && ok)
        markDirty(); // edits arrived during the save
    const QList<SaveDone> pending = m_pendingAfterSave;
    m_pendingAfterSave.clear();
    QPointer<ComposeDraftController> self(this);
    for (const SaveDone &f : pending) {
        f(failure);
        if (!self)
            return;
    }
}

void ComposeDraftController::saveFailed(SaveReason reason, const CallError &error)
{
    const Catalog fallback;
    const Catalog &tr = m_catalog ? *m_catalog : fallback;
    if (m_owner == Owner::Board) {
        if (reading::isCode(error, ErrorCode::Conflict)) {
            refetchVersion();
            return;
        }
        if (reading::isCode(error, ErrorCode::DraftNotFound)) {
            markLost();
            return;
        }
    }
    if (reading::isCode(error, ErrorCode::Conflict)) {
        // Local wins: the next save creates a fresh draft with our text.
        m_draft.draftId.clear();
        m_draft.version = 0;
        m_draft.replaces.clear();
        if (m_form)
            m_form->toast(t("This draft was changed elsewhere; your text will be saved as a new draft"));
        return;
    }
    if (reading::isCode(error, ErrorCode::DraftNotFound)) {
        // Deleted meanwhile: the text survives as a new draft, its
        // attachments with it.
        m_draft.draftId.clear();
        m_draft.version = 0;
        m_draft.replaces.clear();
        if (m_form)
            m_form->toast(t("This draft was removed elsewhere; your text will be saved as a new draft"));
        return;
    }
    if (reading::isCode(error, ErrorCode::MessageNotFound) && !m_draft.replaces.isEmpty()) {
        // The Drafts message it was to take over is gone: save without it.
        m_draft.replaces.clear();
        markDirty();
        return;
    }
    if (isComment()) {
        // A comment is saved to be sent, and otherwise only against a
        // crash: a failed autosave says nothing and tries again.
        const QString text = composerules::commentSaveFailure(reason, error, tr);
        if (!text.isEmpty()) {
            if (m_form)
                m_form->toast(text);
            return;
        }
        qCDebug(lcDraft) << "comment autosave failed, kind" << int(error.kind);
        if (!m_autosavePending)
            markDirty();
        return;
    }
    const QString text = reading::rpcErrorText(t("Saving the draft"), error, tr);
    if (reason == SaveReason::Autosave) {
        // Do not nag every 30 s with the same failure (no daemon, say).
        if (text == m_draft.lastError) {
            qCDebug(lcDraft) << "autosave failed again, kind" << int(error.kind);
            return;
        }
        m_draft.lastError = text;
    }
    if (m_form)
        m_form->toast(text);
    // Retry later.
    if (!m_autosavePending)
        markDirty();
}

// --- sending ------------------------------------------------------------------

void ComposeDraftController::send()
{
    if (m_draft.sending || !m_form)
        return;
    const bool comment = isComment();
    if (!comment) {
        const FormRecipients r = m_form->recipients();
        if (!r.ok) {
            m_form->toast(t("Fix the highlighted recipients"));
            return;
        }
        if (r.to.size() + r.cc.size() + r.bcc.size() == 0) {
            m_form->toast(t("Add at least one recipient"));
            return;
        }
    }
    m_draft.sending = true;
    m_sendPending = true;
    m_form->setSendEnabled(false);
    refreshStatus();
    QPointer<ComposeDraftController> self(this);
    const std::function<void()> fail = [this, self] {
        if (!self)
            return;
        m_draft.sending = false;
        if (m_form)
            m_form->setSendEnabled(true);
        refreshStatus();
        if (onSendFailed)
            onSendFailed();
        if (self)
            sendAnswered();
    };
    if (!comment) {
        queue(fail);
        return;
    }
    m_form->flushEditor([this, self, fail] {
        if (!self || m_draft.closed || !m_form)
            return;
        const Catalog fallback;
        const QString problem = composerules::sendProblem(m_form->editorText(), m_catalog ? *m_catalog : fallback);
        if (!problem.isEmpty()) {
            m_form->toast(problem);
            fail();
            return;
        }
        queue(fail);
    });
}

void ComposeDraftController::queue(std::function<void()> fail)
{
    save(SaveReason::Explicit, [this, fail](const CallError &failure) {
        if (failed(failure)) {
            fail();
            return;
        }
        if (!m_form || m_draft.draftId.isEmpty() || !m_client) {
            fail();
            return;
        }
        m_client->call(this, QStringLiteral("message.send"),
                       messageSendParams(m_form->account().id, m_draft.draftId, m_draft.version),
                       [this, fail](const CallResult &r) {
                           if (m_draft.closed)
                               return;
                           if (!r.ok) {
                               if (m_owner == Owner::Board && reading::isCode(r.error, ErrorCode::DraftNotFound)) {
                                   markLost();
                                   return;
                               }
                               if (reading::isCode(r.error, ErrorCode::Conflict)) {
                                   if (m_owner == Owner::Board) {
                                       m_draft.dirty = true;
                                       refetchVersion();
                                   } else {
                                       m_draft.draftId.clear();
                                       m_draft.version = 0;
                                       m_draft.dirty = true;
                                   }
                               }
                               if (m_form) {
                                   const Catalog fallback;
                                   m_form->toast(reading::rpcErrorText(t("Sending"), r.error,
                                                                       m_catalog ? *m_catalog : fallback));
                               }
                               fail();
                               return;
                           }
                           const bool comment = isComment();
                           m_draft.discard = true;
                           QPointer<ComposeDraftController> self(this);
                           if (onSent) {
                               const Catalog fallback;
                               onSent(composeopen::queuedText(comment, m_catalog ? *m_catalog : fallback));
                           }
                           if (self && m_form)
                               m_form->closeForm();
                           if (self)
                               sendAnswered();
                       });
    });
}

// --- discarding and closing ---------------------------------------------------

void ComposeDraftController::deleteDraft()
{
    if (!m_form)
        return;
    forget(m_form->account().id, m_draft.draftId);
}

void ComposeDraftController::forget(const QString &accountId, const QString &draftId)
{
    forgetDraft(m_client, accountId, draftId);
}

void ComposeDraftController::discard()
{
    if (!m_form)
        return;
    const bool asks = confirmDelete ? confirmDelete() : true;
    if (!asks || (!m_draft.dirty && m_draft.draftId.isEmpty())) {
        discardNow();
        return;
    }
    QPointer<ComposeDraftController> self(this);
    const std::function<void()> proceed = [this, self] {
        if (!self || m_draft.closed)
            return;
        discardNow();
    };
    if (confirmDiscard)
        confirmDiscard(t("Discard this message?"), QString(), t("_Discard"), proceed);
    else
        proceed();
}

void ComposeDraftController::discardNow()
{
    if (!m_form)
        return;
    const QString accountId = m_form->account().id;
    if (m_owner == Owner::Board && !m_draft.draftId.isEmpty()) {
        discardBoard(accountId, m_draft.draftId);
        return;
    }
    if (!m_draft.draftId.isEmpty()) {
        deleteDraft();
    } else if (m_client) {
        // Never saved: what the daemon imported for it is released rather
        // than left for the sweep.
        const QList<DraftAttachment> attachments = m_form->attachments();
        for (const DraftAttachment &a : attachments) {
            m_client->call(QStringLiteral("attachment.remove"), attachmentParams(accountId, a.id),
                           [](const CallResult &r) {
                               if (!r.ok)
                                   qCDebug(lcDraft) << "attachment.remove failed, kind" << int(r.error.kind);
                           });
        }
    }
    m_draft.discard = true;
    m_form->closeForm();
}

void ComposeDraftController::discardBoard(const QString &accountId, const QString &draftId)
{
    if (m_discarding)
        return;
    m_discarding = true;
    cancelAutosave();
    QPointer<ComposeDraftController> self(this);
    const std::function<void(const CallError &)> deliver = [this, self](const CallError &error) {
        if (!self || m_draft.closed)
            return;
        m_discarding = false;
        if (failed(error) && !reading::isCode(error, ErrorCode::DraftNotFound)) {
            // Not already gone (what Discard wanted): report and keep the
            // form.
            if (m_form) {
                const Catalog fallback;
                m_form->toast(reading::rpcErrorText(t("Discarding the draft"), error,
                                                    m_catalog ? *m_catalog : fallback));
            }
            if (m_draft.dirty)
                markDirty();
            return;
        }
        m_draft.discard = true;
        if (m_form)
            m_form->closeForm();
    };
    if (discardStored) {
        discardStored(accountId, draftId, deliver);
        return;
    }
    if (!m_client) {
        deliver(protocolError(QStringLiteral("draft.delete")));
        return;
    }
    m_client->call(this, QStringLiteral("draft.delete"), draftParams(accountId, draftId),
                   [deliver](const CallResult &r) { deliver(r.ok ? CallError() : r.error); });
}

bool ComposeDraftController::closeRequest()
{
    if (canCloseWithoutAsking()) {
        cleanup();
        return false;
    }
    if (!saveDraftQuestion)
        return true; // nobody to ask: as Cancel
    QPointer<ComposeDraftController> self(this);
    saveDraftQuestion([this, self](CloseAnswer answer) {
        if (!self)
            return;
        switch (answer) {
        case CloseAnswer::Discard:
            m_draft.discard = true;
            if (!m_draft.explicitSave && !m_draft.draftId.isEmpty())
                deleteDraft();
            if (m_form)
                m_form->closeForm();
            break;
        case CloseAnswer::Save:
            save(SaveReason::Explicit, [this](const CallError &failure) {
                if (failed(failure) || m_draft.closed)
                    return; // the toast is shown and the pane stays
                m_draft.discard = true;
                if (m_form)
                    m_form->closeForm();
            });
            break;
        case CloseAnswer::Cancel:
            break;
        }
    });
    return true;
}

void ComposeDraftController::cleanup()
{
    if (m_draft.closed)
        return;
    const QString text = m_form ? m_form->editorText() : QString();
    const bool comment = isComment();
    const bool empty = comment && composerules::emptyComment(text);
    m_draft.forgetLate = m_owner == Owner::Window && comment && (empty || (m_draft.discard && !m_draft.explicitSave));
    if (composerules::deletesOnClose(m_draft, m_owner, comment, empty))
        deleteDraft();
    m_draft.closed = true;
    m_life->closed = true;
    m_life->forgetLate = m_draft.forgetLate;
    cancelAutosave();
    if (unregisterCid && m_form) {
        const QList<DraftAttachment> attachments = m_form->attachments();
        for (const DraftAttachment &a : attachments) {
            if (a.isInline)
                unregisterCid(a.contentId);
        }
    }
    const QList<SaveDone> pending = m_pendingAfterSave;
    m_pendingAfterSave.clear();
    QPointer<ComposeDraftController> self(this);
    for (const SaveDone &f : pending) {
        f(formClosed());
        if (!self)
            return;
    }
    sendAnswered();
}

// --- the board's draft --------------------------------------------------------

void ComposeDraftController::editorReady()
{
    if (!m_form || m_draft.closed)
        return;
    m_editorRendered = false;
    QPointer<ComposeDraftController> self(this);
    m_form->flushEditor([this, self] {
        if (self)
            m_editorRendered = true;
    });
}

void ComposeDraftController::refetchVersion()
{
    m_draft.dirty = true;
    if (m_refetching || !m_form || m_draft.draftId.isEmpty() || !m_client)
        return;
    cancelAutosave();
    m_refetching = true;
    m_client->call(this, QStringLiteral("draft.get"), draftParams(m_form->account().id, m_draft.draftId),
                   [this](const CallResult &r) {
                       m_refetching = false;
                       const QList<std::function<void()>> waiters = m_refetchWaiters;
                       m_refetchWaiters.clear();
                       QPointer<ComposeDraftController> self(this);
                       const auto runWaiters = [&] {
                           for (const auto &f : waiters) {
                               if (!self)
                                   return;
                               f();
                           }
                       };
                       if (m_draft.closed) {
                           runWaiters();
                           return;
                       }
                       if (!r.ok) {
                           if (reading::isCode(r.error, ErrorCode::DraftNotFound)) {
                               markLost();
                               runWaiters();
                               return;
                           }
                           qCDebug(lcDraft) << "draft.get failed, kind" << int(r.error.kind);
                       } else {
                           DraftGetResult res;
                           if (DraftGetResult::fromJson(r.result, &res))
                               m_draft.version = res.draft.version;
                       }
                       markDirty();
                       runWaiters();
                   });
}

void ComposeDraftController::markLost()
{
    if (m_draft.lost || m_draft.closed)
        return;
    m_draft.lost = true;
    abandon();
    if (onLost)
        onLost();
}

void ComposeDraftController::finish(std::function<void(bool)> done)
{
    if (m_draft.closed) {
        done(!m_draft.dirty && !m_draft.lost);
        return;
    }
    if (!m_form) {
        cleanup();
        done(!m_draft.dirty);
        return;
    }
    QPointer<ComposeDraftController> self(this);
    settle([this, self, done](bool ok) {
        if (self && ok && !m_draft.closed)
            cleanup();
        done(ok);
    });
}

void ComposeDraftController::settle(std::function<void(bool)> done)
{
    if (m_draft.sending) {
        m_sendWaiters.append([this, done] { settleBegin(done); });
        return;
    }
    settleBegin(done);
}

void ComposeDraftController::settleBegin(std::function<void(bool)> done)
{
    if (m_draft.closed) {
        done(!m_draft.dirty && !m_draft.lost);
        return;
    }
    if (!m_form) {
        done(!m_draft.dirty);
        return;
    }
    // What the editor reported last; the flush may report more. Its
    // "changed" is the flush's own and does not mark the draft dirty, so
    // the difference is looked at here: two reads of the editor's own
    // rendering, once editorReady learned it.
    const QString before = m_form->editorHtml();
    const bool comparable = m_editorRendered;
    QPointer<ComposeDraftController> self(this);
    m_form->flushEditor([this, self, before, comparable, done] {
        if (!self)
            return;
        if (m_draft.closed) {
            done(!m_draft.dirty && !m_draft.lost);
            return;
        }
        if (comparable && m_form->editorHtml() != before) {
            // An edit the editor reported only with the flush.
            m_draft.dirty = true;
        } else if (m_hasLastSavedBody) {
            // Reported by an earlier flush whose save did not carry it.
            if (composerules::bodyOf(build()) != m_lastSavedBody)
                m_draft.dirty = true;
        }
        settleLoop(done, 0);
    });
}

void ComposeDraftController::settleLoop(std::function<void(bool)> done, int i)
{
    if (i >= 4) {
        done(false);
        return;
    }
    if (m_draft.closed) {
        done(!m_draft.dirty && !m_draft.lost);
        return;
    }
    if (m_refetching) {
        m_refetchWaiters.append([this, done, i] { settleLoop(done, i + 1); });
        return;
    }
    if (!m_draft.dirty && !m_draft.saving) {
        done(true);
        return;
    }
    save(SaveReason::Explicit, [this, done, i](const CallError &failure) {
        if (failed(failure) && !m_refetching) {
            done(false);
            return;
        }
        settleLoop(done, i + 1);
    });
}

void ComposeDraftController::sendAnswered()
{
    m_sendPending = false;
    const QList<std::function<void()>> waiters = m_sendWaiters;
    m_sendWaiters.clear();
    QPointer<ComposeDraftController> self(this);
    for (const auto &f : waiters) {
        if (!self)
            return;
        f();
    }
}

void ComposeDraftController::abandon()
{
    if (m_draft.closed)
        return;
    m_draft.discard = true;
    cleanup();
}

} // namespace malachi
