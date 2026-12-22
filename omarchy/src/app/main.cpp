// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// malachi-omarchy: the Qt Quick client of Malachi Mail for Omarchy.
//
// The start-up and the `omarchy agent look app` hook come from the Omarchy
// app template (MIT, Copyright (c) David Heinemeier Hansson; see README.md).

#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QFile>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#include <QtWebEngineQuick>

#include <memory>

#include "app/accountwindows.h"
#include "app/heaptrim.h"
#include "app/keytable.h"
#include "app/look.h"
#include "app/mailapp.h"
#include "app/sampledaemon.h"
#include "app/theme.h"
#include "app/translator.h"
#include "app/windowstate.h"
#include "core/connection.h"
#include "core/mcpsetup.h"
#include "core/notifdbus.h"
#include "core/soundplayer.h"
#include "core/unixsignals.h"
#include "webview/lockedweb.h"
#include "webview/lockdown.h"

#include <cstdio>

namespace {

// MALACHI_OMARCHY_DUMP=1, a development hook: at the first outcome of the
// connection the connection's state and the sidebar's rows are written to
// standard error and the application quits. The outcomes: connected and
// the sidebar loaded; a daemon of another protocol version; unavailable,
// that is the first attempt failed, whatever the reason (nothing answers
// and nothing could be started, a daemon the handshake refused, a socket
// path that is too long); or 20 s passed. For comparing the rows with what
// the daemon lists, without a display.
void dumpWhenSettled(QGuiApplication *app, malachi::Connection *connection, malachi::Mailbox *mailbox,
                     malachi::SidebarModel *sidebar) {
    auto dump = [app, connection, sidebar] {
        static bool done = false;
        if (done)
            return;
        done = true;
        QString line = QStringLiteral("connection: ") + connection->statusName();
        if (!connection->reason().isEmpty())
            line += QStringLiteral(" (") + connection->reason() + QLatin1Char(')');
        if (connection->daemonProtocol() != 0)
            line += QStringLiteral(" daemon protocol %1").arg(connection->daemonProtocol());
        if (!connection->daemonVersion().isEmpty())
            line += QStringLiteral(" malachid %1 pid %2").arg(connection->daemonVersion()).arg(connection->daemonPid());
        std::fprintf(stderr, "%s\n", qPrintable(line));
        for (const QString &row : sidebar->describe())
            std::fprintf(stderr, "%s\n", qPrintable(row));
        QCoreApplication::quit();
    };
    QObject::connect(mailbox, &malachi::Mailbox::rebuilt, app, [mailbox, dump] {
        if (mailbox->isLoaded())
            QTimer::singleShot(0, dump);
    });
    QObject::connect(connection, &malachi::Connection::changed, app, [connection, dump] {
        const QString status = connection->statusName();
        if (status == QLatin1String("mismatch") || status == QLatin1String("unavailable"))
            QTimer::singleShot(0, dump);
    });
    QTimer::singleShot(20000, app, dump);
}

// One token of OMARCHY_LOOK_KEYS. A key is pressed through the window's
// Shortcut for it when there is an enabled one, as the Omarchy template
// does; otherwise it goes to the window as a key event, which is what
// reaches a list or a field that has the keyboard (a menu's rows, the
// search field). "text:needle" types the word into whatever has it.
//
// The keys go to the window in front: a compose window once one is open
// (the one opened last), the main window otherwise; and that is the window
// the picture shows. The token "main" turns back to the main window for
// the keys after it and for the picture; "wait" presses nothing for one
// beat (a compose window's editor takes a moment to load). "wizard" opens
// the account assistant and "prefs" Preferences, which are then the window
// in front; "banner" has the samples' daemon refuse the password of the
// invented mail account (the banner over the list). Over the samples only,
// "conversation" and "chat" group the list and select its first
// conversation, as cards or as a chat; "window" opens the selected message
// in a window of its own, then the window in front. Over the samples only
// as well (stage Q4b): "jira" opens the Jira account assistant,
// "jirasettings" the settings of the invented Jira account, each then the
// window in front, and "jirabanner" has the samples' daemon refuse that
// account's token (its banner over the list). Over the samples only too:
// "icons" draws every action as an icon (the preference Toolbar Display,
// saved in the configuration directory of the run), "askactions" asks the
// question of the first start, which a picture never asks by itself; it
// has no Escape, so it stays in the picture, and the keys after it choose
// ("Right": Icons Only, its own keys drawn as icons) or answer ("Return").
// "attachmentmenu" opens the menu of the first attachment of the message
// on show (in the window in front), as its secondary button does.
void pressLookKey(QQuickWindow *window, const QString &token) {
    if (!window)
        return;
    const auto send = [window](int key, Qt::KeyboardModifiers modifiers, const QString &text) {
        QKeyEvent press(QEvent::KeyPress, key, modifiers, text);
        QCoreApplication::sendEvent(window, &press);
        QKeyEvent release(QEvent::KeyRelease, key, modifiers, text);
        QCoreApplication::sendEvent(window, &release);
    };
    if (token.startsWith(QLatin1String("text:"))) {
        for (const QChar c : token.mid(5))
            send(0, Qt::NoModifier, QString(c));
        return;
    }
    const QKeySequence key(token);
    for (QObject *shortcut : window->findChildren<QObject *>()) {
        if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
            && shortcut->property("enabled").toBool()
            && QKeySequence(shortcut->property("sequence").toString()) == key) {
            QMetaObject::invokeMethod(shortcut, "activated");
            return;
        }
    }
    if (key.isEmpty())
        return;
    const QKeyCombination combination = key[0];
    const int code = combination.key();
    const bool printable = code >= Qt::Key_Space && code <= Qt::Key_AsciiTilde
                           && !(combination.keyboardModifiers() & (Qt::ControlModifier | Qt::AltModifier));
    QString text;
    if (printable) {
        text = QString(QChar(code));
        if (!(combination.keyboardModifiers() & Qt::ShiftModifier))
            text = text.toLower();
    }
    send(code, combination.keyboardModifiers(), text);
}

} // namespace

