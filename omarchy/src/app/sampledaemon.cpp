// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/sampledaemon.h"

#include "core/apimethods.h"
#include "core/handshake.h"
#include "core/paths.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QUrl>

#include <sys/stat.h>

#include <algorithm>
#include <utility>

using namespace malachi;

namespace {

constexpr char Mail[] = "acc_sample_mail";
constexpr char Jira[] = "acc_sample_jira";

QByteArray line(const QJsonObject &o) {
    return QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
}

QJsonObject address(const QString &name, const QString &addr) {
    return QJsonObject{{"name", name}, {"address", addr}};
}

QJsonObject folder(const char *account, const char *id, const QString &name, const char *role, const char *view = "") {
    QJsonObject f{{"id", QLatin1String(id)}, {"accountId", QLatin1String(account)}, {"name", name}, {"path", name},
                  {"subscribed", true},      {"selectable", true},                  {"synced", true}};
    if (*role)
        f.insert("role", QLatin1String(role));
    if (*view)
        f.insert("virtual", QLatin1String(view));
    return f;
}

bool has(const QJsonObject &message, const char *flag) {
    return message.value("flags").toArray().contains(QLatin1String(flag));
}

} // namespace

SampleDaemon::SampleDaemon(QObject *parent)
    : QObject(parent), m_dir(QDir::tempPath() + QStringLiteral("/malachi-sample-XXXXXX")) {
    fill();
    connect(&m_server, &QLocalServer::newConnection, this, &SampleDaemon::accept);
}

SampleDaemon::~SampleDaemon() {
    if (m_peer)
        m_peer->abort();
    m_server.close();
}

bool SampleDaemon::start() {
    if (!m_dir.isValid())
        return false;
    m_socketPath = m_dir.filePath(QStringLiteral("rpc.sock"));
    m_key = rpcauth::newNonce();
    const QString keyPath = paths::keyPath(m_socketPath);
    QFile key(keyPath);
    if (!key.open(QIODevice::WriteOnly))
        return false;
    ::chmod(QFile::encodeName(keyPath).constData(), 0600);
    key.write(m_key.toHex() + '\n');
    key.close();
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    return m_server.listen(m_socketPath);
}

void SampleDaemon::accept() {
    while (QLocalSocket *peer = m_server.nextPendingConnection()) {
        if (m_peer)
            m_peer->abort();
        m_peer = peer;
        m_buffer.clear();
        m_authenticated = false;
        connect(peer, &QLocalSocket::readyRead, this, [this, peer] { read(peer); });
        connect(peer, &QLocalSocket::disconnected, peer, &QObject::deleteLater);
        read(peer);
    }
}

void SampleDaemon::read(QLocalSocket *peer) {
    if (peer != m_peer)
        return;
    m_buffer += peer->readAll();
    for (qsizetype nl; (nl = m_buffer.indexOf('\n')) >= 0;) {
        const QJsonObject message = QJsonDocument::fromJson(m_buffer.left(nl)).object();
        m_buffer.remove(0, nl + 1);
        handle(peer, message);
        if (peer != m_peer)
            return;
    }
}

void SampleDaemon::handle(QLocalSocket *peer, const QJsonObject &message) {
    const QString method = message.value("method").toString();
    const QJsonValue id = message.value("id");
    const QJsonObject params = message.value("params").toObject();
    const auto result = [&](const QJsonObject &r) {
        peer->write(line(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", r}}));
        peer->flush();
    };
    const auto refuse = [&] {
        peer->write(line(QJsonObject{{"jsonrpc", "2.0"}, {"id", id},
                                     {"error", QJsonObject{{"code", 1005}, {"message", "unauthenticated"}}}}));
        peer->flush();
        peer->disconnectFromServer();
    };
    if (!m_authenticated) {
        if (method == QLatin1String(method::SystemHello)) {
            m_clientNonce = QByteArray::fromHex(params.value("clientNonce").toString().toLatin1());
            m_daemonNonce = rpcauth::newNonce();
            result(QJsonObject{{"protocolVersion", ProtocolVersion},
                               {"daemonNonce", QString::fromLatin1(m_daemonNonce.toHex())},
                               {"daemonProof", QString::fromLatin1(
                                                   rpcauth::daemonProof(m_key, m_clientNonce, m_daemonNonce).toHex())}});
        } else if (method == QLatin1String(method::SystemAuthenticate)
                   && QByteArray::fromHex(params.value("clientProof").toString().toLatin1())
                          == rpcauth::clientProof(m_key, m_clientNonce, m_daemonNonce)) {
            m_authenticated = true;
            result(QJsonObject());
        } else {
            refuse();
        }
        return;
    }
    if (id.isUndefined())
        return;
    const QJsonObject r = answer(method, params);
    if (!m_failure.isEmpty()) {
        peer->write(line(QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"error", m_failure}}));
        peer->flush();
        m_failure = QJsonObject();
    } else {
        result(r);
    }
    for (const QJsonObject &n : std::exchange(m_notifications, {}))
        peer->write(line(QJsonObject{{"jsonrpc", "2.0"}, {"method", n.value("method")}, {"params", n.value("params")}}));
    peer->flush();
}

void SampleDaemon::refusePassword(bool jira) {
    if (!m_peer || !m_authenticated)
        return;
    m_peer->write(line(QJsonObject{{"jsonrpc", "2.0"},
                                   {"method", "notify.authRequired"},
                                   {"params", QJsonObject{{"accountId", QLatin1String(jira ? Jira : Mail)},
                                                          {"reason", 1201},
                                                          {"message", "authentication failed"}}}}));
    m_peer->flush();
}

// notify.draftsChanged for any thread of the mail account (an empty
// threadIds names every thread).
void SampleDaemon::draftsChanged() {
    m_notifications.append(QJsonObject{{"method", "notify.draftsChanged"},
                                       {"params", QJsonObject{{"accountId", QLatin1String(Mail)}, {"threadIds", QJsonArray()}}}});
}

QJsonObject SampleDaemon::find(const QString &id) const {
    for (const QJsonValue &v : m_messages) {
        if (v.toObject().value("id").toString() == id)
            return v.toObject();
    }
    return QJsonObject();
}

void SampleDaemon::change(const QJsonArray &ids, const std::function<void(QJsonObject *)> &how) {
    for (qsizetype i = 0; i < m_messages.size(); ++i) {
        QJsonObject m = m_messages.at(i).toObject();
        if (!ids.contains(m.value("id")))
            continue;
        how(&m);
        m_messages.replace(i, m);
    }
}

QJsonArray SampleDaemon::foldersOf(const QString &account) const {
    QJsonArray out;
    for (const QJsonValue &v : m_folders) {
        QJsonObject f = v.toObject();
        if (f.value("accountId").toString() != account)
            continue;
        int unread = 0, total = 0;
        for (const QJsonValue &mv : m_messages) {
            const QJsonObject m = mv.toObject();
            if (m.value("folderId") != f.value("id"))
                continue;
            ++total;
            unread += !has(m, "seen");
        }
        f.insert("unread", unread);
        f.insert("total", total);
        out.append(f);
    }
    return out;
}

