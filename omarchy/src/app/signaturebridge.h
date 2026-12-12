// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Signed mail (phase 1 of docs/plans/signatures.md) through the Go archive
// (gobridge/signatures.go): the GTK client's ui/internal/window/signature.go,
// signature_details.go and preferences_security.go, whose texts, icons and
// rules are ui/internal/signature. This object only carries the archive's
// states to the window (`signatures` in QML) and the window's actions back:
//
// - badge(summary): the header's badge of a verdict as
//   ReaderController::signature and a conversation card carry it
//   ({shown, text, toolTip, severity: good|warning|bad|neutral, icon:
//   good|goodSeen|warning|bad|neutral}), at once on this thread; open(verdict)
//   its click, the Signature Details dialog;
// - `details`: the dialog's state ({open, title, heading, severity, icon,
//   explanation, loading, rows [{label, value, mono}], notes, sections
//   [{title, rows}], caveat, buttons [{id, label, enabled}], checking,
//   revocationCaption, problem, close}); detailsRequested asks for its
//   window (accountwindows.h SignatureDetailsHost), and {open: false} for
//   none;
// - `keys`: Preferences → Security's OpenPGP keys while the page shows
//   ({shown, group, description, importLabel, status, rows [{fingerprint,
//   title, subtitle, origin, trust, verified, state, actions [{id, label,
//   enabled}]}], import {title, body, placeholder, chooseFile, fileFilter,
//   cancel, import}}), which PreferencesModel draws;
// - question(q) / questionClosed(id): Confirm This Key? and Remove This
//   Key?, owner "details" (the dialog's window) or "prefs" (Preferences),
//   in the shape of the calendar's (CalendarQuestion.qml) with the
//   fingerprint under the body; answered with action("answerQuestion",
//   {id, choice});
// - toast(text) the dialog's (GTK's main window toast), prefsToast(text)
//   Preferences'.
//
// Actions (action(name, args)): open {messageId, from, summary}, close,
// checkRevocation, importKey, confirmKey, keysEnter, keysLeave, keyAction
// {action: confirmKey|unconfirmKey|removeKey, fingerprint}, importPasted
// {text}, importFile {path}, answerQuestion {id, choice}.
#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantMap>

#include <memory>

class GoHost;
class Translator;

namespace malachi {
class Connection;
class Settings;
}

class SignatureBridge : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap details READ details NOTIFY detailsChanged)
    Q_PROPERTY(QVariantMap keys READ keys NOTIFY keysChanged)
    // Bumped when the language changed: a badge is asked again.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)

public:
    // connection may be null (only the archive's host takes it);
    // translator and settings are not owned and outlive the bridge.
    SignatureBridge(malachi::Connection *connection, Translator *translator, malachi::Settings *settings,
                    QObject *parent = nullptr);
    ~SignatureBridge() override;

    // Whether this one is the signed mail the archive talks to.
    bool isCurrent() const;

    QVariantMap details() const { return m_details; }
    QVariantMap keys() const { return m_keys; }
    int revision() const { return m_revision; }
    bool detailsOpen() const { return m_details.value(QStringLiteral("open")).toBool(); }

    Q_INVOKABLE bool action(const QString &name, const QVariantMap &args = {});
    // The badge of a verdict: summary is message.get's signature as the
    // API writes it (empty: none).
    Q_INVOKABLE QVariantMap badge(const QVariantMap &summary) const;
    // A badge's click: verdict is ReaderController::signature's map
    // ({messageId, from, summary}).
    Q_INVOKABLE bool open(const QVariantMap &verdict);
    // Whether the import dialog's text can be imported
    // (signature.PastedParams).
    Q_INVOKABLE bool canImport(const QString &text) const;
    // Choose File…'s file as a path (the file dialog gives a URL).
    Q_INVOKABLE QString localPath(const QUrl &url) const { return url.toLocalFile(); }

signals:
    void detailsChanged();
    void keysChanged();
    void revisionChanged();
    void detailsRequested();
    void toast(const QString &text);
    void prefsToast(const QString &text);
    void question(const QVariantMap &question);
    void questionClosed(int id);

private:
    friend class GoHost;

    // On the main thread, queued from the archive's event callback by the
    // host (gohost.h); kind without its "signature." prefix.
    void handle(const QString &kind, const QByteArray &json);
    void retranslate();

    QVariantMap m_details;
    QVariantMap m_keys;
    int m_revision = 0;
    // The archive's host, shared with the other bridges; last, so that it
    // goes after everything above.
    std::shared_ptr<GoHost> m_host;
};
