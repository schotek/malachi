// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The decisions of the New Message window that need neither a daemon nor
// an editor. Ports of the pure parts of
//
//   ui/internal/compose/draft.go     draftState, closesUnasked,
//                                    emptyComment, deletesOnClose,
//                                    draftStatus, bodyOf,
//                                    commentSaveFailure, blockedSummary,
//                                    skippedSummary
//   ui/internal/compose/comment.go   wireComment, chosenVisibility,
//                                    restrictedToolbar
//   ui/internal/compose/pane.go      flushEcho, the From list (setAccounts,
//                                    fromLocked), the window title
//                                    (updateTitle), the texts of the close
//                                    question and of attaching
//   ui/internal/compose/manager.go   Accounts, Placeholder, knownAccount,
//                                    commentAccount, SelfAddress, FindDraft
//   ui/internal/compose/dummy.go     the placeholder account
//   ui/internal/jira/compose.go      the comment mode: formats, visibility,
//                                    title, SendProblem
//
// Every string of an issue or an account is a site's or a server's: a
// window shows it as plain text only.
#pragma once

#include "core/apicompose.h"
#include "core/apitypes.h"
#include "core/catalog.h"
#include "core/composeprefill.h"
#include "core/rpcclient.h"

#include <QDateTime>
#include <QLocale>

#include <optional>