// The messages a listing call asks for, newest first.
QJsonArray SampleDaemon::listed(const QJsonObject &params) const {
    const QString folderId = params.value("folderId").toString();
    const QString filter = params.value("filter").toString();
    const bool unified = params.value("unified").toString() == QLatin1String("inbox");
    QList<QJsonObject> found;
    for (const QJsonValue &v : m_messages) {
        const QJsonObject m = v.toObject();
        if (unified ? m.value("folderId").toString() != QLatin1String("f_inbox") : m.value("folderId").toString() != folderId)
            continue;
        if (filter == QLatin1String("unread") && has(m, "seen"))
            continue;
        if (filter == QLatin1String("flagged") && !has(m, "flagged"))
            continue;
        found.append(m);
    }
    std::sort(found.begin(), found.end(), [](const QJsonObject &a, const QJsonObject &b) {
        return a.value("date").toString() > b.value("date").toString();
    });
    QJsonArray out;
    for (const QJsonObject &m : found)
        out.append(m);
    return out;
}

QJsonArray SampleDaemon::sentOf(const QString &thread, const QString &folderId) const {
    QJsonArray out;
    if (folderId.isEmpty() || folderId == QLatin1String("f_sent"))
        return out;
    for (const QJsonValue &v : m_messages) {
        const QJsonObject m = v.toObject();
        if (m.value("threadId").toString() == thread && m.value("folderId").toString() == QLatin1String("f_sent"))
            out.append(m);
    }
    // Oldest first, as thread.get gives them.
    QList<QJsonValue> sorted(out.begin(), out.end());
    std::sort(sorted.begin(), sorted.end(), [](const QJsonValue &a, const QJsonValue &b) {
        return a.toObject().value("date").toString() < b.toObject().value("date").toString();
    });
    QJsonArray ordered;
    for (const QJsonValue &v : std::as_const(sorted))
        ordered.append(v);
    return ordered;
}

QJsonArray SampleDaemon::draftsOf(const QString &thread) const {
    QJsonArray out;
    for (const QJsonObject &d : std::as_const(m_drafts)) {
        if (!d.contains("comment") && find(d.value("inReplyTo").toString()).value("threadId").toString() == thread)
            out.append(d);
    }
    return out;
}

QJsonObject SampleDaemon::thread(const QString &id, const QJsonArray &members, const QString &folderId) const {
    const QJsonObject latest = members.first().toObject();
    int unread = 0;
    bool flagged = false, attachments = false;
    QJsonArray participants;
    for (const QJsonValue &v : members) {
        const QJsonObject m = v.toObject();
        unread += !has(m, "seen");
        flagged = flagged || has(m, "flagged");
        attachments = attachments || m.value("hasAttachments").toBool();
        const QJsonValue from = m.value("from").toArray().first();
        if (!participants.contains(from))
            participants.append(from);
    }
    QJsonArray flags;
    if (unread == 0)
        flags.append("seen");
    if (flagged)
        flags.append("flagged");
    return QJsonObject{{"id", id},
                       {"accountId", latest.value("accountId")},
                       {"subject", latest.value("subject")},
                       {"participants", participants},
                       {"messageCount", members.size()},
                       {"unreadCount", unread},
                       {"latestDate", latest.value("date")},
                       {"latest", latest},
                       {"snippet", latest.value("snippet")},
                       {"flags", flags},
                       {"hasAttachments", attachments},
                       {"folderIds", QJsonArray{latest.value("folderId")}},
                       {"sentCount", sentOf(id, folderId).size()},
                       {"draftCount", draftsOf(id).size()}};
}

