// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The conversation view of the reading pane as the window binds to it
// (`conversation`): the window's half of ui/internal/window
// conversation_host.go, conversation_view.go, conversation_card.go,
// conversation_draft.go, conversation_chat.go and conversation_chat_row.go,
// over the cores of stage Q4a (core/conversationcontroller.h,
// conversationlisthost.h, conversationlayout.h, conversationchatlayout.h,
// webheightgovernor.h). The rules are the core's; this object turns the
// controller's model into two lists of rows a QML view draws (the
// timeline's cards and the chat's bubbles), keyed so that a card keeps its
// delegate (and its web view) while the conversation changes around it,
// and takes back what the view reports: the frames of the cards near the
// viewport, the heights of their documents, and the user's clicks.
//
// Every string of a row is plain text; the only HTML is a row's `html`,
// a document built here from the sanitiser's output by the core's
// htmlview builders, for the locked view only.

#include "keyedmodel.h"

#include "core/actionscontroller.h"
#include "core/catalog.h"
#include "core/conversationchat.h"
#include "core/conversationchatlayout.h"
#include "core/conversationcontroller.h"
#include "core/conversationfold.h"
#include "core/conversationlisthost.h"
#include "core/htmldocument.h"
#include "core/issueactions.h"
#include "core/listcontroller.h"
#include "core/settings.h"
#include "core/webheightgovernor.h"

#include <QColor>
#include <QHash>
#include <QLocale>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>
#include <memory>
#include <optional>

class IssueCards;

namespace malachi {
class RpcClient;
namespace reading {
class MessageCache;
}
} // namespace malachi

class ConversationPane : public QObject {
    Q_OBJECT
    // A conversation is on show (a conversation row is the one selected).
    Q_PROPERTY(bool shown READ shown NOTIFY shownChanged)
    // Its members are on their way (the spinner).
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    // The chat layout shows (conversation-chat-layout), its toggle's label
    // and tooltip (conversation.ChatToggleLabel).
    Q_PROPERTY(bool chat READ chat NOTIFY layoutChanged)
    Q_PROPERTY(QString toggleLabel READ toggleLabel NOTIFY layoutChanged)
    Q_PROPERTY(QString toggleTooltip READ toggleTooltip NOTIFY layoutChanged)
    // Collapse All / Expand All above the timeline; "" when there is no
    // such button (fewer than two cards fold, or the chat shows).
    Q_PROPERTY(QString foldAllLabel READ foldAllLabel NOTIFY stateChanged)
    // The conversation's subject over its cards, as the reading pane shows
    // a message's (the first message's; "" while loading and over an issue,
    // whose card carries its own).
    Q_PROPERTY(QString subject READ subject NOTIFY stateChanged)
    // That button offers Expand All (every card is folded): its glyph as
    // an icon.
    Q_PROPERTY(bool foldAllExpands READ foldAllExpands NOTIFY stateChanged)
    // The issue card of a Jira conversation, as IssueCards::cardMap draws
    // it (qml/IssueCard.qml); empty for mail.
    Q_PROPERTY(QVariantMap issue READ issue NOTIFY stateChanged)
    // The rows of the two layouts.
    Q_PROPERTY(QObject *timeline READ timeline CONSTANT)
    Q_PROPERTY(QObject *chatRows READ chatRows CONSTANT)
    // The column's width and whether the dates are short
    // (conversation_layout.go cardWidth, compactDates).
    Q_PROPERTY(double columnWidth READ columnWidth NOTIFY widthChanged)
    Q_PROPERTY(double bubbleMax READ bubbleMax NOTIFY widthChanged)
    // Labels of the cards' buttons.
    Q_PROPERTY(QString replyLabel READ replyLabel NOTIFY labelsChanged)
    Q_PROPERTY(QString replyAllLabel READ replyAllLabel NOTIFY labelsChanged)
    Q_PROPERTY(QString forwardLabel READ forwardLabel NOTIFY labelsChanged)
    Q_PROPERTY(QString showMoreLabel READ showMoreLabel NOTIFY labelsChanged)
    Q_PROPERTY(QString loadingLabel READ loadingLabel NOTIFY labelsChanged)
    // The button of a card's pictures bar (window.blp pictures_bar).
    Q_PROPERTY(QString downloadPicturesLabel READ downloadPicturesLabel NOTIFY labelsChanged)

public:
    struct Wiring {
        malachi::ListController *list = nullptr;
        malachi::RpcClient *client = nullptr;
        malachi::reading::MessageCache *cache = nullptr;
        malachi::Settings *settings = nullptr;
        malachi::ActionsController *actions = nullptr;
        const malachi::Catalog *catalog = nullptr;
        std::function<QLocale()> locale;
        std::function<QDateTime()> clock;
        // A handle of a member's attachment (ReaderController::partHandle),
        // which the reader opens, previews, saves and lists the menu of.
        std::function<QString(const malachi::MessageSummary &, const malachi::Attachment &, bool remote)> attachmentHandle;
        // The issue cards of the window (the conversation's card, its
        // Change Status menu); none: no card is drawn.
        IssueCards *issues = nullptr;
        // message.download of a member (ReaderController::downloadMessage,
        // which joins a download of it already running and shows the wait
        // on the chips); none: a card's Download Pictures fails.
        std::function<void(const QString &accountId, const QString &id,
                           std::function<void(const malachi::CallError &)> done)>
            download;
        // A sentence for the window's toast (a failed Download Pictures).
        std::function<void(const QString &)> toast;
    };