namespace malachi::composerules {

// How long after the last edit a dirty draft is saved.
inline constexpr int AutosaveDelayMs = 30000;

enum class SaveReason {
    Explicit, // Ctrl+S, the menu, the close question
    Autosave,
};

// Who keeps the draft behind a pane.
enum class Owner {
    // The compose window: closing may ask, delete an unsaved draft or an
    // empty comment's copy, and a conflict or a draft deleted elsewhere
    // starts a new draft.
    Window,
    // A board case's suggested reply edited inline: nothing ever deletes it
    // but Discard, closing never asks, a conflict keeps the text in the
    // same draft and a draft deleted elsewhere is reported, never
    // recreated.
    Board,
};

// What the user answered to "Save changes to this draft?".
enum class CloseAnswer { Cancel, Discard, Save };

// The lifecycle of the draft behind a pane.
struct DraftState {
    QString draftId;
    int version = 0;
    QString inReplyTo;
    QString forwarding;
    // The issue a comment draft goes to; none for an e-mail.
    std::optional<DraftComment> comment;
    // The Drafts message the first save takes over; cleared once a save
    // went through.
    QString replaces;
    // The draft is the user's to keep: saved on purpose, or opened from
    // the Drafts folder.
    bool explicitSave = false;
    bool dirty = false;          // edits not yet persisted
    bool saving = false;         // draft.save in flight
    bool sending = false;
    bool ownTextPending = false; // own text not yet marked dirty: closing asks
    QDateTime lastSaved;         // invalid until a save went through
    QString lastError;           // the last autosave error shown as a toast
    bool closed = false;         // the pane is gone; late answers are dropped
    // Closes without asking; for a comment also: its copy is settled.
    bool discard = false;
    // The pane closed with a comment not to be kept: a save that answers
    // after the close deletes what it stored.
    bool forgetLate = false;
    // Owner::Board only: the draft was deleted elsewhere.
    bool lost = false;
};

// Whether the pane may go without a question.
bool closesUnasked(const DraftState &d, Owner owner, bool comment, const QString &text);
// A comment with nothing in it to post.
bool emptyComment(const QString &text);
// Whether closing deletes the saved draft: a window's comment with nothing
// in it, not sent or deleted already.
bool deletesOnClose(const DraftState &d, Owner owner, bool comment, bool empty);
// The status line under the pane.
QString draftStatus(const DraftState &d, bool comment, bool placeholder, const Catalog &tr,
                    const QLocale &locale = QLocale());
// The body a save sent: the HTML when there is one, the text otherwise.
QString bodyOf(const Draft &d);
// The toast after a failed save of a comment that was no conflict: the
// explicit save says Sending, its autosave nothing.
QString commentSaveFailure(SaveReason reason, const CallError &error, const Catalog &tr);
// What the daemon's sanitiser removed; "" for nothing.
QString blockedSummary(const BlockedContent &blocked, const Catalog &tr);
// How many parts of the original a reply or forward went without; "" when
// it took them all.
QString skippedSummary(int n, const Catalog &tr);

// The content a flush's own report carried: a "changed" with the same
// content is the flush's echo, not an edit.
class FlushEcho
{
public:
    void record(const QString &html)
    {
        m_html = html;
        m_set = true;
    }
    // Whether html is what the last flush reported; any other content is
    // an edit and forgets the record.
    bool echo(const QString &html)
    {
        if (m_set && m_html == html)
            return true;
        m_html.clear();
        m_set = false;
        return false;
    }

private:
    QString m_html;
    bool m_set = false;
};

// --- the comment mode (ui/internal/jira/compose.go) ------------------------

// A formatting control of the toolbar (jira.Format).
namespace format {
inline constexpr char Bold[] = "bold";
inline constexpr char Italic[] = "italic";
inline constexpr char Underline[] = "underline";
inline constexpr char Code[] = "code";
inline constexpr char Heading[] = "heading";
inline constexpr char Alignment[] = "alignment";
inline constexpr char BulletList[] = "bulletList";
inline constexpr char NumberedList[] = "numberedList";
inline constexpr char Quote[] = "quote";
inline constexpr char Link[] = "link";
inline constexpr char Colour[] = "colour";
inline constexpr char Image[] = "image";
inline constexpr char Clear[] = "clear";
} // namespace format

// The controls of the comment mode, in toolbar order: what both Jira Cloud
// and Data Center keep.
const QStringList &commentFormats();
bool commentAllows(const QString &format);

struct VisibilityOption {
    QString visibility;
    QString label;
};

// The choices of a comment on issue: a reply to the customer and an
// internal note when the issue allows both, none otherwise.
QList<VisibilityOption> visibilityOptions(const IssueInfo &issue, const Catalog &tr);
// The visibility shown as chosen: internal only when the draft asks for it
// and the issue allows it.
QString selectedVisibility(const DraftComment &comment);
// The window's title for a comment on the issue with key.
QString commentTitle(const QString &key, const Catalog &tr);

struct CommentWindow {
    QString title;
    QList<VisibilityOption> visibilities;
    QString visibility;
    QStringList formats;
};

// The comment mode of draft; none for a draft of an e-mail.
std::optional<CommentWindow> commentCompose(const Draft &draft, const Catalog &tr);
// Why a comment with the editor's plain text cannot be sent; "" when it
// can.
QString sendProblem(const QString &text, const Catalog &tr);

// The visibility of the option named active; public when no option has
// that name.
QString chosenVisibility(const QList<VisibilityOption> &options, const QString &active);
// The comment draft.save is sent: the issue as it came and the visibility
// chosen; none for an e-mail.
std::optional<DraftComment> wireComment(const std::optional<DraftComment> &comment, const QString &visibility);

// A child of a formatting toolbar: a separator, or a control of format
// ("" for a control the comment mode leaves alone).
struct ToolItem {
    bool separator = false;
    QString format;
};
// Which of a toolbar's items show in comment mode: a control when a
// comment keeps its format, a separator only between two groups that kept
// a control.
QList<bool> restrictedToolbar(const QList<ToolItem> &items);

// --- the accounts (manager.go, dummy.go, pane.go) --------------------------

// The identity shown while the daemon lists no account that writes mail.
Account placeholderAccount();
// The From list: the accounts that write mail, or the placeholder.
QList<Account> fromAccounts(const QList<Account> &all);
// Whether fromAccounts is the placeholder identity.
bool isPlaceholder(const QList<Account> &all);
// The account with id among all the daemon listed.
bool knownAccount(const QList<Account> &all, const QString &id, Account *out);
// The issue-tracker account a comment window is pinned to: as listed, or
// one that carries its id until the list is there.
Account commentAccount(const QList<Account> &all, const QString &id);
// The first From account's address, for the Reply All exclusion.
Address selfAddress(const QList<Account> &all);

struct FromItem {
    QString accountId;
    QString label; // the address alone
    QString full;  // "Name <address>", the item's tooltip
};
struct FromList {
    QList<FromItem> items;
    int selected = 0;
    // Whether another account may be chosen: more than one, and not a
    // reply or forward whose account is among them.
    bool enabled = false;
};
// The From choice of a window: chosen is what the user picked ("" for
// nothing yet), preset the account the window was opened for, locked
// whether the window is a reply or a forward (fromLocked).
FromList fromList(const QList<Account> &accounts, const QString &chosen, const QString &preset, bool locked);
// A reply or a forward goes out from the account the original is in.
bool fromLocked(const composeprefill::ComposeContent &content);

// The window's title: a comment's, the subject, or "New Message".
QString windowTitle(const std::optional<DraftComment> &comment, const QString &subject, const Catalog &tr);

// Whether a window editing (draftId, replaces) edits draft: the same saved
// draft, or the same Drafts message taken over (Manager.FindDraft).
bool editsDraft(const QString &windowDraftId, const QString &windowReplaces, const Draft &draft);

} // namespace malachi::composerules
