// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "conversationpane.h"

#include "app/issuecards.h"
#include "app/translator.h"

#include "core/apimethods.h"
#include "core/apireading.h"
#include "core/attachmentrules.h"
#include "core/conversationchatlayout.h"
#include "core/conversationdrafts.h"
#include "core/conversationlayout.h"
#include "core/htmllinks.h"
#include "core/jiratexts.h"
#include "core/listformat.h"
#include "core/loadedmessage.h"
#include "core/quoted.h"
#include "core/readerformat.h"
#include "core/readercontroller.h"
#include "core/readerrules.h"
#include "core/rpcclient.h"

#include <QJsonObject>

#include <algorithm>
#include <cmath>

using namespace malachi;
using convview::ConversationController;

namespace {

QString keyOf(const char *prefix, const QString &id) {
    return QLatin1String(prefix) + id;
}

QString idOfKey(const QString &key) {
    const qsizetype colon = key.indexOf(QLatin1Char(':'));
    return colon < 0 ? QString() : key.mid(colon + 1);
}

// A face of the timeline's avatar: the initials of a name ("JD"), one
// letter of an address, "?" for nothing.
QString initials(const QString &name) {
    QString out;
    const QStringList words = name.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &w : words) {
        for (const QChar c : w) {
            if (c.isLetterOrNumber()) {
                out.append(c.toUpper());
                break;
            }
        }
        if (out.size() == 2)
            break;
    }
    return out.isEmpty() ? QStringLiteral("?") : out;
}

QVariantMap railMap(const convview::Rail &r) {
    return QVariantMap{{QStringLiteral("avatar"), r.marker == convview::Marker::Avatar},
                       {QStringLiteral("accent"), r.accent},
                       {QStringLiteral("above"), r.above},
                       {QStringLiteral("below"), r.below}};
}

QString recipientsLine(const QList<Address> &to, const QList<Address> &cc) {
    QStringList names;
    for (const Address &a : to)
        names.append(conversation::sender({a}));
    for (const Address &a : cc)
        names.append(conversation::sender({a}));
    names.removeAll(QString());
    return names.join(QStringLiteral(", "));
}

} // namespace

// One layout of the fan-out (conversation_fanout.go convLayout): the pane
// rebuilds its rows for the controller's changes, and shows or hides the
// layout.
class ConversationPane::Layout : public convview::ConversationLayout {
public:
    Layout(ConversationPane *pane, bool chat) : m_pane(pane), m_chat(chat) {}
    void changed(ConversationController::Change) override {}
    void loaded(const QString &, const reading::LoadedPtr &) override {}
    void setShown(bool on) override {
        if (!on) {
            // A hidden layout lets go of its web views and asks for nothing.
            if (m_chat) {
                m_pane->m_chatWeb.clear();
                m_pane->m_chatNear.clear();
            } else {
                m_pane->m_timelineWeb.clear();
                m_pane->m_timelineNear.clear();
            }
        }
    }
    bool pageBy(bool) override { return false; } // the view pages itself (pageTop)

private:
    ConversationPane *m_pane;
    bool m_chat;
};

ConversationPane::ConversationPane(const Wiring &wiring, QObject *parent)
    : QObject(parent), m_w(wiring),
      m_timeline(QVariantMap{{QStringLiteral("kind"), QString()},
                             {QStringLiteral("messageId"), QString()},
                             {QStringLiteral("sender"), QString()},
                             {QStringLiteral("initials"), QString()},
                             {QStringLiteral("rail"), QVariantMap()},
                             {QStringLiteral("unread"), false},
                             {QStringLiteral("sent"), false},
                             {QStringLiteral("mine"), false},
                             {QStringLiteral("date"), QString()},
                             {QStringLiteral("recipients"), QString()},
                             {QStringLiteral("recipientsOpen"), false},
                             {QStringLiteral("foldable"), false},
                             {QStringLiteral("folded"), false},
                             {QStringLiteral("snippet"), QString()},
                             {QStringLiteral("body"), QString()},
                             {QStringLiteral("placeholder"), false},
                             {QStringLiteral("hint"), QString()},
                             {QStringLiteral("html"), QString()},
                             {QStringLiteral("prefix"), QString()},
                             {QStringLiteral("web"), false},
                             {QStringLiteral("quoted"), QString()},
                             {QStringLiteral("quotedTip"), QString()},
                             {QStringLiteral("quotedShown"), false},
                             {QStringLiteral("attachments"), QVariantList()},
                             {QStringLiteral("canReply"), false},
                             {QStringLiteral("replyText"), QString()},
                             {QStringLiteral("canReplyAll"), false},
                             {QStringLiteral("canForward"), false},
                             {QStringLiteral("badges"), QStringList()},
                             {QStringLiteral("text"), QString()},
                             {QStringLiteral("draftBadge"), QString()},
                             {QStringLiteral("editLabel"), QString()},
                             {QStringLiteral("discardLabel"), QString()},
                             {QStringLiteral("invitation"), QVariantMap()},
                             {QStringLiteral("signature"), QVariantMap()},
                             {QStringLiteral("bulk"), QVariantMap()},
                             {QStringLiteral("pictures"), QVariantMap()},
                             {QStringLiteral("revision"), 0}}),
      m_chat(QVariantMap{{QStringLiteral("kind"), QString()},
                             {QStringLiteral("messageId"), QString()},
                             {QStringLiteral("side"), QString()},
                             {QStringLiteral("sender"), QString()},
                             {QStringLiteral("date"), QString()},
                             {QStringLiteral("dateTip"), QString()},
                             {QStringLiteral("text"), QString()},
                             {QStringLiteral("placeholder"), false},
                             {QStringLiteral("monospace"), false},
                             {QStringLiteral("wantsHtml"), false},
                             {QStringLiteral("html"), QString()},
                             {QStringLiteral("prefix"), QString()},
                             {QStringLiteral("web"), false},
                             {QStringLiteral("shortened"), false},
                             {QStringLiteral("attachments"), 0},
                             {QStringLiteral("meta"), QString()},
                             {QStringLiteral("accessible"), QString()},
                             {QStringLiteral("revision"), 0}}) {
    m_host = std::make_unique<convview::ListConversationHost>(m_w.list, m_w.client, m_w.cache);
    m_ctrl = std::make_unique<ConversationController>(m_host.get(), m_w.catalog);
    m_host->attach(m_ctrl.get());
    m_timelineLayout = std::make_unique<Layout>(this, false);
    m_chatLayout = std::make_unique<Layout>(this, true);
    m_fanout = std::make_unique<convview::ConversationFanout>(m_ctrl.get(), m_timelineLayout.get(),
                                                               m_chatLayout.get());
    m_fanout->onChange = [this](ConversationController::Change c) { onChange(c); };
    m_fanout->markRead = [this](const QStringList &ids) { armMarkRead(ids); };
    m_fanout->attach();
    m_fanout->showLayout(chat());
    // The fan-out tells the layouts of a body's news; the rows are built
    // here, so every news rebuilds them. A body that came changes which
    // cards have a live view (conversation_view.go updateLive after a
    // card's body loaded): the view reports its viewport again.
    connect(m_ctrl.get(), &ConversationController::loadedChanged, this, [this](const QString &) {
        rebuild();
        emit bodyLoaded();
    });
    // A variant of a body the reading pane or another card switched: the
    // card shows the entry the cache holds now (variantSwitched).
    connect(m_host.get(), &convview::ListConversationHost::variantSwitched, this, [this](const QString &id) {
        if (const reading::LoadedPtr lm = m_w.cache ? m_w.cache->find(id) : nullptr; lm && m_ctrl->member(id))
            m_ctrl->adopt(id, lm);
        rebuild();
    });
    m_host->onEditDraft = [this](const Draft &d) {
        if (d.id.isEmpty())
            return;
        ComposeParams p;
        p.kind = ComposeKind::Edit;
        p.accountId = d.accountId;
        p.draftId = d.id;
        emit m_w.actions->composeRequested(p);
    };
    m_host->onOpenMessage = [this](const MessageSummary &s) { m_w.actions->openMessage(s); };
    // A transition's spinner or result: the card is drawn again.
    if (m_w.issues) {
        connect(m_w.issues, &IssueCards::cardsChanged, this, [this] {
            const QVariantMap issue = issueCard();
            if (issue == m_issue)
                return;
            m_issue = issue;
            emit stateChanged();
        });
    }

    connect(m_w.settings, &Settings::conversationChatLayoutChanged, this, [this] {
        if (m_fanout->showLayout(chat())) {
            if (m_ctrl->model())
                emit opened(chat());
        }
        rebuild();
        emit layoutChanged();
        emit stateChanged();
        emit quickReplyChanged();
    });
    const auto again = [this] { rebuild(); };
    connect(m_w.settings, &Settings::conversationChatHtmlChanged, this, again);
    connect(m_w.settings, &Settings::conversationChatTruncateMineChanged, this, again);
    connect(m_w.settings, &Settings::conversationChatTruncateOthersChanged, this, again);

    m_markReadTimer.setSingleShot(true);
    connect(&m_markReadTimer, &QTimer::timeout, this, [this] {
        const QStringList ids = std::exchange(m_markReadIds, {});
        if (ids.isEmpty())
            return;
        if (m_markRead)
            m_markRead(ids);
        emit markReadRequested(ids);
    });
}