    explicit ConversationPane(const Wiring &wiring, QObject *parent = nullptr);
    ~ConversationPane() override;

    // The list's selection moved: true when a conversation shows now.
    bool showSelection();
    void clear();
    // The catalog changed (the language).
    void retranslate();

    bool shown() const { return m_shown; }
    bool loading() const { return m_loading; }
    bool chat() const;
    QString toggleLabel() const;
    QString toggleTooltip() const;
    QString foldAllLabel() const;
    QString subject() const;
    bool foldAllExpands() const;
    QVariantMap issue() const { return m_issue; }
    // conversation_issue.go conversationIssueSubject: what the Change
    // Status menu of the conversation's card acts on, the issue of the
    // first member shown.
    std::optional<malachi::jira::IssueSubject> issueSubject() const;
    QObject *timeline() { return &m_timeline; }
    QObject *chatRows() { return &m_chat; }
    KeyedModel *timelineModel() { return &m_timeline; }
    KeyedModel *chatModel() { return &m_chat; }
    double columnWidth() const;
    double bubbleMax() const;
    QString replyLabel() const;
    QString replyAllLabel() const;
    QString forwardLabel() const;
    QString showMoreLabel() const;
    QString loadingLabel() const;
    QString downloadPicturesLabel() const;

    malachi::convview::ConversationController *controller() { return m_ctrl.get(); }
    malachi::convview::ListConversationHost *host() { return m_host.get(); }
    // The conversation's account and its thread as the daemon names it
    // ("" while none shows).
    QString account() const;
    QString rawThread() const;
    // Whether the pane shows message id of account (a member, a sent card):
    // its pictures may be asked for.
    bool showsMessage(const QString &accountId, const QString &messageId) const;
    // The pictures of the cards and bubbles (malachi-cid:), asked of the
    // daemon (message.part) for a message the pane shows, and only a
    // picture is answered.
    void fetchPicture(const QString &url, std::function<void(bool ok, const QString &type, const QByteArray &data)> done);

    // --- what the window does
    Q_INVOKABLE void toggleLayout();
    Q_INVOKABLE void foldAll();
    Q_INVOKABLE void setFolded(const QString &id, bool folded);
    Q_INVOKABLE void toggleRecipients(const QString &id);
    Q_INVOKABLE void toggleQuoted(const QString &id);
    // A card's attachment chip (conversation_card.go renderChips, the
    // message view's tiles): its handle for the reader (previewHandle,
    // attachmentMenu, openHandle, saveHandle); "" for a chip that is not
    // enabled or no longer there.
    Q_INVOKABLE QString attachmentHandle(const QString &id, int index) const;
    // A card's Download Pictures (conversation_card.go c.mv.pictures,
    // remote.go downloadPictures): the member is downloaded, its body asked
    // for again; the card shows the wait from the click on, and its view
    // loads the page anew once the pictures are in.
    Q_INVOKABLE void downloadPictures(const QString &id);
    // message.get of member id answered again (notify.signaturesChanged,
    // ReaderController::messageRefreshed): its card shows the new verdict.
    void messageRefreshed(const QString &id);
    // The bulk-mail strips of the members (reading::bulkRef), newest
    // first: the window's Unsubscribe key acts on the first whose strip
    // has the button (GTK has the cards' buttons only).
    Q_INVOKABLE QVariantList bulkRefs() const;
    // A card's invitation card shows (its mode is not "none") or went:
    // its calendar part gets no chip while it shows (shownCardPart).
    Q_INVOKABLE void setInvitationShown(const QString &id, bool shown);
    // A double click on a card's header (or Enter on it): the message in a
    // window of its own, a draft in the compose window.
    Q_INVOKABLE void openCard(const QString &key);
    // The card's Reply (Comment), Reply All, Forward ("reply", "replyAll",
    // "forward").
    Q_INVOKABLE void reply(const QString &id, const QString &kind);
    // A draft card's Edit and Discard.
    Q_INVOKABLE void editDraft(const QString &draftId);
    Q_INVOKABLE void discardDraft(const QString &draftId);
    // A link of a card's or a bubble's document.
    Q_INVOKABLE void activateLink(const QString &id, const QString &uri);
    // A click on a bubble: a shortened one opens (Show More), a draft opens
    // for editing (chatClickOpens). A double click: chatActivate.
    Q_INVOKABLE void chatClick(const QString &key);
    Q_INVOKABLE void chatActivate(const QString &key);

