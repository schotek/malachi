// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/printbridge.h"

#include "app/gohost.h"
#include "app/translator.h"

#include "core/htmldocument.h"

// The Go archive's own header (written by the build next to the archive):
// omprintInit, omprintMessages, omprintCalendar, omprintEnabled, … and,
// through bridge.h, the callbacks.
#include "libomarchygo.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPageSize>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QSizeF>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTimer>
#include <QUrl>

#include <fcntl.h>
#include <unistd.h>

using namespace malachi;

namespace {

// How long the hidden view may take to load its document and write it.
constexpr int PdfWaitMs = 60 * 1000;

QJsonArray addressesJson(const QList<Address> &list) {
    QJsonArray out;
    for (const Address &a : list) {
        QJsonObject o{{QStringLiteral("address"), a.address}};
        if (!a.name.isEmpty())
            o.insert(QStringLiteral("name"), a.name);
        out.append(o);
    }
    return out;
}

// api.MessageSummary's JSON as the archive reads it: what a print of the
// message takes of the summary (its header before message.get answers,
// the snippet when no body does).
QJsonObject summaryJson(const MessageSummary &s) {
    QJsonObject o{{QStringLiteral("id"), s.id},
                  {QStringLiteral("accountId"), s.accountId},
                  {QStringLiteral("folderId"), s.folderId},
                  {QStringLiteral("from"), addressesJson(s.from)},
                  {QStringLiteral("subject"), s.subject},
                  {QStringLiteral("snippet"), s.snippet},
                  {QStringLiteral("flags"), QJsonArray::fromStringList(s.flags)},
                  {QStringLiteral("hasAttachments"), s.hasAttachments},
                  {QStringLiteral("size"), s.size}};
    if (!s.threadId.isEmpty())
        o.insert(QStringLiteral("threadId"), s.threadId);
    if (!s.to.isEmpty())
        o.insert(QStringLiteral("to"), addressesJson(s.to));
    if (s.date.isValid())
        o.insert(QStringLiteral("date"), s.date.toUTC().toString(Qt::ISODateWithMs));
    return o;
}

// Where the PDF is written: the user's runtime directory (the user's
// alone), else the temporary one; a file only this user reads.
QString pdfPath() {
    QString dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (dir.isEmpty() || !QFileInfo(dir).isDir())
        dir = QDir::tempPath();
    QTemporaryFile file(dir + QStringLiteral("/malachi-print-XXXXXX.pdf"));
    file.setAutoRemove(false);
    if (!file.open())
        return QString();
    const QString path = file.fileName();
    file.close();
    return path;
}

} // namespace

PrintBridge::PrintBridge(Connection *connection, Translator *translator, Settings *settings,
                         std::shared_ptr<PrintPortal> portal, PdfMaker pdf, std::function<QQmlEngine *()> engine,
                         QObject *parent)
    : QObject(parent), m_translator(translator),
      m_portal(portal ? std::move(portal) : makeDesktopPrintPortal()),
      m_pdf(pdf ? std::move(pdf) : viewPdfMaker(std::move(engine))),
      m_host(GoHost::acquire(connection, translator, settings)) {
    if (m_host->print())
        qWarning("malachi.print: a second printing takes the printing over");
    m_host->setPrint(this);
    m_host->updateCatalog();
    omprintInit();
}

PrintBridge::~PrintBridge() {
    if (!m_job.pdf.isEmpty())
        QFile::remove(m_job.pdf);
    if (!isCurrent())
        return;
    omprintStop();
    m_host->setPrint(nullptr);
}

bool PrintBridge::isCurrent() const { return m_host && m_host->print() == this; }

bool PrintBridge::enabled(const QString &mode, int rows) const {
    QByteArray m = mode.toUtf8();
    return omprintEnabled(m.data(), rows) != 0;
}

bool PrintBridge::begin(const Toast &toast, const QString &prefix) {
    if (!isCurrent() || busy())
        return false;
    m_job = Job();
    m_job.token = ++m_serial;
    m_job.toast = toast;
    m_job.prefix = prefix;
    return true;
}