ConversationPane::~ConversationPane() {
    // The controller goes before its host and the fan-out's layouts.
    m_fanout.reset();
    m_ctrl.reset();
}

bool ConversationPane::chat() const {
    return m_w.settings->conversationChatLayout();
}

QString ConversationPane::toggleLabel() const {
    return conversation::chatToggleLabel(chat(), tr());
}

QString ConversationPane::toggleTooltip() const {
    return conversation::chatToggleTooltip(chat(), tr());
}

QString ConversationPane::subject() const {
    const conversation::Model *m = m_ctrl->model();
    if (!m || m->issue)
        return QString();
    for (const conversation::Item &item : m->items)
        if (item.kind == conversation::ItemKind::Message)
            return malachi::reading::subjectText(item.message.subject, tr());
    return QString();
}

QString ConversationPane::foldAllLabel() const {
    if (chat())
        return QString();
    return conversation::foldAllLabel(conversation::foldAllOffer(m_foldState), tr());
}

bool ConversationPane::foldAllExpands() const {
    return !chat() && conversation::foldAllOffer(m_foldState) == conversation::FoldAll::Expand;
}

double ConversationPane::columnWidth() const {
    return convview::cardWidth(m_paneWidth);
}

double ConversationPane::bubbleMax() const {
    return convview::chatBubbleMax(convview::chatColumn(m_paneWidth));
}

QString ConversationPane::replyLabel() const {
    return jira::replyLabel(false, tr());
}

QString ConversationPane::replyAllLabel() const {
    return tr().t(QStringLiteral("Reply All"));
}

QString ConversationPane::forwardLabel() const {
    return tr().t(QStringLiteral("Forward"));
}

QString ConversationPane::showMoreLabel() const {
    return conversation::chatShowMore(tr());
}

QString ConversationPane::loadingLabel() const {
    return tr().t(QStringLiteral("Loading…"));
}

QString ConversationPane::downloadPicturesLabel() const {
    return reading::downloadPicturesLabel(tr());
}

QString ConversationPane::account() const {
    return m_ctrl->account();
}

QString ConversationPane::rawThread() const {
    return m_ctrl->thread().isEmpty() ? QString() : m_w.list->state().rawThread(m_ctrl->thread());
}

void ConversationPane::retranslate() {
    rebuild();
    emit labelsChanged();
    emit layoutChanged();
    emit stateChanged();
}

// --- the selection --------------------------------------------------------------

bool ConversationPane::showSelection() {
    const bool on = m_host->showSelection();
    if (!on) {
        m_markReadTimer.stop();
        m_markReadIds.clear();
    }
    return on;
}

void ConversationPane::clear() {
    m_ctrl->clear();
    m_markReadTimer.stop();
    m_markReadIds.clear();
}

void ConversationPane::onChange(ConversationController::Change change) {
    const bool wasShown = m_shown;
    m_shown = change != ConversationController::Cleared && !m_ctrl->thread().isEmpty();
    m_loading = change == ConversationController::Loading;
    if (change == ConversationController::Loading || change == ConversationController::Cleared) {
        // Another conversation: the choices about this one's cards go.
        m_recipientsOpen.clear();
        m_timelineWeb.clear();
        m_timelineNear.clear();
        m_chatWeb.clear();
        m_chatNear.clear();
        m_governors.clear();
        m_documents.clear();
        m_reloads.clearBodies();
        m_markReadTimer.stop();
        m_markReadIds.clear();
        resetPictures();
    }
    rebuild();
    if (wasShown != m_shown)
        emit shownChanged();
    emit stateChanged();
    if (change == ConversationController::Opened)
        emit opened(chat());
    else if (change == ConversationController::Updated)
        emit updated();
    emit quickReplyChanged();
}

// conversation_host.go: the window's delayed mark-read of the members that
// opened the conversation.
void ConversationPane::armMarkRead(const QStringList &ids) {
    if (ids.isEmpty())
        return;
    m_markReadIds = ids;
    const int delay = m_w.settings->markReadDelay();
    m_markReadTimer.start(qMax(0, delay) * 1000);
}

// --- the rows -------------------------------------------------------------------

void ConversationPane::rebuild() {
    convview::chatExpandedScope(&m_expanded, &m_expandedScope, m_ctrl->thread());
    notePictures();
    rebuildTimeline();
    rebuildChat();
}

