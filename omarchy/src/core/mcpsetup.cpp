// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/mcpsetup.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

#include <memory>

namespace malachi {

namespace mcpsetup {

namespace {

// The prefix of the bridge's reason when no Claude app was found (part of
// the install contract).
constexpr char NoClientPrefix[] = "no Claude app found";
constexpr int ReasonLimit = 200;

} // namespace

bool Status::registered() const {
    for (const Client &c : clients)
        if (c.registered)
            return true;
    return false;
}

const Client *Status::client(const QString &id) const {
    for (const Client &c : clients)
        if (c.id == id)
            return &c;
    return nullptr;
}

bool Status::registeredIn(const QString &id) const {
    const Client *c = client(id);
    return c && c->registered;
}

bool Status::fromJson(const QByteArray &json, Status *out) {
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
        return false;
    const QJsonObject o = doc.object();
    if (!o.value(QLatin1String("clients")).isArray())
        return false;
    Status s;
    s.command = o.value(QLatin1String("command")).toString();
    for (const QJsonValue &v : o.value(QLatin1String("clients")).toArray()) {
        if (!v.isObject())
            return false;
        const QJsonObject c = v.toObject();
        Client client;
        client.id = c.value(QLatin1String("id")).toString();
        client.name = c.value(QLatin1String("name")).toString();
        client.path = c.value(QLatin1String("path")).toString();
        client.other = c.value(QLatin1String("other")).toString();
        client.present = c.value(QLatin1String("present")).toBool();
        client.registered = c.value(QLatin1String("registered")).toBool();
        s.clients.append(client);
    }
    *out = s;
    return true;
}

QStringList arguments(const QString &subcommand, const QStringList &clients) {
    QStringList args{subcommand, QStringLiteral("--json")};
    for (const QString &c : clients)
        args << QStringLiteral("--client") << c;
    return args;
}

QString reason(const QByteArray &stderrText) {
    QByteArray line = stderrText.trimmed();
    const qsizetype nl = line.indexOf('\n');
    if (nl >= 0)
        line = line.left(nl).trimmed();
    if (line.size() > ReasonLimit) {
        qsizetype n = ReasonLimit;
        // Back to the start of a UTF-8 sequence.
        while (n > 0 && (static_cast<unsigned char>(line.at(n)) & 0xC0) == 0x80)
            --n;
        line = line.left(n);
    }
    return QString::fromUtf8(line);
}

bool isNoClient(const QString &r) {
    return r.startsWith(QLatin1String(NoClientPrefix));
}

QString locate(const QString &appDir) {
    if (!appDir.isEmpty()) {
        const QFileInfo beside(QDir(appDir).filePath(QLatin1String(Name)));
        if (beside.isFile() && beside.isExecutable())
            return beside.absoluteFilePath();
    }
    return QStandardPaths::findExecutable(QLatin1String(Name));
}

QStringList clientIds() {
    return {QLatin1String(ClientDesktop), QLatin1String(ClientCode)};
}

QString clientName(const QString &id) {
    if (id == QLatin1String(ClientDesktop))
        return QStringLiteral("Claude Desktop");
    if (id == QLatin1String(ClientCode))
        return QStringLiteral("Claude Code");
    return QString();
}

} // namespace mcpsetup

using namespace mcpsetup;

McpSetup::McpSetup(const Options &options, const Catalog *catalog, QObject *parent)
    : QObject(parent), m_options(options), m_catalog(catalog) {
    if (!m_options.runner)
        m_options.runner = processRunner();
}

McpSetup::Runner McpSetup::processRunner() {
    return [](const QString &program, const QStringList &args, int timeoutMs, Done done) {
        auto *process = new QProcess;
        auto over = std::make_shared<bool>(false);
        process->setProgram(program);
        process->setArguments(args);
        process->setProcessChannelMode(QProcess::SeparateChannels);
        QObject::connect(process, &QProcess::finished, process,
                         [process, done, over](int code, QProcess::ExitStatus status) {
                             if (*over)
                                 return;
                             *over = true;
                             done(status == QProcess::NormalExit ? code : -1, process->readAllStandardOutput(),
                                  process->readAllStandardError());
                             process->deleteLater();
                         });
        QObject::connect(process, &QProcess::errorOccurred, process, [process, done, over](QProcess::ProcessError e) {
            if (e != QProcess::FailedToStart || *over)
                return;
            *over = true;
            done(-1, QByteArray(), process->errorString().toUtf8());
            process->deleteLater();
        });
        QTimer::singleShot(timeoutMs, process, [process, done, over] {
            if (*over)
                return;
            *over = true;
            process->kill();
            done(-1, QByteArray(), QByteArrayLiteral("timed out"));
            process->deleteLater();
        });
        process->start();
    };
}

void McpSetup::run(const QStringList &args, Done done) {
    QPointer<McpSetup> self(this);
    m_options.runner(m_options.bridge, args, TimeoutMs, [self, done](int code, const QByteArray &out, const QByteArray &err) {
        // The page may have closed meanwhile.
        if (self)
            done(code, out, err);
    });
}

void McpSetup::query() {
    if (!bridgeFound() || !m_changing.isEmpty())
        return;
    const quint64 op = ++m_op;
    run(arguments(QStringLiteral("status")),
        [this, op](int code, const QByteArray &out, const QByteArray &err) {
            if (op == m_op)
                queried(code, out, err);
        });
}

void McpSetup::queried(int code, const QByteArray &out, const QByteArray &err) {
    Status s;
    if (code == 0 && Status::fromJson(out, &s)) {
        m_retries = 0;
        m_status = s;
        m_known = true;
        m_problem.clear();
        emit changed();
        return;
    }
    if (m_retries < m_options.retryDelaysMs.size()) {
        const int delay = m_options.retryDelaysMs.at(m_retries++);
        const quint64 op = m_op;
        QTimer::singleShot(delay, this, [this, op] {
            if (op == m_op)
                query();
        });
        return;
    }
    if (!m_known) {
        QString why = code == 0 ? QStringLiteral("no report") : reason(err);
        if (why.isEmpty())
            why = QString::number(code);
        // TRANSLATORS: %s is a one-line reason from the malachi-mcp bridge.
        m_problem = m_catalog->t(QStringLiteral("The MCP bridge did not answer: %s"), {why});
        emit changed();
    }
}

void McpSetup::set(const QString &client, bool registered) {
    if (!bridgeFound() || !m_changing.isEmpty() || client.isEmpty())
        return;
    m_changing = client;
    const quint64 op = ++m_op;
    emit changed();
    run(arguments(registered ? QStringLiteral("install") : QStringLiteral("uninstall"), {client}),
        [this, op, client, registered](int code, const QByteArray &out, const QByteArray &err) {
            if (op != m_op)
                return;
            m_changing.clear();
            Status s;
            if (code == 0 && Status::fromJson(out, &s)) {
                // The bridge's report is authoritative; it may differ
                // from what was asked for.
                m_retries = 0;
                m_status = s;
                m_known = true;
                m_problem.clear();
                emit changed();
                return;
            }
            const QString why = reason(err);
            if (isNoClient(why)) {
                emit toast(client == QLatin1String(ClientDesktop)
                               ? m_catalog->t(QStringLiteral("Claude Desktop is not installed"))
                               : m_catalog->t(QStringLiteral(
                                     "Claude Code is not installed, or has not been used in a terminal yet")));
            } else if (registered) {
                // TRANSLATORS: %s is a one-line reason from the malachi-mcp bridge.
                emit toast(m_catalog->t(QStringLiteral("The MCP bridge could not be registered: %s"), {why}));
            } else {
                // TRANSLATORS: %s is a one-line reason from the malachi-mcp bridge.
                emit toast(m_catalog->t(QStringLiteral("The MCP bridge could not be unregistered: %s"), {why}));
            }
            emit changed();
            // The app may have gone (or come) meanwhile: ask again.
            query();
        });
}

} // namespace malachi
