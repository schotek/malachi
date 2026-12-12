// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The connection handshake of docs/api.md §1.4, the port of
// backend/pkg/api auth.go and handshake.go (api.ClientHandshake) and of the
// handshake of macos/Sources/MalachiCore/Transport/RPCClient.swift.
//
// Two parts, both without a socket:
//
//   rpcauth          the proofs (HMAC-SHA256 over a 91-byte message), the
//                    nonces and their hex form;
//   ClientHandshake  the client's side of the exchange as a state machine
//                    over bytes: it is given what the daemon sent and says
//                    what to send next, so RpcClient only moves bytes and a
//                    test can drive it line by line.
//
// Nothing here logs, and no text of a failure holds the key, a nonce or a
// proof.
#pragma once

#include "core/apierror.h"

#include <QByteArray>
#include <QString>

namespace malachi {

// api.ProtocolVersion: the protocol this client speaks.
inline constexpr int ProtocolVersion = 2;

namespace rpcauth {

// api.HandshakeTimeout: bounds a client's whole handshake.
inline constexpr int HandshakeTimeoutMs = 5000;
// The cap of one line from the daemon during the handshake.
inline constexpr qsizetype MaxHandshakeLine = 64 << 10;
// How many notifications are skipped before the system.hello answer: a
// daemon of protocol 1 broadcasts them to every connection, and its
// methodNotFound answer must still be reached to report the mismatch.
inline constexpr int MaxSkippedNotifications = 8;
// The size of a key, a nonce and a proof.
inline constexpr int Size = 32;

// A new nonce: 32 bytes of the system's cryptographic random source.
QByteArray newNonce();

// 64 lowercase hex digits, the form of a nonce or a proof on the wire.
QByteArray hex(const QByteArray &bytes);
// The 32 bytes of exactly 64 lowercase hex digits; empty for anything else
// (a prefix, white space, upper case, another length).
QByteArray decodeHex32(const QByteArray &text);

// The daemon's proof on a connection: HMAC-SHA256 under the key of
// "malachi-rpc-auth-v1" 0x00 "daemon" 0x00 clientNonce daemonNonce, the
// nonces as raw bytes.
QByteArray daemonProof(const QByteArray &key, const QByteArray &clientNonce, const QByteArray &daemonNonce);
// The client's proof: the same with the role "client".
QByteArray clientProof(const QByteArray &key, const QByteArray &clientNonce, const QByteArray &daemonNonce);
// The 91 bytes a proof is made over; `role` is "daemon" or "client".
QByteArray proofMessage(const QByteArray &role, const QByteArray &clientNonce, const QByteArray &daemonNonce);

// Whether two proofs are the same, in time that depends only on their
// length. A received proof is compared with nothing else.
bool constantTimeEqual(const QByteArray &a, const QByteArray &b);

} // namespace rpcauth

// Why a daemon that was reached cannot or must not be used
// (api.HandshakeError).
struct HandshakeFailure {
    enum class Reason {
        None,
        // The daemon speaks another protocol version (daemonVersion; 1 for
        // a daemon that does not know system.hello). The key file was not
        // read and nothing was sent after system.hello.
        ProtocolMismatch,
        // The key file is missing, not a key file, or not safe to use;
        // detail names the path, never the content.
        KeyUnavailable,
        // Whatever answers on the socket did not prove that it holds the
        // key of the key file: another process, or a daemon of another
        // run. Nothing was sent after system.hello.
        DaemonUnproven,
        // The daemon answered a handshake call with an error (code;
        // unauthenticated for a proof it refused). Its message is dropped.
        Rejected,
        // An answer broke the protocol; detail is fixed text.
        Malformed,
        // No complete answer within the handshake timeout.
        TimedOut,
    };

    Reason reason = Reason::None;
    int daemonVersion = 0;                        // ProtocolMismatch
    ErrorCode code = ErrorCode::InternalError;    // Rejected
    QString detail;                               // KeyUnavailable, Malformed

    bool isFailure() const { return reason != Reason::None; }
    // The stable symbolic name: "protocolMismatch", "keyUnavailable",
    // "daemonUnproven", "rejected", "malformed", "timedOut"; "" for None.
    QString name() const;
    // A sentence for a log or a status line, as api.HandshakeError.Error.
    QString text() const;

    static HandshakeFailure protocolMismatch(int daemonVersion);
    static HandshakeFailure keyUnavailable(const QString &detail);
    static HandshakeFailure daemonUnproven();
    static HandshakeFailure rejected(ErrorCode code);
    static HandshakeFailure malformed(const QString &detail);
    static HandshakeFailure timedOut();

    bool operator==(const HandshakeFailure &o) const {
        return reason == o.reason && daemonVersion == o.daemonVersion && code == o.code && detail == o.detail;
    }
};

// The client's side of one connection's handshake. Use: send start(), then
// give every chunk the daemon sends to feed() and send what it returns in
// *send, until it answers Done or Failed. After Failed nothing more is to
// be sent and the connection is closed; after Done, rest() is what the
// daemon sent after the system.authenticate answer.
//
// The key file is read inside feed(), afresh, and only once the daemon
// answered system.hello with this client's protocol version; the key is
// dropped again before feed() returns.
class ClientHandshake {
public:
    enum class Status { Waiting, Done, Failed };

    // keyPath: the key file of the socket (paths::keyPath). clientNonce:
    // a test's fixed nonce; a new random one when empty.
    explicit ClientHandshake(const QString &keyPath, const QByteArray &clientNonce = QByteArray());

    // The system.hello line, the first line of the connection.
    QByteArray start();

    // Takes what the daemon sent. Bytes to send now (the
    // system.authenticate line, once) are appended to *send.
    Status feed(const QByteArray &bytes, QByteArray *send);

    // Ends the handshake as timed out, unless it has ended already.
    void timeOut();

    Status status() const { return m_status; }
    HandshakeFailure failure() const { return m_failure; }
    // After Done: the bytes that followed the system.authenticate answer.
    QByteArray rest();

private:
    enum class Stage { Hello, Authenticate };

    struct Answer {
        bool isError = false;
        ErrorCode code = ErrorCode::InternalError;
        QJsonValue result;
    };

    // 1: a line was taken; 0: more bytes are needed; -1: failed.
    int takeLine(QByteArray *line);
    // 1: an answer; 0: a skipped notification; -1: failed.
    int answer(const QByteArray &line, int id, Answer *out);
    bool helloAnswered(const Answer &answer, QByteArray *send);
    bool authenticateAnswered(const Answer &answer);
    Status fail(const HandshakeFailure &failure);

    QString m_keyPath;
    QByteArray m_clientNonce;
    QByteArray m_buffer;
    Stage m_stage = Stage::Hello;
    Status m_status = Status::Waiting;
    HandshakeFailure m_failure;
    int m_skip = rpcauth::MaxSkippedNotifications;
};

} // namespace malachi