    // --- what the view reports
    // The pane's width (the column and the short dates follow).
    Q_INVOKABLE void setPaneWidth(double width);
    // The frames of the open message cards, [{key, top, bottom}] in the
    // column's order, and the viewport (liveCards decides the cards near it
    // and the web views).
    Q_INVOKABLE void timelineViewport(const QVariantList &frames, double top, double bottom);
    // The frames of every row of the chat, [{key, top, bottom}] in order
    // (chatLive).
    Q_INVOKABLE void chatViewport(const QVariantList &frames, double top, double bottom);
    // A document's height report of the view of key (contentMeasured): the
    // height the view should get now, -1 to keep the one it has
    // (WebHeightGovernor).
    Q_INVOKABLE double reportHeight(const QString &key, int css, bool followsView, bool widthChanged);
    // The height the governor of key gave last, -1 for none; whether its
    // document fits the view (the wheel goes to the column).
    Q_INVOKABLE double appliedHeight(const QString &key) const;
    Q_INVOKABLE bool fits(const QString &key) const;
    // Where Space (Shift+Space) takes a column scrolled to from
    // (conversation_layout.go pageTop).
    Q_INVOKABLE double pageTop(double from, bool up, double viewport, double document) const;
    // The look of an HTML bubble's document (htmlview.ChatStyle): the
    // theme's text and link colours in a dark theme, the window's font.
    Q_INVOKABLE void setChatStyle(bool dark, const QColor &text, const QColor &link, const QString &font, double px);
    // The dark style of the cards' HTML pages (htmlview::PageStyle).
    Q_INVOKABLE void setPageStyle(bool dark, const QColor &back, const QColor &text, const QColor &link,
                                  const QString &font = QString(), double fontPx = 0);
    // The height of the preview of a shortened bubble for a line of
    // lineHeight pixels (chatPreviewHeight).
    Q_INVOKABLE int previewHeight(double lineHeight) const;

    // --- the reading position (conversation_view.go anchor and restore,
    // conversation_chat.go settle; the core's rules, the view's numbers)
    // Where the viewport's top goes so that an item whose top is at itemTop
    // keeps offset of it above the viewport's top (anchoredTop).
    Q_INVOKABLE double anchoredTop(double itemTop, double offset, double document, double viewport) const;
    // The chat's end (ChatScroll), in the window's unscaled pixels: a
    // conversation shown anew opens at the end; the user scrolled away;
    // the viewport at rest showed the end or not; whether a change being
    // laid out keeps the end in view.
    Q_INVOKABLE void chatScrollOpen() { m_chatScroll.open(); }
    Q_INVOKABLE void chatScrolled() { m_chatScroll.scrolled(); }
    Q_INVOKABLE void chatMeasure(double top, double viewport, double document);
    Q_INVOKABLE bool chatToEnd() const { return m_chatScroll.toEnd(); }
    Q_INVOKABLE bool chatAtEnd(double top, double viewport, double document) const;
    // The minimum height of the text of a card or a bubble that wants its
    // HTML but shows no view of it now (bubbleFrozenHeight): the height
    // the governor gave last (applied, -1 for none), 0 while web shows.
    Q_INVOKABLE int frozenHeight(bool wantsHtml, bool web, double applied) const;
    // How tall a shortened HTML bubble's view stands (chatShownHeight) and
    // whether it hides part of its document (chatHtmlOverflows); applied
    // -1: no report yet.
    Q_INVOKABLE int shownHeight(double applied, int preview, bool shortened) const;
    Q_INVOKABLE bool htmlOverflows(double applied, int preview, bool shortened) const;

