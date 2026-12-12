// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/composerules.h"

#include "core/capabilities.h"
#include "core/jiratexts.h"
#include "core/listformat.h"
#include "core/readerformat.h"

namespace malachi::composerules {

namespace {

QString T(const char *msgid)
{
    return QString::fromUtf8(msgid);
}

// Go's unicode.IsSpace, IsControl or the Cf category.
bool blankRune(char32_t r)
{
    if (QChar::isSpace(r))
        return true;
    const QChar::Category c = QChar::category(r);
    return c == QChar::Other_Control || c == QChar::Other_Format;
}

// An issue whose comments may be public or internal: exactly those two.
bool allowsBoth(const IssueInfo &issue)
{
    bool pub = false;
    bool internal = false;
    for (const QString &v : issue.commentVisibilities) {
        if (v == QLatin1String(commentvisibility::Public))
            pub = true;
        else if (v == QLatin1String(commentvisibility::Internal))
            internal = true;
        else
            return false;
    }
    return pub && internal;
}

} // namespace

bool closesUnasked(const DraftState &d, Owner owner, bool comment, const QString &text)
{
    if (d.discard || owner == Owner::Board)
        return true;
    if (comment && emptyComment(text) && !d.ownTextPending)
        return true;
    return !d.dirty && !d.saving && !d.ownTextPending;
}

bool emptyComment(const QString &text)
{
    const QList<uint> runes = text.toUcs4();
    for (const uint r : runes) {
        if (!blankRune(r))
            return false;
    }
    return true;
}

bool deletesOnClose(const DraftState &d, Owner owner, bool comment, bool empty)
{
    return owner == Owner::Window && comment && empty && !d.discard && !d.draftId.isEmpty();
}

QString draftStatus(const DraftState &d, bool comment, bool placeholder, const Catalog &tr, const QLocale &locale)
{
    if (d.sending)
        return tr.t(T("Sending…"));
    // A comment is saved only against a crash, not as a draft the user
    // keeps: nothing to say about it but that it is being sent.
    if (comment)
        return QString();
    if (d.saving)
        return tr.t(T("Saving draft…"));
    if (d.dirty)
        return tr.t(T("Unsaved changes"));
    if (d.lastSaved.isValid())
        return tr.t(T("Draft saved %s"), {listformat::formatTime(tr, locale, d.lastSaved)});
    if (placeholder)
        return tr.t(T("Using placeholder account"));
    return QString();
}

QString bodyOf(const Draft &d)
{
    return d.htmlBody.isEmpty() ? d.textBody : d.htmlBody;
}

QString commentSaveFailure(SaveReason reason, const CallError &error, const Catalog &tr)
{
    if (reason == SaveReason::Autosave)
        return QString();
    return reading::rpcErrorText(tr.t(T("Sending")), error, tr);
}

QString blockedSummary(const BlockedContent &b, const Catalog &tr)
{
    const int n = b.remoteImages + b.remoteStyles + b.remoteFonts + b.scripts + b.forms + b.eventHandlers
        + b.dangerousUrls + b.embeddedFrames + b.trackingPixels;
    if (n == 0)
        return QString();
    return tr.n(T("%d unsafe element was removed from the message"),
                T("%d unsafe elements were removed from the message"), n, {n});
}

QString skippedSummary(int n, const Catalog &tr)
{
    if (n <= 0)
        return QString();
    // TRANSLATORS: %d is the number of files of the forwarded (or quoted) message that the new one lacks.
    return tr.n(T("%d attachment of the original could not be attached"),
                T("%d attachments of the original could not be attached"), n, {n});
}

const QStringList &commentFormats()
{
    static const QStringList formats = {
        QLatin1String(format::Bold),       QLatin1String(format::Italic),       QLatin1String(format::Code),
        QLatin1String(format::Link),       QLatin1String(format::BulletList),   QLatin1String(format::NumberedList),
        QLatin1String(format::Quote),      QLatin1String(format::Clear),
    };
    return formats;
}

bool commentAllows(const QString &format)
{
    return commentFormats().contains(format);
}

QList<VisibilityOption> visibilityOptions(const IssueInfo &issue, const Catalog &tr)
{
    if (!allowsBoth(issue))
        return {};
    return {
        // TRANSLATORS: a comment on a service-desk request that the customer reads too.
        {QLatin1String(commentvisibility::Public), tr.t(T("Reply to Customer"))},
        // TRANSLATORS: a comment on a service-desk request that only the team reads.
        {QLatin1String(commentvisibility::Internal), tr.t(T("Internal Note"))},
    };
}

QString selectedVisibility(const DraftComment &comment)
{
    if (comment.visibility == QLatin1String(commentvisibility::Internal) && allowsBoth(comment.issue))
        return QLatin1String(commentvisibility::Internal);
    return QLatin1String(commentvisibility::Public);
}

QString commentTitle(const QString &key, const Catalog &tr)
{
    // TRANSLATORS: title of the window that writes a comment; %s is an issue key such as "ITSD-42".
    return tr.t(T("Comment on %s"), {jira::clean(key)});
}

std::optional<CommentWindow> commentCompose(const Draft &draft, const Catalog &tr)
{
    if (!draft.comment)
        return std::nullopt;
    CommentWindow w;
    w.title = commentTitle(draft.comment->issue.key, tr);
    w.visibilities = visibilityOptions(draft.comment->issue, tr);
    w.visibility = selectedVisibility(*draft.comment);
    w.formats = commentFormats();
    return w;
}

QString sendProblem(const QString &text, const Catalog &tr)
{
    if (emptyComment(text))
        return tr.t(T("Write a comment first"));
    return QString();
}

QString chosenVisibility(const QList<VisibilityOption> &options, const QString &active)
{
    for (const VisibilityOption &o : options) {
        if (o.visibility == active)
            return o.visibility;
    }
    return QLatin1String(commentvisibility::Public);
}

std::optional<DraftComment> wireComment(const std::optional<DraftComment> &comment, const QString &visibility)
{
    if (!comment)
        return std::nullopt;
    DraftComment out;
    out.issue = comment->issue;
    out.visibility = visibility;
    return out;
}

QList<bool> restrictedToolbar(const QList<ToolItem> &items)
{
    QList<bool> shown(items.size(), false);
    qsizetype last = -1; // the last item shown
    for (qsizetype i = 0; i < items.size(); ++i) {
        const ToolItem &it = items.at(i);
        if (it.separator) {
            if (last >= 0 && !items.at(last).separator) {
                shown[i] = true;
                last = i;
            }
        } else if (it.format.isEmpty() || commentAllows(it.format)) {
            shown[i] = true;
            last = i;
        }
    }
    if (last >= 0 && items.at(last).separator)
        shown[last] = false;
    return shown;
}

Account placeholderAccount()
{
    Account a;
    a.id = QStringLiteral("acc_dummy");
    a.enabled = true;
    a.config.name = QStringLiteral("Placeholder");
    a.config.email = QStringLiteral("me@example.invalid");
    a.config.displayName = QStringLiteral("Malachi User");
    return a;
}

QList<Account> fromAccounts(const QList<Account> &all)
{
    const QList<Account> list = capabilities::composeAccounts(all);
    if (list.isEmpty())
        return {placeholderAccount()};
    return list;
}

bool isPlaceholder(const QList<Account> &all)
{
    return capabilities::composeAccounts(all).isEmpty();
}

bool knownAccount(const QList<Account> &all, const QString &id, Account *out)
{
    for (const Account &a : all) {
        if (a.id == id) {
            if (out)
                *out = a;
            return true;
        }
    }
    return false;
}

Account commentAccount(const QList<Account> &all, const QString &id)
{
    Account a;
    if (knownAccount(all, id, &a))
        return a;
    a = Account();
    a.id = id;
    a.enabled = true;
    a.config.kind = AccountKind::Jira;
    a.config.kindName = QStringLiteral("jira");
    a.capabilities = {QLatin1String(capability::Comment)};
    a.hasCapabilities = true;
    return a;
}

Address selfAddress(const QList<Account> &all)
{
    const Account a = fromAccounts(all).first();
    return Address{a.config.displayName, a.config.email};
}

FromList fromList(const QList<Account> &accounts, const QString &chosen, const QString &preset, bool locked)
{
    const QString selectedId = chosen.isEmpty() ? preset : chosen;
    FromList out;
    bool found = false;
    for (qsizetype i = 0; i < accounts.size(); ++i) {
        const Account &a = accounts.at(i);
        const QString name = a.config.displayName.isEmpty() ? a.config.name : a.config.displayName;
        FromItem item;
        item.accountId = a.id;
        item.full = listformat::formatAddress(Address{name, a.config.email});
        // Beside Send there is room for the address alone; the whole
        // identity is the item's tooltip.
        item.label = a.config.email.isEmpty() ? item.full : a.config.email;
        out.items.append(item);
        if (a.id == selectedId) {
            out.selected = int(i);
            found = true;
        }
    }
    out.enabled = accounts.size() > 1 && !(locked && found);
    return out;
}

bool fromLocked(const composeprefill::ComposeContent &content)
{
    return !content.inReplyTo.isEmpty() || !content.forwarding.isEmpty();
}

QString windowTitle(const std::optional<DraftComment> &comment, const QString &subject, const Catalog &tr)
{
    if (comment)
        return commentTitle(comment->issue.key, tr);
    const QString s = subject.trimmed();
    if (!s.isEmpty())
        return s;
    return tr.t(T("New Message"));
}

bool editsDraft(const QString &windowDraftId, const QString &windowReplaces, const Draft &draft)
{
    return (!draft.id.isEmpty() && windowDraftId == draft.id)
        || (!draft.replaces.isEmpty() && windowReplaces == draft.replaces);
}

} // namespace malachi::composerules
