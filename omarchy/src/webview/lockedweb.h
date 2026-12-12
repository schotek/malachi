// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// The one object behind every locked view of the process (LockedMailView):
// the browser profile, the request gate, the two scheme handlers and the
// documents on display. QML reaches it as the singleton LockedWeb of the
// module Malachi.WebView; the application gives it the PartResolver.
//
// It is created on first use, so a window that shows no HTML starts no
// browser engine and no helper process.
//
// The profile is off the record: nothing of it is written to disk (no
// cookies, no cache, no storage, no permissions), cookies are refused even
// in memory, there is no HTTP cache in memory either, no spell checking, no
// push service, no client hints, and every download is cancelled. A profile
// that turns out not to be off the record is not used: profile() is null
// and the views report that they are unavailable.

#pragma once

#include <QObject>
#include <QQmlEngine>
#include <QQuickWebEngineProfile>
#include <QString>
#include <QUrl>
#include <QVariant>

namespace malachi::webview {

class DocumentHandler;
class DocumentStore;
class PartHandler;
class PartResolver;
class RequestGate;

class LockedWeb : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickWebEngineProfile *profile READ profile CONSTANT)
    Q_PROPERTY(int maximumHeight READ maximumHeight CONSTANT)
    Q_PROPERTY(int unmeasuredHeight READ unmeasuredHeight CONSTANT)
    Q_PROPERTY(QString measureScript READ measureScript CONSTANT)
    Q_PROPERTY(int sizeWorld READ sizeWorld CONSTANT)
    Q_PROPERTY(QString sizeScriptName READ sizeScriptName CONSTANT)