int main(int argc, char *argv[]) {
    // The heap's thresholds before anything allocates much (app/heaptrim.h).
    tuneHeap();

    // The locked HTML view (README.md): the browser engine's command line
    // and the application's URL schemes are read once per process, before
    // the application object exists. Nothing of the engine starts here; it
    // starts with the first view.
    // Apple silicon (Asahi): its GPU driver loses the web view's picture
    // while the window is out of sight (another workspace), and the view
    // comes back black; there the browser draws without the GPU. Mail
    // pages are still, so the processor hardly notices.
    QStringList webFlags;
    if (QFile compatible(QStringLiteral("/proc/device-tree/compatible"));
        compatible.open(QIODevice::ReadOnly) && compatible.readAll().contains("apple,"))
        webFlags << QStringLiteral("--disable-gpu");
    malachi::webview::applyLockdownFlags(webFlags);
    malachi::webview::registerSchemes();
    QtWebEngineQuick::initialize();

    // A picture taken without a display (omarchy agent look app) is drawn by
    // the software scene graph: the offscreen platform's hardware one leaves
    // the web view out of what grabWindow() returns, so an HTML message
    // would look like blank paper in the picture and nowhere else.
    if (qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT"))
        qputenv("QT_QUICK_BACKEND", "software");

    QGuiApplication app(argc, argv);
    app.setApplicationName("malachi-omarchy");
    app.setApplicationDisplayName("Malachi Mail");
    app.setApplicationVersion(QStringLiteral(MALACHI_OMARCHY_VERSION));

    // What a closed window leaves in the heap goes back to the system.
    HeapTrim heapTrim;
    app.installEventFilter(&heapTrim);

    // Matches the window to malachi-omarchy.desktop, so the compositor (Wayland
    // app_id) and the launcher pick up the installed icon; the compiled-in
    // copy covers a run from build/. The id is this client's own:
    // io.github.schotek.Malachi belongs to the GTK client.
    app.setDesktopFileName("malachi-omarchy");
    app.setWindowIcon(QIcon::fromTheme("malachi-omarchy", QIcon(":/malachi-omarchy.png")));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the language changes.
    Translator translator;
    app.installTranslator(&translator);

    // SIGTERM, SIGINT and SIGHUP end the event loop, so that what follows
    // app.exec() runs: the daemon this client started is stopped with it.
    malachi::UnixSignals unixSignals;

    Theme theme;
    WindowState windowState;
    Look look(&theme);
    // The window shows the daemon's accounts, folders and mail. With
    // MALACHI_OMARCHY_SAMPLES=1 the daemon is one inside this process that
    // answers with invented mail: no malachid is looked for, started or
    // dialled, and the window is fed the same way.
    const bool live = qEnvironmentVariable("MALACHI_OMARCHY_SAMPLES") != QLatin1String("1");
    std::unique_ptr<SampleDaemon> samples;
    if (!live) {
        samples = std::make_unique<SampleDaemon>();
        if (!samples->start()) {
            std::fprintf(stderr, "malachi-omarchy: the sample daemon could not listen\n");
            return 1;
        }
    }
    std::unique_ptr<malachi::Connection> connection(
        live ? malachi::Connection::forProcess() : new malachi::Connection(samples->socketPath(), QString()));

    malachi::webview::LockedWeb::registerQml();
    MailApp::Options options;
    // Over the samples the MCP switches of Preferences → Integrations talk
    // to a bridge in memory: the real malachi-mcp would read and change the
    // Claude apps' real files of whoever looks at the samples.
    QMap<QString, bool> sampleMcp{{QStringLiteral("claude-desktop"), false}, {QStringLiteral("claude-code"), false}};
    if (!live) {
        options.calendarSamples = true;
        options.boardSamples = true;
        options.contactsSamples = true;
        // The Assistant's panel with the sample assistant, which answers
        // inside this process: nothing is looked up, run or sent.
        options.assistantSamples = true;
        options.mcpBridge = QStringLiteral("/nonexistent.invalid/bin/malachi-mcp");
        options.mcpRunner = [&sampleMcp, &app](const QString &program, const QStringList &args, int,
                                               malachi::McpSetup::Done done) {
            const qsizetype at = args.indexOf(QStringLiteral("--client"));
            const QString client = at >= 0 ? args.value(at + 1) : QString();
            const QString sub = args.value(0);
            if ((sub == QLatin1String("install") || sub == QLatin1String("uninstall")) && sampleMcp.contains(client))
                sampleMcp[client] = sub == QLatin1String("install");
            QJsonArray clients;
            for (auto it = sampleMcp.cbegin(); it != sampleMcp.cend(); ++it)
                clients.append(QJsonObject{{"id", it.key()},
                                           {"name", it.key() == QLatin1String("claude-desktop") ? "Claude Desktop" : "Claude Code"},
                                           {"path", QStringLiteral("/nonexistent.invalid/%1.json").arg(it.key())},
                                           {"present", true},
                                           {"registered", it.value()}});
            const QByteArray out = QJsonDocument(QJsonObject{{"command", program}, {"clients", clients}}).toJson(QJsonDocument::Compact);
            QTimer::singleShot(0, &app, [done, out] { done(0, out, QByteArray()); });
        };
    }
    // New mail is told on the desktop through the session bus's
    // notification server. Not for a picture of `omarchy agent look app`:
    // a run without a display tells nobody.
    // With notifications off, the sound of new mail is played alone.
    std::unique_ptr<malachi::DBusNotifications> notifications;
    malachi::ProcessSoundPlayer sound;
    // The question of the first start (actions as text or as icons) is
    // asked when nothing was chosen yet; a picture asks it only for the
    // token "askactions".
    options.askActionDisplay = !qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    // The Board's triage and Suggest Reply run the user's own Claude Code:
    // over a live daemon only, never for a picture.
    options.boardAssistant = live && !qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    // The Assistant menu hands mail to Claude Code in a terminal: over a
    // live daemon only (Claude reads the mail through it), never for a
    // picture.
    options.assistant = options.boardAssistant;
    // A development build asks at every start and saves nothing.
    options.devBuild = QLatin1String(MALACHI_OMARCHY_VERSION) == QLatin1String("dev");
    if (!qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT")) {
        notifications = std::make_unique<malachi::DBusNotifications>();
        options.notifications = notifications.get();
        options.sound = &sound;
    }
    MailApp mail(connection.get(), &translator, options);
    // A signal ends the run whatever is open: a compose window with
    // unsaved text does not get to ask (mailapp.h quitNow).
    QObject::connect(&unixSignals, &malachi::UnixSignals::received, &mail, &MailApp::quitNow);
    malachi::Mailbox &mailbox = *mail.mailbox();
    malachi::SidebarModel &sidebar = *mail.sidebar();

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("windowState", &windowState);
    engine.rootContext()->setContextProperty("look", &look);
    engine.rootContext()->setContextProperty("connection", connection.get());
    mail.expose(engine.rootContext());
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    // Preferences → General → Board → Open at Launch (board.StartMode):
    // the window opens on Mail, the Board, the Calendar or the mode shown
    // last, which every switch writes (board-last-mode).
    windowState.setMode(mail.settings()->launchMode());
    QObject::connect(&windowState, &WindowState::modeChanged, &mail, [&windowState, &mail] {
        mail.settings()->setBoardLastMode(malachi::Settings::modeNick(windowState.mode()));
    });

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        // Keys act on mail. Over the samples all of them are pressed; over
        // a daemon the caller named, the ones that do not send, discard,
        // move or delete; over the daemon the client would find by itself,
        // none.
        if (!keys.isEmpty() && live && !qEnvironmentVariableIsSet("MALACHI_SOCKET")) {
            std::fprintf(stderr, "malachi-omarchy: OMARCHY_LOOK_KEYS is not honoured without MALACHI_OMARCHY_SAMPLES=1 or MALACHI_SOCKET; "
                                 "no key is pressed\n");
            keys.clear();
        } else if (live) {
            // Nor, over a real daemon, anything that opens the account
            // assistant or Preferences or types text: a script never adds
            // an account, changes a preference or carries a password there
            // (keytable::refusedOverDaemon). A refused text is not echoed.
            for (auto it = keys.begin(); it != keys.end();) {
                if (keytable::changesMail(*it)) {
                    std::fprintf(stderr, "malachi-omarchy: OMARCHY_LOOK_KEYS: the key %s changes mail and is pressed only with "
                                         "MALACHI_OMARCHY_SAMPLES=1\n", qPrintable(*it));
                    it = keys.erase(it);
                } else if (keytable::refusedOverDaemon(*it)) {
                    const QString named = it->startsWith(QLatin1String("text:")) ? QStringLiteral("text:") : *it;
                    std::fprintf(stderr, "malachi-omarchy: OMARCHY_LOOK_KEYS: the key %s opens the account assistant or "
                                         "Preferences or types text and is pressed only with MALACHI_OMARCHY_SAMPLES=1\n",
                                 qPrintable(named));
                    it = keys.erase(it);
                } else {
                    ++it;
                }
            }
        }
        // The window in front: the account assistant, Preferences or a
        // compose window once one is open (in that order), unless the keys
        // turned back to the main one.
        auto mainOnly = std::make_shared<bool>(false);
        // Over a real daemon the keys never go to the assistant or to
        // Preferences, however one of them opened (Enter on the window
        // without accounts opens the assistant).
        const auto front = [&engine, &mail, mainOnly, live]() -> QQuickWindow * {
            if (!*mainOnly) {
                if (QQuickWindow *w = mail.jiraWizardHost()->window(); w && !live)
                    return w;
                if (QQuickWindow *w = mail.jiraAccountHost()->window(); w && !live)
                    return w;
                if (QQuickWindow *w = mail.wizardHost()->window(); w && !live)
                    return w;
                if (QQuickWindow *w = mail.preferencesHost()->window(); w && !live)
                    return w;
                if (QQuickWindow *compose = mail.composeWindow())
                    return compose;
                if (QQuickWindow *message = mail.messageWindow())
                    return message;
            }
            return qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        };
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [front, mainOnly, &mail, sample = samples.get(), token = keys[i]] {
                if (token == QLatin1String("main"))
                    *mainOnly = true;
                else if (token == QLatin1String("banner")) {
                    if (sample)
                        sample->refusePassword();
                }
                else if (token == QLatin1String("wait"))
                    return; // a beat for a window or an editor to come up
                else if (token == QLatin1String("icons") || token == QLatin1String("askactions")) {
                    // Actions as icons, and the question of the first
                    // start: preferences, so over the samples only.
                    if (!sample)
                        return;
                    if (token == QLatin1String("icons"))
                        mail.settings()->setActionDisplay(QString::fromLatin1(malachi::Settings::ActionDisplayIcons));
                    else
                        mail.actionStyle()->ask();
                }
                else if (token == QLatin1String("jira") || token == QLatin1String("jirasettings")
                         || token == QLatin1String("jirabanner")) {
                    // The Jira windows and banner: over the samples only,
                    // whatever the daemon (no account of anybody's is
                    // ever opened or changed by a script).
                    if (!sample)
                        return;
                    if (token == QLatin1String("jirabanner")) {
                        sample->refusePassword(true);
                        return;
                    }
                    *mainOnly = false;
                    if (token == QLatin1String("jira"))
                        mail.addJiraAccount();
                    else
                        mail.editAccount(SampleDaemon::jiraAccountId(), -1);
                }
                else if (token == QLatin1String("conversation") || token == QLatin1String("chat")) {
                    // The first conversation of the list, as cards or as a
                    // chat (the samples only: keytable::refusedOverDaemon).
                    const bool chat = token == QLatin1String("chat");
                    // Asked again while the grouped list loads, until it
                    // took.
                    auto done = std::make_shared<bool>(false);
                    for (int k = 0; k < 15; ++k) {
                        QTimer::singleShot(k * 100, &mail, [&mail, chat, done] {
                            if (!*done)
                                *done = mail.lookConversation(chat);
                        });
                    }
                }
                else if (token == QLatin1String("attachmentmenu")) {
                    // The menu of the first attachment of the message on
                    // show, as its secondary button opens it (no pointer
                    // in a picture). It only opens a menu.
                    if (QQuickWindow *window = front())
                        QMetaObject::invokeMethod(window, "openAttachmentMenu", Q_ARG(QVariant, QVariant(0)));
                }
                else if (token == QLatin1String("window")) {
                    // The selected message in a window of its own, which is
                    // then the window in front.
                    *mainOnly = false;
                    mail.lookMessageWindow();
                }
                else if (token == QLatin1String("wizard") || token == QLatin1String("prefs")) {
                    // The account assistant or Preferences, in front.
                    *mainOnly = false;
                    if (token == QLatin1String("wizard"))
                        mail.addAccount();
                    else
                        mail.openPreferences();
                }
                else
                    pressLookKey(front(), token);
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [front, shot, &mail] {
            if (QQuickWindow *window = front())
                window->grabWindow().save(shot);
            mail.quitNow();
        });
    }

    if (live && qEnvironmentVariable("MALACHI_OMARCHY_DUMP") == QLatin1String("1"))
        dumpWhenSettled(&app, connection.get(), &mailbox, &sidebar);
    connection->start();

    const int code = app.exec();

    // The files written for opening go with the run, and the daemon this
    // client started ends with it (SIGTERM, bounded by the supervisor's
    // grace); one that was found running is left alone.
    mail.shutdown();
    if (live)
        connection->shutdownAndWait();
    return code;
}