QString ConversationPane::dateOf(const QDateTime &t, bool compact) const {
    if (!t.isValid())
        return QString();
    if (compact) {
        const QDateTime now = m_w.clock ? m_w.clock() : QDateTime::currentDateTime();
        return listformat::formatDate(tr(), m_w.locale ? m_w.locale() : QLocale(), t, now);
    }
    return reading::formatDateTime(t, tr());
}

QString ConversationPane::documentFor(const QString &key, const QString &doc) {
    // A new document is measured from scratch (WebHeightGovernor.reset);
    // the view keeps the height it has until the first report.
    const auto it = m_documents.find(key);
    if (it == m_documents.end() || *it != doc) {
        m_documents.insert(key, doc);
        if (auto g = m_governors.find(key); g != m_governors.end())
            g->reset();
    }
    return doc;
}

QVariantMap ConversationPane::cardRow(const conversation::Item &it, const convview::Rail &rail, bool folded,
                                      bool foldable) const {
    const MessageSummary &s = it.message;
    const QString key = keyOf("m:", s.id);
    const bool compact = convview::compactDates(m_paneWidth);
    QVariantMap r{{QStringLiteral("key"), key},
                  {QStringLiteral("kind"), QStringLiteral("card")},
                  {QStringLiteral("messageId"), s.id},
                  {QStringLiteral("sender"), it.sender},
                  {QStringLiteral("initials"), initials(it.sender)},
                  {QStringLiteral("rail"), railMap(rail)},
                  {QStringLiteral("unread"), it.unread},
                  {QStringLiteral("sent"), it.sent},
                  {QStringLiteral("mine"), it.mine},
                  {QStringLiteral("date"), dateOf(s.date, compact)},
                  {QStringLiteral("foldable"), foldable},
                  {QStringLiteral("folded"), folded},
                  {QStringLiteral("snippet"), convview::clampText(s.snippet, 400)},
                  {QStringLiteral("prefix"), s.accountId + QLatin1Char('/') + s.id + QLatin1Char('/')}};

    const reading::LoadedPtr lm = m_ctrl->loaded(s.id);
    // The recipients: the summary's, the whole message's (Cc) once
    // message.get answered.
    const bool open = m_recipientsOpen.contains(s.id);
    r.insert(QStringLiteral("recipientsOpen"), open);
    if (open && lm && lm->msg)
        r.insert(QStringLiteral("recipients"), recipientsLine(lm->msg->to, lm->msg->cc));
    else
        r.insert(QStringLiteral("recipients"), recipientsLine(s.to, {}));

    QStringList badges;
    for (const QString &b : {it.internalLabel, it.via, it.edited}) {
        if (!b.isEmpty())
            badges.append(b);
    }
    r.insert(QStringLiteral("badges"), badges);

    const capabilities::Actions a = m_ctrl->actions(s);
    r.insert(QStringLiteral("canReply"), a.reply);
    r.insert(QStringLiteral("replyText"), jira::replyLabel(a.comment, tr()));
    r.insert(QStringLiteral("canReplyAll"), a.replyAll);
    r.insert(QStringLiteral("canForward"), a.forward);

    // The body.
    QString body, hint, html, quoted, quotedTip;
    bool placeholder = false;
    if (!lm || !lm->bodySettled()) {
        body = loadingLabel();
        placeholder = true;
    } else if (!lm->body && lm->err) {
        body = reading::bodyErrorText(*lm->err, tr());
        placeholder = true;
    } else if (lm->body) {
        if (reading::showsHtml(lm->body)) {
            const htmlview::FoldLabels labels{reading::quotedTextLabel(false, tr()),
                                              reading::quotedTextLabel(true, tr())};
            html = htmlview::compactDocument(htmlview::folded(lm->body->html, m_ctrl->quotedRevealed(s.id), labels), m_pageStyle);
        }
        // An HTML card shows its text too while no view shows the document
        // (far from the viewport, or no locked profile).
        body = reading::bodyText(lm->body.get(), tr());
        if (lm->body->htmlWithheld)
            hint = reading::withheldHint(tr());
    }
    const reading::QuotedOffer offer = reading::quotedOffer(lm.get());
    if (offer != reading::QuotedOffer::None) {
        quoted = reading::quotedDots;
        quotedTip = reading::quotedOfferLabel(offer, tr());
    }
    r.insert(QStringLiteral("body"), body);
    r.insert(QStringLiteral("placeholder"), placeholder);
    r.insert(QStringLiteral("hint"), hint);
    r.insert(QStringLiteral("html"), html.isEmpty() ? QString() : const_cast<ConversationPane *>(this)->documentFor(key, html));
    r.insert(QStringLiteral("web"), !html.isEmpty() && !folded && m_timelineWeb.contains(s.id));
    r.insert(QStringLiteral("quoted"), quoted);
    r.insert(QStringLiteral("quotedTip"), quotedTip);
    r.insert(QStringLiteral("quotedShown"), offer == reading::QuotedOffer::Hide);
    r.insert(QStringLiteral("revision"), m_reloads.revision(s.id));
    // The bar of the pictures kept on the mail server only
    // (conversation_card.go makePicturesBar, renderPicturesBar): its
    // sentence, and whether the download runs (the button waits).
    const reading::PicturesBarState pictures = reading::picturesBarStateFor(lm.get());
    r.insert(QStringLiteral("pictures"),
             pictures.visible ? QVariantMap{{QStringLiteral("text"), reading::picturesBarText(pictures, tr())},
                                            {QStringLiteral("loading"), pictures.loading}}
                              : QVariantMap());

    // The invitation card under the header row (conversation_card.go
    // renderInvitation): what ConversationCard.qml opens through the
    // calendar bridge, as ReaderController::invitation ({accountId,
    // messageId, loaded, card and partId with a calendar part}); a member
    // message.get has not answered for (or let go) keeps its card.
    QVariantMap invitation{{QStringLiteral("accountId"), s.accountId},
                           {QStringLiteral("messageId"), s.id},
                           {QStringLiteral("loaded"), bool(lm && lm->msg)}};
    if (lm && lm->msg && !lm->msg->invitationCard.isEmpty()) {
        invitation.insert(QStringLiteral("card"), lm->msg->invitationCard.toVariantMap());
        invitation.insert(QStringLiteral("partId"), lm->msg->invitationPartId);
    }
    r.insert(QStringLiteral("invitation"), invitation);

    // The signature badge under the header row (conversation_card.go
    // convCard.sig, signature.go shownSignature): as
    // ReaderController::signature, empty without a verdict.
    const QJsonObject sig = reading::shownSignature(s, lm.get());
    r.insert(QStringLiteral("signature"),
             sig.isEmpty() ? QVariantMap()
                           : QVariantMap{{QStringLiteral("accountId"), s.accountId},
                                         {QStringLiteral("messageId"), s.id},
                                         {QStringLiteral("from"), reading::signatureFrom(s, lm.get())},
                                         {QStringLiteral("summary"), sig.toVariantMap()}});

    // The strip of bulk mail (conversation_card.go renderBulk, bulk.go
    // bulkStripFor): as ReaderController::bulk, empty for personal mail;
    // the bulk-mail bridge draws it and acts on its button.
    r.insert(QStringLiteral("bulk"), reading::bulkRef(s, lm.get()));

    // The calendar part of the card shown gets no chip (shownCardPart, as
    // the chat's pill).
    QVariantList atts;
    if (lm && lm->msg) {
        const QList<Attachment> list = reading::chipAttachments(
            reading::tileAttachments(*lm->msg), lm->body.get(),
            convview::shownCardPart(*lm->msg, m_invitationShown.contains(s.id)));
        int index = 0;
        for (const Attachment &at : list) {
            // As the message view's tile: a part that cannot be had is
            // dimmed and does nothing.
            const reading::PartState st = reading::partState(at, lm->body.get(), tr());
            atts.append(QVariantMap{{QStringLiteral("index"), index++},
                                    {QStringLiteral("name"), reading::chipName(at, tr())},
                                    {QStringLiteral("size"), at.size > 0 ? reading::formatSize(at.size, tr()) : QString()},
                                    {QStringLiteral("enabled"), st.state == reading::PartAvailability::Local
                                                                    || st.state == reading::PartAvailability::Remote},
                                    {QStringLiteral("remote"), st.state == reading::PartAvailability::Remote},
                                    // Viewed in its own window on a click
                                    // (attachments.go buildChip, nested).
                                    {QStringLiteral("attachedMessage"), reading::attachedMessage(at)}});
        }
    }
    r.insert(QStringLiteral("attachments"), atts);
    return r;
}

