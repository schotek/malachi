// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

// Printing (docs/plans/toolbar-customization.md §8, P1–P8): a message, a
// conversation, several messages, a calendar event or a calendar day, as
// the GTK client prints them (ui/internal/window/print.go). What is
// printed and how it reads is the Go archive's (gobridge/printing.go over
// ui/internal/printing): it asks the daemon for the headers and the whole
// bodies and answers the document's fragment ("print.document", by the
// token of the print). This object only takes it the rest of the way:
//
// 1. the desktop's print dialog: PreparePrint of the Print portal
//    (app/printportal.h); cancelled is silent;
// 2. the fragment in the locked view's own document and policy
//    (htmlview::printDocument: the CSP, no script, no network,
//    malachi-cid: and data: pictures only) in a view of the locked
//    profile nobody sees (qml/PrintView.qml over LockedMailView), written
//    as a PDF to a file of its own in the page size and orientation the
//    dialog answered;
// 3. Print of the portal with that file; then the file goes.
//
// A failure (the bus, the portal, the PDF) is one toast, said where the
// print was asked for (the main window or a message window). One print at
// a time: another asked meanwhile is not started.
//
// The portal and the PDF step are given, so that the tests give fakes:
// they never talk to a session bus, and need no browser engine.
#pragma once

#include "app/printportal.h"

#include "core/apimessages.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

class GoHost;
class QQmlEngine;
class Translator;

namespace malachi {
class Connection;
class Settings;
}

class PrintBridge : public QObject {
    Q_OBJECT

public:
    // The page the dialog chose: a QPageSize::PageSizeId (the same numbers
    // as WebEngineView.PrintedPageSizeId) and the orientation.
    struct PageSetup {
        int pageSizeId = 0;
        bool landscape = false;
    };
    // Writes document (a whole page: the locked view's document) as a PDF
    // to path, its malachi-cid: pictures limited to partPrefix; done(ok)
    // once, later.
    using PdfDone = std::function<void(bool ok)>;
    using PdfMaker = std::function<void(const QString &document, const QString &partPrefix, const PageSetup &page,
                                        const QString &path, PdfDone done)>;
    // Says a sentence where the print was asked for.
    using Toast = std::function<void(const QString &text)>;

    // connection may be null (only the archive's host takes it);
    // translator and settings are not owned and outlive the bridge. portal
    // null: the desktop's (makeDesktopPrintPortal); pdf null: the locked
    // view of the QML engine engine() answers (viewPdfMaker).
    PrintBridge(malachi::Connection *connection, Translator *translator, malachi::Settings *settings,
                std::shared_ptr<PrintPortal> portal, PdfMaker pdf, std::function<QQmlEngine *()> engine,
                QObject *parent = nullptr);
    ~PrintBridge() override;

    // Whether this one is the printing the archive talks to.
    bool isCurrent() const;

    // Whether Print acts in mode ("mail", "board", "calendar") with rows
    // selected in Mail (refreshPrint).
    bool enabled(const QString &mode, int rows) const;
    // A print runs (from the archive's document to the portal's answer).
    bool busy() const { return m_job.token != 0; }

    // The messages that rows selected rows stand for (a message window:
    // one row of one message), each with its folder's role (api.FolderRole,
    // "none" for a plain folder); false when nothing was started.
    bool printMessages(const QList<malachi::MessageSummary> &messages, const QStringList &roles, int rows,
                       const Toast &toast);
    // The Calendar's selected event, else its day; false when nothing was
    // started (no Calendar shown yet).
    bool printCalendar(const Toast &toast);

    // The page the portal's page-setup names: its paper by size in
    // millimetres ("Width", "Height"), else by name ("Name": "iso_a4",
    // "na_letter", …), else A4; landscape for "landscape" and
    // "reverse_landscape".
    static PageSetup pageSetupOf(const QVariantMap &pageSetup);
    // What the pictures of a print of these messages may be: the one
    // message's own (<account>/<message>/), the account's of several
    // messages of one account, none otherwise.
    static QString partPrefixOf(const QList<malachi::MessageSummary> &messages);
    // The PDF step over a hidden view of the locked profile made in the
    // engine engine() answers (qml/PrintView.qml).
    static PdfMaker viewPdfMaker(std::function<QQmlEngine *()> engine);

signals:
    // A print ended: printed, cancelled or failed (for the tests).
    void finished();

private:
    friend class GoHost;

    struct Job {
        int token = 0;
        Toast toast;
        QString prefix;
        QString title;
        QString fragment;
        QString pdf;
    };

    // On the main thread, queued from the archive's event callback by the
    // host (gohost.h); kind without its "print." prefix.
    void handle(const QString &kind, const QByteArray &json);
    bool begin(const Toast &toast, const QString &prefix);
    void prepared(int token, const PrintPortal::Prepared &p);
    void end(const QString &failure);

    Translator *m_translator;
    std::shared_ptr<PrintPortal> m_portal;
    PdfMaker m_pdf;
    Job m_job;
    int m_serial = 0;
    // The archive's host, shared with the other bridges; last, so that it
    // goes after everything above.
    std::shared_ptr<GoHost> m_host;
};

// The QML side of viewPdfMaker's view (qml/PrintView.qml calls finish).
class PrintViewJob : public QObject {
    Q_OBJECT

public:
    explicit PrintViewJob(PrintBridge::PdfDone done, QObject *parent = nullptr)
        : QObject(parent), m_done(std::move(done)) {}
    // The PDF was written (ok) or could not be; once.
    Q_INVOKABLE void finish(bool ok);

private:
    PrintBridge::PdfDone m_done;
};
