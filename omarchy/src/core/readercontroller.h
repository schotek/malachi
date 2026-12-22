// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The reading pane's controller: what the GTK client's Window does for the
// message alone in its pane (ui/internal/window/message_view.go showMessage,
// fetchMessage, startBody, switchQuoted; remote.go; download.go;
// attachments.go; quoted.go setPaneQuoted; notify.go
// handleMessagesChanged), over this client's asynchronous RpcClient.
//
// The window binds to its properties; everything they hold is plain text
// except htmlDocument, which is the page for the locked web view and for
// nothing else: it is built from message.body's html (the sanitiser's
// output) by core/htmldocument.h. Raw HTML never exists here.
//
// The controller opens nothing itself: a file to open, a URL to open and a
// question to ask are signals for the window, after the rules here decided
// (programs are never opened; a link that is not http, https or mailto is
// dropped; a link whose text names another site is asked about first).
#pragma once

#include "core/apireading.h"
#include "core/attachmentrules.h"
#include "core/catalog.h"
#include "core/htmldocument.h"
#include "core/htmllinks.h"
#include "core/loadedmessage.h"
#include "core/readerrules.h"
#include "core/rpcclient.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

namespace malachi {

class ReaderController : public QObject {
    Q_OBJECT
    Q_PROPERTY(State state READ state NOTIFY changed)
    Q_PROPERTY(QString accountId READ accountId NOTIFY changed)
    Q_PROPERTY(QString messageId READ messageId NOTIFY changed)
    // The header. Every string is plain text.
    Q_PROPERTY(QString subject READ subject NOTIFY changed)
    Q_PROPERTY(QString dateText READ dateText NOTIFY changed)
    Q_PROPERTY(QVariantList from READ from NOTIFY changed)
    Q_PROPERTY(QVariantList to READ to NOTIFY changed)
    Q_PROPERTY(QVariantList cc READ cc NOTIFY changed)
    Q_PROPERTY(QString fromMoreText READ fromMoreText NOTIFY changed)
    Q_PROPERTY(QString toMoreText READ toMoreText NOTIFY changed)
    Q_PROPERTY(QString ccMoreText READ ccMoreText NOTIFY changed)
    Q_PROPERTY(QString fromLabel READ fromLabel NOTIFY changed)
    Q_PROPERTY(QString toLabel READ toLabel NOTIFY changed)
    Q_PROPERTY(QString ccLabel READ ccLabel NOTIFY changed)
    // The body.
    Q_PROPERTY(BodyKind bodyKind READ bodyKind NOTIFY changed)
    Q_PROPERTY(bool spinnerVisible READ spinnerVisible NOTIFY changed)
    Q_PROPERTY(QString bodyText READ bodyText NOTIFY changed)
    // The plain text of an HTML body, for a window whose view of HTML is
    // not available; empty with any other body (bodyText has those).
    Q_PROPERTY(QString plainText READ plainText NOTIFY changed)
    Q_PROPERTY(QString hintText READ hintText NOTIFY changed)
    Q_PROPERTY(QString htmlDocument READ htmlDocument NOTIFY htmlDocumentChanged)
    // Grows with every body published as htmlDocument, even when its page is
    // the same text as the one before (the pictures downloaded, the body asked
    // for again): the view loads the page anew, so that it asks for its
    // pictures again instead of keeping the ones that failed.
    Q_PROPERTY(int htmlRevision READ htmlRevision NOTIFY htmlRevisionChanged)
    // The bars over an HTML body.
    Q_PROPERTY(bool remoteBarVisible READ remoteBarVisible NOTIFY changed)
    Q_PROPERTY(bool remoteBarLoading READ remoteBarLoading NOTIFY changed)
    Q_PROPERTY(QString remoteBarText READ remoteBarText NOTIFY changed)
    Q_PROPERTY(QString loadImagesLabel READ loadImagesLabel NOTIFY changed)
    Q_PROPERTY(QString trustSenderLabel READ trustSenderLabel NOTIFY changed)
    Q_PROPERTY(QString trustSenderTooltip READ trustSenderTooltip NOTIFY changed)
    Q_PROPERTY(bool picturesBarVisible READ picturesBarVisible NOTIFY changed)
    Q_PROPERTY(bool picturesBarLoading READ picturesBarLoading NOTIFY changed)
    Q_PROPERTY(QString picturesBarText READ picturesBarText NOTIFY changed)
    Q_PROPERTY(QString downloadPicturesLabel READ downloadPicturesLabel NOTIFY changed)
    // The "•••" under a body whose quoted history was cut or shows.
    Q_PROPERTY(bool quotedButtonVisible READ quotedButtonVisible NOTIFY changed)
    Q_PROPERTY(QString quotedButtonText READ quotedButtonText CONSTANT)
    Q_PROPERTY(QString quotedButtonLabel READ quotedButtonLabel NOTIFY changed)
    // The quoted history shows (the button hides it).
    Q_PROPERTY(bool quotedShown READ quotedShown NOTIFY changed)
    // The attachments.
    Q_PROPERTY(QVariantList attachments READ attachments NOTIFY changed)
    Q_PROPERTY(QString attachmentSummary READ attachmentSummary NOTIFY changed)
    Q_PROPERTY(bool saveAllVisible READ saveAllVisible NOTIFY changed)
    Q_PROPERTY(bool saveAllEnabled READ saveAllEnabled NOTIFY changed)
    Q_PROPERTY(QString saveAllLabel READ saveAllLabel NOTIFY changed)
    // The invitation card's message (message_view.go renderHeaders ->
    // invitationCard.showMessage): {accountId, messageId, loaded (message.get
    // answered), card (message.get's api.InvitationCard as sent, absent
    // without one), partId}; empty while nothing shows. What the window's
    // InvitationCard.qml opens through the calendar bridge (cardOpen).
    Q_PROPERTY(QVariantMap invitation READ invitation NOTIFY changed)
    // The signature badge's verdict (signature.go renderSignature,
    // reading::shownSignature): {accountId, messageId, from (the address
    // a mismatch names), summary (message.get's api.SignatureSummary as
    // the API writes it)}; empty without a verdict. The window's badge is
    // the Go archive's (signaturebridge.h badge), its click the details.
    Q_PROPERTY(QVariantMap signature READ signature NOTIFY changed)
    // The strip of bulk mail above the message (bulk.go renderBulk,
    // reading::bulkRef): {accountId, messageId, folderId, loaded, message:
    // {bulk, unsubscribe}}; empty for personal mail and for an attached
    // message (which has no bar). The window's strip is the Go archive's
    // (app/bulkbridge.h strip), its button the unsubscribing.
    Q_PROPERTY(QVariantMap bulk READ bulk NOTIFY changed)

public:
    enum class State {
        Empty,   // nothing is shown
        Loading, // the body is on its way
        Loaded,  // the body, or the text that stands for it, shows
        Failed,  // message.body failed; bodyText says how
        Gone,    // the same, and the daemon or the server no longer has the message
    };
    Q_ENUM(State)

