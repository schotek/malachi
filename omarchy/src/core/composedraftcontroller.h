// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The draft behind a New Message pane: autosave, the explicit save, Send,
// Discard and the close question. A port of the draft controller of
// ui/internal/compose/draft.go (draftController and composeForm), with the
// board owner's rules and the Jira comment's; its pure decisions are in
// core/composerules.h.
//
// The controller reads the pane through ComposeForm and talks to the
// daemon through RpcClient; it shows nothing itself. Go's loop.Post and
// goroutines are the client's callbacks here, its loop.After a single-shot
// timer.
#pragma once

#include "core/apicompose.h"
#include "core/apitypes.h"
#include "core/catalog.h"
#include "core/composerules.h"
#include "core/rpcclient.h"

#include <QObject>

#include <functional>
#include <memory>

namespace malachi {

// What the three recipient rows hold; ok is false when any token is
// invalid.
struct FormRecipients {
    QList<Address> to;
    QList<Address> cc;
    QList<Address> bcc;
    bool ok = true;
};

// What the draft controller reads from and writes to the pane (composeForm
// of draft.go).
class ComposeForm
{
public:
    virtual ~ComposeForm();
    // The selected From identity: the placeholder account while the daemon
    // lists none, or (board owner) the draft's own account.
    virtual Account account() const = 0;
    virtual FormRecipients recipients() const = 0;
    virtual QString subject() const = 0;
    // What the pane lists, in order.
    virtual QList<DraftAttachment> attachments() const = 0;
    // The editor's last reported content.
    virtual QString editorHtml() const = 0;
    virtual QString editorText() const = 0;
    // Asks the editor for its current content and calls done once it
    // reported it.
    virtual void flushEditor(std::function<void()> done) = 0;
    // Replaces the list with what the daemon kept.
    virtual void setAttachments(const QList<DraftAttachment> &attachments) = 0;
    virtual void setStatus(const QString &text) = 0;
    virtual void toast(const QString &text) = 0;
    virtual void setSendEnabled(bool enabled) = 0;
    // Called once the controller decided the pane goes: sent, discarded,
    // or closed after the close question.
    virtual void closeForm() = 0;
    // The pane writes a comment on an issue: no recipients, no Save Draft.
    virtual bool isComment() const = 0;
    // The comment's visibility as chosen in the pane; public for an
    // e-mail.
    virtual QString commentVisibility() const = 0;
};

class ComposeDraftController : public QObject
{
    Q_OBJECT

public:
    using SaveReason = composerules::SaveReason;
    using Owner = composerules::Owner;
    using CloseAnswer = composerules::CloseAnswer;
    // Empty error (kind None) for success.
    using SaveDone = std::function<void(const CallError &failure)>;

    ComposeDraftController(Owner owner, RpcClient *client, const Catalog *catalog, QObject *parent = nullptr);
    ~ComposeDraftController() override;

    // The pane; set before use, not owned. May be null (nothing happens).
    void setForm(ComposeForm *form) { m_form = form; }

    // --- hooks (all optional) ---

    // The setting that makes Discard ask; true without a hook.
    std::function<bool()> confirmDelete;
    // Whether the From list is the placeholder identity.
    std::function<bool()> placeholder;
    // The clock behind lastSaved.
    std::function<QDateTime()> now;
    // The autosave delay.
    int delayMs = composerules::AutosaveDelayMs;
    // Called with a short confirmation once a send went through.
    std::function<void(const QString &text)> onSent;
    // Owner::Board: the draft was deleted elsewhere; the controller has
    // abandoned itself.
    std::function<void()> onLost;
    // Owner::Board: Discard deletes the stored draft through this instead
    // of a plain draft.delete; done gets the failure (kind None for none).
    std::function<void(const QString &accountId, const QString &draftId, std::function<void(const CallError &)> done)>
        discardStored;
    // Called once a send failed and Send is back.
    std::function<void()> onSendFailed;
    // Forgets an inline picture's cid: registration.
    std::function<void(const QString &contentId)> unregisterCid;
    // Asks before a destructive step; proceed runs only if the user
    // confirms. Without a hook it always confirms.
    std::function<void(const QString &heading, const QString &body, const QString &label,
                       std::function<void()> proceed)>
        confirmDiscard;
    // Presents "Save changes to this draft?". Without a hook the answer is
    // Cancel.
    std::function<void(std::function<void(CloseAnswer)> done)> saveDraftQuestion;

    // --- state ---

    const composerules::DraftState &draft() const { return m_draft; }
    bool autosaveArmed() const { return m_autosavePending; }
    bool isComment() const;
    Owner owner() const { return m_owner; }

    // What draft.create answered: the message a reply or forward refers
    // to, and for a comment the issue it goes to.
    void setOriginal(const QString &inReplyTo, const QString &forwarding, const std::optional<DraftComment> &comment);
    // The saved draft the pane edits; fromDrafts: opened from the Drafts
    // folder, never deleted by closing unasked.
    void setOpened(const QString &draftId, int version, const QString &replaces, bool fromDrafts);
    // Own text waits for the editor to load: closing asks meanwhile.
    void setOwnTextPending(bool pending) { m_draft.ownTextPending = pending; }

    // --- actions ---

    // Records an edit and arms the autosave (once).
    void markDirty();
    void refreshStatus();
    // Persists the draft; done runs with the outcome. A save in flight
    // queues done behind it.
    void save(SaveReason reason, SaveDone done = nullptr);
    // Validates, saves and queues the message.
    void send();
    // Drops the draft, after confirmation when the setting is on.
    void discard();
    // True blocks the close for now (a question is shown, or nothing
    // without the hook); false lets it proceed, cleanup already ran.
    bool closeRequest();
    bool canCloseWithoutAsking() const;
    // Runs when the pane really closes. Idempotent.
    void cleanup();

    // --- Owner::Board ---

    // The editor reported ready for the loaded draft.
    void editorReady();
    // Saves what was typed, then cleans up. done(true) when nothing typed
    // was lost.
    void finish(std::function<void(bool ok)> done);
    // Saves everything typed and leaves the controller open.
    void settle(std::function<void(bool ok)> done);
    // Forgets the form without saving or deleting anything. Idempotent.
    void abandon();

private:
    struct Life;

    Draft build() const;
    void saved(SaveReason reason, const DraftSaveResult &res, const CallError &failure);
    void saveFailed(SaveReason reason, const CallError &error);
    void queue(std::function<void()> fail);
    void deleteDraft();
    void forget(const QString &accountId, const QString &draftId);
    void discardNow();
    void discardBoard(const QString &accountId, const QString &draftId);
    void cancelAutosave();
    void refetchVersion();
    void markLost();
    void settleBegin(std::function<void(bool)> done);
    void settleLoop(std::function<void(bool)> done, int i);
    void sendAnswered();
    QString t(const char *msgid) const;

    Owner m_owner;
    RpcClient *m_client;
    const Catalog *m_catalog;
    ComposeForm *m_form = nullptr;
    composerules::DraftState m_draft;
    std::shared_ptr<Life> m_life;

    QList<SaveDone> m_pendingAfterSave;
    bool m_autosavePending = false;
    int m_autosaveGen = 0;
    bool m_sendPending = false;
    QList<std::function<void()>> m_sendWaiters;
    bool m_refetching = false;
    QList<std::function<void()>> m_refetchWaiters;
    QString m_lastSavedBody;
    bool m_hasLastSavedBody = false;
    bool m_editorRendered = false;
    bool m_discarding = false;
};

} // namespace malachi
