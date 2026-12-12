// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The one object behind every editor of the process (MailEditor): the
// realms of the compose windows, each a browser profile of the editors'
// own with its request gate, its two scheme handlers, the documents on
// display and the inline pictures that window registered. QML reaches it as
// the singleton EditorWeb of the module Malachi.WebView. README.md, "The
// editor".
//
// No profile is the locked view's (lockedweb.h): a message on display and
// a message being written share no profile, no gate, no documents and no
// pictures; nor do two messages being written. Each is made the same way
// and fails closed the same way: off
// the record, nothing on disk, no cookies, no cache, every download
// cancelled, and not made at all while the process's lockdown is not in
// force (lockdown.h lockdownInForce).
#pragma once

#include "core/editorcid.h"

#include <QHash>
#include <QObject>
#include <QQmlEngine>
#include <QQuickWebEngineProfile>
#include <QString>
#include <QUrl>

namespace malachi::webview {

class DocumentStore;
class EditorDocumentHandler;
class EditorGate;
class EditorPictureHandler;

// What the editors of one compose window share and no other window's
// editors reach: a browser profile of their own, its request gate, its two
// scheme handlers, the documents on display and the inline pictures the
// window registered. The engine does not say which document asks for a
// cid: address (the editor's document is sandboxed: no origin, no first
// party), so a registry shared by two windows would show one window's
// picture in the other's quoted mail; a profile each is what keeps them
// apart.
class EditorRealm : public QObject {
    Q_OBJECT

public:
    // The realm's profile, made by the first call; null when it could not
    // be had as the lock needs it.
    QQuickWebEngineProfile *profile();

    // The inline pictures of the draft being composed (RegisterCID,
    // RegisterCIDFetcher, UnregisterCID of the GTK client's editor).
    editor::CidRegistry *pictures() { return &m_pictures; }

    EditorGate *gate() const { return m_gate; }
    DocumentStore *documents() const { return m_documents; }
    EditorDocumentHandler *documentHandler() const { return m_documentHandler; }
    EditorPictureHandler *pictureHandler() const { return m_pictureHandler; }
    int cancelledDownloads() const { return m_cancelledDownloads; }

    ~EditorRealm() override;

private:
    friend class EditorWeb;
    explicit EditorRealm(QObject *parent);

    void makeProfile();

    QQuickWebEngineProfile *m_profile = nullptr;
    bool m_profileTried = false;
    QObject *m_prototype = nullptr;
    editor::CidRegistry m_pictures;
    DocumentStore *m_documents;
    EditorGate *m_gate;
    EditorDocumentHandler *m_documentHandler;
    EditorPictureHandler *m_pictureHandler;
    int m_cancelledDownloads = 0;
};

class EditorWeb : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickWebEngineProfile *profile READ profile CONSTANT)

public:
    // The process's instance, created by the first call (after the
    // application object). Creating it starts nothing of the browser engine.
    static EditorWeb *instance();
    static EditorWeb *existing();

    // Registers MailEditor, EditorSession and the singleton EditorWeb in
    // the module Malachi.WebView. LockedWeb::registerQml() calls it.
    static void registerQml();

    // The realm of a key, made by the first call for it: a compose window
    // names one of its own for its editor and its quoted view. "" is the
    // realm of an editor that named none.
    EditorRealm *realm(const QString &key);
    // The realm of key, when there is one.
    EditorRealm *existingRealm(const QString &key) const;
    // The window of key is gone, and its views with it: its pictures are
    // forgotten at once and the realm goes on the next turn of the loop.
    // Never for "".
    void release(const QString &key);
    int realmCount() const { return int(m_realms.size()); }

    // The realm of "": its profile, pictures, gate and documents.
    QQuickWebEngineProfile *profile() { return realm(QString())->profile(); }
    editor::CidRegistry *pictures() { return realm(QString())->pictures(); }
    EditorGate *gate() { return realm(QString())->gate(); }
    DocumentStore *documents() { return realm(QString())->documents(); }
    EditorDocumentHandler *documentHandler() { return realm(QString())->documentHandler(); }
    EditorPictureHandler *pictureHandler() { return realm(QString())->pictureHandler(); }
    int cancelledDownloads() { return realm(QString())->cancelledDownloads(); }

    // The two files of the editor's user script (editorshim.js,
    // editorbridge.js), as the resources hold them.
    static QString shimSource();
    static QString bridgeSource();
    // The user script of a read-only document (editorquoted.js).
    static QString quotedSource();

#ifdef MALACHI_WEBVIEW_TESTING
    // The canary's control run only (an engine without the lockdown).
    static void setUnlockedForTesting(bool unlocked);
#endif

    ~EditorWeb() override;

private:
    friend class EditorRealm;
    explicit EditorWeb(QObject *parent);

    // The engine the profiles' prototypes are made in.
    QQmlEngine *prototypeEngine();
    // A realm tried to make its profile, the first of the process or not.
    void profileTried();

    QQmlEngine *m_prototypeEngine = nullptr;
    QHash<QString, EditorRealm *> m_realms;
    bool m_postRoutine = false;
};

} // namespace malachi::webview