    enum class BodyKind {
        None,  // nothing yet (Loading)
        Text,  // bodyText: the plain text, a placeholder or an error
        Html,  // htmlDocument, for the locked web view
        Event, // an issue's status or assignee change: it has no body
    };
    Q_ENUM(BodyKind)

    // The fields of expandAddresses.
    enum class AddressField { From, To, Cc };
    Q_ENUM(AddressField)

    explicit ReaderController(RpcClient *client, QObject *parent = nullptr);
    ~ReaderController() override;

    // The texts' language; what is shown is rendered again.
    void setCatalog(const Catalog &catalog);
    const Catalog &catalog() const { return m_catalog; }
    // Seconds a message is shown before markReadRequested; <= 0 = at once.
    // The window's setting (GTK: mark-read-delay).
    void setMarkReadDelay(int seconds) { m_markReadDelay = seconds; }
    // The directory files are written to for opening; reading::openDir()
    // unless set (tests).
    void setOpenDirectory(const QString &directory) { m_openDirectory = directory; }
    QString openDirectory() const;
    // Shows a file written for opening in a quick-look window (Folio's
    // preview); false when there is none (no Folio), and then the file
    // goes to the desktop as Open does, never a program. None: always that.
    using Previewer = std::function<bool(const QString &path)>;
    void setPreviewer(Previewer previewer) { m_previewer = std::move(previewer); }
    // Whether the window shows an invitation card for a message's calendar
    // part: only then that part gets no tile. Off until the card exists
    // (InvitationCard.qml turns it on while its mode is not "none").
    Q_INVOKABLE void setInvitationCardShown(bool shown);
    QVariantMap invitation() const;
    QVariantMap signature() const;
    QVariantMap bulk() const;