// print.go printSelection, printMessages: the archive asks for every
// header and body and answers the fragment.
bool PrintBridge::printMessages(const QList<MessageSummary> &messages, const QStringList &roles, int rows,
                                const Toast &toast) {
    if (messages.isEmpty() || !begin(toast, partPrefixOf(messages)))
        return false;
    QJsonArray list;
    for (int i = 0; i < int(messages.size()); ++i)
        list.append(QJsonObject{{QStringLiteral("summary"), summaryJson(messages.at(i))},
                                {QStringLiteral("role"), roles.value(i)}});
    const QJsonObject args{{QStringLiteral("token"), m_job.token},
                           {QStringLiteral("rows"), rows},
                           {QStringLiteral("messages"), list}};
    QByteArray a = QJsonDocument(args).toJson(QJsonDocument::Compact);
    if (omprintMessages(a.data()) == 0) {
        m_job = Job();
        return false;
    }
    return true;
}

// print.go printCalendar: no pictures in an event's or a day's print.
bool PrintBridge::printCalendar(const Toast &toast) {
    if (!begin(toast, QString()))
        return false;
    if (omprintCalendar(m_job.token) == 0) {
        m_job = Job();
        return false;
    }
    return true;
}

void PrintBridge::handle(const QString &kind, const QByteArray &json) {
    if (!isCurrent())
        return;
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    const int token = o.value(QStringLiteral("token")).toInt();
    if (token == 0 || token != m_job.token || !m_job.fragment.isEmpty())
        return;
    if (kind == QLatin1String("failed")) {
        // As GTK: the event could not be read, a line in the log.
        qWarning("malachi.print: the event could not be read");
        end(QString());
        return;
    }
    if (kind != QLatin1String("document"))
        return;
    m_job.fragment = o.value(QStringLiteral("html")).toString();
    m_job.title = o.value(QStringLiteral("title")).toString();
    QPointer<PrintBridge> self(this);
    m_portal->preparePrint(m_job.title, [self, token](const PrintPortal::Prepared &p) {
        if (self)
            self->prepared(token, p);
    });
}

