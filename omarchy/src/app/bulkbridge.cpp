// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/bulkbridge.h"

#include "app/gohost.h"
#include "app/translator.h"

#include "core/apimethods.h"
#include "core/catalog.h"
#include "core/connection.h"
#include "core/readerformat.h"
#include "core/rpcclient.h"

// The Go archive's own header (written by the build next to the archive):
// ombulkStrip, ombulkConfirm, ombulkOutcome, ombulkErrorWhat.
#include "libomarchygo.h"

#include <QJsonDocument>
#include <QTimer>

#include <cstdlib>

using namespace malachi;

namespace {

// bulk.go unsubscribeTimeout: the daemon may verify the message and talk
// to the sender's server (15 s) first.
constexpr int UnsubscribeTimeoutMs = 30000;

QByteArray compact(const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

// An answer of the archive (malloc'ed JSON), freed.
QJsonObject taken(char *out) {
    if (!out)
        return QJsonObject();
    const QJsonObject o = QJsonDocument::fromJson(QByteArray(out)).object();
    std::free(out);
    return o;
}

} // namespace

BulkBridge::BulkBridge(Connection *connection, Translator *translator, Settings *settings, const Catalog *catalog,
                       RoleOf roleOf, OwnerAlive ownerAlive, QObject *parent)
    : QObject(parent), m_connection(connection), m_catalog(catalog), m_roleOf(std::move(roleOf)),
      m_ownerAlive(std::move(ownerAlive)), m_host(GoHost::acquire(connection, translator, settings)) {
    if (translator) {
        connect(translator, &Translator::changed, this, [this] {
            m_host->updateCatalog();
            bump();
        });
    }
    m_host->updateCatalog();
}

BulkBridge::~BulkBridge() = default;

void BulkBridge::bump() {
    ++m_revision;
    emit revisionChanged();
}

QJsonObject BulkBridge::viewOf(const QVariantMap &ref) const {
    const QString id = ref.value(QStringLiteral("messageId")).toString();
    QJsonObject message = QJsonObject::fromVariantMap(ref.value(QStringLiteral("message")).toMap());
    if (const auto it = m_offers.constFind(id); it != m_offers.constEnd() && message.contains(QStringLiteral("unsubscribe")))
        message.insert(QStringLiteral("unsubscribe"), *it);
    const QString role = m_roleOf ? m_roleOf(ref.value(QStringLiteral("accountId")).toString(),
                                             ref.value(QStringLiteral("folderId")).toString())
                                  : QString();
    return QJsonObject{{QStringLiteral("role"), role},
                       {QStringLiteral("busy"), m_busy.contains(id)},
                       {QStringLiteral("message"), message}};
}

QVariantMap BulkBridge::strip(const QVariantMap &ref) const {
    if (ref.isEmpty())
        return QVariantMap{{QStringLiteral("shown"), false}};
    const QByteArray view = compact(viewOf(ref));
    return taken(ombulkStrip(const_cast<char *>(view.constData()))).toVariantMap();
}

QString BulkBridge::ownerFor(const QString &owner) const {
    if (owner.isEmpty() || owner == QLatin1String("main"))
        return QStringLiteral("main");
    return m_ownerAlive && m_ownerAlive(owner) ? owner : QStringLiteral("main");
}

bool BulkBridge::unsubscribe(const QVariantMap &ref, const QString &owner) {
    const QString id = ref.value(QStringLiteral("messageId")).toString();
    if (id.isEmpty() || m_busy.contains(id))
        return false;
    const QJsonObject view = viewOf(ref);
    const QByteArray raw = compact(view);
    const QJsonObject q = taken(ombulkConfirm(const_cast<char *>(raw.constData())));
    if (!q.value(QStringLiteral("shown")).toBool())
        return false;
    Pending p;
    p.step = q.value(QStringLiteral("page")).toBool() ? Step::Page : Step::Unsubscribe;
    p.owner = owner;
    p.account = ref.value(QStringLiteral("accountId")).toString();
    p.message = id;
    p.url = q.value(QStringLiteral("openUrl")).toString();
    p.view = view;
    ask(q, p);
    return true;
}

void BulkBridge::ask(const QJsonObject &q, const Pending &pending) {
    const int id = ++m_nextQuestion;
    m_questions.insert(id, pending);
    const QString confirm = q.value(QStringLiteral("confirm")).toString();
    QVariantList choices{QVariantMap{{QStringLiteral("id"), QStringLiteral("cancel")},
                                     {QStringLiteral("title"), q.value(QStringLiteral("cancel")).toString()},
                                     {QStringLiteral("style"), QStringLiteral("default")}}};
    if (!confirm.isEmpty())
        choices.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("go")},
                                   {QStringLiteral("title"), confirm},
                                   {QStringLiteral("style"), QStringLiteral("suggested")}});
    // GTK's dialog: the suggested response is the default (Enter), close
    // is Cancel; one that only informs has Close alone.
    emit question(QVariantMap{{QStringLiteral("id"), id},
                              {QStringLiteral("owner"), ownerFor(pending.owner)},
                              {QStringLiteral("heading"), q.value(QStringLiteral("heading")).toString()},
                              {QStringLiteral("body"), q.value(QStringLiteral("body")).toString()},
                              {QStringLiteral("choices"), choices},
                              {QStringLiteral("default"), confirm.isEmpty() ? QStringLiteral("cancel") : QStringLiteral("go")}});
}

