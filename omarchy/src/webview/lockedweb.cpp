// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "webview/lockedweb.h"

#include "core/editorbridge.h"
#include "webview/documentstore.h"
#include "webview/editorweb.h"
#include "webview/lockdown.h"
#include "webview/parthandler.h"
#include "webview/requestgate.h"

#include <QCoreApplication>
#include <QFile>
#include <QRegularExpression>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWebEngineDownloadRequest>
#include <QWebEngineClientHints>
#include <QWebEngineCookieStore>
#include <QWebEngineNotification>
#include <QtQml>

#include <cmath>

static void initWebviewResources() {
    Q_INIT_RESOURCE(webview);
}

namespace malachi::webview {

namespace {

constexpr char Module[] = "Malachi.WebView";

} // namespace

namespace {
QPointer<LockedWeb> s_instance;
}

LockedWeb::~LockedWeb() {
    // The profile goes before what it points at.
    if (m_profile) {
        m_profile->setUrlRequestInterceptor(nullptr);
        m_profile->removeAllUrlSchemeHandlers();
    }
    m_profile = nullptr;
    delete m_prototypeEngine;
}

LockedWeb::LockedWeb(QObject *parent) : QObject(parent) {
    m_documents = new DocumentStore(this);
    m_gate = new RequestGate(m_documents, this);
    m_documentHandler = new DocumentHandler(m_documents, this);
    m_parts = new PartHandler(this);
}

QQuickWebEngineProfile *LockedWeb::profile() {
    if (!m_profileTried) {
        m_profileTried = true;
        makeProfile();
        // The profile goes before the browser engine does: the engine
        // ends in a routine of the application object's destruction, and a
        // routine added after the engine's runs before it.
        qAddPostRoutine([] { delete LockedWeb::existing(); });
    }
    return m_profile;
}

#ifdef MALACHI_WEBVIEW_TESTING
namespace {
bool s_unlocked = false;
}
void LockedWeb::setUnlockedForTesting(bool unlocked) {
    s_unlocked = unlocked;
}
#endif

void LockedWeb::makeProfile() {
    // Fails closed: an engine that would start without the lockdown is
    // not started at all.
    QString why;
    bool locked = lockdownInForce(&why);
#ifdef MALACHI_WEBVIEW_TESTING
    locked = locked || s_unlocked;
#endif
    if (!locked) {
        qWarning("malachi webview: the lockdown is not in force (%s); HTML is not shown", qPrintable(why));
        return;
    }
    // Without a storage name a profile is off the record. The engine
    // makes a profile from its QML prototype and the prototype owns it,
    // so both live as long as this object, in a QML engine that holds
    // nothing else.
    QQuickWebEngineProfile *profile = nullptr;
    m_prototypeEngine = new QQmlEngine(this);
    QQmlComponent component(m_prototypeEngine);
    component.setData("import QtWebEngine\nWebEngineProfilePrototype { }", QUrl(QStringLiteral("qrc:/malachi/webview/Profile.qml")));
    m_prototype = component.create();
    if (m_prototype) {
        m_prototype->setParent(m_prototypeEngine);
        QMetaObject::invokeMethod(m_prototype, "instance", Q_RETURN_ARG(QQuickWebEngineProfile *, profile));
    }
    if (!profile) {
        qWarning("malachi webview: no profile; HTML is not shown");
        return;
    }
    if (!profile->isOffTheRecord() || !profile->storageName().isEmpty()) {
        qWarning("malachi webview: the profile is not off the record; HTML is not shown");
        delete m_prototype;
        m_prototype = nullptr;
        return;
    }
    profile->setHttpCacheType(QQuickWebEngineProfile::NoCache);
    profile->setPersistentCookiesPolicy(QQuickWebEngineProfile::NoPersistentCookies);
    profile->setPersistentPermissionsPolicy(QQuickWebEngineProfile::PersistentPermissionsPolicy::AskEveryTime);
    profile->setSpellCheckEnabled(false);
    profile->setPushServiceEnabled(false);
    profile->setHttpAcceptLanguage(QString());
    profile->clientHints()->setAllClientHintsEnabled(false);
    profile->cookieStore()->setCookieFilter([](const QWebEngineCookieStore::FilterRequest &) { return false; });
    profile->setUrlRequestInterceptor(m_gate);
    profile->installUrlSchemeHandler(DocumentScheme, m_documentHandler);
    profile->installUrlSchemeHandler(PartScheme, m_parts);
    connect(profile, &QQuickWebEngineProfile::downloadRequested, this, [this](QQuickWebEngineDownloadRequest *download) {
        ++m_cancelledDownloads;
        download->cancel();
    });
    connect(profile, &QQuickWebEngineProfile::presentNotification, this,
            [](QWebEngineNotification *notification) { notification->close(); });
    m_profile = profile;
}

LockedWeb *LockedWeb::instance() {
    if (!s_instance) {
        Q_ASSERT_X(QCoreApplication::instance(), "LockedWeb", "needs the application object");
        s_instance = new LockedWeb(QCoreApplication::instance());
    }
    return s_instance;
}

LockedWeb *LockedWeb::existing() {
    return s_instance;
}

void LockedWeb::registerQml() {
    initWebviewResources();
    qmlRegisterSingletonType<LockedWeb>(Module, 1, 0, "LockedWeb", [](QQmlEngine *, QJSEngine *) -> QObject * {
        LockedWeb *web = LockedWeb::instance();
        QJSEngine::setObjectOwnership(web, QJSEngine::CppOwnership);
        return web;
    });
    qmlRegisterType(QUrl(QStringLiteral("qrc:/malachi/webview/LockedMailView.qml")), Module, 1, 0, "LockedMailView");
    // The editor of the same module (editorweb.h): its own singleton, its
    // own profile.
    EditorWeb::registerQml();
}

void LockedWeb::setPartResolver(PartResolver *resolver) {
    m_parts->setResolver(resolver);
}

QUrl LockedWeb::publish(const QString &html, const QString &partPrefix) {
    return m_documents->publish(html.toUtf8(), partPrefix);
}

void LockedWeb::retire(const QUrl &url) {
    m_documents->retire(url);
}

bool LockedWeb::isPublished(const QUrl &url) const {
    return m_documents->contains(url);
}

QString LockedWeb::encoded(const QUrl &url) const {
    return url.isValid() ? QString::fromLatin1(url.toEncoded(QUrl::FullyEncoded)) : QString();
}

int LockedWeb::sizedHeight(const QVariant &css, double zoom) const {
    const int type = css.typeId();
    if (type != QMetaType::Double && type != QMetaType::Int && type != QMetaType::LongLong && type != QMetaType::Float)
        return -1;
    const double value = css.toDouble();
    if (!std::isfinite(value) || value < 0 || !std::isfinite(zoom) || zoom <= 0)
        return -1;
    const double pixels = std::ceil(std::min(value, MaximumReported) * zoom);
    return int(std::min(pixels, double(MaximumHeight)));
}

#ifdef MALACHI_WEBVIEW_TESTING
namespace {
QString s_measureScript;
}
void LockedWeb::setMeasureScriptForTesting(const QString &script) {
    s_measureScript = script;
}
#endif

QString LockedWeb::measureScript() const {
#ifdef MALACHI_WEBVIEW_TESTING
    if (!s_measureScript.isEmpty())
        return s_measureScript;
#endif
    // Nothing is reached through a name the document can take: an element
    // named "getElementById", "body" or "documentElement" replaces that
    // property of the document object (and a form's control one of the
    // form's), in this world as in the document's. The functions and the
    // getters are taken from the prototypes, which no document reaches
    // from here, and called on the objects. Whatever still goes wrong
    // evaluates to null: a height that is not known, never a wrong one.
    return QStringLiteral(R"((function () {
  try {
    var getter = function (proto, name) { return Object.getOwnPropertyDescriptor(proto, name).get; };
    var scrollHeight = getter(Element.prototype, 'scrollHeight');
    var col = Document.prototype.getElementById.call(document, 'malachi-column');
    var h = null;
    if (col) {
      var r = Element.prototype.getBoundingClientRect.call(col);
      h = r.top + window.scrollY + Math.max(r.height, scrollHeight.call(col));
    } else {
      var root = getter(Document.prototype, 'documentElement').call(document);
      if (root)
        h = scrollHeight.call(root);
    }
    return typeof h === 'number' && isFinite(h) && h >= 0 ? Math.ceil(h) : null;
  } catch (e) {
    return null;
  }
})())");
}