QJsonObject SampleDaemon::answer(const QString &method, const QJsonObject &params) {
    const QJsonObject page{{"total", -1}};
    if (method == QLatin1String(method::SystemInfo)) {
        return QJsonObject{{"version", "sample"}, {"protocolVersion", ProtocolVersion},
                           {"pid", QCoreApplication::applicationPid()}, {"storePath", QString()}};
    }
    if (method == QLatin1String(method::ConfigGet))
        return QJsonObject{{"preferences", m_preferences}};
    if (method == QLatin1String(method::ConfigSet)) {
        // Members left out stay as they were.
        const QJsonObject set = params.value("preferences").toObject();
        for (auto it = set.begin(); it != set.end(); ++it)
            m_preferences.insert(it.key(), it.value());
        return QJsonObject{{"preferences", m_preferences}};
    }
    if (method == QLatin1String(method::SystemStorage))
        return QJsonObject{{"totalBytes", 48'500'000}, {"messageBytes", 41'000'000}, {"databaseBytes", 7'500'000}};
    if (method == QLatin1String(method::SenderList))
        return QJsonObject{{"senders", m_senders}};
    if (method == QLatin1String(method::SenderRemove)) {
        QJsonArray left;
        for (const QJsonValue &v : m_senders)
            if (v.toObject().value("address") != params.value("address"))
                left.append(v);
        m_senders = left;
        return QJsonObject();
    }
    if (method == QLatin1String(method::SyncTrigger))
        return QJsonObject();
    if (method == QLatin1String(method::AccountLinked))
        return QJsonObject{{"accounts", QJsonArray()}};
    if (method == QLatin1String(method::AccountDiscover)) {
        // Any address: the servers of its domain.
        const QString email = params.value("email").toString().trimmed();
        const QString domain = email.section(QLatin1Char('@'), 1).toLower();
        const auto endpoint = [&](const QString &host, int port, const char *security) {
            return QJsonObject{{"host", host}, {"port", port}, {"security", QLatin1String(security)},
                               {"username", email}, {"authMethod", "password"}};
        };
        return QJsonObject{{"config", QJsonObject{{"name", domain},
                                                  {"email", email},
                                                  {"kind", "imap"},
                                                  {"imap", endpoint(QStringLiteral("imap.") + domain, 993, "tls")},
                                                  {"smtp", endpoint(QStringLiteral("smtp.") + domain, 587, "starttls")}}},
                           {"source", "ispdb"}};
    }
    if (method == QLatin1String(method::AccountTest)) {
        const QJsonObject config = params.value("config").toObject();
        const auto endpoint = [](const QJsonObject &server, int latency) {
            const QString host = server.value("host").toString();
            // A refused certificate, until it is pinned.
            if (host.contains(QLatin1String("untrusted")) && server.value("certificateSha256").toString().isEmpty()) {
                const QJsonObject certificate{{"sha256", QString(QStringLiteral("5e")).repeated(32)},
                                              {"subject", host},
                                              {"issuer", "Invented Test CA"},
                                              {"dnsNames", QJsonArray{host}},
                                              {"selfSigned", true},
                                              {"notBefore", "2026-01-01T00:00:00Z"},
                                              {"notAfter", "2027-01-01T00:00:00Z"}};
                return QJsonObject{{"ok", false},
                                   {"error", QJsonObject{{"code", 1303},
                                                         {"message", "x509: certificate signed by unknown authority"},
                                                         {"data", QJsonObject{{"reason", "untrusted"}, {"certificate", certificate}}}}}};
            }
            return QJsonObject{{"ok", true}, {"latencyMs", latency}};
        };
        return QJsonObject{{"imap", endpoint(config.value("imap").toObject(), 14)},
                           {"smtp", endpoint(config.value("smtp").toObject(), 31)}};
    }
    if (method == QLatin1String(method::AccountDetectSite))
        return detectSite(params.value("url").toString());
    if (method == QLatin1String(method::AccountListSpaces))
        return listSpaces(params);
    if (method == QLatin1String(method::AccountAdd)) {
        const QJsonObject config = params.value("config").toObject();
        if (config.value("kind").toString() == QLatin1String("jira"))
            return addJira(config);
        const QString accountId = QStringLiteral("acc_sample_%1").arg(++m_serial);
        QJsonObject state{{"accountId", accountId}, {"status", "idle"},
                          {"lastSync", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
        m_accounts.append(QJsonObject{{"id", accountId}, {"config", config}, {"enabled", true}, {"state", state},
                                      {"capabilities", QJsonArray{"reply", "replyAll", "forward", "move", "delete",
                                                                  "archive", "junk", "compose"}}});
        const QByteArray id = accountId.toLatin1();
        m_folders.append(folder(id.constData(), QStringLiteral("f_in_%1").arg(m_serial).toLatin1().constData(),
                                QStringLiteral("INBOX"), "inbox"));
        m_notifications.append(QJsonObject{{"method", "notify.accountsChanged"}, {"params", QJsonObject()}});
        return QJsonObject{{"accountId", accountId}};
    }
    if (method == QLatin1String(method::AccountUpdate) || method == QLatin1String(method::AccountSetEnabled)) {
        for (qsizetype i = 0; i < m_accounts.size(); ++i) {
            QJsonObject a = m_accounts.at(i).toObject();
            if (a.value("id") != params.value("accountId"))
                continue;
            if (params.contains("config"))
                a.insert("config", params.value("config"));
            if (params.contains("enabled"))
                a.insert("enabled", params.value("enabled"));
            m_accounts.replace(i, a);
        }
        m_notifications.append(QJsonObject{{"method", "notify.accountsChanged"}, {"params", QJsonObject()}});
        return QJsonObject();
    }
    if (method == QLatin1String(method::AccountRemove)) {
        QJsonArray left;
        for (const QJsonValue &v : m_accounts)
            if (v.toObject().value("id") != params.value("accountId"))
                left.append(v);
        m_accounts = left;
        m_notifications.append(QJsonObject{{"method", "notify.accountsChanged"}, {"params", QJsonObject()}});
        return QJsonObject();
    }
    if (method == QLatin1String(method::AccountReorder)) {
        QJsonArray ordered;
        for (const QJsonValue &id : params.value("accountIds").toArray())
            for (const QJsonValue &v : m_accounts)
                if (v.toObject().value("id") == id)
                    ordered.append(v);
        for (const QJsonValue &v : m_accounts)
            if (!ordered.contains(v))
                ordered.append(v);
        m_accounts = ordered;
        m_notifications.append(QJsonObject{{"method", "notify.accountsChanged"}, {"params", QJsonObject()}});
        return QJsonObject();
    }
    if (method == QLatin1String(method::AccountOAuthStart)) {
        m_failure = QJsonObject{{"code", 1000}, {"message", "the samples sign in to no provider"}};
        return QJsonObject();
    }
    if (method == QLatin1String(method::AccountList))
        return QJsonObject{{"accounts", m_accounts}};
    if (method == QLatin1String(method::FolderList))
        return QJsonObject{{"folders", foldersOf(params.value("accountId").toString())}};
    if (method == QLatin1String(method::SyncStatus)) {
        QJsonArray states;
        for (const QJsonValue &a : m_accounts)
            states.append(a.toObject().value("state"));
        return QJsonObject{{"accounts", states}};
    }
    if (method == QLatin1String(method::MessageList))
        return QJsonObject{{"messages", listed(params)}, {"page", page}};
    if (method == QLatin1String(method::ThreadList) || method == QLatin1String(method::ThreadGet)) {
        // Conversations: the listed messages by their thread, in the order
        // of each one's newest.
        QStringList order;
        QHash<QString, QJsonArray> members;
        const QJsonArray all = listed(QJsonObject{{"folderId", params.value("folderId")},
                                                  {"unified", params.value("unified")},
                                                  {"filter", method == QLatin1String(method::ThreadGet)
                                                                 ? QJsonValue() : params.value("filter")}});
        for (const QJsonValue &v : all) {
            const QString t = v.toObject().value("threadId").toString();
            if (!members.contains(t))
                order.append(t);
            members[t].append(v);
        }
        if (method == QLatin1String(method::ThreadGet)) {
            const QString t = params.value("threadId").toString();
            if (!members.contains(t))
                return QJsonObject();
            const QString folderId = params.value("folderId").toString();
            // The members oldest first (thread.get), the listing has them
            // newest first.
            QJsonArray oldest;
            for (const QJsonValue &v : members.value(t))
                oldest.prepend(v);
            QJsonObject out{{"thread", thread(t, members.value(t), folderId)}, {"messages", oldest}};
            if (params.value("withSent").toBool())
                out.insert("sent", sentOf(t, folderId));
            if (params.value("withDrafts").toBool())
                out.insert("drafts", draftsOf(t));
            return out;
        }
        QJsonArray threads;
        for (const QString &t : order)
            threads.append(thread(t, members.value(t), params.value("folderId").toString()));
        return QJsonObject{{"threads", threads}, {"page", page}};
    }
    if (method == QLatin1String(method::MessageGet)) {
        QJsonObject m = find(params.value("messageId").toString());
        m.insert("attachments", m_bodies.value(m.value("id").toString()).value("attachments").toArray());
        // The daemon gives no offer for a message in the junk folder.
        if (m_offers.contains(m.value("id").toString()) && m.value("folderId").toString() != QLatin1String("f_junk"))
            m.insert("unsubscribe", m_offers.value(m.value("id").toString()));
        return QJsonObject{{"message", m}};
    }
    // Bulk mail (bulk.go): the invented newsletter's one-click request is
    // "accepted" at once, and the offer remembers when; nothing leaves
    // the samples. A message without an offer is refused as malachid
    // refuses it.
    if (method == QLatin1String(method::MessageUnsubscribe)) {
        const QString id = params.value("messageId").toString();
        if (!m_offers.contains(id) || find(id).value("folderId").toString() == QLatin1String("f_junk")) {
            m_failure = QJsonObject{{"code", 1001}, {"message", "the message offers no unsubscribe method"}};
            return QJsonObject();
        }
        const QString at = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        QJsonObject offer = m_offers.value(id);
        offer.insert("unsubscribedAt", at);
        m_offers.insert(id, offer);
        const bool mail = params.value("method").toString() == QLatin1String("mailto")
                          || offer.value("method").toString() == QLatin1String("mailto");
        return QJsonObject{{"outcome", mail ? "queued" : "unsubscribed"}, {"unsubscribedAt", at}};
    }
    if (method == QLatin1String(method::MessageBody)) {
        const QString id = params.value("messageId").toString();
        QJsonObject body = m_bodies.value(id);
        body.remove("attachments");
        body.insert("messageId", id);
        body.insert("bodyState", "fetched");
        body.insert("remoteContent", "block");
        return body;
    }
    if (method == QLatin1String(method::MessageFlag)) {
        const QJsonArray set = params.value("set").toArray(), clear = params.value("clear").toArray();
        change(params.value("messageIds").toArray(), [&](QJsonObject *m) {
            QJsonArray flags;
            for (const QJsonValue &f : m->value("flags").toArray()) {
                if (!clear.contains(f) && !set.contains(f))
                    flags.append(f);
            }
            for (const QJsonValue &f : set)
                flags.append(f);
            m->insert("flags", flags);
        });
        return QJsonObject();
    }
    if (method == QLatin1String(method::MessageMove)) {
        change(params.value("messageIds").toArray(),
               [&](QJsonObject *m) { m->insert("folderId", params.value("targetFolderId")); });
        return QJsonObject();
    }
    if (method == QLatin1String(method::MessageDelete)) {
        change(params.value("messageIds").toArray(), [&](QJsonObject *m) { m->insert("folderId", "f_trash"); });
        return QJsonObject();
    }
    if (method == QLatin1String(method::SearchQuery)) {
        const QString query = params.value("query").toString();
        QJsonArray results;
        for (const QJsonValue &v : m_messages) {
            const QJsonObject m = v.toObject();
            const QString snippet = m.value("snippet").toString();
            const qsizetype at = snippet.indexOf(query, 0, Qt::CaseInsensitive);
            if (query.isEmpty() || at < 0 || m.value("accountId").toString() != QLatin1String(Mail))
                continue;
            // Ranges count bytes of the snippet's UTF-8 (docs/api.md §4.6).
            const int start = int(snippet.left(at).toUtf8().size());
            const int end = start + int(snippet.mid(at, query.size()).toUtf8().size());
            results.append(QJsonObject{{"message", m}, {"snippet", snippet},
                                       {"ranges", QJsonArray{QJsonObject{{"start", start}, {"end", end}}}}});
        }
        return QJsonObject{{"results", results}, {"page", QJsonObject{{"total", results.size()}}}};
    }
    if (method == QLatin1String(method::IssueTransitions) || method == QLatin1String(method::IssueTransition))
        return issueAnswer(method, params);
    // Writing mail. A draft is kept for the run and listed in Drafts once
    // saved; sending moves it to Sent. Nothing is delivered anywhere.
    if (method == QLatin1String(method::DraftCreate)) {
        const QString mode = params.value("mode").toString();
        const QJsonObject original = find(params.value("messageId").toString());
        // A reply on an issue is a comment, written in the Jira account.
        if (mode != QLatin1String("new") && mode != QLatin1String("forward")
            && params.value("accountId").toString() == QLatin1String(Jira) && original.contains("issue"))
            return commentDraft(original);
        QJsonObject draft{{"accountId", QLatin1String(Mail)}, {"version", 0}, {"to", QJsonArray()},
                          {"subject", QString()}, {"textBody", QString()}};
        QString quoted = QStringLiteral("none");
        if (mode == QLatin1String("new")) {
            const QUrl mailto(params.value("mailto").toString());
            if (mailto.scheme() == QLatin1String("mailto") && !mailto.path().isEmpty())
                draft.insert("to", QJsonArray{address(QString(), mailto.path())});
        } else {
            QString subject = original.value("subject").toString();
            while (subject.startsWith(QLatin1String("Re: ")) || subject.startsWith(QLatin1String("Fwd: ")))
                subject = subject.mid(subject.indexOf(QLatin1Char(' ')) + 1);
            const QString text = m_bodies.value(original.value("id").toString()).value("text").toString();
            const QString attribution = params.value("attribution").toString();
            QString html;
            if (!attribution.isEmpty())
                html += QStringLiteral("<p>") + attribution.toHtmlEscaped() + QStringLiteral("</p>");
            html += QStringLiteral("<blockquote type=\"cite\"><p>")
                    + text.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br>")) + QStringLiteral("</p></blockquote>");
            QString plain = attribution.isEmpty() ? QString() : attribution + QLatin1Char('\n');
            for (const QString &l : text.split(QLatin1Char('\n')))
                plain += QStringLiteral("> ") + l + QLatin1Char('\n');
            draft.insert("htmlBody", html);
            draft.insert("textBody", plain);
            quoted = QStringLiteral("text");
            if (mode == QLatin1String("forward")) {
                draft.insert("subject", QStringLiteral("Fwd: ") + subject);
                draft.insert("forwarding", original.value("id"));
            } else {
                draft.insert("subject", QStringLiteral("Re: ") + subject);
                draft.insert("inReplyTo", original.value("id"));
                draft.insert("to", original.value("from"));
            }
        }
        return QJsonObject{{"draft", draft}, {"quoted", quoted}, {"blocked", QJsonObject()}};
    }
    if (method == QLatin1String(method::DraftSave)) {
        QJsonObject draft = params.value("draft").toObject();
        QString id = draft.value("id").toString();
        if (id.isEmpty())
            id = QStringLiteral("d_sample_%1").arg(++m_serial);
        const int version = m_drafts.value(id).value("version").toInt() + 1;
        const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        draft.insert("id", id);
        draft.insert("version", version);
        draft.insert("updatedAt", now);
        m_drafts.insert(id, draft);
        // A comment is no row of Drafts (a Jira account has none).
        if (draft.contains("comment"))
            return QJsonObject{{"draftId", id}, {"version", version}};
        // The draft as a row of Drafts.
        const QString messageId = QStringLiteral("m_") + id;
        const QString text = draft.value("textBody").toString();
        const QJsonObject row{{"id", messageId}, {"accountId", QLatin1String(Mail)}, {"folderId", "f_drafts"},
                              {"threadId", QStringLiteral("t_") + id},
                              {"from", QJsonArray{address(QStringLiteral("Jana Dvořáková"),
                                                          QStringLiteral("jana.dvorakova@example.com"))}},
                              {"to", draft.value("to")}, {"subject", draft.value("subject")}, {"date", now},
                              {"snippet", QString(text).replace(QLatin1Char('\n'), QLatin1Char(' ')).simplified().left(140)},
                              {"flags", QJsonArray{"seen", "draft"}}, {"hasAttachments", false}, {"size", text.size()}};
        bool listed = false;
        for (qsizetype i = 0; i < m_messages.size(); ++i) {
            if (m_messages.at(i).toObject().value("id").toString() == messageId) {
                m_messages.replace(i, row);
                listed = true;
            }
        }
        if (!listed)
            m_messages.append(row);
        m_bodies.insert(messageId, QJsonObject{{"text", text}, {"attachments", QJsonArray()}});
        draftsChanged();
        return QJsonObject{{"draftId", id}, {"version", version}};
    }
    if (method == QLatin1String(method::DraftGet))
        return QJsonObject{{"draft", m_drafts.value(params.value("draftId").toString())}};
    if (method == QLatin1String(method::DraftOpen)) {
        const QString id = params.value("messageId").toString().mid(2);
        return QJsonObject{{"draft", m_drafts.value(id)}, {"blocked", QJsonObject()}};
    }
    if (method == QLatin1String(method::DraftList)) {
        QJsonArray drafts;
        for (const QJsonObject &d : std::as_const(m_drafts))
            drafts.append(d);
        return QJsonObject{{"drafts", drafts}, {"page", page}};
    }
    if (method == QLatin1String(method::DraftDelete) || method == QLatin1String(method::MessageSend)) {
        const QString id = params.value("draftId").toString();
        const bool send = method == QLatin1String(method::MessageSend);
        if (send && m_drafts.value(id).contains("comment"))
            return sendComment(m_drafts.take(id));
        m_drafts.remove(id);
        draftsChanged();
        change(QJsonArray{QStringLiteral("m_") + id}, [&](QJsonObject *m) {
            m->insert("folderId", send ? "f_sent" : "f_gone");
            m->insert("flags", QJsonArray{"seen"});
        });
        return send ? QJsonObject{{"messageId", QStringLiteral("m_") + id}} : QJsonObject();
    }
    if (method == QLatin1String(method::DraftMarkdown))
        return QJsonObject{{"markdown", false}, {"html", QString()}};
    if (method == QLatin1String(method::AttachmentImport)) {
        const QFileInfo file(params.value("path").toString());
        return QJsonObject{{"attachment", QJsonObject{{"id", QStringLiteral("a_sample_%1").arg(++m_serial)},
                                                      {"filename", file.fileName()},
                                                      {"contentType", "application/octet-stream"},
                                                      {"size", file.size()}, {"inline", params.value("inline").toBool()}}}};
    }
    if (method == QLatin1String(method::ContactSearch)) {
        // The people of the invented mail, by a part of a name or address.
        const QString query = params.value("query").toString();
        QJsonArray contacts;
        QStringList seen;
        for (const QJsonValue &v : m_messages) {
            const QJsonObject from = v.toObject().value("from").toArray().first().toObject();
            const QString addr = from.value("address").toString();
            if (seen.contains(addr) || addr.startsWith(QLatin1String("jana."))
                || !(addr.contains(query, Qt::CaseInsensitive)
                     || from.value("name").toString().contains(query, Qt::CaseInsensitive)))
                continue;
            seen.append(addr);
            contacts.append(QJsonObject{{"name", from.value("name")}, {"address", addr}, {"source", "collected"}});
        }
        return QJsonObject{{"contacts", contacts}};
    }
    return QJsonObject();
}

void SampleDaemon::fill() {
    const QString me = QStringLiteral("jana.dvorakova@example.com");
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const QJsonObject idle{{"status", "idle"}, {"lastSync", now.toString(Qt::ISODate)}};
    const auto account = [&](const char *id, const QString &name, const char *kind, const QJsonArray &caps) {
        QJsonObject state = idle;
        state.insert("accountId", QLatin1String(id));
        return QJsonObject{{"id", QLatin1String(id)},
                           {"config", QJsonObject{{"name", name}, {"email", me}, {"kind", QLatin1String(kind)}}},
                           {"enabled", true}, {"state", state}, {"capabilities", caps}};
    };
    m_preferences = QJsonObject{{"syncIntervalSeconds", 900}, {"remoteContent", "knownSenders"}, {"offlineDays", 30},
                                {"compressStore", true},      {"attachmentOfflineDays", 30},    {"neverStoreAttachments", false}};
    m_senders = QJsonArray{QJsonObject{{"address", "tomas.holub@example.com"}, {"source", "sent"}},
                           QJsonObject{{"address", "newsletter@bluebird.invalid"}, {"source", "user"}}};
    m_accounts = {account(Mail, me, "imap",
                          QJsonArray{"reply", "replyAll", "forward", "move", "delete", "archive", "junk", "compose"}),
                  account(Jira, QStringLiteral("Acme Jira"), "jira", QJsonArray{"comment", "forward", "transition"})};
    {
        // The invented site of the Jira account (stage Q4b: its settings).
        QJsonObject jira = m_accounts.at(1).toObject();
        QJsonObject config = jira.value("config").toObject();
        config.insert("jira", QJsonObject{{"siteUrl", "https://acme.example.com"},
                                          {"deployment", "cloud"},
                                          {"cloudId", "0b7e5f4c-1d2a-4c3b-9e8f-7a6b5c4d3e2f"},
                                          {"login", me},
                                          {"spaces", QJsonArray{QJsonObject{{"id", "10001"}, {"key", "WEB"}, {"name", "Web"}}}},
                                          {"authorPrefixes", QJsonArray{"[Acme]"}}});
        jira.insert("config", config);
        m_accounts.replace(1, jira);
    }
    m_folders = {folder(Mail, "f_inbox", "INBOX", "inbox"),       folder(Mail, "f_drafts", "Drafts", "drafts"),
                 folder(Mail, "f_sent", "Sent", "sent"),          folder(Mail, "f_archive", "Archive", "archive"),
                 folder(Mail, "f_junk", "Junk", "junk"),          folder(Mail, "f_trash", "Trash", "trash"),
                 folder(Jira, "f_assigned", "assignedToMe", "", "assignedToMe"),
                 folder(Jira, "f_space_web", "Web", "")};

    int minutes = 0;
    const auto add = [&](const char *id, const char *thread, const char *folderId, const QString &name, const QString &addr,
                         const QString &subject, const QString &text, const QJsonArray &flags, int ago,
                         const QString &html = QString(), const QJsonArray &attachments = {}) {
        minutes += ago;
        const QString folderName = QLatin1String(folderId);
        m_messages.append(QJsonObject{
            {"id", QLatin1String(id)},
            {"accountId", folderName.startsWith(QLatin1String("f_space")) || folderName == QLatin1String("f_assigned")
                              ? QLatin1String(Jira) : QLatin1String(Mail)},
            {"folderId", folderName},
            {"threadId", QLatin1String(thread)},
            {"from", QJsonArray{address(name, addr)}},
            {"to", QJsonArray{address(QStringLiteral("Jana Dvořáková"), me)}},
            {"subject", subject},
            {"date", now.addSecs(-60 * minutes).toString(Qt::ISODate)},
            {"snippet", QString(text).replace(QLatin1Char('\n'), QLatin1Char(' ')).simplified().left(140)},
            {"flags", flags},
            {"hasAttachments", !attachments.isEmpty()},
            {"size", text.size()}});
        QJsonObject body{{"text", text}, {"attachments", attachments}};
        if (!html.isEmpty()) {
            body.insert("hasHtml", true);
            body.insert("html", html);
        }
        m_bodies.insert(QLatin1String(id), body);
    };
    const QJsonArray seen{"seen"};
    add("boss1", "t_boss", "f_inbox", "Tomáš Holub", "tomas.holub@example.com",
        "Prezentace pro představenstvo: slajdy do středy",
        "Jano,\n\npředstavenstvo chce v pátek případ Acme jako první bod. Mohla bys mít slajdy hotové do středy večer? "
        "Deset minut, čísla a rizika, nic víc.\n\nT.",
        QJsonArray{"flagged"}, 40);
    add("it2", "t_it2", "f_inbox", "Martin Beneš", "martin.benes@example.com", "Nový notebook je připravený",
        "Ahoj Jano,\n\nnový notebook je nastavený a čeká u mě na stole: pošta, VPN i CAD jsou nainstalované, soubory "
        "zkopírované. Stav se, kdykoli budeš mít deset minut, a přeneseme zbytek.\n\nMartin",
        {}, 35);
    add("eva2", "t_eva", "f_inbox", "Eva Králová", "eva.kralova@bluebird.invalid", "Re: Poptávka: vestavba do nového studia",
        "Dobrý den,\n\nposílám půdorys dílny a fotky stávajícího stavu. Středa ve tři nám vyhovuje.\n\nEva Králová",
        {}, 50,
        QStringLiteral("<p>Dobrý den,</p><p>posílám <b>půdorys dílny</b> a fotky stávajícího stavu. Středa ve tři nám "
                       "vyhovuje.</p><ul><li>světlá výška 5,4 m</li><li>nosnost stropu ověří statik</li></ul>"
                       "<p>Eva Králová<br>Bluebird Studio</p>"),
        QJsonArray{QJsonObject{{"partId", "2"}, {"filename", "pudorys-dilna.pdf"}, {"contentType", "application/pdf"}, {"size", 184320}},
                   QJsonObject{{"partId", "3"}, {"filename", "stav.jpg"}, {"contentType", "image/jpeg"}, {"size", 912000}}});
    add("news1", "t_news", "f_inbox", "Design Weekly", "news@designweekly.invalid",
        "Design Weekly #212: typografie na desktopu",
        "Tento týden v Design Weekly:\n\n- Proč zase vyhrávají systémová písma.\n- Tmavý režim pořádně: kontrast, vrstvy "
        "a barva stínů.\n- Rozhovor: jak navrhnout poštovního klienta, který nepřekáží.",
        {}, 120);
    add("conf1", "t_conf", "f_inbox", "DevConf Prague", "programme@devconf-prague.invalid",
        "DevConf Prague 2026: váš program na čtvrtek",
        "Dobrý den,\n\nděkujeme za registraci na DevConf Prague. Posíláme program, který jste si označila na čtvrtek.",
        seen, 180,
        QStringLiteral("<p>Dobrý den,</p><p>děkujeme za registraci na DevConf Prague. Posíláme program, který jste si "
                       "označila na čtvrtek; sály jsou ve druhém patře, registrace začíná v 8:30.</p>"
                       "<table border=\"1\" cellpadding=\"6\" style=\"border-collapse:collapse\">"
                       "<tr><th>Čas</th><th>Přednáška</th><th>Sál</th></tr>"
                       "<tr><td>9:30</td><td>Nativní desktopové aplikace v roce 2026</td><td>A1</td></tr>"
                       "<tr><td>11:00</td><td>Jedno jádro, tři okna</td><td>A1</td></tr>"
                       "<tr><td>13:30</td><td>E-mail jako nepřátelský vstup</td><td>B2</td></tr></table>"
                       "<p>Na shledanou ve čtvrtek,<br>tým DevConf</p>"));
    // A reply of mine in Sent: the Inbox shows the conversation with it.
    add("sent2", "t_eva", "f_sent", "Jana Dvořáková", me, "Re: Poptávka: vestavba do nového studia",
        "Dobrý den, paní Králová,\n\nděkuji za poptávku. Pošlete prosím půdorys a fotky stávajícího stavu; můžeme se "
        "potkat na místě ve středu ve tři?\n\nJana Dvořáková",
        seen, 60 * 20);
    add("eva1", "t_eva", "f_inbox", "Eva Králová", "eva.kralova@bluebird.invalid", "Poptávka: vestavba do nového studia",
        "Vážená paní Dvořáková,\n\nnašli jsme vás přes Acme Logistics, kteří vás vřele doporučili. Stěhujeme studio do "
        "bývalé dílny v Karlíně (asi 220 m²) a potřebujeme ocelové mezipatro, zábradlí a schodiště.\n\nS pozdravem\nEva Králová",
        seen, 60 * 6);
    add("it1", "t_it1", "f_inbox", "Martin Beneš", "martin.benes@example.com", "Odstávka serverů v sobotu",
        "Ahoj,\n\nsouborový a poštovní server budou v sobotu od 8:00 asi do 11:00 mimo provoz kvůli výměně disků.\n\nMartin",
        seen, 60 * 30);
    add("sent1", "t_boss", "f_sent", "Jana Dvořáková", me, "Re: Prezentace pro představenstvo: slajdy do středy",
        "Tomáši,\n\nstihnu to. Pošlu ve středu odpoledne.\n\nJana", seen, 5);
    add("old1", "t_old", "f_archive", "Acme Logistics", "fakturace@acme-logistics.invalid", "Faktura 2026-118",
        "Dobrý den,\n\nv příloze posíláme fakturu za listopad.", seen, 60 * 24 * 9);
    add("web1", "t_web1", "f_space_web", "Petr Novotný", "petr.novotny@example.com", "WEB-42: Kontaktní formulář neodesílá",
        "Formulář na stránce Kontakt po odeslání zobrazí chybu 500.", {}, 60);
    fillIssues(add);
    // Bulk mail (the strip above the message, bulk.go): Design Weekly is a
    // newsletter whose List-Unsubscribe offers one click, the DevConf
    // programme an automated message without an offer.
    change(QJsonArray{"news1"}, [](QJsonObject *m) {
        m->insert("bulk", QJsonObject{{"kind", "newsletter"},
                                      {"listId", "weekly.designweekly.invalid"},
                                      {"domain", "designweekly.invalid"}});
    });
    change(QJsonArray{"conf1"}, [](QJsonObject *m) {
        m->insert("bulk", QJsonObject{{"kind", "automated"}, {"domain", "devconf-prague.invalid"}});
    });
    m_offers.insert(QStringLiteral("news1"), QJsonObject{{"method", "oneClick"}, {"target", "designweekly.invalid"}});
    // A reply not sent yet, to Eva's newest: a draft card in the
    // conversation.
    m_drafts.insert(QStringLiteral("d_eva"),
                    QJsonObject{{"id", "d_eva"},
                                {"accountId", QLatin1String(Mail)},
                                {"version", 1},
                                {"updatedAt", now.addSecs(-60 * 20).toString(Qt::ISODate)},
                                {"to", QJsonArray{address(QStringLiteral("Eva Králová"), QStringLiteral("eva.kralova@bluebird.invalid"))}},
                                {"subject", "Re: Poptávka: vestavba do nového studia"},
                                {"inReplyTo", "eva2"},
                                {"textBody", "Dobrý den,\n\nděkuji za podklady, ve středu ve tři u vás. Statika "
                                             "zajistíme my.\n\nJana"},
                                {"htmlBody", "<p>Dobrý den,</p><p>děkuji za podklady, ve středu ve tři u vás. Statika "
                                             "zajistíme my.</p><p>Jana</p>"}});
}

// --- the Jira assistant -------------------------------------------------------------

namespace {

// The host of what was typed or stored: "acme.example.com" of
// "https://acme.example.com/jira".
QString siteHost(const QString &url) {
    const QString trimmed = url.trimmed();
    const QUrl u = QUrl::fromUserInput(trimmed.contains(QLatin1String("://")) ? trimmed : QStringLiteral("https://") + trimmed);
    return u.host().toLower();
}

bool inventedHost(const QString &host) {
    return host == QLatin1String("example.com") || host.endsWith(QLatin1String(".example.com"))
           || host.endsWith(QLatin1String(".invalid"));
}

} // namespace

QJsonObject SampleDaemon::detectSite(const QString &url) {
    const QString host = siteHost(url);
    if (!inventedHost(host)) {
        // Nothing real is ever asked: what is no invented site is no Jira.
        m_failure = QJsonObject{{"code", 1302}, {"message", "the samples know only invented sites"}};
        return QJsonObject();
    }
    QString title = host.section(QLatin1Char('.'), 0, 0);
    if (!title.isEmpty())
        title[0] = title.at(0).toUpper();
    if (host.contains(QLatin1String("datacenter")))
        return QJsonObject{{"kind", "jira"}, {"siteUrl", QStringLiteral("https://") + host}, {"deployment", "datacenter"},
                           {"title", title}, {"version", "9.12.4"}};
    return QJsonObject{{"kind", "jira"},
                       {"siteUrl", QStringLiteral("https://") + host},
                       {"deployment", "cloud"},
                       {"cloudId", "3f2a1b0c-9d8e-4f7a-8b6c-5d4e3f2a1b0c"},
                       {"title", title}};
}

QJsonObject SampleDaemon::listSpaces(const QJsonObject &params) {
    const QJsonObject jira = params.value("config").toObject().value("jira").toObject();
    const QString token = params.value("credentials").toObject().value("password").toString();
    const bool stored = !params.value("accountId").toString().isEmpty();
    if (!inventedHost(siteHost(jira.value("siteUrl").toString()))) {
        m_failure = QJsonObject{{"code", 1001}, {"message", "the samples know only invented sites"}};
        return QJsonObject();
    }
    if (token.isEmpty() && !stored) {
        m_failure = QJsonObject{{"code", 1200}, {"message", "no token"}};
        return QJsonObject();
    }
    if (token.contains(QLatin1String("bad"))) {
        m_failure = QJsonObject{{"code", 1201}, {"message", "the site refused the token"}};
        return QJsonObject();
    }
    const bool counts = params.value("counts").toBool();
    const int days = jira.value("offlineDays").toInt() > 0 ? jira.value("offlineDays").toInt() : 30;
    const auto space = [&](const char *id, const char *key, const QString &name, int issues, bool desk = false) {
        QJsonObject s{{"id", QLatin1String(id)}, {"key", QLatin1String(key)}, {"name", name},
                      {"issues", counts ? issues * days / 30 : -1}};
        if (desk)
            s.insert("serviceDesk", true);
        return s;
    };
    const auto status = [](const char *id, const QString &name, const char *category) {
        return QJsonObject{{"id", QLatin1String(id)}, {"name", name}, {"category", QLatin1String(category)}};
    };
    return QJsonObject{
        {"user", QJsonObject{{"name", QStringLiteral("Jana Dvořáková")}, {"email", QStringLiteral("jana.dvorakova@example.com")}}},
        {"spaces", QJsonArray{space("10001", "WEB", QStringLiteral("Web"), 42), space("10002", "OPS", QStringLiteral("Operations"), 17, true),
                              space("10003", "MOB", QStringLiteral("Mobile App"), 8), space("10004", "DOC", QStringLiteral("Documentation"), 3)}},
        {"statuses", QJsonArray{status("1", QStringLiteral("To Do"), "todo"), status("3", QStringLiteral("In Progress"), "inProgress"),
                                status("10010", QStringLiteral("In Review"), "inProgress"), status("10011", QStringLiteral("Done"), "done"),
                                status("10012", QStringLiteral("Won't Do"), "done")}}};
}

QJsonObject SampleDaemon::addJira(const QJsonObject &config) {
    const QString accountId = QStringLiteral("acc_sample_%1").arg(++m_serial);
    QJsonObject state{{"accountId", accountId}, {"status", "idle"},
                      {"lastSync", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
    m_accounts.append(QJsonObject{{"id", accountId}, {"config", config}, {"enabled", true}, {"state", state},
                                  {"capabilities", QJsonArray{"comment", "forward", "transition"}}});
    const QByteArray id = accountId.toLatin1();
    const QJsonObject jira = config.value("jira").toObject();
    const QJsonArray disabled = jira.value("disabledFolders").toArray();
    for (const char *view : {"assignedToMe", "watching", "open"}) {
        if (disabled.contains(QLatin1String(view)))
            continue;
        const QByteArray folderId = QByteArray("f_") + view + '_' + QByteArray::number(m_serial);
        m_folders.append(folder(id.constData(), folderId.constData(), QLatin1String(view), "", view));
    }
    for (const QJsonValue &v : jira.value("spaces").toArray()) {
        const QJsonObject sp = v.toObject();
        const QByteArray folderId = "space:" + sp.value("id").toString().toLatin1();
        m_folders.append(folder(id.constData(), folderId.constData(), sp.value("name").toString(), ""));
    }
    m_notifications.append(QJsonObject{{"method", "notify.accountsChanged"}, {"params", QJsonObject()}});
    return QJsonObject{{"accountId", accountId}};
}

// --- Jira issues (stage Q4b) ---------------------------------------------------------

namespace {

QJsonObject issueInfo(const QString &key, const QString &summary, const QString &status, const char *category,
                      const QString &type, const QString &priority, const QString &assignee, const QString &reporter,
                      bool desk = false) {
    QJsonObject i{{"key", key},
                  {"url", QStringLiteral("https://acme.example.com/browse/") + key},
                  {"summary", summary},
                  {"status", status},
                  {"statusCategory", QLatin1String(category)},
                  {"type", type},
                  {"priority", priority},
                  {"assignee", assignee},
                  {"reporter", reporter}};
    if (desk)
        i.insert("commentVisibilities", QJsonArray{"public", "internal"});
    return i;
}

// The members of IssueInfo in a message's "issue" (the rest is the item's).
const char *const IssueInfoKeys[] = {"key",      "url",      "summary",  "status",       "statusCategory",       "type",
                                     "priority", "assignee", "reporter", "assignedToMe", "commentVisibilities", "watching"};

QJsonObject infoOf(const QJsonObject &issue) {
    QJsonObject out;
    for (const char *k : IssueInfoKeys) {
        if (issue.contains(QLatin1String(k)))
            out.insert(QLatin1String(k), issue.value(QLatin1String(k)));
    }
    return out;
}

// The workflow of every invented issue: the site's order; the one to the
// status the issue is in is offered too, as a site does (the client drops
// it). Resolve needs a screen of the site.
struct SampleTransition {
    const char *id;
    const char *name;
    const char *to;
    const char *category;
    bool needsInput;
};
const SampleTransition Workflow[] = {
    {"11", "Vrátit do K řešení", "K řešení", "todo", false},
    {"21", "Zahájit práci", "Probíhá", "inProgress", false},
    {"31", "Vyřešit", "Hotovo", "done", true},
    {"41", "Hotovo", "Hotovo", "done", false},
};

} // namespace

void SampleDaemon::fillIssues(const std::function<void(const char *, const char *, const char *, const QString &,
                                                       const QString &, const QString &, const QString &,
                                                       const QJsonArray &, int, const QString &, const QJsonArray &)> &add) {
    const QString petr = QStringLiteral("Petr Novotný"), lucie = QStringLiteral("Lucie Marková"),
                  jana = QStringLiteral("Jana Dvořáková");
    const QJsonObject web42 = issueInfo("WEB-42", QStringLiteral("Kontaktní formulář neodesílá"), QStringLiteral("K řešení"),
                                        "todo", QStringLiteral("Chyba"), QStringLiteral("Vysoká"), jana, petr);
    const QJsonObject web57 = issueInfo("WEB-57", QStringLiteral("Tmavý režim na mobilu"), QStringLiteral("Probíhá"),
                                        "inProgress", QStringLiteral("Úkol"), QStringLiteral("Střední"), lucie, jana);
    const QJsonObject sd7 = issueInfo("SD-7", QStringLiteral("Nejde přihlášení do zákaznického portálu"),
                                      QStringLiteral("Čeká na podporu"), "todo", QStringLiteral("Požadavek"),
                                      QStringLiteral("Vysoká"), jana, QStringLiteral("Eva Králová"), true);
    const auto issue = [&](const char *id, QJsonObject info, const char *item, const QJsonObject &extra = {}) {
        info.insert("item", QLatin1String(item));
        for (auto it = extra.begin(); it != extra.end(); ++it)
            info.insert(it.key(), it.value());
        change(QJsonArray{QLatin1String(id)}, [&](QJsonObject *m) { m->insert("issue", info); });
    };
    issue("web1", web42, "description");
    add("web2", "t_web1", "f_space_web", petr, "petr.novotny@example.com", "WEB-42: Kontaktní formulář neodesílá",
        QString(), QJsonArray{"seen"}, -50, QString(), {});
    issue("web2", web42, "event",
          QJsonObject{{"changes", QJsonArray{QJsonObject{{"field", "assignee"}, {"from", QString()}, {"to", jana}}}}});
    add("web3", "t_web1", "f_space_web", lucie, "lucie.markova@example.com", "WEB-42: Kontaktní formulář neodesílá",
        QStringLiteral("Chyba je ve validaci telefonního čísla: s mezerou za předvolbou server spadne. Opravu mám rozpracovanou."),
        {}, -5, QString(), {});
    issue("web3", web42, "comment");
    add("web57", "t_web57", "f_space_web", jana, "jana.dvorakova@example.com", "WEB-57: Tmavý režim na mobilu",
        QStringLiteral("Na telefonech se tmavým režimem je text patičky téměř nečitelný."), QJsonArray{"seen"}, 60 * 5, QString(), {});
    issue("web57", web57, "description", QJsonObject{{"mine", true}});
    add("sd7", "t_sd7", "f_assigned", QStringLiteral("Eva Králová"), "eva.kralova@bluebird.invalid",
        "SD-7: Nejde přihlášení do zákaznického portálu",
        QStringLiteral("Od včerejška se nemůžeme přihlásit do portálu, po zadání hesla se stránka jen obnoví."), {}, 60 * 2, QString(), {});
    issue("sd7", sd7, "description", QJsonObject{{"assignedToMe", true}, {"via", "portal"}});
}

QJsonObject SampleDaemon::issueAnswer(const QString &method, const QJsonObject &params) {
    const QJsonObject message = find(params.value("messageId").toString());
    const QJsonObject issue = message.value("issue").toObject();
    if (message.isEmpty() || issue.isEmpty() || message.value("accountId") != params.value("accountId")) {
        m_failure = QJsonObject{{"code", 1102}, {"message", "no such issue"}};
        return QJsonObject();
    }
    if (method == QLatin1String(method::IssueTransitions)) {
        QJsonArray transitions;
        for (const SampleTransition &t : Workflow) {
            QJsonObject o{{"id", QLatin1String(t.id)}, {"name", QString::fromUtf8(t.name)}, {"to", QString::fromUtf8(t.to)},
                          {"toCategory", QLatin1String(t.category)}};
            if (t.needsInput)
                o.insert("needsInput", true);
            transitions.append(o);
        }
        return QJsonObject{{"issue", infoOf(issue)}, {"transitions", transitions}};
    }
    const QString wanted = params.value("transitionId").toString();
    for (const SampleTransition &t : Workflow) {
        if (wanted != QLatin1String(t.id))
            continue;
        if (t.needsInput) {
            m_failure = QJsonObject{{"code", 1001}, {"message", "the transition needs input on the site"}};
            return QJsonObject();
        }
        // Every item of the issue has the new status.
        const QString key = issue.value("key").toString();
        QJsonArray ids;
        for (const QJsonValue &v : std::as_const(m_messages)) {
            if (v.toObject().value("issue").toObject().value("key").toString() == key)
                ids.append(v.toObject().value("id"));
        }
        change(ids, [&](QJsonObject *m) {
            QJsonObject i = m->value("issue").toObject();
            i.insert("status", QString::fromUtf8(t.to));
            i.insert("statusCategory", QLatin1String(t.category));
            m->insert("issue", i);
        });
        m_notifications.append(QJsonObject{{"method", "notify.messagesChanged"},
                                           {"params", QJsonObject{{"accountId", QLatin1String(Jira)},
                                                                  {"folderIds", QJsonArray{message.value("folderId")}}}}});
        return QJsonObject{{"issue", infoOf(find(message.value("id").toString()).value("issue").toObject())}};
    }
    m_failure = QJsonObject{{"code", 1001}, {"message", "no such transition"}};
    return QJsonObject();
}

QJsonObject SampleDaemon::commentDraft(const QJsonObject &original) {
    const QJsonObject info = infoOf(original.value("issue").toObject());
    const QString visibility = info.contains("commentVisibilities") ? QStringLiteral("public") : QString();
    QJsonObject draft{{"accountId", QLatin1String(Jira)},
                      {"version", 0},
                      {"to", QJsonArray()},
                      {"subject", original.value("subject")},
                      {"textBody", QString()},
                      {"inReplyTo", original.value("id")},
                      {"comment", QJsonObject{{"issue", info}, {"visibility", visibility}}}};
    return QJsonObject{{"draft", draft}, {"quoted", "none"}, {"blocked", QJsonObject()}};
}

// A sent comment goes as Jira's do: through the outbox, and then it is an
// item of its issue, mine.
QJsonObject SampleDaemon::sendComment(const QJsonObject &draft) {
    const QJsonObject original = find(draft.value("inReplyTo").toString());
    const QJsonObject comment = draft.value("comment").toObject();
    QJsonObject issue = original.value("issue").toObject();
    for (const char *k : {"changes", "via", "edited", "visibility"})
        issue.remove(QLatin1String(k));
    issue.insert("item", "comment");
    issue.insert("mine", true);
    if (comment.value("visibility").toString() == QLatin1String("internal"))
        issue.insert("visibility", "internal");
    const QString id = QStringLiteral("c_sample_%1").arg(++m_serial);
    const QString text = draft.value("textBody").toString();
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    m_messages.append(QJsonObject{
        {"id", id},
        {"accountId", QLatin1String(Jira)},
        {"folderId", original.value("folderId")},
        {"threadId", original.value("threadId")},
        {"from", QJsonArray{address(QStringLiteral("Jana Dvořáková"), QStringLiteral("jana.dvorakova@example.com"))}},
        {"to", QJsonArray()},
        {"subject", original.value("subject")},
        {"date", now},
        {"snippet", QString(text).replace(QLatin1Char('\n'), QLatin1Char(' ')).simplified().left(140)},
        {"flags", QJsonArray{"seen"}},
        {"hasAttachments", false},
        {"size", text.size()},
        {"issue", issue}});
    m_bodies.insert(id, QJsonObject{{"text", text}, {"attachments", QJsonArray()}});
    m_notifications.append(QJsonObject{{"method", "notify.messagesChanged"},
                                       {"params", QJsonObject{{"accountId", QLatin1String(Jira)},
                                                              {"folderIds", QJsonArray{original.value("folderId")}}}}});
    return QJsonObject{{"messageId", id}};
}