QVariantList ConversationPane::bulkRefs() const {
    QVariantList out;
    const conversation::Model *m = m_ctrl->model();
    if (!m)
        return out;
    for (qsizetype i = m->items.size() - 1; i >= 0; --i) {
        const conversation::Item &it = m->items.at(i);
        if (it.kind != conversation::ItemKind::Message)
            continue;
        const reading::LoadedPtr lm = m_ctrl->loaded(it.message.id);
        const QVariantMap ref = reading::bulkRef(it.message, lm.get());
        if (!ref.isEmpty())
            out.append(ref);
    }
    return out;
}

QVariantMap ConversationPane::draftRow(const conversation::DraftCard &d, const convview::Rail &rail) const {
    const QString saved = d.draft.updatedAt.isValid()
                              ? conversation::draftSaved(dateOf(d.draft.updatedAt, true), tr())
                              : QString();
    QStringList badges{conversation::draftBadge(tr())};
    if (d.internal && !d.internalLabel.isEmpty())
        badges.append(d.internalLabel);
    return QVariantMap{{QStringLiteral("key"), keyOf("d:", d.draft.id)},
                       {QStringLiteral("kind"), QStringLiteral("draft")},
                       {QStringLiteral("messageId"), d.draft.id},
                       {QStringLiteral("sender"), d.sender},
                       {QStringLiteral("initials"), initials(d.sender)},
                       {QStringLiteral("rail"), railMap(rail)},
                       {QStringLiteral("mine"), true},
                       {QStringLiteral("date"), saved},
                       {QStringLiteral("body"), d.text},
                       {QStringLiteral("badges"), badges},
                       {QStringLiteral("draftBadge"), conversation::draftBadge(tr())},
                       {QStringLiteral("editLabel"), Translator::plain(conversation::draftEditLabel(tr()))},
                       {QStringLiteral("discardLabel"), Translator::plain(conversation::draftDiscardLabel(tr()))}};
}

// conversation_view.go apply: the items in the order shown, the draft
// cards right under what opened the conversation, each with its piece of
// the timeline, every card folded as the user or the default says.
void ConversationPane::rebuildTimeline() {
    QList<QVariantMap> rows;
    const conversation::Model *m = m_ctrl->model();
    const QVariantMap issue = issueCard();
    if (m) {
        const convview::Display display = convview::displayOrder(m->items);
        const QList<conversation::Item> &items = display.items;
        m_folds.show(m->thread);
        m_foldState = m_folds.state(items, display.opening);
        const QList<conversation::DraftCard> &drafts = m_ctrl->drafts();
        const int at = std::min(conversation::draftsFirst(display.root), int(items.size()));
        const QList<convview::Rail> rails = convview::rails(convview::withDrafts(items, at, int(drafts.size())));
        const auto putDrafts = [&] {
            for (int j = 0; j < drafts.size(); ++j)
                rows.append(draftRow(drafts.at(j), rails.value(at + j)));
        };
        const bool compact = convview::compactDates(m_paneWidth);
        for (int i = 0; i < items.size(); ++i) {
            if (i == at)
                putDrafts();
            const conversation::Item &it = items.at(i);
            const convview::Rail rail = rails.value(i >= at ? i + int(drafts.size()) : i);
            switch (it.kind) {
            case conversation::ItemKind::Truncated:
                rows.append(QVariantMap{{QStringLiteral("key"), QStringLiteral("t")},
                                        {QStringLiteral("kind"), QStringLiteral("truncated")},
                                        {QStringLiteral("rail"), railMap(rail)},
                                        {QStringLiteral("text"), it.text}});
                break;
            case conversation::ItemKind::Event:
                rows.append(QVariantMap{{QStringLiteral("key"), keyOf("e:", it.message.id)},
                                        {QStringLiteral("kind"), QStringLiteral("event")},
                                        {QStringLiteral("messageId"), it.message.id},
                                        {QStringLiteral("sender"), it.sender},
                                        {QStringLiteral("rail"), railMap(rail)},
                                        {QStringLiteral("date"), dateOf(it.message.date, compact)},
                                        {QStringLiteral("text"), it.eventText}});
                break;
            case conversation::ItemKind::Message: {
                const bool foldable = conversation::foldable(it);
                const bool folded = foldable && m_foldState.value(it.message.id);
                rows.append(cardRow(it, rail, folded, foldable));
                break;
            }
            }
        }
        if (at == items.size())
            putDrafts();
    } else {
        m_foldState.clear();
    }
    if (issue != m_issue)
        m_issue = issue;
    m_timeline.setRows(rows);
}

// conversation_issue.go convIssueSlot.show and conversationApplyIssue: the
// card of the conversation's issue over the stack (the issue it was built
// from, or the refreshed one a transition returned while that is still
// what the conversation shows), its key a link on the account's own site.
QVariantMap ConversationPane::issueCard() const {
    const conversation::Model *m = m_ctrl->model();
    const std::optional<jira::IssueSubject> subject = issueSubject();
    if (!m || !m->issue || !m_w.issues || !subject)
        return QVariantMap();
    const QString acc = subject->account;
    if (const std::optional<IssueInfo> &info = m_ctrl->issue(); info) {
        if (const std::optional<IssueInfo> after = m_w.issues->applied(acc, *info))
            return m_w.issues->conversationCard(conversation::issueCard(*after, nullptr, tr()), acc);
    }
    return m_w.issues->conversationCard(*m->issue, acc);
}

