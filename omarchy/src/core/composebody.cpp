// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/composebody.h"

namespace malachi::composebody {

Layout Layout::make(ComposeMode mode, bool comment, const QString &bodyHtml) {
    switch (mode) {
    case ComposeMode::Reply:
    case ComposeMode::ReplyAll:
    case ComposeMode::Forward:
        if (!comment && !bodyHtml.isEmpty())
            return Layout{QString::fromLatin1(EmptyBody), bodyHtml};
        break;
    case ComposeMode::New:
    case ComposeMode::Unknown:
        break;
    }
    return Layout{bodyHtml, QString()};
}

Layout Layout::withOwn(const QString &own) const {
    Layout l = *this;
    if (!own.isEmpty())
        l.editorHtml = own;
    return l;
}

QString Layout::html(const QString &own, bool include) const {
    if (include && hasQuote())
        return own + QLatin1Char('\n') + quotedHtml;
    return own;
}

QString Layout::text(const QString &own, const QString &quote, bool include) const {
    if (include && hasQuote())
        return own + QLatin1String("\n\n") + quote;
    return own;
}

QString draftBody(const Draft &draft) {
    if (!draft.htmlBody.isEmpty())
        return draft.htmlBody;
    return escapeText(draft.textBody);
}

QString escapeText(const QString &text) {
    QString out;
    out.reserve(text.size() + text.size() / 8);
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        switch (c.unicode()) {
        case '&':
            out += QLatin1String("&amp;");
            break;
        case '<':
            out += QLatin1String("&lt;");
            break;
        case '>':
            out += QLatin1String("&gt;");
            break;
        case '"':
            out += QLatin1String("&#34;");
            break;
        case '\'':
            out += QLatin1String("&#39;");
            break;
        case '\r':
            if (i + 1 < text.size() && text.at(i + 1) == QLatin1Char('\n'))
                break; // CRLF is one line break
            out += c;
            break;
        case '\n':
            out += QLatin1String("<br>");
            break;
        default:
            out += c;
        }
    }
    return out;
}

} // namespace malachi::composebody