    // Removes the files written for opening: call at the start and at the
    // end of a run (GTK: SweepOpenedAttachments).
    bool sweepOpenedAttachments(QString *error = nullptr);

    // Shows a message: its summary's headers at once, the rest when the
    // daemon answered. `markRead` is false for a message that is not
    // marked by being shown (one of the outbox). Showing the message that
    // is shown already shows it afresh and keeps what the user revealed.
    void show(const MessageSummary &summary, bool markRead = true);
    // The same for a message the caller has no summary of.
    Q_INVOKABLE void show(const QString &accountId, const QString &messageId);
    // Shows nothing.
    Q_INVOKABLE void clear();
    // Fetches what is shown again after the daemon rebuilt it.
    Q_INVOKABLE void refresh();

    Q_INVOKABLE void expandAddresses(malachi::ReaderController::AddressField field);
    // The bars' buttons.
    Q_INVOKABLE void loadImages();
    Q_INVOKABLE void trustSender();
    Q_INVOKABLE void downloadPictures();
    // The "•••" button.
    Q_INVOKABLE void toggleQuoted();

    // The fold of the quoted history inside the HTML: the state the next
    // document of the message starts with, and what the view's fold script
    // reported (htmldocument.h readFold).
    bool foldOpen() const;
    Q_INVOKABLE void setFoldOpen(bool open);
    // The dark style of the HTML page (htmlview::PageStyle), its colours as
    // "#rrggbb" (a QML color passed as a string); a change rebuilds the
    // page on show.
    Q_INVOKABLE void setPageStyle(bool dark, const QString &back, const QString &text, const QString &link,
                                  const QString &font = QString(), double fontPx = 0);

    // A link the user activated in the HTML. Emits openUrlRequested,
    // composeRequested or linkQuestion, or nothing for a link that is
    // refused.
    Q_INVOKABLE void activateLink(const QString &uri);
    htmlview::LinkDecision decideLink(const QString &uri) const;
    // The user's yes to linkQuestion.
    Q_INVOKABLE void confirmLink(const QString &uri);

    // A picture of the document: the answer for the view's handler of the
    // malachi-cid: scheme. A URL that is not a part reference is refused
    // without asking the daemon; a part that is not a picture is refused
    // after. `done` is called exactly once, from the event loop or at once
    // for a refused URL.
    using PictureCallback = std::function<void(bool ok, const QString &contentType, const QByteArray &data,
                                               const QString &error)>;
    void fetchPicture(const QString &url, PictureCallback done);
    // What one document may ask: so many different parts, so many
    // message.part calls at a time, and so many bytes of answers kept for
    // a part that is asked for again. A part beyond the first is refused.
    static constexpr int MaxPictureParts = 512;
    static constexpr int MaxPictureCalls = 6;
    static constexpr qint64 MaxPictureCacheBytes = 32 << 20;

    // The attachments, by their index in `attachments`: for what acts at
    // once (a click on a tile).
    Q_INVOKABLE void openAttachment(int index);
    Q_INVOKABLE void previewAttachment(int index);
    Q_INVOKABLE void saveAttachment(int index, const QString &path);
    Q_INVOKABLE void saveAllAttachments(const QString &folder);
    // The name Save As proposes for an attachment; never a path.
    Q_INVOKABLE QString attachmentFileName(int index) const;

