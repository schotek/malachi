// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "webview/editorweb.h"

#include "webview/documentstore.h"
#include "webview/editorgate.h"
#include "webview/editorsession.h"
#include "webview/lockdown.h"

#include <QCoreApplication>
#include <QFile>
#include <QPointer>
#include <QQmlComponent>
#include <QQuickWebEngineDownloadRequest>
#include <QWebEngineClientHints>
#include <QWebEngineCookieStore>
#include <QWebEngineNotification>
#include <QtQml>

static void initEditorResources() {
    Q_INIT_RESOURCE(webview);
}

namespace malachi::webview {

namespace {

constexpr char Module[] = "Malachi.WebView";
QPointer<EditorWeb> s_instance;

QString resourceText(const QString &path) {
    initEditorResources();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.readAll());
}

} // namespace

EditorRealm::~EditorRealm() {
    // The profile goes before what it points at.
    if (m_profile) {
        m_profile->setUrlRequestInterceptor(nullptr);
        m_profile->removeAllUrlSchemeHandlers();
    }
    m_profile = nullptr;
    delete m_prototype;
}

EditorRealm::EditorRealm(QObject *parent) : QObject(parent) {
    m_documents = new DocumentStore(this);
    m_gate = new EditorGate(m_documents, &m_pictures, this);
    m_documentHandler = new EditorDocumentHandler(m_documents, this);
    m_pictureHandler = new EditorPictureHandler(&m_pictures, this);
}

QQuickWebEngineProfile *EditorRealm::profile() {
    if (!m_profileTried) {
        m_profileTried = true;
        makeProfile();
        EditorWeb::instance()->profileTried();
    }
    return m_profile;
}

#ifdef MALACHI_WEBVIEW_TESTING
namespace {
bool s_unlocked = false;
}
void EditorWeb::setUnlockedForTesting(bool unlocked) {
    s_unlocked = unlocked;
}
#endif

void EditorRealm::makeProfile() {
    // Fails closed, as the locked view's profile does.
    QString why;
    bool locked = lockdownInForce(&why);
#ifdef MALACHI_WEBVIEW_TESTING
    locked = locked || s_unlocked;
#endif
    if (!locked) {
        qWarning("malachi webview: the lockdown is not in force (%s); there is no editor", qPrintable(why));
        return;
    }
    EditorWeb *web = EditorWeb::instance();
    QQuickWebEngineProfile *profile = nullptr;
    QQmlComponent component(web->prototypeEngine());
    component.setData("import QtWebEngine\nWebEngineProfilePrototype { }",
                      QUrl(QStringLiteral("qrc:/malachi/webview/EditorProfile.qml")));
    m_prototype = component.create();
    if (m_prototype) {
        QQmlEngine::setObjectOwnership(m_prototype, QQmlEngine::CppOwnership);
        QMetaObject::invokeMethod(m_prototype, "instance", Q_RETURN_ARG(QQuickWebEngineProfile *, profile));
    }
    if (!profile) {
        qWarning("malachi webview: no profile; there is no editor");
        return;
    }
    if (!profile->isOffTheRecord() || !profile->storageName().isEmpty()) {
        qWarning("malachi webview: the editor's profile is not off the record; there is no editor");
        delete m_prototype;
        m_prototype = nullptr;
        return;
    }
    profile->setHttpCacheType(QQuickWebEngineProfile::NoCache);
    profile->setPersistentCookiesPolicy(QQuickWebEngineProfile::NoPersistentCookies);
    profile->setPersistentPermissionsPolicy(QQuickWebEngineProfile::PersistentPermissionsPolicy::AskEveryTime);
    // No spell checking yet: the engine would need dictionaries of its own.
    profile->setSpellCheckEnabled(false);
    profile->setPushServiceEnabled(false);
    profile->setHttpAcceptLanguage(QString());
    profile->clientHints()->setAllClientHintsEnabled(false);
    profile->cookieStore()->setCookieFilter([](const QWebEngineCookieStore::FilterRequest &) { return false; });
    profile->setUrlRequestInterceptor(m_gate);
    profile->installUrlSchemeHandler(DocumentScheme, m_documentHandler);
    profile->installUrlSchemeHandler(EditorPictureScheme, m_pictureHandler);
    connect(profile, &QQuickWebEngineProfile::downloadRequested, this, [this](QQuickWebEngineDownloadRequest *download) {
        ++m_cancelledDownloads;
        download->cancel();
    });
    connect(profile, &QQuickWebEngineProfile::presentNotification, this,
            [](QWebEngineNotification *notification) { notification->close(); });
    m_profile = profile;
}

EditorWeb::~EditorWeb() {
    // The realms (and their profiles) before the engine their prototypes
    // were made in.
    const QList<EditorRealm *> realms = m_realms.values();
    m_realms.clear();
    qDeleteAll(realms);
    delete m_prototypeEngine;
}

EditorWeb::EditorWeb(QObject *parent) : QObject(parent) {}

void EditorWeb::profileTried() {
    if (m_postRoutine)
        return;
    m_postRoutine = true;
    // Before the browser engine goes (see LockedWeb::profile): registered
    // after the engine's own routine, which the first profile brought, so
    // that it runs before it. A profile that outlives the engine's
    // routine is gone when this object looks at it.
    qAddPostRoutine([] { delete EditorWeb::existing(); });
}

QQmlEngine *EditorWeb::prototypeEngine() {
    if (!m_prototypeEngine)
        m_prototypeEngine = new QQmlEngine(this);
    return m_prototypeEngine;
}

EditorRealm *EditorWeb::realm(const QString &key) {
    EditorRealm *&found = m_realms[key];
    if (!found)
        found = new EditorRealm(this);
    return found;
}

EditorRealm *EditorWeb::existingRealm(const QString &key) const {
    return m_realms.value(key);
}

void EditorWeb::release(const QString &key) {
    if (key.isEmpty())
        return;
    EditorRealm *gone = m_realms.take(key);
    if (!gone)
        return;
    // Nothing is served from now on; the profile goes once the views that
    // used it have had their turn to go.
    gone->pictures()->clear();
    gone->deleteLater();
}

EditorWeb *EditorWeb::instance() {
    if (!s_instance) {
        Q_ASSERT_X(QCoreApplication::instance(), "EditorWeb", "needs the application object");
        s_instance = new EditorWeb(QCoreApplication::instance());
    }
    return s_instance;
}

EditorWeb *EditorWeb::existing() {
    return s_instance;
}

void EditorWeb::registerQml() {
    initEditorResources();
    qmlRegisterSingletonType<EditorWeb>(Module, 1, 0, "EditorWeb", [](QQmlEngine *, QJSEngine *) -> QObject * {
        EditorWeb *web = EditorWeb::instance();
        QJSEngine::setObjectOwnership(web, QJSEngine::CppOwnership);
        return web;
    });
    qmlRegisterType<EditorSession>(Module, 1, 0, "EditorSession");
    qmlRegisterType(QUrl(QStringLiteral("qrc:/malachi/webview/MailEditor.qml")), Module, 1, 0, "MailEditor");
}

QString EditorWeb::shimSource() {
    return resourceText(QStringLiteral(":/malachi/webview/editorshim.js"));
}

QString EditorWeb::quotedSource() {
    return resourceText(QStringLiteral(":/malachi/webview/editorquoted.js"));
}

QString EditorWeb::bridgeSource() {
    return resourceText(QStringLiteral(":/malachi/webview/editorbridge.js"));
}

} // namespace malachi::webview
