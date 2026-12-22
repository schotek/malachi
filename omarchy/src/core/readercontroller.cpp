// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/readercontroller.h"

#include "core/accountbanner.h"
#include "core/apimethods.h"
#include "core/apitypes.h"
#include "core/attachmentfiles.h"
#include "core/attachmentrules.h"
#include "core/htmllinks.h"
#include "core/readerformat.h"
#include "core/withdownload.h"

#include <QFuture>
#include <QRegularExpression>
#include <QTimer>
#include <QVariantMap>
#include <QtConcurrentRun>

namespace malachi {

using namespace reading;

namespace {

// The result of a call as a type; false with *error set when the call
// failed or its result is not what the method answers with.
template <typename T> bool decode(const CallResult &r, T *out, CallError *error) {
    if (!r.ok) {
        *error = r.error;
        return false;
    }
    if (!T::fromJson(r.result, out)) {
        error->kind = CallError::Kind::Protocol;
        error->method = r.error.method;
        return false;
    }
    return true;
}

QString mname(const char *name) {
    return QString::fromLatin1(name);
}

QString stateName(PartAvailability st) {
    switch (st) {
    case PartAvailability::Local:
        return QStringLiteral("local");
    case PartAvailability::Remote:
        return QStringLiteral("remote");
    case PartAvailability::Unavailable:
        return QStringLiteral("unavailable");
    case PartAvailability::Waiting:
        break;
    }
    return QStringLiteral("waiting");
}

// A failure that is not the daemon's (a file that could not be written):
// said as "<action> failed".
CallError localFailure() {
    CallError e;
    e.kind = CallError::Kind::Protocol;
    return e;
}

} // namespace

ReaderController::ReaderController(RpcClient *client, QObject *parent) : QObject(parent), m_client(client) {
    // One file at a time, in the order asked: Save All writes its files in
    // the order of the tiles, and no two writes race for a name.
    m_files.setMaxThreadCount(1);
    m_spinnerTimer.setSingleShot(true);
    connect(&m_spinnerTimer, &QTimer::timeout, this, [this]() {
        m_spinner = true;
        emit changed();
    });
    m_markReadTimer.setSingleShot(true);
    connect(&m_markReadTimer, &QTimer::timeout, this, [this]() {
        const QStringList ids = m_markReadIds;
        m_markReadIds.clear();
        if (!ids.isEmpty())
            emit markReadRequested(m_markReadAccount, ids);
    });
    if (client)
        connect(client, &RpcClient::notification, this, &ReaderController::handleNotification);
}

ReaderController::~ReaderController() {
    // The view's requests still waiting are answered (refused), and what
    // is being written ends before the members it was handed go.
    resetPictures();
    m_files.waitForDone();
}

void ReaderController::waitForFiles() {
    m_files.waitForDone();
}

template <typename R> void ReaderController::offThread(std::function<R()> work, std::function<void(const R &)> then) {
    // The continuation runs on this object's thread, and not at all once
    // the object is gone.
    QtConcurrent::run(&m_files, std::move(work)).then(this, [then = std::move(then)](const R &result) { then(result); });
}

void ReaderController::call(const QString &name, const QJsonObject &params, int timeoutMs,
                            std::function<void(const CallResult &)> then) {
    const QPointer<ReaderController> self(this);
    if (!m_client) {
        QTimer::singleShot(0, this, [then, name]() {
            CallResult r;
            r.error.kind = CallError::Kind::NotConnected;
            r.error.method = name;
            then(r);
        });
        return;
    }
    m_client->call(
        this, name, params,
        [self, then](const CallResult &r) {
            if (self)
                then(r);
        },
        timeoutMs);
}

void ReaderController::setCatalog(const Catalog &catalog) {
    m_catalog = catalog;
    m_htmlBody.reset(); // the fold's labels are in the document
    if (m_hasShown)
        render(m_rendered);
    else
        emit changed();
}

QString ReaderController::openDirectory() const {
    return m_openDirectory.isEmpty() ? reading::openDir() : m_openDirectory;
}

void ReaderController::setInvitationCardShown(bool shown) {
    if (m_cardShown == shown)
        return;
    m_cardShown = shown;
    if (m_hasShown)
        render(m_rendered);
}

QVariantMap ReaderController::invitation() const {
    if (!m_hasShown || m_embedded)
        return QVariantMap();
    QVariantMap out{{QStringLiteral("accountId"), m_shown.accountId}, {QStringLiteral("messageId"), m_shown.id}};
    const reading::LoadedPtr lm = shownLoaded();
    const bool loaded = lm && lm->msg;
    out.insert(QStringLiteral("loaded"), loaded);
    if (loaded && !lm->msg->invitationCard.isEmpty()) {
        out.insert(QStringLiteral("card"), lm->msg->invitationCard.toVariantMap());
        out.insert(QStringLiteral("partId"), lm->msg->invitationPartId);
    }
    return out;
}

QVariantMap ReaderController::signature() const {
    // An attached message has no verdict of its own (signature.go: no
    // badge in a nested view).
    if (!m_hasShown || m_embedded)
        return QVariantMap();
    const reading::LoadedPtr lm = shownLoaded();
    const QJsonObject summary = reading::shownSignature(m_shown, lm.get());
    if (summary.isEmpty())
        return QVariantMap();
    return QVariantMap{{QStringLiteral("accountId"), m_shown.accountId},
                       {QStringLiteral("messageId"), m_shown.id},
                       {QStringLiteral("from"), reading::signatureFrom(m_shown, lm.get())},
                       {QStringLiteral("summary"), summary.toVariantMap()}};
}

QVariantMap ReaderController::bulk() const {
    // An attached message's view has no bar (bulk.go: v.bulkBar is nil).
    if (!m_hasShown || m_embedded)
        return QVariantMap();
    const reading::LoadedPtr lm = shownLoaded();
    return reading::bulkRef(m_shown, lm.get());
}

bool ReaderController::sweepOpenedAttachments(QString *error) {
    m_files.waitForDone(); // nothing is written into what is removed
    return purgeOpenDir(openDirectory(), error);
}

htmlview::FoldLabels ReaderController::foldLabels() const {
    return {quotedTextLabel(false, m_catalog), quotedTextLabel(true, m_catalog)};
}

QString ReaderController::saveAllLabel() const {
    return attachmentTexts(m_catalog).saveAll;
}

// --- showing ------------------------------------------------------------------

void ReaderController::show(const MessageSummary &summary, bool markRead) {
    if (summary.id.isEmpty()) {
        clear();
        return;
    }
    if (!m_hasShown || summary.id != m_shown.id || summary.accountId != m_shown.accountId) {
        m_expanded.clear(); // another message starts folded
        resetPictures();
    }
    m_shown = summary;
    m_hasShown = true;
    m_embedded = false;
    m_embeddedLoaded.reset();
    m_localLoaded.reset();
    scheduleMarkRead(summary, markRead);
    showAgain();
}

void ReaderController::show(const QString &accountId, const QString &messageId) {
    MessageSummary s;
    s.accountId = accountId;
    s.id = messageId;
    // Nothing is known of its flags: it is not marked by being shown.
    show(s, false);
}

void ReaderController::clear() {
    ++m_generation;
    resetPictures();
    m_hasShown = false;
    m_embedded = false;
    m_embeddedLoaded.reset();
    m_localLoaded.reset();
    m_embeddedPart = Attachment();
    m_shown = MessageSummary();
    m_rendered.reset();
    m_quoted.clear();
    m_expanded.clear();
    m_markReadTimer.stop();
    m_markReadIds.clear();
    m_spinnerTimer.stop();
    m_spinner = false;
    m_view = View();
    m_links.clear();
    m_attachments.clear();
    m_attachmentStates.clear();
    m_htmlBody.reset();
    m_htmlMessage.clear();
    const bool hadDocument = !m_htmlDocument.isEmpty();
    m_htmlDocument.clear();
    emit changed();
    if (hadDocument)
        emit htmlDocumentChanged();
}

void ReaderController::refresh() {
    if (m_hasShown)
        showAgain();
}

void ReaderController::showAgain() {
    if (m_localLoaded) {
        // Nothing of a pending draft is fetched.
        ++m_generation;
        render(m_localLoaded);
        return;
    }
    if (m_embedded) {
        // Nothing of an attached message is fetched again.
        ++m_generation;
        render(m_embeddedLoaded);
        return;
    }
    const quint64 gen = ++m_generation;
    const QString acc = m_shown.accountId;
    const QString id = m_shown.id;
    // What the user revealed of another message is forgotten.
    m_quoted.show(id);
    render(nullptr);
    if (readsWithoutBody(m_shown))
        return; // its changes are the whole message
    fetchMessageQuoted(acc, id, m_quoted.isRevealed(id), [this, gen](const LoadedPtr &lm) {
        if (gen != m_generation)
            return; // the pane moved on
        render(lm);
    });
}

void ReaderController::scheduleMarkRead(const MessageSummary &summary, bool markRead) {
    m_markReadTimer.stop();
    m_markReadIds.clear();
    if (!markRead || summary.id.isEmpty() || summary.isSeen())
        return;
    if (m_markReadDelay <= 0) {
        emit markReadRequested(summary.accountId, {summary.id});
        return;
    }
    m_markReadAccount = summary.accountId;
    m_markReadIds = {summary.id};
    m_markReadTimer.start(m_markReadDelay * 1000);
}

void ReaderController::expandAddresses(AddressField field) {
    if (m_expanded.contains(int(field)))
        return;
    m_expanded.insert(int(field));
    if (m_hasShown)
        render(m_rendered);
}

// --- rendering ----------------------------------------------------------------

QVariantList ReaderController::addressRow(const QList<Address> &list, AddressField field, QString *more) const {
    const FoldedAddresses folded = foldAddresses(list, m_expanded.contains(int(field)));
    QVariantList out;
    out.reserve(folded.shown.size());
    for (const Address &a : folded.shown) {
        QVariantMap row;
        row.insert(QStringLiteral("name"), a.name);
        row.insert(QStringLiteral("address"), a.address.trimmed());
        row.insert(QStringLiteral("displayName"), displayName(a));
        row.insert(QStringLiteral("full"), formatAddress(a));
        out.append(row);
    }
    *more = folded.more > 0 ? moreAddressesText(folded.more, m_catalog) : QString();
    return out;
}

void ReaderController::render(const LoadedPtr &lm) {
    if (!m_hasShown)
        return;
    m_rendered = lm;
    View v;
    const MessageSummary &s = m_shown;
    const Message *m = lm ? lm->msg.get() : nullptr;
    const MessageSummary &head = m ? static_cast<const MessageSummary &>(*m) : s;
    v.subject = subjectText(head.subject, m_catalog);
    v.dateText = formatDateTime(head.date, m_catalog);
    v.from = addressRow(head.from, AddressField::From, &v.fromMore);
    v.to = addressRow(head.to, AddressField::To, &v.toMore);
    v.cc = addressRow(m ? m->cc : QList<Address>(), AddressField::Cc, &v.ccMore);

    m_links.clear();
    bool loading = false;
    if (readsWithoutBody(head)) {
        v.state = State::Loaded;
        v.bodyKind = BodyKind::Event;
    } else if (lm && lm->bodySettled()) {
        const MessageBody *b = lm->body.get();
        if (lm->err) {
            const ErrorCode code = lm->err->error.code;
            const bool gone = lm->err->kind == CallError::Kind::Daemon &&
                              (code == ErrorCode::MessageNotFound || code == ErrorCode::MessageGone);
            v.state = gone ? State::Gone : State::Failed;
            v.bodyKind = BodyKind::Text;
            v.bodyText = bodyErrorText(*lm->err, m_catalog);
        } else if (showsHtml(b)) {
            v.state = State::Loaded;
            v.bodyKind = BodyKind::Html;
            v.plainText = reading::bodyText(b, m_catalog);
            for (const Link &l : b->links)
                m_links.append({l.text, l.href});
            v.remoteBar = remoteBarStateFor(lm.get());
            v.picturesBar = picturesBarStateFor(lm.get());
        } else {
            v.state = State::Loaded;
            v.bodyKind = BodyKind::Text;
            if (b && b->htmlWithheld)
                v.hint = withheldHint(m_catalog);
            v.bodyText = reading::bodyText(b, m_catalog);
        }
        v.quoted = reading::quotedOffer(lm.get());
        if (m_embedded) {
            // The window of an attached message has the remote-image bar
            // alone (embedded_window.blp: no pictures bar), and its body
            // is whole: nothing is switched.
            v.picturesBar = PicturesBarState();
            v.quoted = QuotedOffer::None;
        }
    } else {
        loading = true;
        v.state = State::Loading;
        v.bodyKind = BodyKind::None;
        v.quoted = reading::quotedOffer(lm.get());
    }
    if (loading) {
        // Most bodies come sooner than a spinner is worth showing.
        if (!m_spinner && !m_spinnerTimer.isActive())
            m_spinnerTimer.start(BodySpinnerDelayMs);
    } else {
        m_spinnerTimer.stop();
        m_spinner = false;
    }
    renderAttachments(lm, &v);
    m_view = v;
    setHtml(lm);
    emit changed();
}

void ReaderController::renderAttachments(const LoadedPtr &lm, View *view) {
    m_attachments.clear();
    m_attachmentStates.clear();
    if (!lm || !lm->msg)
        return;
    const MessageBody *body = lm->body.get();
    const QString card = m_cardShown ? lm->msg->invitationPartId : QString();
    const QList<Attachment> atts = chipAttachments(tileAttachments(*lm->msg), body, card);
    const bool downloading = m_spinning.contains(m_shown.id);
    bool allOk = true;
    qint64 total = 0;
    int index = 0;
    for (const Attachment &a : atts) {
        PartState st = partState(a, body, m_catalog);
        if (m_embedded)
            // The parts of an attached message have no numbers; nothing
            // can fetch them (attachments.go renderAttachments, nested).
            st = PartState{PartAvailability::Unavailable, attachmentTexts(m_catalog).nestedUnavailable};
        const bool usable = st.state == PartAvailability::Local || st.state == PartAvailability::Remote;
        allOk = allOk && usable;
        total += a.size > 0 ? a.size : 0;
        const QString name = chipName(a, m_catalog);
        const bool exe = executableAttachment(a.filename, a.contentType);
        const bool nested = attachedMessage(a);
        QString tooltip = name;
        if (!usable)
            tooltip = st.why;
        else if (!nested && exe)
            tooltip = executableRefusal(m_catalog);
        QVariantMap row;
        row.insert(QStringLiteral("index"), index++);
        row.insert(QStringLiteral("name"), name);
        row.insert(QStringLiteral("sizeText"), a.size > 0 ? formatSize(a.size, m_catalog) : QString());
        row.insert(QStringLiteral("contentType"), fileContentType(a.filename, a.contentType));
        row.insert(QStringLiteral("iconKind"), iconKind(a));
        row.insert(QStringLiteral("state"), stateName(st.state));
        row.insert(QStringLiteral("enabled"), usable);
        row.insert(QStringLiteral("remote"), st.state == PartAvailability::Remote);
        row.insert(QStringLiteral("why"), st.why);
        row.insert(QStringLiteral("tooltip"), tooltip);
        row.insert(QStringLiteral("executable"), exe);
        row.insert(QStringLiteral("attachedMessage"), nested);
        row.insert(QStringLiteral("downloading"), st.state == PartAvailability::Remote && downloading);
        view->attachments.append(row);
        m_attachments.append(a);
        m_attachmentStates.append(st.state);
    }
    if (atts.size() >= 2 && allOk) {
        view->saveAll = true;
        view->attachmentSummary = reading::attachmentSummary(int(atts.size()), total, m_catalog);
    }
}

void ReaderController::setHtml(const LoadedPtr &lm) {
    if (m_view.bodyKind == BodyKind::None)
        return; // on its way: what the view holds stays until then
    if (m_view.bodyKind != BodyKind::Html) {
        m_htmlBody.reset();
        m_htmlMessage.clear();
        if (!m_htmlDocument.isEmpty()) {
            m_htmlDocument.clear();
            emit htmlDocumentChanged();
        }
        return;
    }
    if (lm->body == m_htmlBody && m_htmlMessage == m_shown.id && !m_htmlDocument.isEmpty())
        return; // the same body of the same message: the view has it
    m_htmlBody = lm->body;
    m_htmlMessage = m_shown.id;
    resetPictures(); // another document: its pictures are asked for afresh
    // The sanitiser's output and nothing else, with the fold as the user
    // left it.
    m_htmlDocument = htmlview::document(htmlview::folded(lm->body->html, foldOpen(), foldLabels()), m_pageStyle);
    ++m_htmlRevision;
    emit htmlDocumentChanged();
    emit htmlRevisionChanged();
}

void ReaderController::setPageStyle(bool dark, const QString &back, const QString &text, const QString &link,
                                    const QString &font, double fontPx) {
    // "#rrggbb" or "#aarrggbb"; anything else is black.
    const auto colour = [](const QString &name) {
        const QString hex = name.startsWith(QLatin1Char('#')) ? name.right(6) : QString();
        bool ok = hex.size() == 6;
        const uint v = ok ? hex.toUInt(&ok, 16) : 0;
        return ok ? htmlview::Colour{quint8(v >> 16), quint8(v >> 8), quint8(v)} : htmlview::Colour{};
    };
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
    if (m_htmlBody && !m_htmlDocument.isEmpty()) {
        m_htmlDocument = htmlview::document(htmlview::folded(m_htmlBody->html, foldOpen(), foldLabels()), m_pageStyle);
        emit htmlDocumentChanged();
    }
}

bool ReaderController::foldOpen() const {
    return m_hasShown && m_quoted.isRevealed(m_shown.id);
}

void ReaderController::setFoldOpen(bool open) {
    if (m_hasShown)
        m_quoted.set(m_shown.id, open);
}

// --- fetching -----------------------------------------------------------------

void ReaderController::fetchMessage(const QString &acc, const QString &id, Done done) {
    const LoadedPtr lm = m_cache.loadedFor(id);
    if (lm->account.isEmpty())
        lm->account = acc;
    if (lm->complete()) {
        done(lm);
        return;
    }
    lm->waiters.append(done);
    if (!lm->msg && !lm->getting) {
        lm->getting = true;
        call(mname(method::MessageGet), messageParams(acc, id), RpcTimeoutMs, [this, id, lm](const CallResult &r) {
            lm->getting = false;
            MessageResult res;
            CallError error;
            if (decode(r, &res, &error)) {
                lm->msg = std::make_shared<const Message>(res.message);
                lm->getErr.reset();
            } else {
                lm->getErr = error; // the summary's headers stay; retried at the next show
            }
            settleLoaded(id, lm);
        });
    }
    if (!lm->body && !lm->fetching)
        startBody(acc, id, lm);
}

void ReaderController::startBody(const QString &acc, const QString &id, const LoadedPtr &lm) {
    const bool quoted = lm->quotedShown;
    const QJsonObject params = bodyParams(acc, id, quoted, lm->switchPolicy);
    lm->fetching = true;
    lm->err.reset(); // a retry after a failure
    // The stored policy may let the daemon fetch remote images first.
    call(mname(method::MessageBody), params, RemoteTimeoutMs, [this, id, lm, quoted](const CallResult &r) {
        const bool current = lm->bodyAnswered(quoted);
        MessageBody res;
        CallError error;
        if (decode(r, &res, &error))
            lm->store(std::make_shared<const MessageBody>(res), quoted, false);
        else if (current)
            lm->err = error;
        settleLoaded(id, lm);
    });
}

void ReaderController::switchQuoted(const QString &id, const LoadedPtr &lm, bool quoted) {
    if (!lm->showQuoted(quoted))
        return;
    if (m_hasShown && m_shown.id == id)
        m_quoted.set(id, quoted);
    m_cache.prune(); // the entry grew by the variant it keeps aside
    if (lm->body)
        showLoaded(id, lm);
}

void ReaderController::fetchMessageQuoted(const QString &acc, const QString &id, bool quoted, Done done) {
    const LoadedPtr lm = m_cache.loadedFor(id);
    if (lm->account.isEmpty())
        lm->account = acc;
    switchQuoted(id, lm, quoted);
    fetchMessage(acc, id, done);
}

void ReaderController::settleLoaded(const QString &id, const LoadedPtr &lm) {
    if (!m_cache.contains(id))
        m_cache.store(id, lm); // evicted meanwhile
    const auto waiters = lm->waiters;
    if (!lm->getting && !lm->fetching)
        lm->waiters.clear();
    for (const Done &done : waiters)
        done(lm);
}

void ReaderController::showLoaded(const QString &id, const LoadedPtr &lm) {
    if (m_hasShown && m_shown.id == id)
        render(lm);
}

void ReaderController::refreshChips(const QString &id) {
    if (!m_hasShown || m_shown.id != id)
        return;
    const LoadedPtr lm = m_cache.find(id);
    render(lm ? lm : m_rendered);
}

void ReaderController::setQuoted(bool on) {
    if (!m_hasShown)
        return;
    const QString acc = m_shown.accountId;
    const QString id = m_shown.id;
    m_quoted.set(id, on);
    const quint64 gen = m_generation;
    fetchMessageQuoted(acc, id, on, [this, gen](const LoadedPtr &lm) {
        if (gen != m_generation)
            return; // the pane moved on
        render(lm);
    });
    const LoadedPtr lm = m_cache.find(id);
    if (lm && !lm->body && gen == m_generation)
        render(lm); // the wait, with the way back
}

void ReaderController::toggleQuoted() {
    if (m_embedded || m_localLoaded)
        return;
    switch (m_view.quoted) {
    case QuotedOffer::Show:
        setQuoted(true);
        break;
    case QuotedOffer::Hide:
        setQuoted(false);
        break;
    case QuotedOffer::None:
        break;
    }
}

// --- remote images ------------------------------------------------------------

void ReaderController::loadImages() {
    if (!m_hasShown || m_localLoaded)
        return;
    if (m_embedded) {
        loadEmbeddedImages();
        return;
    }
    const QString id = m_shown.id;
    const LoadedPtr lm = m_cache.loadedFor(id);
    if (lm->loadingImages)
        return;
    lm->loadingImages = true;
    showLoaded(id, lm);
    fetchRemoteImages(m_shown.accountId, id, lm);
}

void ReaderController::fetchRemoteImages(const QString &acc, const QString &id, const LoadedPtr &lm) {
    const bool quoted = lm->quotedShown;
    const QJsonObject params = bodyParams(acc, id, quoted, QString::fromLatin1(remotecontent::Allow));
    call(mname(method::MessageBody), params, RemoteTimeoutMs, [this, id, lm, quoted](const CallResult &r) {
        MessageBody res;
        CallError error;
        if (!decode(r, &res, &error)) {
            emit toast(rpcErrorText(m_catalog.t(QStringLiteral("Loading the images")), error, m_catalog));
            imagesDone(id, lm);
            return;
        }
        lm->loadingImages = false;
        lm->store(std::make_shared<const MessageBody>(res), quoted, true);
        if (!m_cache.contains(id))
            m_cache.store(id, lm);
        showLoaded(id, lm);
    });
}

void ReaderController::imagesDone(const QString &id, const LoadedPtr &lm) {
    lm->loadingImages = false;
    showLoaded(id, lm);
}

void ReaderController::trustSender() {
    // The window of an attached message offers only "load now": trusting
    // is about the containing message's sender (embedded_window.blp).
    if (!m_hasShown || m_embedded || m_localLoaded || m_shown.from.isEmpty())
        return;
    const QString address = m_shown.from.first().address.trimmed();
    if (address.isEmpty())
        return;
    const QString acc = m_shown.accountId;
    const QString id = m_shown.id;
    const LoadedPtr lm = m_cache.loadedFor(id);
    if (lm->loadingImages)
        return;
    lm->loadingImages = true;
    showLoaded(id, lm);
    call(mname(method::SenderAdd), senderAddParams(address), RpcTimeoutMs, [this, acc, id, lm](const CallResult &r) {
        if (!r.ok) {
            emit toast(rpcErrorText(m_catalog.t(QStringLiteral("Trusting the sender")), r.error, m_catalog));
            imagesDone(id, lm);
            return;
        }
        ensureKnownSendersPolicy([this, acc, id, lm]() { fetchRemoteImages(acc, id, lm); });
    });
}

void ReaderController::ensureKnownSendersPolicy(std::function<void()> done) {
    const auto finish = [this, done](const CallError *error) {
        if (error)
            emit toast(rpcErrorText(m_catalog.t(QStringLiteral("Changing the remote content preference")), *error,
                                    m_catalog));
        done();
    };
    call(mname(method::ConfigGet), QJsonObject(), RpcTimeoutMs, [this, finish](const CallResult &r) {
        ConfigResult got;
        CallError error;
        if (!decode(r, &got, &error)) {
            finish(&error);
            return;
        }
        if (got.preferences.remoteContent != QLatin1String(remotecontent::Block)) {
            finish(nullptr);
            return;
        }
        const QJsonObject want =
            configSetRemoteContentParams(got.preferences, QString::fromLatin1(remotecontent::KnownSenders));
        call(mname(method::ConfigSet), want, RpcTimeoutMs, [finish](const CallResult &set) {
            if (set.ok)
                finish(nullptr);
            else
                finish(&set.error);
        });
    });
}

// --- pictures on the server only ----------------------------------------------

void ReaderController::downloadPictures() {
    if (!m_hasShown || m_embedded || m_localLoaded)
        return;
    const QString acc = m_shown.accountId;
    const QString id = m_shown.id;
    const LoadedPtr lm = m_cache.loadedFor(id);
    if (lm->loadingPictures)
        return;
    lm->loadingPictures = true;
    showLoaded(id, lm);
    const auto failedWith = [this, id, lm](const CallError &error) {
        lm->loadingPictures = false;
        emit toast(rpcErrorText(m_catalog.t(QStringLiteral("Downloading the pictures")), error, m_catalog));
        showLoaded(id, lm);
    };
    download(acc, id, [this, acc, id, lm, failedWith](const MessagePtr &, const CallError &error) {
        if (failed(error)) {
            failedWith(error);
            return;
        }
        const bool quoted = lm->quotedShown;
        const QJsonObject params = bodyParams(acc, id, quoted, picturesPolicy(*lm));
        call(mname(method::MessageBody), params, RemoteTimeoutMs,
             [this, id, lm, quoted, failedWith](const CallResult &r) {
                 MessageBody res;
                 CallError bodyError;
                 if (!decode(r, &res, &bodyError)) {
                     failedWith(bodyError);
                     return;
                 }
                 lm->loadingPictures = false;
                 lm->store(std::make_shared<const MessageBody>(res), quoted, true);
                 if (!m_cache.contains(id))
                     m_cache.store(id, lm);
                 showLoaded(id, lm);
             });
    });
}

void ReaderController::fetchPicture(const QString &url, PictureCallback done) {
    htmlview::PartReference ref;
    QString error;
    if (!htmlview::resolveCidUrl(url, &ref, &error)) {
        done(false, QString(), QByteArray(), error);
        return;
    }
    if (!m_client) {
        done(false, QString(), QByteArray(), QStringLiteral("no connection"));
        return;
    }
    // Only the message on show has pictures: a document cannot name the
    // parts of another message, whatever its address says. An attached
    // message's arrive inlined: it names none.
    if (!m_hasShown || m_embedded || ref.accountId != m_shown.accountId || ref.messageId != m_shown.id) {
        done(false, QString(), QByteArray(), QStringLiteral("not a part of the message on show"));
        return;
    }
    const QString part = ref.partId;
    const auto answered = m_pictureAnswers.constFind(part);
    if (answered != m_pictureAnswers.constEnd()) {
        // Asked before by this document: the same answer, from the event
        // loop like every other.
        const PictureAnswer answer = *answered;
        QTimer::singleShot(0, this, [done, answer] { done(answer.ok, answer.contentType, answer.data, answer.error); });
        return;
    }
    const auto waiting = m_pictureWaiters.find(part);
    if (waiting != m_pictureWaiters.end()) {
        waiting->append(std::move(done)); // one call for a part, however often it is named
        return;
    }
    if (m_pictureParts.size() >= MaxPictureParts && !m_pictureParts.contains(part)) {
        done(false, QString(), QByteArray(), QStringLiteral("too many pictures"));
        return;
    }
    m_pictureParts.insert(part);
    m_pictureWaiters.insert(part, {std::move(done)});
    m_pictureQueue.append(part);
    pumpPictures();
}

void ReaderController::pumpPictures() {
    while (m_pictureCalls < MaxPictureCalls && !m_pictureQueue.isEmpty()) {
        const QString part = m_pictureQueue.takeFirst();
        if (!m_pictureWaiters.contains(part))
            continue;
        if (!m_client) {
            pictureAnswered(part, PictureAnswer{false, QString(), QByteArray(), QStringLiteral("no connection")});
            continue;
        }
        ++m_pictureCalls;
        const quint64 gen = m_pictureGen;
        const QString acc = m_shown.accountId;
        const QString id = m_shown.id;
        m_client->call(
            this, mname(method::MessagePart), messagePartParams(acc, id, part),
            [this, gen, acc, id, part](const CallResult &r) {
                if (gen != m_pictureGen)
                    return; // of a document that is gone; its waiters were answered
                --m_pictureCalls;
                PictureAnswer answer;
                MessagePart res;
                CallError callError;
                if (!decode(r, &res, &callError)) {
                    // A picture the daemon moved to the server since the
                    // body was built: the body is asked for again, once.
                    answer.error = callError.text();
                    const bool lost = partNotDownloaded(callError);
                    pictureAnswered(part, answer);
                    if (lost && gen == m_pictureGen)
                        lostPicture(acc, id, part);
                } else if (!htmlview::pictureAnswer(res.contentType, &answer.error)) {
                    pictureAnswered(part, answer);
                } else {
                    answer.ok = true;
                    answer.contentType = res.contentType;
                    answer.data = res.data;
                    pictureAnswered(part, answer);
                }
                if (gen == m_pictureGen)
                    pumpPictures();
            },
            htmlview::CidTimeoutMs);
    }
}

void ReaderController::pictureAnswered(const QString &part, const PictureAnswer &answer) {
    const quint64 gen = m_pictureGen;
    const QList<PictureCallback> waiters = m_pictureWaiters.take(part);
    // Kept for a part that is named again; the bytes while they fit.
    if (!answer.ok || m_pictureBytes + answer.data.size() <= MaxPictureCacheBytes) {
        m_pictureAnswers.insert(part, answer);
        m_pictureBytes += answer.data.size();
    } else {
        m_pictureParts.remove(part); // asked again when named again
    }
    for (const PictureCallback &done : waiters)
        done(answer.ok, answer.contentType, answer.data, answer.error);
    Q_UNUSED(gen);
}

void ReaderController::resetPictures() {
    ++m_pictureGen;
    const QHash<QString, QList<PictureCallback>> waiters = m_pictureWaiters;
    m_pictureWaiters.clear();
    m_pictureAnswers.clear();
    m_pictureParts.clear();
    m_pictureQueue.clear();
    m_pictureCalls = 0;
    m_pictureBytes = 0;
    for (const QList<PictureCallback> &list : waiters) {
        for (const PictureCallback &done : list)
            done(false, QString(), QByteArray(), QStringLiteral("the document is gone"));
    }
}

void ReaderController::lostPicture(const QString &acc, const QString &id, const QString &part) {
    const LoadedPtr lm = m_cache.find(id);
    if (!recheckPictures(lm.get(), part))
        return;
    lm->picturesRechecked = true;
    reloadPictures(acc, id, lm);
}

void ReaderController::reloadPictures(const QString &acc, const QString &id, const LoadedPtr &lm) {
    const BodyPtr shown = lm->body;
    const bool quoted = lm->quotedShown;
    const QJsonObject params = bodyParams(acc, id, quoted, picturesPolicy(*lm));
    call(mname(method::MessageBody), params, RemoteTimeoutMs, [this, id, lm, shown, quoted](const CallResult &r) {
        MessageBody res;
        CallError error;
        if (!decode(r, &res, &error))
            return;
        if (lm->body != shown || lm->quotedShown != quoted || lm->loadingPictures)
            return; // another answer replaced the body meanwhile
        lm->store(std::make_shared<const MessageBody>(res), quoted, true);
        if (!m_cache.contains(id))
            m_cache.store(id, lm);
        showLoaded(id, lm);
        // The entry is shared: a conversation card of the message (whose
        // chip downloaded it) shows the pictures too.
        emit messageRefreshed(id);
    });
}

// --- message.download ---------------------------------------------------------

void ReaderController::downloadMessage(const QString &acc, const QString &id, std::function<void(const CallError &)> done) {
    download(acc, id, [done = std::move(done)](const MessagePtr &, const CallError &error) { done(error); });
}

void ReaderController::download(const QString &acc, const QString &id, DownloadDone done) {
    const bool joined = m_downloads.contains(id);
    m_downloads[id].append(done);
    if (joined)
        return; // one download per message; the others hear its answer
    if (!m_spinning.contains(id) && !m_downloadTimers.contains(id)) {
        auto *timer = new QTimer(this);
        timer->setSingleShot(true);
        connect(timer, &QTimer::timeout, this, [this, id, timer]() {
            m_downloadTimers.remove(id);
            timer->deleteLater();
            m_spinning.insert(id);
            refreshChips(id);
        });
        m_downloadTimers.insert(id, timer);
        timer->start(BodySpinnerDelayMs);
    }
    call(mname(method::MessageDownload), messageParams(acc, id), DownloadTimeoutMs,
         [this, acc, id](const CallResult &r) {
             MessageResult res;
             CallError error;
             MessagePtr m;
             if (decode(r, &res, &error))
                 m = std::make_shared<const Message>(res.message);
             endDownload(acc, id, m);
             const QList<DownloadDone> waiters = m_downloads.take(id);
             for (const DownloadDone &w : waiters)
                 w(m, error);
         });
}

void ReaderController::endDownload(const QString &acc, const QString &id, const MessagePtr &m) {
    if (QTimer *timer = m_downloadTimers.take(id)) {
        timer->stop();
        timer->deleteLater();
    }
    m_spinning.remove(id);
    const LoadedPtr lm = m_cache.find(id);
    if (lm && m) {
        lm->msg = m;
        lm->picturesRechecked = false;
        if (lm->otherBody && lm->otherBody->bodyState != BodyState::Fetched)
            lm->otherBody.reset(); // fetched again when switched to
        if (lm->body && lm->body->bodyState != BodyState::Fetched && !lm->fetching) {
            lm->body.reset();
            lm->err.reset();
            fetchMessage(acc, id, [this, id](const LoadedPtr &now) {
                showLoaded(id, now);
                emit messageRefreshed(id); // a conversation card of it too
            });
        } else if (reloadAfterDownload(lm.get())) {
            reloadPictures(acc, id, lm);
        }
    }
    refreshChips(id);
}

void ReaderController::partData(const QString &acc, const QString &id, const Attachment &a, bool remote,
                                PartDone done) {
    withDownload<MessagePart>(
        a, remote,
        [this, acc, id](const Attachment &part, std::function<void(const MessagePart &, const CallError &)> answer) {
            call(mname(method::MessagePart), messagePartParams(acc, id, part.partId), PartTimeoutMs,
                 [this, answer](const CallResult &r) {
                     // The bytes of an attachment are decoded off the main
                     // thread: they may be many.
                     using Decoded = std::pair<MessagePart, CallError>;
                     offThread<Decoded>(
                         [r] {
                             Decoded d;
                             decode(r, &d.first, &d.second);
                             return d;
                         },
                         [answer](const Decoded &d) { answer(d.first, d.second); });
                 });
        },
        [this, acc, id](DownloadDone answer) { download(acc, id, answer); }, done);
}

// --- attachments --------------------------------------------------------------

bool ReaderController::attachmentAt(int index, Attachment *a, bool *remote) const {
    if (!m_hasShown || index < 0 || index >= m_attachments.size())
        return false;
    const PartAvailability st = m_attachmentStates.at(index);
    if (st != PartAvailability::Local && st != PartAvailability::Remote)
        return false; // the tile is not enabled
    *a = m_attachments.at(index);
    *remote = st == PartAvailability::Remote;
    return true;
}

QString ReaderController::attachmentFileName(int index) const {
    if (index < 0 || index >= m_attachments.size())
        return QString();
    return fileName(QString(), m_attachments.at(index).filename);
}

QString ReaderController::newHandle(const Handle &handle) {
    // A few are alive at a time (a picker's rows, a dialog); the oldest go.
    constexpr int MaxHandles = 256;
    const QString name = QStringLiteral("h%1").arg(++m_handleSeq);
    m_handles.insert(name, handle);
    m_handleOrder.append(name);
    while (m_handleOrder.size() > MaxHandles)
        m_handles.remove(m_handleOrder.takeFirst());
    return name;
}

QString ReaderController::attachmentHandle(int index) {
    Attachment a;
    bool remote = false;
    if (!attachmentAt(index, &a, &remote))
        return QString();
    return newHandle(Handle{m_shown.accountId, m_shown.id, a.partId, false});
}

QString ReaderController::partHandle(const MessageSummary &message, const Attachment &attachment, bool remote) {
    if (message.id.isEmpty() || attachment.partId.isEmpty())
        return QString();
    Handle h{message.accountId, message.id, attachment.partId, false};
    h.bound = true;
    h.attachment = attachment;
    h.remote = remote;
    h.subject = message.subject;
    h.thread = message.threadId;
    return newHandle(h);
}

QString ReaderController::imageHandle(const QString &cidUrl) {
    htmlview::PartReference ref;
    if (!htmlview::resolveCidUrl(cidUrl, &ref))
        return QString();
    const LoadedPtr lm = m_cache.find(ref.messageId);
    if (!lm || !lm->msg || lm->msg->accountId != ref.accountId)
        return QString();
    for (Attachment a : lm->msg->attachments) {
        if (a.partId != ref.partId)
            continue;
        if (!htmlview::imageType(a.contentType))
            return QString();
        const PartState st = partState(a, lm->body.get(), m_catalog);
        if (st.state != PartAvailability::Local && st.state != PartAvailability::Remote)
            return QString();
        // An inline picture often has no name of its own: "image" and
        // the extension of its type.
        if (fileName(QString(), a.filename) == QLatin1String("attachment")) {
            QString sub = a.contentType.section(QLatin1Char(';'), 0, 0).section(QLatin1Char('/'), 1).trimmed().toLower();
            if (sub == QLatin1String("jpeg"))
                sub = QStringLiteral("jpg");
            sub.remove(QRegularExpression(QStringLiteral("[^a-z0-9]")));
            a.filename = sub.isEmpty() ? QStringLiteral("image") : QStringLiteral("image.") + sub;
        }
        return partHandle(*lm->msg, a, st.state == PartAvailability::Remote);
    }
    return QString();
}

bool ReaderController::handleTarget(const QString &handle, Handle *target) const {
    const auto it = m_handles.constFind(handle);
    if (it != m_handles.constEnd() && it->bound) {
        *target = *it;
        return true;
    }
    Attachment a;
    bool remote = false;
    if (!attachmentAt(handleIndex(handle), &a, &remote))
        return false;
    *target = Handle{m_shown.accountId, m_shown.id, a.partId, false};
    target->attachment = a;
    target->remote = remote;
    target->subject = m_shown.subject;
    target->thread = m_shown.threadId;
    return true;
}

QString ReaderController::saveAllHandle() {
    if (!m_hasShown || !m_view.saveAll)
        return QString();
    return newHandle(Handle{m_shown.accountId, m_shown.id, QString(), true});
}

int ReaderController::handleIndex(const QString &handle) const {
    const auto it = m_handles.constFind(handle);
    if (it == m_handles.constEnd() || it->all || !m_hasShown || it->account != m_shown.accountId || it->message != m_shown.id)
        return -1;
    for (int i = 0; i < m_attachments.size(); ++i) {
        if (m_attachments.at(i).partId == it->part)
            return i;
    }
    return -1;
}

QString ReaderController::handleFileName(const QString &handle) const {
    if (const auto it = m_handles.constFind(handle); it != m_handles.constEnd() && it->bound)
        return fileName(QString(), it->attachment.filename);
    return attachmentFileName(handleIndex(handle));
}

bool ReaderController::openHandle(const QString &handle) {
    return writeForOpening(handle, false);
}

bool ReaderController::previewHandle(const QString &handle) {
    return writeForOpening(handle, true);
}

bool ReaderController::writeForOpening(const QString &handle, bool preview) {
    Handle t;
    if (!handleTarget(handle, &t))
        return false;
    const Attachment a = t.attachment;
    // Without a quick look a preview is an Open, and a program is refused
    // before anything is fetched.
    if (preview && !m_previewer && executableAttachment(a.filename, a.contentType)) {
        emit toast(executableRefusal(m_catalog));
        return true;
    }
    const QString dir = openDirectory();
    partData(t.account, t.message, a, t.remote, [this, a, dir, preview](const MessagePart &res, const CallError &error) {
        if (failed(error)) {
            emit toast(rpcErrorText(m_catalog.t(QStringLiteral("Opening the attachment")), error, m_catalog));
            return;
        }
        const QString name = fileName(res.filename, a.filename);
        // By what the list said and by what the daemon served: either
        // makes it a program, and a program is never opened. A preview
        // shows it (it never runs what it shows), as GTK's does.
        const bool program = executableAttachment(a.filename, a.contentType) || executableAttachment(name, res.contentType);
        if (program && !preview) {
            emit toast(executableRefusal(m_catalog));
            return;
        }
        const QByteArray data = res.data;
        offThread<QString>([dir, name, data] { return writeOpenFile(dir, name, data); },
                           [this, preview, program](const QString &path) {
                               if (path.isEmpty()) {
                                   emit toast(attachmentTexts(m_catalog).couldNotOpen);
                                   return;
                               }
                               if (preview) {
                                   if (m_previewer && m_previewer(path))
                                       return;
                                   // No quick look: the desktop's application, as
                                   // Open, which a program never reaches.
                                   if (program) {
                                       emit toast(executableRefusal(m_catalog));
                                       return;
                                   }
                               }
                               emit openFileRequested(path);
                           });
    });
    return true;
}

bool ReaderController::askHandle(const QString &handle) {
    return writeHandle(handle, m_catalog.t(QStringLiteral("Opening the attachment")),
                       [this](const QString &path) { emit askFileRequested(path); });
}

QVariantMap ReaderController::askRef(const QString &handle) const {
    Handle t;
    if (!handleTarget(handle, &t))
        return {};
    return {{QStringLiteral("account"), t.account},
            {QStringLiteral("message"), t.message},
            {QStringLiteral("part"), t.attachment.partId},
            {QStringLiteral("contentType"), t.attachment.contentType},
            {QStringLiteral("subject"), t.subject},
            {QStringLiteral("thread"), t.thread}};
}

bool ReaderController::writeHandle(const QString &handle, const QString &what,
                                   std::function<void(const QString &)> done) {
    Handle t;
    if (!handleTarget(handle, &t))
        return false;
    const Attachment a = t.attachment;
    const QString dir = openDirectory();
    partData(t.account, t.message, a, t.remote,
             [this, a, dir, what, done = std::move(done)](const MessagePart &res, const CallError &error) {
                 if (failed(error)) {
                     emit toast(rpcErrorText(what, error, m_catalog));
                     return;
                 }
                 const QString name = fileName(res.filename, a.filename);
                 const QByteArray data = res.data;
                 offThread<QString>([dir, name, data] { return writeOpenFile(dir, name, data); },
                                    [this, done](const QString &path) {
                                        if (path.isEmpty()) {
                                            emit toast(attachmentTexts(m_catalog).couldNotOpen);
                                            return;
                                        }
                                        done(path);
                                    });
             });
    return true;
}

QVariantList ReaderController::attachmentMenu(const QString &handle, bool save) const {
    Attachment a;
    if (const auto it = m_handles.constFind(handle); it != m_handles.constEnd() && it->bound) {
        a = it->attachment;
    } else {
        const int index = handleIndex(handle);
        if (index < 0 || index >= m_attachments.size())
            return {};
        a = m_attachments.at(index);
    }
    const auto row = [](const QString &id, const QString &label, bool enabled) {
        return QVariantMap{{QStringLiteral("id"), id},
                           {QStringLiteral("label"), accountbanner::withoutMnemonic(label)},
                           {QStringLiteral("enabled"), enabled},
                           {QStringLiteral("depth"), 0},
                           {QStringLiteral("section"), false}};
    };
    QVariantList out;
    // An attached message is viewed in its own window (chipMenu, nested).
    if (attachedMessage(a))
        out.append(row(QStringLiteral("view"), attachmentTexts(m_catalog).view, true));
    // Open is the default application's, which a program never reaches.
    out.append(row(QStringLiteral("open"), m_catalog.t(QStringLiteral("_Open")),
                   !executableAttachment(a.filename, a.contentType)));
    if (save)
        out.append(row(QStringLiteral("save"), m_catalog.t(QStringLiteral("Save _As…")), true));
    return out;
}

bool ReaderController::saveHandle(const QString &handle, const QString &path) {
    Handle t;
    if (path.isEmpty() || !handleTarget(handle, &t))
        return false;
    partData(t.account, t.message, t.attachment, t.remote, [this, path](const MessagePart &res, const CallError &error) {
        const QString what = m_catalog.t(QStringLiteral("Saving the attachment"));
        if (failed(error)) {
            emit toast(rpcErrorText(what, error, m_catalog));
            return;
        }
        const QByteArray data = res.data;
        offThread<bool>([path, data] { return replaceFile(path, data); }, [this](const bool &ok) {
            if (!ok)
                emit toast(rpcErrorText(m_catalog.t(QStringLiteral("Saving the attachment")), localFailure(), m_catalog));
        });
    });
    return true;
}

bool ReaderController::saveAllHandle(const QString &handle, const QString &folder) {
    const auto it = m_handles.constFind(handle);
    if (it == m_handles.constEnd() || !it->all || !m_hasShown || it->account != m_shown.accountId || it->message != m_shown.id)
        return false;
    if (!m_view.saveAll || folder.isEmpty())
        return false;
    startSaveAll(folder);
    return true;
}

void ReaderController::openAttachment(int index) {
    openHandle(attachmentHandle(index));
}

void ReaderController::previewAttachment(int index) {
    previewHandle(attachmentHandle(index));
}

void ReaderController::saveAttachment(int index, const QString &path) {
    saveHandle(attachmentHandle(index), path);
}

void ReaderController::saveAllAttachments(const QString &folder) {
    if (!m_hasShown || !m_view.saveAll || folder.isEmpty())
        return;
    startSaveAll(folder);
}

void ReaderController::startSaveAll(const QString &folder) {
    const QString acc = m_shown.accountId;
    const QString id = m_shown.id;
    if (m_savingAll.contains(id))
        return; // another Save All of the message runs
    m_savingAll.insert(id);
    emit changed();
    const QList<Attachment> atts = m_attachments;
    const LoadedPtr lm = m_rendered;
    const bool remote = anyRemote(atts, lm ? lm->body.get() : nullptr);
    if (!remote) {
        saveNext(acc, id, folder, atts, nullptr, 0, 0, 0);
        return;
    }
    download(acc, id, [this, acc, id, folder, atts](const MessagePtr &m, const CallError &error) {
        if (failed(error)) {
            finishSaveAll(id, rpcErrorText(m_catalog.t(QStringLiteral("Saving the attachments")), error, m_catalog));
            return;
        }
        saveNext(acc, id, folder, atts, m, 0, 0, 0);
    });
}

void ReaderController::saveNext(const QString &acc, const QString &id, const QString &folder,
                                const QList<Attachment> &atts, const MessagePtr &downloaded, int index, int saved,
                                int failedCount) {
    // Parts the downloaded message no longer lists are counted and passed.
    Attachment now;
    while (index < atts.size() && !partAfterDownload(atts.at(index), downloaded.get(), &now)) {
        ++failedCount;
        ++index;
    }
    if (index >= atts.size()) {
        finishSaveAll(id, saveAllSummary(saved, failedCount, m_catalog));
        return;
    }
    partData(acc, id, now, false,
             [this, acc, id, folder, atts, downloaded, index, saved, failedCount, now](const MessagePart &res,
                                                                                         const CallError &error) {
                 if (failed(error)) {
                     saveNext(acc, id, folder, atts, downloaded, index + 1, saved, failedCount + 1);
                     return;
                 }
                 // Never a hidden file: a folder of the user's gets no
                 // name that starts with a dot from a message.
                 const QString name = visibleFileName(fileName(res.filename, now.filename));
                 const QByteArray data = res.data;
                 offThread<bool>([folder, name, data] { return !saveInto(folder, name, data).isEmpty(); },
                                 [this, acc, id, folder, atts, downloaded, index, saved, failedCount](const bool &ok) {
                                     saveNext(acc, id, folder, atts, downloaded, index + 1, saved + (ok ? 1 : 0),
                                              failedCount + (ok ? 0 : 1));
                                 });
             });
}

void ReaderController::finishSaveAll(const QString &id, const QString &text) {
    m_savingAll.remove(id);
    emit changed();
    emit toast(text);
}

void ReaderController::fetchEmbedded(int index, const QString &remoteContent, EmbeddedCallback done) {
    PartRef ref;
    if (!attachmentAt(index, &ref.attachment, &ref.remote)) {
        done(MessageEmbedded(), errPartNotFound());
        return;
    }
    ref.account = m_shown.accountId;
    ref.message = m_shown.id;
    fetchEmbedded(ref, remoteContent, std::move(done));
}

void ReaderController::fetchEmbedded(const PartRef &ref, const QString &remoteContent, EmbeddedCallback done) {
    const QString acc = ref.account;
    const QString id = ref.message;
    withDownload<MessageEmbedded>(
        ref.attachment, ref.remote,
        [this, acc, id, remoteContent](const Attachment &part,
                                       std::function<void(const MessageEmbedded &, const CallError &)> answer) {
            call(mname(method::MessageEmbedded), messageEmbeddedParams(acc, id, part.partId, remoteContent),
                 RemoteTimeoutMs, [answer](const CallResult &r) {
                     MessageEmbedded res;
                     CallError error;
                     decode(r, &res, &error);
                     answer(res, error);
                 });
        },
        [this, acc, id](DownloadDone answer) { download(acc, id, answer); }, done);
}

bool ReaderController::partRef(const QString &handle, PartRef *out) const {
    Handle t;
    if (!handleTarget(handle, &t))
        return false;
    out->account = t.account;
    out->message = t.message;
    out->subject = t.subject;
    out->thread = t.thread;
    out->attachment = t.attachment;
    out->remote = t.remote;
    return true;
}

bool ReaderController::isAttachedMessage(const QString &handle) const {
    PartRef ref;
    return partRef(handle, &ref) && attachedMessage(ref.attachment);
}

void ReaderController::showEmbedded(const MessageSummary &containing, const Attachment &part,
                                    const MessageEmbedded &res) {
    if (!m_hasShown || containing.id != m_shown.id || containing.accountId != m_shown.accountId) {
        m_expanded.clear();
        resetPictures();
    }
    ++m_generation;
    m_markReadTimer.stop();
    m_markReadIds.clear();
    m_shown = containing;
    m_hasShown = true;
    m_embedded = true;
    m_localLoaded.reset();
    m_embeddedPart = part;
    // The part the daemon rendered: after a download its number may have
    // changed (partAfterDownload).
    if (!res.partId.isEmpty())
        m_embeddedPart.partId = res.partId;
    // An entry of its own, never the cache's: the attached message has no
    // id the daemon knows it by.
    const LoadedPtr lm = std::make_shared<LoadedMessage>();
    lm->account = containing.accountId;
    lm->msg = std::make_shared<const Message>(res.message);
    lm->body = std::make_shared<const MessageBody>(res.body);
    m_embeddedLoaded = lm;
    render(lm);
}

void ReaderController::showLocal(const Message &message, const MessageBody &body) {
    if (message.id.isEmpty()) {
        clear();
        return;
    }
    const MessageSummary &summary = message;
    if (!m_hasShown || summary.id != m_shown.id || summary.accountId != m_shown.accountId) {
        m_expanded.clear();
        resetPictures();
    }
    ++m_generation;
    m_markReadTimer.stop();
    m_markReadIds.clear();
    m_shown = summary;
    m_hasShown = true;
    m_embedded = false;
    m_embeddedLoaded.reset();
    // An entry of its own, never the cache's: no message has the id.
    const LoadedPtr lm = std::make_shared<LoadedMessage>();
    lm->account = summary.accountId;
    lm->msg = std::make_shared<const Message>(message);
    lm->body = std::make_shared<const MessageBody>(body);
    m_localLoaded = lm;
    render(lm);
}

// embedded.go loadImages: message.embedded again with remote images
// allowed for this one call, shown in place of what is on display; a
// failure is a toast, and the bar offers the images again.
void ReaderController::loadEmbeddedImages() {
    const LoadedPtr lm = m_embeddedLoaded;
    if (!lm || lm->loadingImages)
        return;
    lm->loadingImages = true;
    render(lm);
    PartRef ref;
    ref.account = m_shown.accountId;
    ref.message = m_shown.id;
    ref.attachment = m_embeddedPart;
    fetchEmbedded(ref, QString::fromLatin1(remotecontent::Allow),
                  [this, lm](const MessageEmbedded &res, const CallError &error) {
                      lm->loadingImages = false;
                      if (!m_embedded || m_embeddedLoaded != lm)
                          return; // another message on show meanwhile
                      if (failed(error)) {
                          emit toast(rpcErrorText(m_catalog.t(QStringLiteral("Loading the images")), error, m_catalog));
                          render(lm);
                          return;
                      }
                      showEmbedded(m_shown, m_embeddedPart, res);
                  });
}

// --- links ----------------------------------------------------------------------

htmlview::LinkDecision ReaderController::decideLink(const QString &uri) const {
    return htmlview::decideLink(uri, m_links, m_catalog);
}

void ReaderController::activateLink(const QString &uri) {
    const htmlview::LinkDecision d = decideLink(uri);
    switch (d.kind) {
    case htmlview::LinkDecision::Kind::Refuse:
        break;
    // The encoded target from here on: what is asked about is what opens.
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

void ReaderController::confirmLink(const QString &address) {
    const QString uri = htmlview::encodedLink(address);
    const QString lower = uri.toLower();
    if (lower.startsWith(QLatin1String("http://")) || lower.startsWith(QLatin1String("https://")))
        emit openUrlRequested(uri);
}

// --- notifications --------------------------------------------------------------

// Trust changed (a key imported, confirmed or removed, a revocation
// check): what message.get says of a verdict (its signer, its notes) is
// asked again; a failure keeps what the entry had. The rows whose verdict
// changed arrive as notify.messagesChanged.
void ReaderController::refreshSignatures() {
    const QStringList ids = m_cache.ids();
    for (const QString &id : ids) {
        const LoadedPtr lm = m_cache.find(id);
        if (!lm || !lm->msg || !lm->msg->signatureSummary || lm->getting || lm->account.isEmpty())
            continue;
        lm->getting = true;
        call(mname(method::MessageGet), messageParams(lm->account, id), RpcTimeoutMs, [this, id, lm](const CallResult &r) {
            lm->getting = false;
            MessageResult res;
            CallError error;
            const bool ok = decode(r, &res, &error);
            if (ok) {
                lm->msg = std::make_shared<const Message>(res.message);
                lm->getErr.reset();
            }
            settleLoaded(id, lm);
            if (!ok)
                return;
            showLoaded(id, lm);
            emit messageRefreshed(id);
        });
    }
}

void ReaderController::handleNotification(const QString &name, const QJsonObject &params) {
    if (name == QLatin1String(notify::SignaturesChanged)) {
        refreshSignatures();
        return;
    }
    if (name != QLatin1String(notify::MessagesChanged))
        return;
    MessagesChangedNotification n;
    if (!MessagesChangedNotification::fromJson(params, &n) || n.accountId.isEmpty())
        return;
    // The daemon rebuilt messages of the account: what the cache holds of
    // it is fetched again when shown.
    m_cache.evictAccount(n.accountId);
    if (!m_hasShown || m_shown.accountId != n.accountId)
        return;
    if (!n.folderIds.isEmpty() && !m_shown.folderId.isEmpty() && !n.folderIds.contains(m_shown.folderId))
        return;
    refresh();
}

} // namespace malachi