    // The same for what acts later (a picker, a file dialog): a handle
    // names one attachment of the message on show (account, message and
    // part), or that message's Save All. Acting on a handle does nothing
    // and answers false once the reader shows another message, or none:
    // an index would then name another message's attachment. "" for a
    // tile that is not enabled or does not exist.
    Q_INVOKABLE QString attachmentHandle(int index);
    // A handle of an attachment of any message (a conversation's card
    // chip, conversation_card.go renderChips): acted on as a tile's, by
    // the same Open, quick look, Save As… and menu, whatever message the
    // reader shows. remote: the message is to be downloaded first.
    QString partHandle(const MessageSummary &message, const Attachment &attachment, bool remote);
    // A handle of a picture the message's HTML shows inline (its
    // malachi-cid: URL, under the pointer of a right click): saved as an
    // attachment is, though it has no chip. "" for anything else: not a
    // picture part of a message in the cache, or one not to be had.
    Q_INVOKABLE QString imageHandle(const QString &cidUrl);
    Q_INVOKABLE QString saveAllHandle();
    Q_INVOKABLE QString handleFileName(const QString &handle) const;
    Q_INVOKABLE bool openHandle(const QString &handle);
    // A click on a tile and o: the quick look (setPreviewer). A program
    // is shown as well, since a preview never runs it.
    Q_INVOKABLE bool previewHandle(const QString &handle);
    // The menu of an attachment (attachments.go chipMenu): View first for
    // an attached message (its own window), Open (in the default
    // application; off for a program) and, where the window has its
    // dialogs (save), Save As…. Rows of the window's Picker, ids "view",
    // "open" and "save"; none for a handle that names nothing.
    Q_INVOKABLE QVariantList attachmentMenu(const QString &handle, bool save) const;
    // An attachment's "Ask the Assistant…" (assistant.go askAboutAttachment):
    // the part fetched (the message downloaded first when remote) and
    // written like Open writes it, then handed on as askFileRequested.
    // A program is written too: Claude reads the file, never runs it.
    Q_INVOKABLE bool askHandle(const QString &handle);
    // The part a handle names, for the Assistant's panel (In App: Claude
    // Code reads it through the bridge, nothing is written): {account,
    // message, part, contentType, subject, thread}; empty for a handle
    // that names nothing or a tile that is not enabled.
    Q_INVOKABLE QVariantMap askRef(const QString &handle) const;
    Q_INVOKABLE bool saveHandle(const QString &handle, const QString &path);
    Q_INVOKABLE bool saveAllHandle(const QString &handle, const QString &folder);
    // Waits for the files being written off the main thread (the answers
    // still come from the event loop).
    void waitForFiles();
    // The pool (of one thread) attachments are decoded and written on.
    QThreadPool *filePool() { return &m_files; }
    // An attached message (message.embedded), read-only; `remoteContent`
    // "allow" loads its remote images. Called exactly once.
    using EmbeddedCallback = std::function<void(const MessageEmbedded &, const CallError &)>;
    void fetchEmbedded(int index, const QString &remoteContent, EmbeddedCallback done);

    // The attachment a handle names, with its message: what the window of
    // an attached message is opened from (embedded.go openEmbeddedWindow).
    struct PartRef {
        QString account, message, subject, thread;
        Attachment attachment;
        // The message is on the mail server only: downloaded first.
        bool remote = false;
    };
    // False for a handle that names nothing, Save All, or a tile that is
    // not enabled.
    bool partRef(const QString &handle, PartRef *out) const;
    // Whether a handle names an attached message (message/rfc822 or
    // *.eml), which a click views in its own window (attachments.go
    // buildChip) and not in the quick look.
    Q_INVOKABLE bool isAttachedMessage(const QString &handle) const;
    // message.embedded for the part ref names (embedded.go fetchEmbedded,
    // embeddedData): a part on the server only is downloaded first, and
    // after a download it is asked for as the downloaded message lists it
    // (the answer's partId says which part was rendered).
    void fetchEmbedded(const PartRef &ref, const QString &remoteContent, EmbeddedCallback done);
    // Shows an attached message read-only (embedded.go show, the view
    // with nested set): res as message.embedded answered for `part` of
    // `containing`. Nothing more is fetched: its pictures arrive inlined,
    // its own attachments have no part numbers (their tiles only name
    // them), it has no signature, invitation or quoted history to switch,
    // and Load Images asks message.embedded again with remote images
    // allowed for this one call (embedded.go loadImages). Showing another
    // message (show, clear) ends it.
    void showEmbedded(const MessageSummary &containing, const Attachment &part, const MessageEmbedded &res);
    bool isEmbedded() const { return m_embedded; }
    // A pending draft's row (core/pendingdraft.h) shows what is given: the
    // draft's headers and its plain text. Nothing is fetched or marked
    // read (the daemon has no message of the row's id). Showing another
    // message (show, clear, showEmbedded) ends it.
    void showLocal(const Message &message, const MessageBody &body);
    bool isLocal() const { return bool(m_localLoaded); }
    // The part shown by showEmbedded, as the daemon last numbered it.
    Attachment embeddedPart() const { return m_embeddedPart; }