std::optional<jira::IssueSubject> ConversationPane::issueSubject() const {
    const conversation::Model *m = m_ctrl->model();
    if (!m || !m->issue)
        return std::nullopt;
    for (const conversation::Item &it : m->items) {
        if (it.kind != conversation::ItemKind::Truncated)
            return jira::subjectOf(it.message);
    }
    return std::nullopt;
}

QVariantMap ConversationPane::chatRow(const conversation::ChatRow &row) const {
    using conversation::ChatRowKind;
    using conversation::ChatSide;
    const QString side = row.side == ChatSide::Left ? QStringLiteral("left")
                         : row.side == ChatSide::Right ? QStringLiteral("right")
                                                       : QStringLiteral("center");
    const double column = convview::chatColumn(m_paneWidth);
    const bool compact = convview::chatCompactDates(column);
    QVariantMap r{{QStringLiteral("side"), side}};
    switch (row.kind) {
    case ChatRowKind::Truncated:
        r.insert(QStringLiteral("key"), QStringLiteral("t"));
        r.insert(QStringLiteral("kind"), QStringLiteral("truncated"));
        r.insert(QStringLiteral("text"), row.item.text);
        return r;
    case ChatRowKind::Event: {
        const MessageSummary &s = row.item.message;
        r.insert(QStringLiteral("key"), keyOf("e:", s.id));
        r.insert(QStringLiteral("kind"), QStringLiteral("event"));
        r.insert(QStringLiteral("messageId"), s.id);
        r.insert(QStringLiteral("text"), row.item.eventText);
        r.insert(QStringLiteral("meta"), convview::chatEventMeta(row.item.sender, dateOf(s.date, true)));
        r.insert(QStringLiteral("accessible"),
                 convview::chatAccessibleName({row.item.eventText, row.item.sender, dateOf(s.date, false)}));
        return r;
    }
    case ChatRowKind::Draft: {
        const conversation::DraftCard &d = row.draft;
        r.insert(QStringLiteral("key"), keyOf("d:", d.draft.id));
        r.insert(QStringLiteral("kind"), QStringLiteral("draft"));
        r.insert(QStringLiteral("messageId"), d.draft.id);
        r.insert(QStringLiteral("sender"), d.sender);
        r.insert(QStringLiteral("text"), conversation::bubbleText(d.text));
        r.insert(QStringLiteral("date"), conversation::draftBadge(tr()));
        // The sender, the Draft badge and when it was saved (showDate).
        r.insert(QStringLiteral("accessible"),
                 convview::chatAccessibleName({d.sender, conversation::draftBadge(tr()),
                                               d.draft.updatedAt.isValid()
                                                   ? conversation::draftSaved(dateOf(d.draft.updatedAt, true), tr())
                                                   : QString()}));
        // A draft's bubble is always shortened, opens on one click
        // (chatRowShortened, chatClickOpens).
        r.insert(QStringLiteral("shortened"),
                 convview::chatRowShortened(m_w.settings->conversationChatTruncateMine(),
                                            m_w.settings->conversationChatTruncateOthers(), m_expanded, row));
        return r;
    }
    case ChatRowKind::Bubble:
        break;
    }
    const MessageSummary &s = row.item.message;
    const QString key = keyOf("b:", s.id);
    const reading::LoadedPtr lm = m_ctrl->loaded(s.id);
    r.insert(QStringLiteral("key"), key);
    r.insert(QStringLiteral("kind"), QStringLiteral("bubble"));
    r.insert(QStringLiteral("messageId"), s.id);
    r.insert(QStringLiteral("sender"), row.item.sender);
    const QString full = dateOf(s.date, false), shortForm = dateOf(s.date, true);
    const convview::ChatDate date = convview::chatDateText(full, shortForm, compact);
    r.insert(QStringLiteral("date"), date.text);
    r.insert(QStringLiteral("dateTip"), date.tooltip);
    r.insert(QStringLiteral("accessible"), convview::chatAccessibleName({row.item.sender, full}));
    const convview::BubbleBody b = convview::bubbleBody(lm.get(), s.snippet, tr());
    r.insert(QStringLiteral("text"), b.text);
    r.insert(QStringLiteral("placeholder"), b.placeholder);
    r.insert(QStringLiteral("monospace"), convview::bubbleMonospace(lm.get(), false));
    const reading::BodyPtr html = convview::bubbleHtml(lm.get(), m_w.settings->conversationChatHtml());
    const bool web = html && m_chatWeb.contains(s.id);
    r.insert(QStringLiteral("wantsHtml"), bool(html));
    r.insert(QStringLiteral("html"),
             html ? const_cast<ConversationPane *>(this)->documentFor(key, htmlview::chatDocument(html->html, m_chatStyle))
                  : QString());
    r.insert(QStringLiteral("prefix"), s.accountId + QLatin1Char('/') + s.id + QLatin1Char('/'));
    r.insert(QStringLiteral("web"), web);
    r.insert(QStringLiteral("revision"), m_reloads.revision(s.id));
    r.insert(QStringLiteral("shortened"),
             convview::chatRowShortened(m_w.settings->conversationChatTruncateMine(),
                                        m_w.settings->conversationChatTruncateOthers(), m_expanded, row));
    const convview::BubbleAttachments att = convview::bubbleAttachmentBadge(s, lm.get(), m_invitationShown.contains(s.id));
    r.insert(QStringLiteral("attachments"), att.shown ? qMax(att.count, 1) : 0);
    return r;
}

void ConversationPane::rebuildChat() {
    QList<QVariantMap> rows;
    const conversation::Model *m = m_ctrl->model();
    m_rows = m ? conversation::chatRows(*m, m_ctrl->drafts()) : QList<conversation::ChatRow>();
    for (const conversation::ChatRow &row : std::as_const(m_rows))
        rows.append(chatRow(row));
    m_chat.setRows(rows);
}

// --- what the window does -------------------------------------------------------

void ConversationPane::toggleLayout() {
    m_w.settings->setConversationChatLayout(!chat());
}

// conversation_view.go foldAllClicked.
void ConversationPane::foldAll() {
    const conversation::Model *m = m_ctrl->model();
    const conversation::FoldAll offer = conversation::foldAllOffer(m_foldState);
    if (!m || offer == conversation::FoldAll::None || chat())
        return;
    const convview::Display display = convview::displayOrder(m->items);
    m_folds.setAll(display.items, conversation::foldAllFolded(offer));
    rebuild();
    emit stateChanged();
}

void ConversationPane::setFolded(const QString &id, bool folded) {
    if (!m_foldState.contains(id))
        return;
    m_folds.set(id, folded);
    rebuild();
    emit stateChanged();
}

void ConversationPane::toggleRecipients(const QString &id) {
    if (m_recipientsOpen.remove(id)) {
        rebuild();
        return;
    }
    m_recipientsOpen.insert(id);
    // The whole message tells the Cc.
    m_ctrl->needsBody(id, true);
    rebuild();
}