    // The window's delayed mark-read (tests set 0 and a clock-free run).
    void setMarkRead(std::function<void(const QStringList &)> markRead) { m_markRead = std::move(markRead); }
    // Raises the compose window that edits a draft; false when none does.
    void setRaiseDraft(std::function<bool(const malachi::Draft &)> raise) { m_raiseDraft = std::move(raise); }

signals:
    void shownChanged();
    // A chip's secondary button or ▾ (ConversationCard.qml): the window
    // opens the attachment menu of handle (attachmentHandle), titled with
    // the chip's name.
    void attachmentMenuRequested(const QString &handle, const QString &title);
    void stateChanged();
    void layoutChanged();
    // A member's body came: the rows near the viewport are reported again.
    void bodyLoaded();
    void widthChanged();
    void labelsChanged();
    // The conversation was built anew: the timeline opens at its top, the
    // chat at its end.
    void opened(bool chat);
    // The conversation changed under the reader (Updated).
    void updated();
    // What the reader's links do (readercontroller.h): a mailto:, a link
    // that opens, and one asked about first.
    void composeRequested(const QString &uri);
    void openUrlRequested(const QString &uri);
    void linkQuestion(const QString &uri, const QString &heading, const QString &body, const QString &cancel,
                      const QString &open);
    // The members the opening of the conversation counts as read, once the
    // mark-read delay passed.
    void markReadRequested(const QStringList &ids);
    // A quick-reply input changed: the bar is fed again.
    void quickReplyChanged();

private:
    class Layout;
    friend class Layout;

    void onChange(malachi::convview::ConversationController::Change change);
    void rebuild();
    void rebuildTimeline();
    QVariantMap issueCard() const;
    void rebuildChat();
    QVariantMap cardRow(const malachi::conversation::Item &it, const malachi::convview::Rail &rail, bool folded,
                        bool foldable) const;
    QVariantMap draftRow(const malachi::conversation::DraftCard &d, const malachi::convview::Rail &rail) const;
    QVariantMap chatRow(const malachi::conversation::ChatRow &row) const;
    QString dateOf(const QDateTime &t, bool compact) const;
    QString documentFor(const QString &key, const QString &doc);
    void armMarkRead(const QStringList &ids);
    std::optional<malachi::conversation::ChatRow> chatRowOf(const QString &key) const;
    const malachi::conversation::DraftCard *draftOf(const QString &draftId) const;
    const malachi::Catalog &tr() const { return *m_w.catalog; }

    Wiring m_w;
    std::unique_ptr<malachi::convview::ListConversationHost> m_host;
    std::unique_ptr<malachi::convview::ConversationController> m_ctrl;
    std::unique_ptr<Layout> m_timelineLayout;
    std::unique_ptr<Layout> m_chatLayout;
    std::unique_ptr<malachi::convview::ConversationFanout> m_fanout;
    KeyedModel m_timeline;
    KeyedModel m_chat;

    bool m_shown = false;
    bool m_loading = false;
    QVariantMap m_issue;
    malachi::conversation::Folds m_folds;
    malachi::conversation::FoldState m_foldState;
    QSet<QString> m_recipientsOpen;
    // The members whose invitation card shows (setInvitationShown).
    QSet<QString> m_invitationShown;
    // The live web views and the cards near the viewport, of each layout.
    QSet<QString> m_timelineWeb, m_timelineNear;
    QSet<QString> m_chatWeb, m_chatNear;
    QList<malachi::conversation::ChatRow> m_rows;
    malachi::conversation::Expanded m_expanded;
    QString m_expandedScope;
    QHash<QString, malachi::convview::WebHeightGovernor> m_governors;
    QHash<QString, QString> m_documents;
    double m_paneWidth = 0;
    malachi::htmlview::ChatStyle m_chatStyle;
    malachi::htmlview::PageStyle m_pageStyle; // the cards' page
    QTimer m_markReadTimer;
    QStringList m_markReadIds;
    std::function<void(const QStringList &)> m_markRead;
    std::function<bool(const malachi::Draft &)> m_raiseDraft;
    malachi::convview::ChatScroll m_chatScroll;
    // The pictures of the cards (malachi-cid:), as the reading pane asks
    // for them (readercontroller.cpp): at most MaxPictureCalls at a time,
    // one call for each part however many documents show it, the answers
    // kept for the conversation shown.
    struct PictureAnswer {
        bool ok = false;
        QString type;
        QByteArray data;
    };
    using PictureDone = std::function<void(bool ok, const QString &type, const QByteArray &data)>;
    void pumpPictures();
    void pictureAnswered(const QString &url, const PictureAnswer &answer);
    void resetPictures();
    // The pictures of the members arrived (PictureReloads), called before
    // the rows are built: the failed answers of such a member go, so that
    // its page asks for them again.
    void notePictures();
    void dropFailedPictures(const QString &accountId, const QString &id);
    malachi::convview::PictureReloads m_reloads;
    QHash<QString, QList<PictureDone>> m_pictureWaiters;
    QStringList m_pictureQueue;
    QHash<QString, PictureAnswer> m_pictureAnswers;
    qint64 m_pictureBytes = 0;
    int m_pictureCalls = 0;
    // A new conversation: answers of calls of the one before are dropped.
    quint64 m_pictureEpoch = 0;
};