public:
    // The tallest a view in sized mode gets, in pixels; a longer document
    // scrolls inside it.
    static constexpr int MaximumHeight = 4000;
    // The height of a view in sized mode whose document is loaded but
    // could not be measured: the document scrolls inside it. Never
    // nothing, which would hide a message.
    static constexpr int UnmeasuredHeight = 480;
    // The largest height a document may report, in CSS pixels.
    static constexpr double MaximumReported = 1 << 20;

    // The script world of the size script and of measureScript: an
    // isolated world of the application's own, neither the document's
    // (MainWorld, 0) nor the one of the view's other scripts
    // (ApplicationWorld, 1) nor the engine's UserWorld (2).
    static constexpr int SizeWorld = 7;
    // The name of the size script (sizeScript); the engine reports its
    // console lines with the source "userscript:" + this name.
    static constexpr char SizeScriptName[] = "malachi-size";
    // The longest console line a size report can be: the token and at
    // most nine digits.
    static constexpr int MaximumReportChars = 32 + 9;

    // The process's instance, created by the first call (after the
    // application object) and destroyed with the application object.
    // Creating it starts nothing of the browser engine.
    static LockedWeb *instance();
    // The instance if there is one.
    static LockedWeb *existing();

    // Registers the QML module Malachi.WebView 1.0 (LockedMailView and the
    // singleton LockedWeb). Call once, before the QML that imports it is
    // loaded; it creates nothing.
    static void registerQml();

    // The source of malachi-cid: pictures (see partresolver.h); not owned,
    // and it must outlive this object or be replaced by null first. Without
    // one every picture is refused.
    void setPartResolver(PartResolver *resolver);

    // The one profile of every locked view, made by the first call: the
    // browser engine starts here and not before. Null when it could not
    // be had as the lock needs it, and when the process's lockdown is not
    // in force at this moment (lockdown.h lockdownInForce); no HTML is
    // shown then, and no engine starts.
    QQuickWebEngineProfile *profile();
    int maximumHeight() const { return MaximumHeight; }
    int unmeasuredHeight() const { return UnmeasuredHeight; }

    // Publishes a document for a view and returns the address to navigate
    // to; see DocumentStore::publish.
    Q_INVOKABLE QUrl publish(const QString &html, const QString &partPrefix = QString());
    Q_INVOKABLE void retire(const QUrl &url);
    // Whether url is the address of a document on display.
    Q_INVOKABLE bool isPublished(const QUrl &url) const;

    // A link's address for the application: ASCII only, the host as
    // punycode and nothing decoded (QUrl::FullyEncoded). The view reports
    // every address through this, never through a URL's own conversion to
    // a string, which decodes what it can (a right-to-left override in a
    // path, a host in another script).
    Q_INVOKABLE QString encoded(const QUrl &url) const;

    // The height of a view for a document that measured css CSS pixels
    // (the result of measureScript) at zoom: whole pixels, rounded up, at
    // most MaximumHeight; -1 for anything that is not a finite number that
    // is not negative.
    Q_INVOKABLE int sizedHeight(const QVariant &css, double zoom) const;

    // The application's one script, run by the view in an isolated world
    // of its own (the application world), never in the document's, where
    // no script runs at all. It evaluates to the document's height in CSS
    // pixels: where the column the application puts a message in ends
    // (#malachi-column), its overflow included, so it does not depend on
    // the view's own height unless the message's CSS makes it; without
    // the column, the height of the root element's content. It reads the
    // layout only, through nothing a document can rename, and evaluates
    // to null when the height cannot be had.
    QString measureScript() const;

    // The size channel (README.md, "The sized view"): the view's own
    // script that reports the document's height whenever it changes, with
    // a token of 128 random bits that the host made for that document and
    // that exists nowhere but in the script's isolated world (SizeWorld).
    // The document can run no script, so it cannot log at all; what the
    // engine itself logs about the document (the policy's reports, which
    // quote it) does not know the token and comes from another source.
    int sizeWorld() const { return SizeWorld; }
    QString sizeScriptName() const { return QLatin1String(SizeScriptName); }
    // A new token for a document (editor::newToken).
    Q_INVOKABLE QString newToken() const;
    // The size script for a document with token; "" for a token that is
    // not one (and, in the tests' copy, while a measure script of the
    // test's own is set: the view then has only that one).
    Q_INVOKABLE QString sizeScript(const QString &token) const;
    // A console line of the view as the size channel takes it: the height
    // in CSS pixels the script reported for the document with token, or
    // -1 when the line is anything else (another source, another token, not
    // a whole number of at most nine digits right after the token). The
    // height is capped at MaximumReported.
    Q_INVOKABLE double sizeReport(const QString &token, const QString &sourceId, const QString &message) const;
    static double readSizeReport(const QString &token, const QString &sourceId, const QString &message);
    // CSS pixels at zoom as whole pixels, rounded up and capped at
    // MaximumReported; -1 for anything that is not a finite number that is
    // not negative (and for a zoom that is not positive).
    Q_INVOKABLE int contentPixels(const QVariant &css, double zoom) const;
    static int pixelsOf(double css, double zoom);

    RequestGate *gate() const { return m_gate; }
    DocumentStore *documents() const { return m_documents; }
    DocumentHandler *documentHandler() const { return m_documentHandler; }
    PartHandler *parts() const { return m_parts; }

    // How many downloads the profile was asked for (and cancelled).
    int cancelledDownloads() const { return m_cancelledDownloads; }

#ifdef MALACHI_WEBVIEW_TESTING
    // The canary's control runs only (an engine without the lockdown, to
    // show that the observers see what the lock stops). Compiled into the
    // tests' copy of this library, never into the application's.
    static void setUnlockedForTesting(bool unlocked);
    // Another script in place of measureScript (one that fails), "" for
    // the real one.
    static void setMeasureScriptForTesting(const QString &script);
#endif

    ~LockedWeb() override;

private:
    explicit LockedWeb(QObject *parent);

    void makeProfile();

    QQuickWebEngineProfile *m_profile = nullptr;
    bool m_profileTried = false;
    QQmlEngine *m_prototypeEngine = nullptr;
    QObject *m_prototype = nullptr;
    DocumentStore *m_documents;
    RequestGate *m_gate;
    DocumentHandler *m_documentHandler;
    PartHandler *m_parts;
    int m_cancelledDownloads = 0;
};

} // namespace malachi::webview