// remote.go downloadPictures, for a card: the reader's download (one per
// message, the chips wait with it), then the body in the variant and under
// the policy the card shows. The reader's own reload after a download
// stays away meanwhile (reloadAfterDownload: loadingPictures).
void ConversationPane::downloadPictures(const QString &id) {
    const std::optional<MessageSummary> s = m_ctrl->member(id);
    const reading::LoadedPtr lm = m_ctrl->loaded(id);
    if (!s || !lm || lm->loadingPictures || !m_w.client)
        return;
    const QString acc = s->accountId;
    lm->loadingPictures = true;
    rebuild();
    QPointer<ConversationPane> self(this);
    const auto failedWith = [self, lm](const CallError &error) {
        lm->loadingPictures = false;
        if (!self)
            return;
        if (self->m_w.toast)
            self->m_w.toast(reading::rpcErrorText(self->tr().t(QStringLiteral("Downloading the pictures")), error, self->tr()));
        self->rebuild();
    };
    const auto bodyAgain = [self, acc, id, lm, failedWith] {
        if (!self || !self->m_w.client) {
            lm->loadingPictures = false;
            return;
        }
        const bool quoted = lm->quotedShown;
        self->m_w.client->call(
            self, QString::fromLatin1(method::MessageBody), reading::bodyParams(acc, id, quoted, reading::picturesPolicy(*lm)),
            [self, id, lm, quoted, failedWith](const CallResult &r) {
                MessageBody body;
                if (!r.ok || !MessageBody::fromJson(r.result, &body)) {
                    CallError error = r.error;
                    if (r.ok)
                        error.kind = CallError::Kind::Protocol;
                    failedWith(error);
                    return;
                }
                lm->loadingPictures = false;
                lm->store(std::make_shared<const MessageBody>(body), quoted, true);
                if (self)
                    self->messageRefreshed(id);
            },
            reading::RemoteTimeoutMs);
    };
    if (!m_w.download) {
        failedWith(CallError{});
        return;
    }
    m_w.download(acc, id, [bodyAgain, failedWith](const CallError &error) {
        if (error.kind != CallError::Kind::None) {
            failedWith(error);
            return;
        }
        bodyAgain();
    });
}

void ConversationPane::notePictures() {
    const conversation::Model *m = m_ctrl->model();
    if (!m)
        return;
    for (const conversation::Item &it : m->items) {
        if (it.kind != conversation::ItemKind::Message)
            continue;
        const reading::LoadedPtr lm = m_ctrl->loaded(it.message.id);
        if (lm && m_reloads.note(it.message.id, lm->body))
            dropFailedPictures(it.message.accountId, it.message.id);
    }
}

void ConversationPane::dropFailedPictures(const QString &accountId, const QString &id) {
    const QString prefix = accountId + QLatin1Char('/') + id + QLatin1Char('/');
    for (auto it = m_pictureAnswers.begin(); it != m_pictureAnswers.end();) {
        if (!it->ok && it.key().startsWith(prefix))
            it = m_pictureAnswers.erase(it);
        else
            ++it;
    }
}

void ConversationPane::messageRefreshed(const QString &id) {
    if (const reading::LoadedPtr lm = m_w.cache ? m_w.cache->find(id) : nullptr; lm && m_ctrl->member(id))
        m_ctrl->adopt(id, lm);
    rebuild();
}

void ConversationPane::setInvitationShown(const QString &id, bool shown) {
    if (id.isEmpty() || m_invitationShown.contains(id) == shown)
        return;
    if (shown)
        m_invitationShown.insert(id);
    else
        m_invitationShown.remove(id);
    rebuild();
}

void ConversationPane::toggleQuoted(const QString &id) {
    const reading::LoadedPtr lm = m_ctrl->loaded(id);
    if (!lm)
        return;
    const reading::QuotedOffer offer = reading::quotedOffer(lm.get());
    if (offer == reading::QuotedOffer::None)
        return;
    m_ctrl->setQuoted(id, !lm->quotedShown, m_recipientsOpen.contains(id));
    rebuild();
}

QString ConversationPane::attachmentHandle(const QString &id, int index) const {
    const reading::LoadedPtr lm = m_ctrl->loaded(id);
    const std::optional<MessageSummary> s = m_ctrl->member(id);
    if (!m_w.attachmentHandle || !lm || !lm->msg || !s || index < 0)
        return QString();
    // The chips as the card lists them (cardRow).
    const QList<Attachment> list = reading::chipAttachments(
        reading::tileAttachments(*lm->msg), lm->body.get(),
        convview::shownCardPart(*lm->msg, m_invitationShown.contains(id)));
    if (index >= list.size())
        return QString();
    const Attachment &at = list.at(index);
    const reading::PartState st = reading::partState(at, lm->body.get(), tr());
    if (st.state != reading::PartAvailability::Local && st.state != reading::PartAvailability::Remote)
        return QString();
    MessageSummary message = *s;
    if (message.accountId.isEmpty())
        message.accountId = lm->msg->accountId;
    return m_w.attachmentHandle(message, at, st.state == reading::PartAvailability::Remote);
}

void ConversationPane::openCard(const QString &key) {
    if (key.startsWith(QLatin1String("d:"))) {
        editDraft(idOfKey(key));
        return;
    }
    convview::activate(*m_ctrl, convview::cardActivation(*m_ctrl, idOfKey(key)));
}

void ConversationPane::reply(const QString &id, const QString &kind) {
    ComposeKind k;
    if (kind == QLatin1String("reply"))
        k = ComposeKind::Reply;
    else if (kind == QLatin1String("replyAll"))
        k = ComposeKind::ReplyAll;
    else if (kind == QLatin1String("forward"))
        k = ComposeKind::Forward;
    else
        return;
    const std::optional<MessageSummary> s = m_ctrl->member(id);
    if (!s)
        return;
    const capabilities::Actions a = m_ctrl->actions(*s);
    if ((k == ComposeKind::Reply && !a.reply) || (k == ComposeKind::ReplyAll && !a.replyAll)
        || (k == ComposeKind::Forward && !a.forward))
        return;
    m_w.actions->openCompose(k, id);
}

const conversation::DraftCard *ConversationPane::draftOf(const QString &draftId) const {
    for (const conversation::DraftCard &d : m_ctrl->drafts()) {
        if (d.draft.id == draftId)
            return &d;
    }
    return nullptr;
}

void ConversationPane::editDraft(const QString &draftId) {
    if (const conversation::DraftCard *d = draftOf(draftId))
        m_host->editDraft(d->draft);
}