void PrintBridge::prepared(int token, const PrintPortal::Prepared &p) {
    if (token != m_job.token)
        return;
    switch (p.outcome) {
    case PrintPortal::Outcome::Cancelled:
        end(QString());
        return;
    case PrintPortal::Outcome::Failed:
        end(p.error.isEmpty() ? QStringLiteral("the print dialog failed") : p.error);
        return;
    case PrintPortal::Outcome::Ok:
        break;
    }
    m_job.pdf = pdfPath();
    if (m_job.pdf.isEmpty()) {
        end(QStringLiteral("no file for the PDF"));
        return;
    }
    const PageSetup page = pageSetupOf(p.pageSetup);
    const quint32 portalToken = p.token;
    QPointer<PrintBridge> self(this);
    m_pdf(htmlview::printDocument(m_job.fragment), m_job.prefix, page, m_job.pdf, [self, token, portalToken](bool ok) {
        if (!self || token != self->m_job.token)
            return;
        if (!ok) {
            self->end(QStringLiteral("the PDF could not be written"));
            return;
        }
        if (QFileInfo(self->m_job.pdf).size() <= 0) {
            self->end(QStringLiteral("the PDF is empty"));
            return;
        }
        const int fd = ::open(QFile::encodeName(self->m_job.pdf).constData(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            self->end(QStringLiteral("the PDF could not be read"));
            return;
        }
        QPointer<PrintBridge> again(self);
        self->m_portal->print(self->m_job.title, fd, portalToken, [again, token](const PrintPortal::Printed &printed) {
            if (!again || token != again->m_job.token)
                return;
            again->end(printed.outcome == PrintPortal::Outcome::Failed
                           ? (printed.error.isEmpty() ? QStringLiteral("printing failed") : printed.error)
                           : QString());
        });
        ::close(fd);
    });
}

void PrintBridge::end(const QString &failure) {
    if (!m_job.pdf.isEmpty())
        QFile::remove(m_job.pdf);
    const Toast toast = m_job.toast;
    m_job = Job();
    if (!failure.isEmpty()) {
        qWarning("malachi.print: %s", qPrintable(failure));
        if (toast && m_translator)
            // Omarchy catalog (omarchy/po)
            toast(m_translator->catalog().t(QStringLiteral("The document could not be printed.")));
    }
    emit finished();
}

PrintBridge::PageSetup PrintBridge::pageSetupOf(const QVariantMap &pageSetup) {
    PageSetup page;
    page.pageSizeId = QPageSize::A4;
    const double width = pageSetup.value(QStringLiteral("Width")).toDouble();
    const double height = pageSetup.value(QStringLiteral("Height")).toDouble();
    QPageSize::PageSizeId id = QPageSize::Custom;
    if (width > 0 && height > 0)
        id = QPageSize::id(QSizeF(width, height), QPageSize::Millimeter, QPageSize::FuzzyOrientationMatch);
    if (id == QPageSize::Custom) {
        static const QHash<QString, QPageSize::PageSizeId> names{
            {QStringLiteral("iso_a3"), QPageSize::A3},       {QStringLiteral("iso_a4"), QPageSize::A4},
            {QStringLiteral("iso_a5"), QPageSize::A5},       {QStringLiteral("iso_b5"), QPageSize::B5},
            {QStringLiteral("na_letter"), QPageSize::Letter}, {QStringLiteral("na_legal"), QPageSize::Legal},
            {QStringLiteral("na_executive"), QPageSize::Executive}};
        id = names.value(pageSetup.value(QStringLiteral("Name")).toString(), QPageSize::A4);
    }
    page.pageSizeId = int(id);
    const QString orientation = pageSetup.value(QStringLiteral("Orientation")).toString();
    page.landscape = orientation == QLatin1String("landscape") || orientation == QLatin1String("reverse_landscape");
    return page;
}

QString PrintBridge::partPrefixOf(const QList<MessageSummary> &messages) {
    if (messages.isEmpty())
        return QString();
    const QString account = messages.first().accountId;
    if (account.isEmpty())
        return QString();
    if (messages.size() == 1)
        return messages.first().id.isEmpty() ? QString() : account + QLatin1Char('/') + messages.first().id + QLatin1Char('/');
    for (const MessageSummary &m : messages) {
        if (m.accountId != account)
            return QString();
    }
    return account + QLatin1Char('/');
}

PrintBridge::PdfMaker PrintBridge::viewPdfMaker(std::function<QQmlEngine *()> engine) {
    return [engine](const QString &document, const QString &partPrefix, const PageSetup &page, const QString &path,
                    PdfDone done) {
        QQmlEngine *e = engine ? engine() : nullptr;
        if (!e) {
            QTimer::singleShot(0, [done] { done(false); });
            return;
        }
        auto *job = new PrintViewJob(done);
        QQmlComponent component(e, QUrl(QStringLiteral("qrc:/qml/PrintView.qml")));
        QObject *view = component.createWithInitialProperties({{QStringLiteral("job"), QVariant::fromValue<QObject *>(job)},
                                                               {QStringLiteral("pageSizeId"), page.pageSizeId},
                                                               {QStringLiteral("landscape"), page.landscape},
                                                               {QStringLiteral("path"), path},
                                                               {QStringLiteral("partPrefix"), partPrefix},
                                                               {QStringLiteral("document"), document}});
        if (!view) {
            qWarning("malachi.print: no view: %s", qPrintable(component.errorString()));
            QTimer::singleShot(0, job, [job] { job->finish(false); });
            return;
        }
        // The view goes with its job.
        QQmlEngine::setObjectOwnership(view, QQmlEngine::CppOwnership);
        view->setParent(job);
        QTimer::singleShot(PdfWaitMs, job, [job] { job->finish(false); });
    };
}

void PrintViewJob::finish(bool ok) {
    if (!m_done)
        return;
    const PrintBridge::PdfDone done = std::move(m_done);
    m_done = nullptr;
    // Not at once: the view that calls this goes with the job.
    deleteLater();
    done(ok);
}