    // A notification of the daemon (RpcClient::notification is connected
    // by the constructor; tests call it directly).
    void handleNotification(const QString &method, const QJsonObject &params);

    State state() const { return m_view.state; }
    QString accountId() const { return m_shown.accountId; }
    QString messageId() const { return m_shown.id; }
    QString subject() const { return m_view.subject; }
    QString dateText() const { return m_view.dateText; }
    QVariantList from() const { return m_view.from; }
    QVariantList to() const { return m_view.to; }
    QVariantList cc() const { return m_view.cc; }
    QString fromMoreText() const { return m_view.fromMore; }
    QString toMoreText() const { return m_view.toMore; }
    QString ccMoreText() const { return m_view.ccMore; }
    QString fromLabel() const { return m_catalog.t(QStringLiteral("From")); }
    QString toLabel() const { return m_catalog.t(QStringLiteral("To")); }
    QString ccLabel() const { return m_catalog.t(QStringLiteral("Cc")); }
    BodyKind bodyKind() const { return m_view.bodyKind; }
    bool spinnerVisible() const { return m_view.state == State::Loading && m_spinner; }
    QString bodyText() const { return m_view.bodyText; }
    QString plainText() const { return m_view.plainText; }
    QString hintText() const { return m_view.hint; }
    QString htmlDocument() const { return m_htmlDocument; }
    int htmlRevision() const { return m_htmlRevision; }
    bool remoteBarVisible() const { return m_view.remoteBar.visible; }
    bool remoteBarLoading() const { return m_view.remoteBar.loading; }
    QString remoteBarText() const { return reading::remoteBarText(m_view.remoteBar, m_catalog); }
    QString loadImagesLabel() const { return reading::loadImagesLabel(m_catalog); }
    QString trustSenderLabel() const { return reading::trustSenderLabel(m_catalog); }
    QString trustSenderTooltip() const { return reading::trustSenderTooltip(m_catalog); }
    bool picturesBarVisible() const { return m_view.picturesBar.visible; }
    bool picturesBarLoading() const { return m_view.picturesBar.loading; }
    QString picturesBarText() const { return reading::picturesBarText(m_view.picturesBar, m_catalog); }
    QString downloadPicturesLabel() const { return reading::downloadPicturesLabel(m_catalog); }
    bool quotedButtonVisible() const { return m_view.quoted != reading::QuotedOffer::None; }
    QString quotedButtonText() const { return reading::quotedDots; }
    QString quotedButtonLabel() const { return reading::quotedOfferLabel(m_view.quoted, m_catalog); }
    reading::QuotedOffer quotedOffer() const { return m_view.quoted; }
    bool quotedShown() const { return m_view.quoted == reading::QuotedOffer::Hide; }
    QVariantList attachments() const { return m_view.attachments; }
    QString attachmentSummary() const { return m_view.attachmentSummary; }
    bool saveAllVisible() const { return m_view.saveAll; }
    bool saveAllEnabled() const { return m_view.saveAll && !m_savingAll.contains(m_shown.id); }
    QString saveAllLabel() const;

