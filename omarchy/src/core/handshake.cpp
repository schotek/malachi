// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/handshake.h"

#include "core/apimethods.h"
#include "core/daemonkey.h"
#include "core/jsonrpc.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>

#include <cmath>

namespace malachi {

namespace rpcauth {

namespace {

// Starts the message of every proof: it keeps these MACs apart from any
// other use of a key and names the construction's version.
const char Label[] = "malachi-rpc-auth-v1";

int lowerHexDigit(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

QByteArray proof(const QByteArray &key, const char *role, const QByteArray &clientNonce, const QByteArray &daemonNonce) {
    return QMessageAuthenticationCode::hash(proofMessage(QByteArray(role), clientNonce, daemonNonce), key,
                                            QCryptographicHash::Sha256);
}

} // namespace

QByteArray newNonce() {
    quint32 words[Size / 4];
    QRandomGenerator::system()->fillRange(words);
    return QByteArray(reinterpret_cast<const char *>(words), Size);
}

QByteArray hex(const QByteArray &bytes) {
    return bytes.toHex();
}

QByteArray decodeHex32(const QByteArray &text) {
    if (text.size() != 2 * Size)
        return QByteArray();
    QByteArray out(Size, '\0');
    for (int i = 0; i < Size; ++i) {
        const int hi = lowerHexDigit(text.at(2 * i));
        const int lo = lowerHexDigit(text.at(2 * i + 1));
        if (hi < 0 || lo < 0)
            return QByteArray();
        out[i] = char(hi << 4 | lo);
    }
    return out;
}

QByteArray proofMessage(const QByteArray &role, const QByteArray &clientNonce, const QByteArray &daemonNonce) {
    QByteArray message(Label);
    message.append('\0');
    message.append(role);
    message.append('\0');
    message.append(clientNonce);
    message.append(daemonNonce);
    return message;
}

QByteArray daemonProof(const QByteArray &key, const QByteArray &clientNonce, const QByteArray &daemonNonce) {
    return proof(key, "daemon", clientNonce, daemonNonce);
}

QByteArray clientProof(const QByteArray &key, const QByteArray &clientNonce, const QByteArray &daemonNonce) {
    return proof(key, "client", clientNonce, daemonNonce);
}

bool constantTimeEqual(const QByteArray &a, const QByteArray &b) {
    if (a.size() != b.size())
        return false;
    volatile unsigned char difference = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        difference = difference | static_cast<unsigned char>(a.at(i) ^ b.at(i));
    return difference == 0;
}

} // namespace rpcauth

// --- HandshakeFailure ------------------------------------------------------

QString HandshakeFailure::name() const {
    switch (reason) {
    case Reason::None:
        return QString();
    case Reason::ProtocolMismatch:
        return QStringLiteral("protocolMismatch");
    case Reason::KeyUnavailable:
        return QStringLiteral("keyUnavailable");
    case Reason::DaemonUnproven:
        return QStringLiteral("daemonUnproven");
    case Reason::Rejected:
        return QStringLiteral("rejected");
    case Reason::Malformed:
        return QStringLiteral("malformed");
    case Reason::TimedOut:
        return QStringLiteral("timedOut");
    }
    return QString();
}

QString HandshakeFailure::text() const {
    switch (reason) {
    case Reason::None:
        return QString();
    case Reason::ProtocolMismatch:
        return QStringLiteral("malachid speaks protocol version %1, this client %2").arg(daemonVersion).arg(ProtocolVersion);
    case Reason::KeyUnavailable:
        if (detail.isEmpty())
            return QStringLiteral("cannot use malachid's connection key");
        return QStringLiteral("cannot use malachid's connection key: %1").arg(detail);
    case Reason::DaemonUnproven:
        return QStringLiteral("the process on the socket did not prove it holds malachid's connection key");
    case Reason::Rejected:
        return QStringLiteral("malachid rejected the handshake (%1)").arg(errorCodeName(code));
    case Reason::Malformed:
        if (detail.isEmpty())
            return QStringLiteral("malformed handshake answer from malachid");
        return QStringLiteral("malformed handshake answer from malachid: %1").arg(detail);
    case Reason::TimedOut:
        return QStringLiteral("malachid did not complete the handshake in time");
    }
    return QString();
}

HandshakeFailure HandshakeFailure::protocolMismatch(int daemonVersion) {
    HandshakeFailure f;
    f.reason = Reason::ProtocolMismatch;
    f.daemonVersion = daemonVersion;
    return f;
}

HandshakeFailure HandshakeFailure::keyUnavailable(const QString &detail) {
    HandshakeFailure f;
    f.reason = Reason::KeyUnavailable;
    f.detail = detail;
    return f;
}

HandshakeFailure HandshakeFailure::daemonUnproven() {
    HandshakeFailure f;
    f.reason = Reason::DaemonUnproven;
    return f;
}

HandshakeFailure HandshakeFailure::rejected(ErrorCode code) {
    HandshakeFailure f;
    f.reason = Reason::Rejected;
    f.code = code;
    return f;
}

HandshakeFailure HandshakeFailure::malformed(const QString &detail) {
    HandshakeFailure f;
    f.reason = Reason::Malformed;
    f.detail = detail;
    return f;
}

HandshakeFailure HandshakeFailure::timedOut() {
    HandshakeFailure f;
    f.reason = Reason::TimedOut;
    return f;
}

// --- ClientHandshake -------------------------------------------------------

ClientHandshake::ClientHandshake(const QString &keyPath, const QByteArray &clientNonce)
    : m_keyPath(keyPath), m_clientNonce(clientNonce.size() == rpcauth::Size ? clientNonce : rpcauth::newNonce()) {}

QByteArray ClientHandshake::start() {
    QJsonObject params;
    params.insert(QLatin1String("clientNonce"), QString::fromLatin1(rpcauth::hex(m_clientNonce)));
    return jsonrpc::encodeRequest(1, QString::fromLatin1(method::SystemHello), params);
}

ClientHandshake::Status ClientHandshake::fail(const HandshakeFailure &failure) {
    if (m_status == Status::Waiting) {
        m_status = Status::Failed;
        m_failure = failure;
        m_buffer.clear();
    }
    return m_status;
}

void ClientHandshake::timeOut() {
    fail(HandshakeFailure::timedOut());
}

QByteArray ClientHandshake::rest() {
    QByteArray rest;
    if (m_status == Status::Done)
        rest.swap(m_buffer);
    return rest;
}

int ClientHandshake::takeLine(QByteArray *line) {
    const qsizetype nl = m_buffer.indexOf('\n');
    if (nl < 0) {
        if (m_buffer.size() >= rpcauth::MaxHandshakeLine) {
            fail(HandshakeFailure::malformed(QStringLiteral("a line is longer than 64 KiB")));
            return -1;
        }
        return 0;
    }
    if (nl + 1 > rpcauth::MaxHandshakeLine) {
        fail(HandshakeFailure::malformed(QStringLiteral("a line is longer than 64 KiB")));
        return -1;
    }
    *line = m_buffer.left(nl);
    m_buffer.remove(0, nl + 1);
    return 1;
}

int ClientHandshake::answer(const QByteArray &line, int id, Answer *out) {
    const auto malformed = [this](const char *detail) {
        fail(HandshakeFailure::malformed(QString::fromLatin1(detail)));
        return -1;
    };
    QJsonParseError parse;
    const QJsonDocument document = QJsonDocument::fromJson(line, &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject())
        return malformed("a line is not a JSON-RPC 2.0 message");
    const QJsonObject m = document.object();
    const QJsonValue idValue = m.value(QLatin1String("id"));
    const QJsonValue methodValue = m.value(QLatin1String("method"));
    const QJsonValue errorValue = m.value(QLatin1String("error"));
    const QJsonValue resultValue = m.value(QLatin1String("result"));
    const bool methodOk = methodValue.isUndefined() || methodValue.isNull() || methodValue.isString();
    const bool errorOk = errorValue.isUndefined() || errorValue.isNull() || errorValue.isObject();
    if (m.value(QLatin1String("jsonrpc")).toString() != QLatin1String(jsonrpc::Version) || !methodOk || !errorOk)
        return malformed("a line is not a JSON-RPC 2.0 message");

    const QString name = methodValue.toString();
    if ((idValue.isUndefined() || idValue.isNull()) && !name.isEmpty()) {
        if (m_skip == 0)
            return malformed("an unexpected notification");
        --m_skip;
        return 0;
    }
    if (!name.isEmpty())
        return malformed("a request instead of an answer");
    if (!idValue.isDouble() || idValue.toDouble() != double(id))
        return malformed("an answer without the request's id");
    if (errorValue.isObject()) {
        if (m.contains(QLatin1String("result")))
            return malformed("an answer with both a result and an error");
        // A code that is not an integer reads as 0, an unknown code; the
        // message is dropped.
        const double code = errorValue.toObject().value(QLatin1String("code")).toDouble();
        out->isError = true;
        out->code = (std::floor(code) == code && std::fabs(code) < 2147483648.0) ? static_cast<ErrorCode>(int(code))
                                                                                  : static_cast<ErrorCode>(0);
        return 1;
    }
    if (resultValue.isUndefined() || resultValue.isNull())
        return malformed("an answer without a result");
    out->isError = false;
    out->result = resultValue;
    return 1;
}

bool ClientHandshake::helloAnswered(const Answer &answer, QByteArray *send) {
    if (answer.isError) {
        // A daemon of protocol 1 does not know system.hello.
        if (answer.code == ErrorCode::MethodNotFound)
            fail(HandshakeFailure::protocolMismatch(1));
        else
            fail(HandshakeFailure::rejected(answer.code));
        return false;
    }
    // protocolVersion first and on its own: it is the one member of the
    // result that every protocol version keeps, whatever the others are.
    const QJsonObject result = answer.result.toObject();
    const QJsonValue versionValue = result.value(QLatin1String("protocolVersion"));
    const double version = versionValue.toDouble();
    if (!answer.result.isObject() || !versionValue.isDouble() || std::floor(version) != version || version <= 0
        || version > 2147483647.0) {
        fail(HandshakeFailure::malformed(QStringLiteral("the system.hello result has no valid protocolVersion")));
        return false;
    }
    if (int(version) != ProtocolVersion) {
        fail(HandshakeFailure::protocolMismatch(int(version)));
        return false;
    }
    const QJsonValue nonceValue = result.value(QLatin1String("daemonNonce"));
    const QJsonValue proofValue = result.value(QLatin1String("daemonProof"));
    const auto textOrAbsent = [](const QJsonValue &v) { return v.isString() || v.isUndefined() || v.isNull(); };
    if (!textOrAbsent(nonceValue) || !textOrAbsent(proofValue)) {
        fail(HandshakeFailure::malformed(QStringLiteral("the system.hello result does not decode")));
        return false;
    }
    const QByteArray daemonNonce = rpcauth::decodeHex32(nonceValue.toString().toUtf8());
    if (daemonNonce.isEmpty()) {
        fail(HandshakeFailure::malformed(QStringLiteral("daemonNonce is not 64 lowercase hex digits")));
        return false;
    }
    const QByteArray daemonProof = rpcauth::decodeHex32(proofValue.toString().toUtf8());
    if (daemonProof.isEmpty()) {
        fail(HandshakeFailure::malformed(QStringLiteral("daemonProof is not 64 lowercase hex digits")));
        return false;
    }

    // Only now, and on every connection: a restarted daemon has a new key.
    QString reason;
    QByteArray key = DaemonKey::read(m_keyPath, &reason);
    if (key.isEmpty()) {
        fail(HandshakeFailure::keyUnavailable(reason));
        return false;
    }
    const bool proven = rpcauth::constantTimeEqual(rpcauth::daemonProof(key, m_clientNonce, daemonNonce), daemonProof);
    QByteArray proof;
    if (proven)
        proof = rpcauth::clientProof(key, m_clientNonce, daemonNonce);
    key.fill('\0');
    if (!proven) {
        fail(HandshakeFailure::daemonUnproven());
        return false;
    }
    QJsonObject params;
    params.insert(QLatin1String("clientProof"), QString::fromLatin1(rpcauth::hex(proof)));
    send->append(jsonrpc::encodeRequest(2, QString::fromLatin1(method::SystemAuthenticate), params));
    m_stage = Stage::Authenticate;
    m_skip = 0;
    return true;
}

bool ClientHandshake::authenticateAnswered(const Answer &answer) {
    if (answer.isError) {
        fail(HandshakeFailure::rejected(answer.code));
        return false;
    }
    if (!answer.result.isObject()) {
        fail(HandshakeFailure::malformed(QStringLiteral("the system.authenticate result is not an object")));
        return false;
    }
    m_status = Status::Done;
    return true;
}

ClientHandshake::Status ClientHandshake::feed(const QByteArray &bytes, QByteArray *send) {
    if (m_status == Status::Failed)
        return m_status;
    m_buffer.append(bytes);
    QByteArray out;
    while (m_status == Status::Waiting) {
        QByteArray line;
        if (takeLine(&line) <= 0)
            break;
        Answer a;
        const int kind = answer(line, m_stage == Stage::Hello ? 1 : 2, &a);
        if (kind <= 0)
            continue; // a skipped notification, or failed (the loop ends)
        if (m_stage == Stage::Hello)
            helloAnswered(a, &out);
        else
            authenticateAnswered(a);
    }
    // Nothing is sent once the handshake has failed, whatever was staged.
    if (m_status != Status::Failed && send)
        send->append(out);
    return m_status;
}

} // namespace malachi
