// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/readerformat.h"

#include "core/endpointerror.h"
#include "core/gettextformat.h"

#include <QLocale>

namespace malachi::reading {

QString displayName(const Address &address) {
    const QString name = address.name.trimmed();
    if (!name.isEmpty())
        return name;
    return address.address.trimmed();
}

QString formatAddress(const Address &address) {
    const QString name = address.name.trimmed();
    const QString addr = address.address.trimmed();
    if (name.isEmpty())
        return addr;
    if (addr.isEmpty())
        return name;
    return name + QStringLiteral(" <") + addr + QLatin1Char('>');
}

namespace {

// v with one decimal below 100 and none from there, with the translated
// decimal separator.
QString sizeNumber(double v, const Catalog &catalog) {
    const int precision = v >= 99.95 ? 0 : 1;
    QString s = QString::number(v, 'f', precision);
    const qsizetype dot = s.indexOf(QLatin1Char('.'));
    if (dot >= 0)
        s.replace(dot, 1, catalog.c(QStringLiteral("decimal separator"), QStringLiteral(".")));
    return s;
}

} // namespace

QString formatSize(qint64 n, const Catalog &catalog) {
    if (n < 1000)
        return catalog.t(QStringLiteral("%d B"), {n});
    const double v = double(n);
    if (n >= 999500000)
        return catalog.t(QStringLiteral("%s GB"), {sizeNumber(v / 1e9, catalog)});
    if (n >= 999500)
        return catalog.t(QStringLiteral("%s MB"), {sizeNumber(v / 1e6, catalog)});
    return catalog.t(QStringLiteral("%s kB"), {sizeNumber(v / 1e3, catalog)});
}

QString attachmentSummary(int count, qint64 total, const Catalog &catalog) {
    const QString files = catalog.n(QStringLiteral("%d attachment"), QStringLiteral("%d attachments"), count);
    return GettextFormat::format(catalog.c(QStringLiteral("attachment summary"), QStringLiteral("%s · %s")),
                                 {files, formatSize(total, catalog)});
}

QString strftime(const QDateTime &t, const QString &format, const Catalog &catalog) {
    const QLocale locale(catalog.language());
    const QDate d = t.date();
    const QTime c = t.time();
    QString out;
    for (qsizetype i = 0; i < format.size(); ++i) {
        const QChar ch = format.at(i);
        if (ch != QLatin1Char('%') || i + 1 >= format.size()) {
            out += ch;
            continue;
        }
        qsizetype j = i + 1;
        bool noPad = false;
        if (format.at(j) == QLatin1Char('-') && j + 1 < format.size()) {
            noPad = true;
            ++j;
        }
        // %OB, %Ey: the alternative forms of glibc; O with a month is its
        // stand-alone name.
        bool alternative = false;
        if ((format.at(j) == QLatin1Char('O') || format.at(j) == QLatin1Char('E')) && j + 1 < format.size()) {
            alternative = format.at(j) == QLatin1Char('O');
            ++j;
        }
        const auto number = [&](int value, int width, QChar pad = QLatin1Char('0')) {
            return noPad ? QString::number(value) : QStringLiteral("%1").arg(value, width, 10, pad);
        };
        bool known = true;
        switch (format.at(j).unicode()) {
        case 'a':
            out += locale.dayName(d.dayOfWeek(), QLocale::ShortFormat);
            break;
        case 'A':
            out += locale.dayName(d.dayOfWeek(), QLocale::LongFormat);
            break;
        case 'b':
        case 'h':
            out += locale.monthName(d.month(), QLocale::ShortFormat);
            break;
        case 'B':
            out += alternative ? locale.standaloneMonthName(d.month(), QLocale::LongFormat)
                               : locale.monthName(d.month(), QLocale::LongFormat);
            break;
        case 'd':
            out += number(d.day(), 2);
            break;
        case 'e':
            out += number(d.day(), 2, QLatin1Char(' '));
            break;
        case 'H':
            out += number(c.hour(), 2);
            break;
        case 'I':
            out += number(c.hour() % 12 == 0 ? 12 : c.hour() % 12, 2);
            break;
        case 'M':
            out += number(c.minute(), 2);
            break;
        case 'S':
            out += number(c.second(), 2);
            break;
        case 'p':
            out += c.hour() < 12 ? locale.amText() : locale.pmText();
            break;
        case 'Y':
            out += QString::number(d.year());
            break;
        case 'y':
            out += number(d.year() % 100, 2);
            break;
        case 'm':
            out += number(d.month(), 2);
            break;
        case 'j':
            out += number(d.dayOfYear(), 3);
            break;
        case '%':
            out += QLatin1Char('%');
            break;
        default:
            known = false;
        }
        if (known)
            i = j;
        else
            out += ch;
    }
    return out;
}

QString formatDateTime(const QDateTime &time, const Catalog &catalog) {
    if (!time.isValid())
        return QString();
    return strftime(time.toLocalTime(), catalog.t(QStringLiteral("%a, %-d %b %Y at %H:%M")), catalog);
}

bool isCode(const CallError &error, ErrorCode code) {
    return error.kind == CallError::Kind::Daemon && error.error.code == code;
}

QString rpcErrorText(const QString &what, const CallError &error, const Catalog &catalog) {
    const auto with = [&](const char *msgid) { return catalog.t(QString::fromUtf8(msgid), {what}); };
    switch (error.kind) {
    case CallError::Kind::NotConnected:
    case CallError::Kind::Disconnected:
        return with("%s needs a running mail backend");
    case CallError::Kind::Timeout:
        return with("%s timed out");
    case CallError::Kind::Daemon:
        switch (error.error.code) {
        case ErrorCode::NotImplemented:
        case ErrorCode::MethodNotFound: // an older daemon lacks the method
            return with("%s is not available yet");
        case ErrorCode::Conflict:
            return with("%s conflicted with another change");
        case ErrorCode::InvalidArgument:
            return catalog.t(QStringLiteral("%s was rejected: %s"), {what, error.error.message});
        case ErrorCode::DraftNotFound:
            return catalog.t(QStringLiteral("The draft no longer exists"));
        case ErrorCode::AttachmentNotFound:
        case ErrorCode::PartNotFound: // of a draft, or of a message
            return catalog.t(QStringLiteral("The attachment no longer exists"));
        case ErrorCode::AttachmentTooBig:
            return catalog.t(QStringLiteral("The attachment is too big"));
        case ErrorCode::SanitizeFailed:
            return with("%s failed: formatted text cannot be saved yet");
        case ErrorCode::AccountNotFound:
            return with("%s failed: unknown account");
        case ErrorCode::KeyringError:
            return with("%s failed: the system keyring is unavailable");
        case ErrorCode::AuthFailed:
            return with("%s failed: the server rejected the user name or password");
        case ErrorCode::AuthRequired:
            return with("%s failed: sign-in required");
        case ErrorCode::NetworkError:
            return with("%s failed: the server could not be reached");
        case ErrorCode::ServerError:
            return with("%s failed: the server returned an error");
        case ErrorCode::TLSError: {
            // A refused certificate says why on its own.
            const QString reason = tlsReasonText(error.error, catalog);
            if (!reason.isEmpty())
                return reason;
            return with("%s failed: the secure connection could not be established");
        }
        case ErrorCode::ServerTimeout:
            return with("%s failed: the server did not respond in time");
        case ErrorCode::Offline:
            return with("%s failed: no network connection");
        case ErrorCode::Unavailable:
            return with("%s failed: try again in a moment");
        case ErrorCode::PartNotDownloaded:
            return with("%s failed: the attachment is not on this computer");
        case ErrorCode::UnsubscribeFailed:
            return catalog.t(QStringLiteral("The sender's server refused the request."));
        case ErrorCode::MessageGone:
            return with("%s failed: the message is no longer on the server");
        default:
            break;
        }
        break;
    default:
        break;
    }
    return with("%s failed");
}

} // namespace malachi::reading
