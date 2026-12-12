// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "webview/lockdown.h"

#include <QWebEngineUrlScheme>

namespace malachi::webview {

namespace {

// Features of the engine that reach for the network by themselves, or that
// a page could have it reach with. A name this build of Chromium does not
// know is ignored by it.
const char *const DisabledFeatures[] = {
    // Speculative loading: prefetch, prerender, preconnect, predictions.
    "Prerender2",
    "SpeculationRulesPrefetchFuture",
    "SpeculativeServiceWorkerWarmUp",
    "NavigationPredictor",
    "LinkPreview",
    "PreloadingHeuristicsMLModel",
    "Prefetch",
    "LoadingPredictorPrefetch",
    "PreconnectToSearch",
    "NetworkPrediction",
    // Services of the browser vendor.
    "OptimizationHints",
    "OptimizationHintsFetching",
    "OptimizationGuideModelDownloading",
    "OptimizationTargetPrediction",
    "MediaRouter",
    "DialMediaRouteProvider",
    "GlobalMediaControls",
    "Translate",
    "TranslateUI",
    "AutofillServerCommunication",
    "SafeBrowsingEnhancedProtection",
    "CertificateTransparencyComponentUpdater",
    "InterestFeedContentSuggestions",
    "NetworkTimeServiceQuerying",
    "Variations",
    "FirstPartySets",
    "PrivacySandboxSettings4",
    "InterestCohortAPI",
    "Fledge",
    "BrowsingTopics",
    "AttributionReporting",
    "PrivateAggregationApi",
    "SharedStorageAPI",
    // Reports a server may ask the browser to send later.
    "Reporting",
    "NetworkErrorLogging",
    "CrashReporting",
    "DocumentReporting",
    // Name resolution outside the system resolver.
    "AsyncDns",
    "DnsOverHttpsUpgrade",
    "UseDnsHttpsSvcb",
    "EncryptedClientHello",
    "HappyEyeballsV3",
    // What a document could otherwise use to talk.
    "WebRtcHideLocalIpsWithMdns",
    "WebTransport",
    "DirectSockets",
    "WebBluetooth",
    "WebUSB",
    "WebOTP",
    "WebPayments",
    "IdleDetection",
    "BackgroundFetch",
    "PeriodicBackgroundSync",
    "PushMessaging",
    "Notifications",
    "FedCm",
    "HttpsUpgrades",
    "HttpsFirstBalancedModeAutoEnable",
};

} // namespace

QStringList lockdownFlags() {
    QStringList features;
    for (const char *feature : DisabledFeatures)
        features.append(QLatin1String(feature));
    return {
        // The kill switch: no name and no address literal resolves, so no
        // lookup and no connection happens, whoever asks.
        QStringLiteral("--host-resolver-rules=MAP * ~NOTFOUND"),
        // The second barrier, independent of the first.
        QStringLiteral("--proxy-server=") + QLatin1String(DeadProxy),
        QStringLiteral("--proxy-bypass-list=<-loopback>"),
        // The engine's own traffic.
        QStringLiteral("--disable-background-networking"),
        QStringLiteral("--disable-component-update"),
        QStringLiteral("--disable-sync"),
        QStringLiteral("--disable-domain-reliability"),
        QStringLiteral("--disable-client-side-phishing-detection"),
        QStringLiteral("--disable-default-apps"),
        QStringLiteral("--disable-breakpad"),
        QStringLiteral("--disable-crash-reporter"),
        QStringLiteral("--no-default-browser-check"),
        QStringLiteral("--no-first-run"),
        QStringLiteral("--metrics-recording-only"),
        QStringLiteral("--safebrowsing-disable-auto-update"),
        QStringLiteral("--disable-field-trial-config"),
        // What a page could ask for.
        QStringLiteral("--no-pings"),
        QStringLiteral("--dns-prefetch-disable"),
        QStringLiteral("--disable-quic"),
        QStringLiteral("--disable-remote-fonts"),
        QStringLiteral("--disable-webgl"),
        QStringLiteral("--disable-speech-api"),
        QStringLiteral("--disable-notifications"),
        QStringLiteral("--disable-remote-playback-api"),
        QStringLiteral("--disable-presentation-api"),
        QStringLiteral("--disable-file-system"),
        QStringLiteral("--disable-databases"),
        QStringLiteral("--disable-shared-workers"),
        QStringLiteral("--disable-extensions"),
        QStringLiteral("--disable-pinch"),
        QStringLiteral("--force-webrtc-ip-handling-policy=disable_non_proxied_udp"),
        QStringLiteral("--webrtc-ip-handling-policy=disable_non_proxied_udp"),
        // No script of a document runs, and the application's one script
        // only reads the layout: the engine needs no compiler for it.
        QStringLiteral("--js-flags=--jitless"),
        QStringLiteral("--disable-features=") + features.join(QLatin1Char(',')),
    };
}

QByteArray chromiumFlagsValue(const QStringList &flags) {
    QStringList words;
    for (QString flag : flags) {
        if (flag.contains(QLatin1Char(' ')) || flag.contains(QLatin1Char('"')) || flag.contains(QLatin1Char('\''))) {
            // --name="value", the quote and the backslash escaped.
            const qsizetype at = flag.indexOf(QLatin1Char('='));
            QString value = at < 0 ? QString() : flag.mid(at + 1);
            value.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
            value.replace(QLatin1Char('"'), QStringLiteral("\\\""));
            flag = (at < 0 ? flag : flag.left(at + 1)) + QLatin1Char('"') + value + QLatin1Char('"');
        }
        words.append(flag);
    }
    return words.join(QLatin1Char(' ')).toUtf8();
}

void applyLockdownFlags(const QStringList &extra) {
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS", chromiumFlagsValue(lockdownFlags() + extra));
    qunsetenv("QTWEBENGINE_REMOTE_DEBUGGING");
    qunsetenv("QTWEBENGINE_DISABLE_SANDBOX");
}

namespace {

void because(QString *why, const QString &text) {
    if (why)
        *why = text;
}

// Switches that would undo a part of the lockdown when they follow it
// (the last one of a name wins), besides the lockdown's own names.
const char *const UndoingSwitches[] = {
    "--no-proxy-server",
    "--proxy-auto-detect",
    "--proxy-pac-url",
    "--host-rules",
    "--enable-features",
    "--remote-debugging-port",
    "--remote-debugging-pipe",
    "--remote-debugging-address",
    "--remote-allow-origins",
    "--no-sandbox",
    "--disable-web-security",
    "--allow-running-insecure-content",
    "--enable-quic",
    "--enable-webgl",
    "--user-data-dir",
    "--load-extension",
    "--single-process",
};

QString switchName(const QString &flag) {
    const qsizetype at = flag.indexOf(QLatin1Char('='));
    return at < 0 ? flag : flag.left(at);
}

} // namespace

bool lockdownFlagsIntact(const QByteArray &value, QString *why) {
    const QByteArray base = chromiumFlagsValue(lockdownFlags());
    if (value == base)
        return true;
    if (!value.startsWith(base + ' ')) {
        because(why, QStringLiteral("the engine's command line is not the lockdown's"));
        return false;
    }
    // What follows may add (a NetLog of a test), not take back.
    QStringList names;
    for (const QString &flag : lockdownFlags())
        names.append(switchName(flag));
    for (const char *name : UndoingSwitches)
        names.append(QLatin1String(name));
    const QString rest = QString::fromUtf8(value.mid(base.size()));
    for (const QString &name : std::as_const(names)) {
        qsizetype from = 0;
        while ((from = rest.indexOf(name, from)) >= 0) {
            const qsizetype end = from + name.size();
            const bool starts = from == 0 || rest.at(from - 1).isSpace() || rest.at(from - 1) == QLatin1Char('"') ||
                                rest.at(from - 1) == QLatin1Char('\'');
            const bool ends = end == rest.size() || rest.at(end) == QLatin1Char('=') || rest.at(end).isSpace() ||
                              rest.at(end) == QLatin1Char('"') || rest.at(end) == QLatin1Char('\\');
            if (starts && ends) {
                because(why, QStringLiteral("the engine's command line takes back a switch of the lockdown"));
                return false;
            }
            from = end;
        }
    }
    return true;
}

bool lockdownInForce(QString *why) {
    if (!qEnvironmentVariableIsSet("QTWEBENGINE_CHROMIUM_FLAGS")) {
        because(why, QStringLiteral("the engine's command line was not set"));
        return false;
    }
    if (!lockdownFlagsIntact(qgetenv("QTWEBENGINE_CHROMIUM_FLAGS"), why))
        return false;
    if (qEnvironmentVariableIsSet("QTWEBENGINE_REMOTE_DEBUGGING")) {
        because(why, QStringLiteral("remote debugging is asked for"));
        return false;
    }
    if (qEnvironmentVariableIsSet("QTWEBENGINE_DISABLE_SANDBOX")) {
        because(why, QStringLiteral("the engine's sandbox is turned off"));
        return false;
    }
    if (QWebEngineUrlScheme::schemeByName(PartScheme) == QWebEngineUrlScheme() ||
        QWebEngineUrlScheme::schemeByName(DocumentScheme) == QWebEngineUrlScheme()) {
        because(why, QStringLiteral("the application's schemes are not registered"));
        return false;
    }
    return true;
}

void registerSchemes() {
    if (QWebEngineUrlScheme::schemeByName(PartScheme) != QWebEngineUrlScheme())
        return;

    // Pictures of the message on display. Secure, so that showing one is
    // not mixed content; a document of this scheme (there is none) could
    // reach nothing. Not local, not allowed to read local files, no
    // service workers, no CORS, no fetch().
    QWebEngineUrlScheme part(PartScheme);
    part.setSyntax(QWebEngineUrlScheme::Syntax::Path);
    part.setFlags(QWebEngineUrlScheme::SecureScheme | QWebEngineUrlScheme::NoAccessAllowed);
    QWebEngineUrlScheme::registerScheme(part);

    // A view's document. With a host, so that every document is an origin
    // of its own; secure, so that a plain http: picture is mixed content
    // besides everything else that refuses it. Not local either: file: and
    // qrc: stay out of its reach.
    QWebEngineUrlScheme document(DocumentScheme);
    document.setSyntax(QWebEngineUrlScheme::Syntax::Host);
    document.setFlags(QWebEngineUrlScheme::SecureScheme);
    QWebEngineUrlScheme::registerScheme(document);

    // The inline pictures of a message being written (the editor's
    // profile only). Like PartScheme: secure, and a document of it (there
    // is none) could reach nothing.
    QWebEngineUrlScheme picture(EditorPictureScheme);
    picture.setSyntax(QWebEngineUrlScheme::Syntax::Path);
    picture.setFlags(QWebEngineUrlScheme::SecureScheme | QWebEngineUrlScheme::NoAccessAllowed);
    QWebEngineUrlScheme::registerScheme(picture);
}

} // namespace malachi::webview
