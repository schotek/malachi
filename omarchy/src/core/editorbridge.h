// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Port of ui/internal/editor/bridge.go (bridgeMessage, decodeMessage,
// validHeight, State, RewriteTarget, RewriteInsertion, jsString) and of the
// scripts editor.go evaluates in the page (Flush, Exec, FocusStart,
// SetBottomPadding, TrimQuoteDisplay, RewriteTarget, ApplyRewrite, paste's
// answer); the Windows client's Malachi.Core EditorBridge is the same port
// for the same kind of engine.
//
// The script that runs in the page is the GTK client's own
// (src/webview/editorbridge.js, a copy of bridgeJS that a test compares
// with the Go source) inside this client's shim (src/webview/editorshim.js):
// bridgeScript() puts the two together. Nothing here knows a web engine.
#pragma once

#include "core/editordocument.h"

#include <QString>

#include <optional>
#include <utility>

namespace malachi::editor {

// The formatting at the caret, for the toggles of a toolbar.
struct State {
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strike = false;
    bool ul = false;
    bool ol = false;
    bool link = false;
    QString block; // "p", "h1", "blockquote", …
    QString align; // left | center | right

    bool operator==(const State &other) const;
    bool operator!=(const State &other) const { return !(*this == other); }
};

// What the page posts (bridgeMessage).
struct BridgeMessage {
    QString type;
    int seq = 0;
    // The "paste" message's: what pasted() answers to. The "timer"
    // message's as well (this client's).
    int id = 0;
    QString html;
    QString text;
    // The "rewrite" message's: the passage is the selection.
    bool selected = false;
    // The "height" message's document height in CSS pixels (validHeight).
    double h = 0;
    State state;
    // This client's "timer" message: the delay asked for, in milliseconds.
    double ms = 0;
};

// decodeMessage: raw as a message, or nothing for what is not one. As
// encoding/json reads the Go struct: a JSON object (or null, the empty
// message), unknown members ignored, a member that is null left alone, and
// a member of another type than its field's refuses the whole message. The
// two counters take whole numbers only. Stricter than Go in one thing: a
// member's name is matched exactly, not without regard to case.
std::optional<BridgeMessage> decodeMessage(const QString &raw);

// The largest reported height, in CSS pixels.
inline constexpr double MaxReportedHeight = 1 << 20;

// validHeight: a reported height as the host takes it: a finite number
// that is not negative, capped at MaxReportedHeight; nothing otherwise.
std::optional<double> validHeight(double h);

// What the compose window's rewrite works on, as the bridge reports it: the
// selection (selected), or the user's own text above the quoted original,
// and its text as the page renders it. Mail text: plain text only.
struct RewriteTarget {
    bool selected = false;
    QString text;
};

// RewriteInsertion: the editing command (first) and its argument (second)
// that put the rewrite's answer into the message as plain text: in place of
// the passage one line with insertText, several lines as escaped HTML (each
// line break a <br>) with insertHTML; below the passage always the latter,
// on a line of its own. Nothing of text is ever markup.
std::pair<QString, QString> rewriteInsertion(const QString &text, bool below);

// jsString: s as a JavaScript string literal, escaped the way encoding/json
// does it (quotes, backslashes, control characters, < > & and U+2028/2029
// as escapes; half a surrogate pair as U+FFFD), so the result is safe to
// splice into a script. Only such literals and numbers ever are.
QString jsString(const QString &s);

// --- the scripts the host evaluates (editor.go) --------------------------------

extern const QString flushScript;      // Flush
extern const QString focusStartScript; // FocusStart

// The editing commands the host may run: the ones the compose window of the
// GTK client uses and undo, redo and selectAll. Compared without regard to
// case, as the engine does.
bool isEditingCommand(const QString &command);

// Exec: the script that runs one editing command on the selection; "" for a
// command that is not one of isEditingCommand. An empty argument is none.
QString execScript(const QString &command, const QString &argument = QString());
// SetBottomPadding: whole CSS pixels, none for a value that is not positive.
QString bottomPaddingScript(double pixels);
// TrimQuoteDisplay; the attribution is mail's text: a literal.
QString trimQuoteScript(const QString &attribution);
QString rewriteTargetScript(const QString &attribution);
// ApplyRewrite.
QString rewriteApplyScript(const QString &text, bool below);
// The answer to the page's "paste" id: html (the daemon's rendering of the
// pasted Markdown), or "" for the pasted text as it is.
QString pastedScript(int id, const QString &html);
// This client's: the colours of palette for a page that was loaded with
// one (paletteCSS); "" for a palette that is not valid.
QString paletteScript(const Palette &palette);
// This client's: the text size of a page that is being written in; a size
// that is none (isTextSize) gives the page its own back.
QString textSizeScript(int px);
// This client's: the face of a page that is being written in; a family
// that is none (isFontFamily) gives the page its own back.
QString fontFamilyScript(const QString &family);
// This client's: the timer id is due.
QString fireScript(int id);

// --- the transport (this client's) ---------------------------------------------

// The name of the editor's user script; the engine names it as the source
// of every console line the script writes (bridgeSource).
extern const QString bridgeScriptName;
QString bridgeSource();

// 128 random bits as 32 hex digits: the token of one document.
QString newToken();
bool isToken(const QString &token);

// The message of one console line: what follows token in message, when
// token is one, the line comes from the editor's own script and is no
// longer than MaxTransportChars. Nothing otherwise: the engine's own
// reports (what the policy refused, quoting the message) come from the
// document and without the token.
std::optional<QString> transportPayload(const QString &token, const QString &sourceId, const QString &message);
inline constexpr qsizetype MaxTransportChars = 64 * 1024 * 1024;

// The longest a timer of the page may ask for, in milliseconds, and how
// many may wait at once.
inline constexpr int MaxTimerMs = 2000;
inline constexpr int MaxTimers = 64;

// The user script of one document: shim (editorshim.js) with bridge
// (editorbridge.js) and token in it; "" when token is not one or the shim
// lacks a mark. The comment lines either file opens with are left out.
QString bridgeScript(const QString &shim, const QString &bridge, const QString &token, bool sized);

// The user script of a read-only document (the quoted original of a
// reply): quoted (editorquoted.js) with token in it. It is not the bridge:
// it has no editing command, takes no paste and no drop, and answers only
// to what showing needs. "" when token is not one or a mark is missing.
QString quotedScript(const QString &quoted, const QString &token, bool sized);

// A script file without the comment lines it opens with.
QString withoutHeader(const QString &source);

} // namespace malachi::editor