    // The links of the HTML on display (message.body's).
    QList<htmlview::BodyLink> links() const { return m_links; }
    // The labels of the fold in the HTML, in the catalog's language.
    htmlview::FoldLabels foldLabels() const;
    // The cache, and the entry of what is shown (null when none).
    reading::MessageCache &cache() { return m_cache; }
    reading::LoadedPtr shownLoaded() const { return m_cache.find(m_shown.id); }
    // One message.download for what needs the whole message before it
    // acts (a reply whose quote shows pictures kept on the server, a
    // forward): it joins a download on its way, and what it brings is the
    // cache's as after any other download.
    void downloadMessage(const QString &acc, const QString &id, std::function<void(const CallError &)> done);
    const MessageSummary &shownSummary() const { return m_shown; }
    // The attachments that have tiles, as the model lists them.
    QList<Attachment> shownAttachments() const { return m_attachments; }

signals:
    // Any property but htmlDocument changed.
    void changed();
    // The page for the locked view changed: load it. Not emitted when only
    // the fold inside it was toggled.
    void htmlDocumentChanged();
    // Another body was published as htmlDocument (htmlRevision).
    void htmlRevisionChanged();
    // A short sentence for a toast, plain text.
    void toast(const QString &text);
    // The message was shown for the delay: mark it read (message.flag).
    void markReadRequested(const QString &accountId, const QStringList &messageIds);
    // Hand the file to the desktop. Never a program or a script.
    void openFileRequested(const QString &path);
    // Hand the written file to the Assistant (askHandle).
    void askFileRequested(const QString &path);
    // Hand the URL (http or https) to the desktop.
    void openUrlRequested(const QString &uri);
    // message.get of a cached message answered again after
    // notify.signaturesChanged, or its body asked for again after a
    // download (a chip's, the pictures): another view of the shared entry
    // (a conversation card) shows it again.
    void messageRefreshed(const QString &id);
    // A mailto: link: the composer's.
    void composeRequested(const QString &uri);
    // The link's text names another site: ask, cancel being the default;
    // confirmLink(uri) is the yes.
    void linkQuestion(const QString &uri, const QString &heading, const QString &body, const QString &cancelLabel,
                      const QString &openLabel);

private:
    struct View {
        State state = State::Empty;
        QString subject;
        QString dateText;
        QVariantList from, to, cc;
        QString fromMore, toMore, ccMore;
        BodyKind bodyKind = BodyKind::None;
        QString bodyText;
        QString plainText;
        QString hint;
        reading::RemoteBarState remoteBar;
        reading::PicturesBarState picturesBar;
        reading::QuotedOffer quoted = reading::QuotedOffer::None;
        QVariantList attachments;
        QString attachmentSummary;
        bool saveAll = false;
    };

    using Done = std::function<void(const reading::LoadedPtr &)>;
    using DownloadDone = std::function<void(const reading::MessagePtr &, const CallError &)>;
    using PartDone = std::function<void(const MessagePart &, const CallError &)>;

    void call(const QString &method, const QJsonObject &params, int timeoutMs,
              std::function<void(const CallResult &)> then);
    void showAgain();
    void render(const reading::LoadedPtr &lm);
    void refreshChips(const QString &id);
    QVariantList addressRow(const QList<Address> &list, AddressField field, QString *more) const;
    void renderAttachments(const reading::LoadedPtr &lm, View *view);
    void setHtml(const reading::LoadedPtr &lm);
    void scheduleMarkRead(const MessageSummary &summary, bool markRead);

    void fetchMessage(const QString &acc, const QString &id, Done done);
    void fetchMessageQuoted(const QString &acc, const QString &id, bool quoted, Done done);
    void startBody(const QString &acc, const QString &id, const reading::LoadedPtr &lm);
    void switchQuoted(const QString &id, const reading::LoadedPtr &lm, bool quoted);
    void settleLoaded(const QString &id, const reading::LoadedPtr &lm);
    void showLoaded(const QString &id, const reading::LoadedPtr &lm);
    void setQuoted(bool on);
    // notify.signaturesChanged (signature.go signaturesChanged): every
    // cached message with a verdict is asked for again (message.get).
    void refreshSignatures();

    void fetchRemoteImages(const QString &acc, const QString &id, const reading::LoadedPtr &lm);
    void imagesDone(const QString &id, const reading::LoadedPtr &lm);
    void ensureKnownSendersPolicy(std::function<void()> done);
    // Open and preview: the part written to a fresh file of the open
    // directory, then handed on (openFileRequested, or the previewer).
    bool writeForOpening(const QString &handle, bool preview);
    // The part written to a fresh file of the open directory; then calls
    // done with its path (not on a failure, which is a toast).
    bool writeHandle(const QString &handle, const QString &what, std::function<void(const QString &)> done);
    void lostPicture(const QString &acc, const QString &id, const QString &part);
    void reloadPictures(const QString &acc, const QString &id, const reading::LoadedPtr &lm);