// conversation_draft.go discardThreadDraft: after the question,
// draft.delete; notify.draftsChanged takes the card away.
void ConversationPane::discardDraft(const QString &draftId) {
    const conversation::DraftCard *d = draftOf(draftId);
    if (!d)
        return;
    const Draft draft = d->draft;
    if (m_raiseDraft && m_raiseDraft(draft))
        return; // a compose window edits it: that window's to discard
    m_w.actions->discardThreadDraft(conversation::discardQuestion(tr()), conversation::draftDiscardLabel(tr()), draft);
}

void ConversationPane::activateLink(const QString &id, const QString &uri) {
    const reading::LoadedPtr lm = m_ctrl->loaded(id);
    QList<htmlview::BodyLink> links;
    if (lm && lm->body) {
        for (const Link &l : lm->body->links)
            links.append({l.text, l.href});
    }
    const htmlview::LinkDecision d = htmlview::decideLink(uri, links, tr());
    switch (d.kind) {
    case htmlview::LinkDecision::Kind::Refuse:
        break;
    case htmlview::LinkDecision::Kind::Compose:
        emit composeRequested(d.uri);
        break;
    case htmlview::LinkDecision::Kind::Open:
        emit openUrlRequested(d.uri);
        break;
    case htmlview::LinkDecision::Kind::Ask:
        emit linkQuestion(d.uri, d.heading, d.body, d.cancelLabel, d.openLabel);
        break;
    }
}

std::optional<conversation::ChatRow> ConversationPane::chatRowOf(const QString &key) const {
    const QString id = idOfKey(key);
    for (const conversation::ChatRow &r : m_rows) {
        if (r.kind == conversation::ChatRowKind::Draft && key.startsWith(QLatin1String("d:")) && r.draft.draft.id == id)
            return r;
        if (r.kind == conversation::ChatRowKind::Bubble && key.startsWith(QLatin1String("b:"))
            && r.item.message.id == id)
            return r;
    }
    return std::nullopt;
}

// conversation_chat_row.go: one click on a bubble opens a shortened one, a
// draft opens for editing.
void ConversationPane::chatClick(const QString &key) {
    const std::optional<conversation::ChatRow> row = chatRowOf(key);
    if (!row)
        return;
    if (convview::chatClickOpens(*row)) {
        convview::chatActivate(*m_ctrl, *row);
        return;
    }
    const bool shortened = convview::chatRowShortened(m_w.settings->conversationChatTruncateMine(),
                                                      m_w.settings->conversationChatTruncateOthers(), m_expanded, *row);
    if (shortened && convview::chatExpandRow(&m_expanded, *row))
        rebuildChat();
}

void ConversationPane::chatActivate(const QString &key) {
    if (const std::optional<conversation::ChatRow> row = chatRowOf(key))
        convview::chatActivate(*m_ctrl, *row);
}

// --- what the view reports ------------------------------------------------------

void ConversationPane::setPaneWidth(double width) {
    if (width == m_paneWidth)
        return;
    const bool compact = convview::compactDates(m_paneWidth);
    const bool chatCompact = convview::chatCompactDates(convview::chatColumn(m_paneWidth));
    m_paneWidth = width;
    emit widthChanged();
    if (compact != convview::compactDates(width) || chatCompact != convview::chatCompactDates(convview::chatColumn(width)))
        rebuild();
}

// conversation_view.go updateLive.
void ConversationPane::timelineViewport(const QVariantList &frames, double top, double bottom) {
    if (!m_ctrl->model() || chat())
        return;
    QList<convview::Span> spans;
    QList<bool> html;
    QStringList ids;
    for (const QVariant &v : frames) {
        const QVariantMap f = v.toMap();
        const QString key = f.value(QStringLiteral("key")).toString();
        if (!key.startsWith(QLatin1String("m:")))
            continue;
        const QString id = idOfKey(key);
        if (m_foldState.value(id))
            continue; // no body, no view while folded
        ids.append(id);
        spans.append(convview::spanOf(f.value(QStringLiteral("top")).toDouble(), f.value(QStringLiteral("bottom")).toDouble()));
        const reading::LoadedPtr lm = m_ctrl->loaded(id);
        html.append(lm && reading::showsHtml(lm->body));
    }
    const convview::Live live = convview::liveCards(spans, html, convview::spanOf(top, bottom), convview::LiveScreens,
                                                    convview::MaxLiveWebViews);
    QSet<QString> web, near;
    for (int i = 0; i < ids.size(); ++i) {
        if (live.web.contains(i))
            web.insert(ids.at(i));
        if (live.near.contains(i)) {
            near.insert(ids.at(i));
            const std::optional<MessageSummary> s = m_ctrl->member(ids.at(i));
            m_ctrl->needsBody(ids.at(i), m_recipientsOpen.contains(ids.at(i)) || (s && s->hasAttachments));
        }
    }
    m_fanout->near(m_timelineLayout.get(), near);
    if (web != m_timelineWeb || near != m_timelineNear) {
        m_timelineWeb = web;
        m_timelineNear = near;
        rebuildTimeline();
    }
}

// conversation_chat.go updateNear.
void ConversationPane::chatViewport(const QVariantList &frames, double top, double bottom) {
    if (!m_ctrl->model() || !chat())
        return;
    QStringList ids;
    QList<convview::Span> spans;
    QList<bool> html;
    for (const QVariant &v : frames) {
        const QVariantMap f = v.toMap();
        const QString key = f.value(QStringLiteral("key")).toString();
        // Only the bubbles of messages have bodies.
        if (!key.startsWith(QLatin1String("b:")))
            continue;
        const QString id = idOfKey(key);
        ids.append(id);
        spans.append(convview::spanOf(f.value(QStringLiteral("top")).toDouble(), f.value(QStringLiteral("bottom")).toDouble()));
        const reading::LoadedPtr lm = m_ctrl->loaded(id);
        html.append(bool(convview::bubbleHtml(lm.get(), m_w.settings->conversationChatHtml())));
    }
    const convview::ChatLiveSet live = convview::chatLive(m_ctrl.get(), ids, spans, html, convview::spanOf(top, bottom));
    m_fanout->near(m_chatLayout.get(), live.near);
    if (live.web != m_chatWeb || live.near != m_chatNear) {
        m_chatWeb = live.web;
        m_chatNear = live.near;
        rebuildChat();
    }
}

double ConversationPane::reportHeight(const QString &key, int css, bool followsView, bool widthChanged) {
    if (css < 0)
        return -1;
    convview::WebHeightGovernor &g = m_governors[key];
    if (widthChanged)
        g.widthChanged();
    const std::optional<double> h = g.report(css, followsView);
    return h ? *h : -1;
}

double ConversationPane::appliedHeight(const QString &key) const {
    const auto it = m_governors.constFind(key);
    if (it == m_governors.constEnd())
        return -1;
    const std::optional<double> h = it->applied();
    return h ? *h : -1;
}

bool ConversationPane::fits(const QString &key) const {
    const auto it = m_governors.constFind(key);
    return it != m_governors.constEnd() && it->fits();
}

double ConversationPane::pageTop(double from, bool up, double viewport, double document) const {
    // The overlap of the list's Space: a line of the previous page stays.
    return convview::pageTop(from, up, viewport, document, 40);
}