QString LockedWeb::newToken() const {
    return editor::newToken();
}

QString LockedWeb::sizeScript(const QString &token) const {
#ifdef MALACHI_WEBVIEW_TESTING
    if (!s_measureScript.isEmpty())
        return QString();
#endif
    if (!editor::isToken(token))
        return QString();
    static const QString source = [] {
        initWebviewResources();
        QFile file(QStringLiteral(":/malachi/webview/lockedsize.js"));
        if (!file.open(QIODevice::ReadOnly))
            return QString();
        // The header is the file's, not the script's.
        return editor::withoutHeader(QString::fromUtf8(file.readAll()));
    }();
    static const QLatin1String mark("@TOKEN@");
    if (source.count(mark) != 1)
        return QString();
    QString script = source;
    return script.replace(mark, token);
}

double LockedWeb::sizeReport(const QString &token, const QString &sourceId, const QString &message) const {
    return readSizeReport(token, sourceId, message);
}

double LockedWeb::readSizeReport(const QString &token, const QString &sourceId, const QString &message) {
    if (!editor::isToken(token) || sourceId != QLatin1String("userscript:") + QLatin1String(SizeScriptName))
        return -1;
    if (message.size() > MaximumReportChars || !message.startsWith(token))
        return -1;
    const QStringView digits = QStringView(message).mid(token.size());
    if (digits.isEmpty() || digits.size() > 9 || (digits.size() > 1 && digits.front() == QLatin1Char('0')))
        return -1;
    double value = 0;
    for (const QChar c : digits) {
        if (c < QLatin1Char('0') || c > QLatin1Char('9'))
            return -1;
        value = value * 10 + (c.unicode() - '0');
    }
    return std::min(value, MaximumReported);
}

int LockedWeb::contentPixels(const QVariant &css, double zoom) const {
    const int type = css.typeId();
    if (type != QMetaType::Double && type != QMetaType::Int && type != QMetaType::LongLong && type != QMetaType::Float)
        return -1;
    return pixelsOf(css.toDouble(), zoom);
}

int LockedWeb::pixelsOf(double css, double zoom) {
    if (!std::isfinite(css) || css < 0 || !std::isfinite(zoom) || zoom <= 0)
        return -1;
    return int(std::min(std::ceil(css * zoom), MaximumReported));
}

} // namespace malachi::webview
