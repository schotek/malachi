// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// What has to happen before the application object exists so that the
// locked HTML view (LockedMailView) can be locked at all: the browser
// engine's command line and the application's own URL schemes. Chromium
// reads both once per process.
//
//     malachi::webview::applyLockdownFlags();
//     malachi::webview::registerSchemes();
//     QtWebEngineQuick::initialize();
//     QGuiApplication app(argc, argv);
//
// Layer 2 of docs/security.md §3.2 for this client. The flags are the part
// of it that holds for the whole process tree, whatever a page, a view or
// the engine itself asks for:
//
// - every host name and every IP literal fails to resolve
//   (--host-resolver-rules), so nothing is looked up and nothing connects;
// - an independent second barrier: a proxy nothing answers on, with
//   loopback no longer bypassing it;
// - the engine's own background traffic and everything that predicts,
//   preloads, reports or synchronises is off;
// - WebRTC may not use UDP outside the proxy, QUIC is off;
// - no remote debugging port.

#pragma once

#include <QByteArray>
#include <QStringList>

namespace malachi::webview {

// The scheme the sanitiser rewrites cid: references to:
// malachi-cid:<accountId>/<messageId>/<partId>.
inline constexpr char PartScheme[] = "malachi-cid";

// The scheme a view's document is loaded from: malachi-doc://<token>/,
// where the token is random and names one document of one view, so every
// document is an origin of its own.
inline constexpr char DocumentScheme[] = "malachi-doc";

// The scheme of the inline pictures of a message being written, as the
// message itself names them (cid:<content id>). Only the editor's profile
// (editorweb.h) has a handler for it; the locked view's has none and its
// gate refuses the scheme like any other.
inline constexpr char EditorPictureScheme[] = "cid";

// The proxy nothing answers on.
inline constexpr char DeadProxy[] = "http://127.0.0.1:1";

// The Chromium switches of the lockdown, one per entry, values unquoted.
QStringList lockdownFlags();

// The value of QTWEBENGINE_CHROMIUM_FLAGS for flags: every value with a
// space or a quote in it is quoted the way Qt WebEngine reads that variable.
QByteArray chromiumFlagsValue(const QStringList &flags);

// Sets the engine's command line to lockdownFlags() followed by extra
// (tests: a NetLog). Whatever QTWEBENGINE_CHROMIUM_FLAGS held is replaced,
// not extended, and with the variable set Qt WebEngine ignores Chromium
// switches on the application's own command line: a stray proxy or
// debugging switch of the environment cannot undo the lockdown. The
// variable that opens a remote debugging port is removed, and so is the one
// that turns the engine's sandbox off. Call before
// QtWebEngineQuick::initialize() and before the application object.
void applyLockdownFlags(const QStringList &extra = {});

// Whether the lockdown holds for a browser engine started now: the
// engine's command line is lockdownFlags(), followed at most by switches
// that undo none of them, neither variable applyLockdownFlags() removes is
// set, and both schemes are registered. The profile of the locked view is
// not made otherwise (LockedWeb::profile() is null), so a process that
// forgot applyLockdownFlags(), or whose environment was changed after it,
// shows no HTML instead of showing it unlocked. *why names what is
// missing.
bool lockdownInForce(QString *why = nullptr);

// The same for a value of QTWEBENGINE_CHROMIUM_FLAGS alone.
bool lockdownFlagsIntact(const QByteArray &value, QString *why = nullptr);

// Registers PartScheme, DocumentScheme and EditorPictureScheme. Call before the application
// object; calling it again does nothing.
void registerSchemes();

} // namespace malachi::webview