bool BulkBridge::action(const QString &name, const QVariantMap &args) {
    if (name != QLatin1String("answerQuestion"))
        return false;
    const int id = args.value(QStringLiteral("id")).toInt();
    const auto it = m_questions.find(id);
    if (it == m_questions.end())
        return false;
    const Pending p = *it;
    m_questions.erase(it);
    if (args.value(QStringLiteral("choice")).toString() != QLatin1String("go"))
        return true;
    switch (p.step) {
    case Step::Page:
        // https only, never anything else the mail carries.
        if (!p.url.isEmpty())
            emit openUrlRequested(p.url);
        break;
    case Step::Unsubscribe:
        call(p, QString());
        break;
    case Step::Mailto:
        call(p, QStringLiteral("mailto"));
        break;
    }
    return true;
}

void BulkBridge::call(const Pending &pending, const QString &way) {
    if (m_busy.contains(pending.message))
        return;
    m_busy.insert(pending.message);
    bump();
    QJsonObject params{{QStringLiteral("accountId"), pending.account}, {QStringLiteral("messageId"), pending.message}};
    if (!way.isEmpty())
        params.insert(QStringLiteral("method"), way);
    const QString name = QString::fromLatin1(malachi::method::MessageUnsubscribe);
    const auto done = [this, pending](const CallResult &r) {
        m_busy.remove(pending.message);
        if (!r.ok) {
            qWarning("malachi.bulk: message.unsubscribe: %s", qPrintable(r.error.text()));
            char *w = ombulkErrorWhat();
            const QString what = w ? QString::fromUtf8(w) : QString();
            std::free(w);
            if (m_catalog)
                emit toast(ownerFor(pending.owner), reading::rpcErrorText(what, r.error, *m_catalog));
            bump();
            return;
        }
        answered(pending, r.object());
        bump();
    };
    RpcClient *client = m_connection ? m_connection->client() : nullptr;
    if (!client) {
        QTimer::singleShot(0, this, [done, name] {
            CallResult r;
            r.error.kind = CallError::Kind::NotConnected;
            r.error.method = name;
            done(r);
        });
        return;
    }
    client->call(this, name, params, done, UnsubscribeTimeoutMs);
}

void BulkBridge::answered(const Pending &pending, const QJsonObject &result) {
    const QByteArray view = compact(pending.view);
    const QByteArray res = compact(result);
    const QJsonObject out = taken(ombulkOutcome(const_cast<char *>(view.constData()), const_cast<char *>(res.constData())));
    const QJsonValue offer = out.value(QStringLiteral("offer"));
    if (offer.isObject())
        m_offers.insert(pending.message, offer.toObject());
    const QString text = out.value(QStringLiteral("toast")).toString();
    if (!text.isEmpty())
        emit toast(ownerFor(pending.owner), text);
    const QJsonObject unverified = out.value(QStringLiteral("unverified")).toObject();
    if (unverified.value(QStringLiteral("shown")).toBool()) {
        Pending next = pending;
        next.step = Step::Mailto;
        ask(unverified, next);
    }
    // Only for a web-page offer, confirmed already.
    const QString url = out.value(QStringLiteral("openUrl")).toString();
    if (!url.isEmpty())
        emit openUrlRequested(url);
}
