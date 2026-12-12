// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/editordocument.h"

#include <QRegularExpression>

namespace malachi::editor {

const QString CSP = QStringLiteral("default-src 'none'; style-src 'unsafe-inline'; img-src cid: data:");

namespace {

// editor.documentTemplate up to the end of its sheet.
QString headStart() {
    return QStringLiteral("<!doctype html>\n"
                          "<html>\n"
                          "<head>\n"
                          "<meta charset=\"utf-8\">\n"
                          "<meta http-equiv=\"Content-Security-Policy\" content=\"") +
           CSP +
           QStringLiteral("\">\n"
                          "<style>\n"
                          " body { margin: 12px; font-family: sans-serif; font-size: 15px; line-height: 1.4; }\n"
                          " blockquote[type=cite] { margin: 0 0 0 .8ex; border-left: 2px solid #999; padding-left: 1ex; color: #555; }\n"
                          " img { max-width: 100%; }\n"
                          " a { color: #1c71d8; }\n"
                          "</style>\n");
}

const QLatin1String headEnd("</head>\n");
const QLatin1String editableBody("<body contenteditable=\"true\">");
const QLatin1String readOnlyBody("<body contenteditable=\"false\">");
const QLatin1String tail("</body>\n</html>\n");

} // namespace

const QString fillCSS =
    QStringLiteral(" html { height: 100%; }\n body { box-sizing: border-box; min-height: calc(100% - 24px); }\n");

QString document(const QString &body) {
    return headStart() + headEnd + editableBody + body + tail;
}

QString readOnlyDocument(const QString &body) {
    return headStart() + headEnd + readOnlyBody + body + tail;
}

bool isColour(const QString &colour) {
    if (colour.size() != 7 || colour.at(0) != QLatin1Char('#'))
        return false;
    for (qsizetype i = 1; i < colour.size(); ++i) {
        const char16_t c = colour.at(i).unicode();
        const bool hex = (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f') || (c >= u'A' && c <= u'F');
        if (!hex)
            return false;
    }
    return true;
}

bool Palette::isValid() const {
    return isColour(text) && isColour(background) && isColour(link) && isColour(quoteLine) && isColour(quoteText);
}

Palette whitePaper() {
    Palette paper;
    paper.text = QStringLiteral("#000000");
    paper.background = QStringLiteral("#ffffff");
    paper.link = QStringLiteral("#1c71d8");
    paper.quoteLine = QStringLiteral("#999999");
    paper.quoteText = QStringLiteral("#555555");
    paper.dark = false;
    return paper;
}

Palette paletteFor(const Palette &theme, bool readOnly, bool wholeDraft) {
    return readOnly || wholeDraft ? whitePaper() : theme;
}

QString paletteCSS(const Palette &palette) {
    if (!palette.isValid())
        return QString();
    // The colours are custom properties of the root, so that a theme that
    // changes while a message is being written is followed without a new
    // document (core/editorbridge.h paletteScript).
    return QStringLiteral(" html { color-scheme: %1; --malachi-text: %2; --malachi-background: %3; --malachi-link: %4;"
                          " --malachi-quote-line: %5; --malachi-quote-text: %6; }\n")
               .arg(palette.dark ? QStringLiteral("dark") : QStringLiteral("light"), palette.text, palette.background,
                    palette.link, palette.quoteLine, palette.quoteText) +
           QStringLiteral(" body { color: var(--malachi-text); background: var(--malachi-background);"
                          " caret-color: var(--malachi-text); }\n"
                          " a { color: var(--malachi-link); }\n"
                          " blockquote[type=cite] { border-left-color: var(--malachi-quote-line);"
                          " color: var(--malachi-quote-text); }\n");
}

bool isTextSize(int px) {
    return px >= 6 && px <= 96;
}

QString textSizeCSS(int px) {
    if (!isTextSize(px))
        return QString();
    // A custom property of the root, as the colours are: a text size that
    // changes while a message is being written is followed without a new
    // document (core/editorbridge.h textSizeScript). 15px is the
    // template's own.
    return QStringLiteral(" html { --malachi-text-size: %1px; }\n body { font-size: var(--malachi-text-size, 15px); }\n").arg(px);
}

bool isFontFamily(const QString &family) {
    static const QRegularExpression name(QStringLiteral("^[\\w .-]{1,128}$"),
                                         QRegularExpression::UseUnicodePropertiesOption);
    return !family.trimmed().isEmpty() && name.match(family).hasMatch();
}

QString fontFamilyCSS(const QString &family) {
    if (!isFontFamily(family))
        return QString();
    // The same rule editorshim.js setFontFamily writes; the face is quoted,
    // and isFontFamily lets nothing through that could end the string.
    return QStringLiteral(" body { font-family: \"%1\", monospace; }\n").arg(family);
}

QString document(const QString &body, const Options &options) {
    QString sheet = paletteCSS(options.palette);
    if (!options.readOnly)
        sheet += textSizeCSS(options.textPx) + fontFamilyCSS(options.fontFamily);
    if (options.fill && !options.readOnly)
        sheet += fillCSS;
    QString page = headStart();
    if (!sheet.isEmpty())
        page += QStringLiteral("<style>\n") + sheet + QStringLiteral("</style>\n");
    return page + headEnd + (options.readOnly ? readOnlyBody : editableBody) + body + tail;
}

} // namespace malachi::editor