void ConversationPane::setChatStyle(bool dark, const QColor &text, const QColor &link, const QString &font, double px) {
    htmlview::ChatStyle s;
    s.dark = dark;
    s.text = {quint8(text.red()), quint8(text.green()), quint8(text.blue())};
    s.link = {quint8(link.red()), quint8(link.green()), quint8(link.blue())};
    s.font = font;
    s.fontPx = px;
    if (s.dark == m_chatStyle.dark && s.text.css() == m_chatStyle.text.css() && s.link.css() == m_chatStyle.link.css()
        && s.font == m_chatStyle.font && s.fontPx == m_chatStyle.fontPx)
        return;
    m_chatStyle = s;
    rebuildChat();
}

void ConversationPane::setPageStyle(bool dark, const QColor &back, const QColor &text, const QColor &link,
                                    const QString &font, double fontPx) {
    const auto colour = [](const QColor &c) { return htmlview::Colour{quint8(c.red()), quint8(c.green()), quint8(c.blue())}; };
    htmlview::PageStyle s;
    s.dark = dark;
    s.back = colour(back);
    s.text = colour(text);
    s.link = colour(link);
    s.font = font;
    s.fontPx = font.isEmpty() ? 0 : fontPx;
    if (s.dark == m_pageStyle.dark && s.back.css() == m_pageStyle.back.css() && s.text.css() == m_pageStyle.text.css()
        && s.link.css() == m_pageStyle.link.css() && s.font == m_pageStyle.font
        && s.fontPx == m_pageStyle.fontPx)
        return;
    m_pageStyle = s;
    rebuild();
}

int ConversationPane::previewHeight(double lineHeight) const {
    return convview::chatPreviewHeight(lineHeight);
}

// --- pictures -------------------------------------------------------------------

bool ConversationPane::showsMessage(const QString &accountId, const QString &messageId) const {
    if (!m_shown || accountId != m_ctrl->account())
        return false;
    const std::optional<MessageSummary> s = m_ctrl->member(messageId);
    return s && s->accountId == accountId;
}

void ConversationPane::fetchPicture(const QString &url, PictureDone done) {
    htmlview::PartReference ref;
    if (!htmlview::resolveCidUrl(url, &ref) || !m_w.client || !showsMessage(ref.accountId, ref.messageId)) {
        done(false, QString(), QByteArray());
        return;
    }
    // One call for a part however many documents (a card and its bubble)
    // name it, the answer kept, and at most a few calls at a time
    // (readercontroller.cpp, scheme.go): a document naming hundreds of
    // parts asks for them one batch after another, none refused.
    const QString key = ref.accountId + QLatin1Char('/') + ref.messageId + QLatin1Char('/') + ref.partId;
    if (const auto answered = m_pictureAnswers.constFind(key); answered != m_pictureAnswers.constEnd()) {
        const PictureAnswer answer = *answered;
        QTimer::singleShot(0, this, [done, answer] { done(answer.ok, answer.type, answer.data); });
        return;
    }
    if (auto waiting = m_pictureWaiters.find(key); waiting != m_pictureWaiters.end()) {
        waiting->append(std::move(done));
        return;
    }
    if (m_pictureWaiters.size() + m_pictureAnswers.size() >= ReaderController::MaxPictureParts) {
        done(false, QString(), QByteArray());
        return;
    }
    m_pictureWaiters.insert(key, {std::move(done)});
    m_pictureQueue.append(key);
    pumpPictures();
}

void ConversationPane::pumpPictures() {
    while (m_pictureCalls < ReaderController::MaxPictureCalls && !m_pictureQueue.isEmpty()) {
        const QString key = m_pictureQueue.takeFirst();
        if (!m_pictureWaiters.contains(key))
            continue;
        const QStringList parts = key.split(QLatin1Char('/'));
        if (!m_w.client || parts.size() != 3) {
            pictureAnswered(key, PictureAnswer{});
            continue;
        }
        ++m_pictureCalls;
        const quint64 epoch = m_pictureEpoch;
        QPointer<ConversationPane> self(this);
        m_w.client->call(
            this, QString::fromLatin1(method::MessagePart), messagePartParams(parts.at(0), parts.at(1), parts.at(2)),
            [self, epoch, key](const CallResult &r) {
                if (!self || epoch != self->m_pictureEpoch)
                    return; // of a conversation that is gone; its waiters were answered
                --self->m_pictureCalls;
                PictureAnswer answer;
                MessagePart part;
                if (r.ok && MessagePart::fromJson(r.result, &part) && htmlview::pictureAnswer(part.contentType)) {
                    answer.ok = true;
                    answer.type = part.contentType;
                    answer.data = part.data;
                }
                self->pictureAnswered(key, answer);
                if (self && epoch == self->m_pictureEpoch)
                    self->pumpPictures();
            },
            htmlview::CidTimeoutMs);
    }
}

void ConversationPane::pictureAnswered(const QString &key, const PictureAnswer &answer) {
    const QList<PictureDone> waiters = m_pictureWaiters.take(key);
    if (!answer.ok || m_pictureBytes + answer.data.size() <= ReaderController::MaxPictureCacheBytes) {
        m_pictureAnswers.insert(key, answer);
        m_pictureBytes += answer.data.size();
    }
    for (const PictureDone &done : waiters)
        done(answer.ok, answer.type, answer.data);
}

void ConversationPane::resetPictures() {
    ++m_pictureEpoch;
    m_pictureCalls = 0;
    m_pictureQueue.clear();
    m_pictureAnswers.clear();
    m_pictureBytes = 0;
    // The documents that asked are gone with the conversation.
    const QHash<QString, QList<PictureDone>> waiters = std::exchange(m_pictureWaiters, {});
    for (const QList<PictureDone> &list : waiters) {
        for (const PictureDone &done : list)
            done(false, QString(), QByteArray());
    }
}

double ConversationPane::anchoredTop(double itemTop, double offset, double document, double viewport) const {
    return convview::anchoredTop(itemTop, offset, document, viewport);
}

void ConversationPane::chatMeasure(double top, double viewport, double document) {
    m_chatScroll.measure(top, viewport, document);
}

bool ConversationPane::chatAtEnd(double top, double viewport, double document) const {
    return convview::chatAtEnd(top, viewport, document);
}

int ConversationPane::frozenHeight(bool wantsHtml, bool web, double applied) const {
    return convview::bubbleFrozenHeight(wantsHtml, web, applied >= 0, int(std::lround(applied)));
}

int ConversationPane::shownHeight(double applied, int preview, bool shortened) const {
    return convview::chatShownHeight(int(std::lround(applied)), preview, shortened);
}

bool ConversationPane::htmlOverflows(double applied, int preview, bool shortened) const {
    return convview::chatHtmlOverflows(applied >= 0, int(std::lround(applied)), preview, shortened);
}