    void download(const QString &acc, const QString &id, DownloadDone done);
    void endDownload(const QString &acc, const QString &id, const reading::MessagePtr &m);
    void partData(const QString &acc, const QString &id, const Attachment &a, bool remote, PartDone done);
    bool attachmentAt(int index, Attachment *a, bool *remote) const;
    void saveNext(const QString &acc, const QString &id, const QString &folder, const QList<Attachment> &atts,
                  const reading::MessagePtr &downloaded, int index, int saved, int failed);
    void finishSaveAll(const QString &id, const QString &text);
    void startSaveAll(const QString &folder);

    struct Handle {
        QString account, message, part;
        bool all = false;
        // A partHandle: the attachment kept, not looked up in the
        // message on show.
        bool bound = false;
        Attachment attachment;
        bool remote = false;
        QString subject, thread;
    };
    // What a handle of one attachment names: a partHandle's, or a tile's
    // of the message on show (enabled); false for anything else.
    bool handleTarget(const QString &handle, Handle *target) const;
    QString newHandle(const Handle &handle);
    // The index of the attachment a handle names, in the message on show;
    // -1 for a handle of another message, of Save All, or unknown.
    int handleIndex(const QString &handle) const;

    // Runs work on the file thread and then with its result on this one;
    // never `then` once the controller is gone.
    template <typename R> void offThread(std::function<R()> work, std::function<void(const R &)> then);

    struct PictureAnswer {
        bool ok = false;
        QString contentType;
        QByteArray data;
        QString error;
    };
    void pumpPictures();
    void pictureAnswered(const QString &part, const PictureAnswer &answer);
    void resetPictures();

    QPointer<RpcClient> m_client;
    Catalog m_catalog;
    reading::MessageCache m_cache;
    reading::QuotedReveal m_quoted;
    MessageSummary m_shown;
    bool m_hasShown = false;
    quint64 m_generation = 0;
    View m_view;
    QString m_htmlDocument;
    int m_htmlRevision = 0;
    malachi::htmlview::PageStyle m_pageStyle;
    reading::BodyPtr m_htmlBody; // the body m_htmlDocument was built from
    reading::LoadedPtr m_rendered; // what render() last showed of the message
    QString m_htmlMessage;
    QList<htmlview::BodyLink> m_links;
    QList<Attachment> m_attachments;
    QList<reading::PartAvailability> m_attachmentStates;
    QSet<int> m_expanded; // AddressField values
    bool m_cardShown = false;
    bool m_spinner = false;
    QTimer m_spinnerTimer;
    QTimer m_markReadTimer;
    int m_markReadDelay = 0;
    QStringList m_markReadIds;
    QString m_markReadAccount;
    QString m_openDirectory;
    Previewer m_previewer;
    QHash<QString, QList<DownloadDone>> m_downloads;
    QHash<QString, QTimer *> m_downloadTimers;
    QSet<QString> m_spinning; // messages whose download shows a spinner
    QSet<QString> m_savingAll;

    // An attached message on show (showEmbedded): the part, and what
    // message.embedded answered for it.
    bool m_embedded = false;
    Attachment m_embeddedPart;
    reading::LoadedPtr m_embeddedLoaded;
    // What showLocal shows; null otherwise.
    reading::LoadedPtr m_localLoaded;
    void loadEmbeddedImages();

    QHash<QString, Handle> m_handles;
    QStringList m_handleOrder;
    quint64 m_handleSeq = 0;
    QThreadPool m_files;

    // The pictures of the document on show, by part id.
    QHash<QString, QList<PictureCallback>> m_pictureWaiters;
    QHash<QString, PictureAnswer> m_pictureAnswers;
    QSet<QString> m_pictureParts; // every part asked for
    QStringList m_pictureQueue;
    int m_pictureCalls = 0;
    qint64 m_pictureBytes = 0;
    quint64 m_pictureGen = 0;
};

} // namespace malachi
