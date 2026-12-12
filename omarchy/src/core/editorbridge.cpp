// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/editorbridge.h"

#include "core/htmldocument.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRandomGenerator>
#include <QStringList>

#include <cmath>
#include <limits>

namespace malachi::editor {

bool State::operator==(const State &other) const {
    return bold == other.bold && italic == other.italic && underline == other.underline && strike == other.strike &&
           ul == other.ul && ol == other.ol && link == other.link && block == other.block && align == other.align;
}

namespace {

// A member of object into *out; false when it is there and of another type.
bool takeString(const QJsonObject &object, QLatin1String name, QString *out) {
    const QJsonValue value = object.value(name);
    if (value.isUndefined() || value.isNull())
        return true;
    if (!value.isString())
        return false;
    *out = value.toString();
    return true;
}

bool takeBool(const QJsonObject &object, QLatin1String name, bool *out) {
    const QJsonValue value = object.value(name);
    if (value.isUndefined() || value.isNull())
        return true;
    if (!value.isBool())
        return false;
    *out = value.toBool();
    return true;
}

bool takeNumber(const QJsonObject &object, QLatin1String name, double *out) {
    const QJsonValue value = object.value(name);
    if (value.isUndefined() || value.isNull())
        return true;
    if (!value.isDouble())
        return false;
    *out = value.toDouble();
    return true;
}

bool takeInt(const QJsonObject &object, QLatin1String name, int *out) {
    double number = *out;
    if (!takeNumber(object, name, &number))
        return false;
    if (!std::isfinite(number) || number != std::floor(number) || number < std::numeric_limits<int>::min() ||
        number > std::numeric_limits<int>::max())
        return false;
    *out = int(number);
    return true;
}

} // namespace

std::optional<BridgeMessage> decodeMessage(const QString &raw) {
    BridgeMessage m;
    if (raw.trimmed() == QLatin1String("null"))
        return m;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(raw.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return std::nullopt;
    const QJsonObject o = document.object();
    const bool ok = takeString(o, QLatin1String("type"), &m.type) && takeInt(o, QLatin1String("seq"), &m.seq) &&
                    takeInt(o, QLatin1String("id"), &m.id) && takeString(o, QLatin1String("html"), &m.html) &&
                    takeString(o, QLatin1String("text"), &m.text) && takeBool(o, QLatin1String("selected"), &m.selected) &&
                    takeNumber(o, QLatin1String("h"), &m.h) && takeNumber(o, QLatin1String("ms"), &m.ms) &&
                    takeBool(o, QLatin1String("bold"), &m.state.bold) && takeBool(o, QLatin1String("italic"), &m.state.italic) &&
                    takeBool(o, QLatin1String("underline"), &m.state.underline) &&
                    takeBool(o, QLatin1String("strike"), &m.state.strike) && takeBool(o, QLatin1String("ul"), &m.state.ul) &&
                    takeBool(o, QLatin1String("ol"), &m.state.ol) && takeBool(o, QLatin1String("link"), &m.state.link) &&
                    takeString(o, QLatin1String("block"), &m.state.block) && takeString(o, QLatin1String("align"), &m.state.align);
    if (!ok)
        return std::nullopt;
    return m;
}

std::optional<double> validHeight(double h) {
    if (std::isnan(h) || std::isinf(h) || h < 0)
        return std::nullopt;
    return std::min(h, MaxReportedHeight);
}

std::pair<QString, QString> rewriteInsertion(const QString &text, bool below) {
    QString lines = text;
    lines.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    QString escaped = htmlview::escapeHtml(lines);
    escaped.replace(QLatin1Char('\n'), QLatin1String("<br>"));
    if (below)
        return {QStringLiteral("insertHTML"), QStringLiteral("<br>") + escaped + QStringLiteral("<br>")};
    if (!lines.contains(QLatin1Char('\n')))
        return {QStringLiteral("insertText"), lines};
    return {QStringLiteral("insertHTML"), escaped};
}

QString jsString(const QString &s) {
    QString out;
    out.reserve(s.size() + 2);
    out += QLatin1Char('"');
    for (qsizetype i = 0; i < s.size(); ++i) {
        const QChar ch = s.at(i);
        const char16_t c = ch.unicode();
        switch (c) {
        case u'"':
            out += QLatin1String("\\\"");
            break;
        case u'\\':
            out += QLatin1String("\\\\");
            break;
        case u'\b':
            out += QLatin1String("\\b");
            break;
        case u'\f':
            out += QLatin1String("\\f");
            break;
        case u'\n':
            out += QLatin1String("\\n");
            break;
        case u'\r':
            out += QLatin1String("\\r");
            break;
        case u'\t':
            out += QLatin1String("\\t");
            break;
        case u'<':
            out += QLatin1String("\\u003c");
            break;
        case u'>':
            out += QLatin1String("\\u003e");
            break;
        case u'&':
            out += QLatin1String("\\u0026");
            break;
        case 0x2028:
            out += QLatin1String("\\u2028");
            break;
        case 0x2029:
            out += QLatin1String("\\u2029");
            break;
        default:
            if (c < 0x20) {
                out += QStringLiteral("\\u00%1").arg(int(c), 2, 16, QLatin1Char('0'));
            } else if (ch.isHighSurrogate() && i + 1 < s.size() && s.at(i + 1).isLowSurrogate()) {
                out += ch;
                out += s.at(++i);
            } else if (ch.isSurrogate()) {
                out += QLatin1String("\\ufffd");
            } else {
                out += ch;
            }
        }
    }
    out += QLatin1Char('"');
    return out;
}

const QString flushScript = QStringLiteral("window.malachi.flush()");
const QString focusStartScript = QStringLiteral("window.malachi.focusStart()");

bool isEditingCommand(const QString &command) {
    static const QStringList known = {
        QStringLiteral("bold"),          QStringLiteral("italic"),
        QStringLiteral("underline"),     QStringLiteral("strikethrough"),
        QStringLiteral("insertunorderedlist"), QStringLiteral("insertorderedlist"),
        QStringLiteral("indent"),        QStringLiteral("outdent"),
        QStringLiteral("formatblock"),   QStringLiteral("createlink"),
        QStringLiteral("unlink"),        QStringLiteral("removeformat"),
        QStringLiteral("justifyleft"),   QStringLiteral("justifycenter"),
        QStringLiteral("justifyright"),  QStringLiteral("forecolor"),
        QStringLiteral("insertimage"),   QStringLiteral("inserthtml"),
        QStringLiteral("inserttext"),    QStringLiteral("undo"),
        QStringLiteral("redo"),          QStringLiteral("selectall"),
    };
    return known.contains(command.toLower());
}

QString execScript(const QString &command, const QString &argument) {
    if (!isEditingCommand(command))
        return QString();
    return QStringLiteral("window.malachi.exec(") + jsString(command) + QStringLiteral(", ") +
           (argument.isEmpty() ? QStringLiteral("null") : jsString(argument)) + QLatin1Char(')');
}

QString bottomPaddingScript(double pixels) {
    const qlonglong whole = std::isfinite(pixels) && pixels > 0 ? qlonglong(std::min(std::round(pixels), 4096.0)) : 0;
    return QStringLiteral("window.malachi.padBottom(%1)").arg(whole);
}

QString trimQuoteScript(const QString &attribution) {
    return QStringLiteral("window.malachi.trimQuote(") + jsString(attribution.trimmed()) + QLatin1Char(')');
}

QString rewriteTargetScript(const QString &attribution) {
    return QStringLiteral("window.malachi.rewriteTarget(") + jsString(attribution) + QLatin1Char(')');
}

QString rewriteApplyScript(const QString &text, bool below) {
    const auto [command, argument] = rewriteInsertion(text, below);
    return QStringLiteral("window.malachi.rewriteApply(") + (below ? QStringLiteral("true") : QStringLiteral("false")) +
           QStringLiteral(", ") + jsString(command) + QStringLiteral(", ") + jsString(argument) + QLatin1Char(')');
}

QString pastedScript(int id, const QString &html) {
    return QStringLiteral("window.malachi.pasted(%1, ").arg(id) + (html.isEmpty() ? QStringLiteral("null") : jsString(html)) +
           QLatin1Char(')');
}

QString paletteScript(const Palette &palette) {
    if (!palette.isValid())
        return QString();
    return QStringLiteral("window.malachi.setPalette(%1, %2, %3, %4, %5, %6)")
        .arg(palette.dark ? QStringLiteral("true") : QStringLiteral("false"), jsString(palette.text),
             jsString(palette.background), jsString(palette.link), jsString(palette.quoteLine), jsString(palette.quoteText));
}

QString textSizeScript(int px) {
    return QStringLiteral("window.malachi.setTextSize(%1)").arg(isTextSize(px) ? px : 0);
}

QString fontFamilyScript(const QString &family) {
    return QStringLiteral("window.malachi.setFontFamily(%1)").arg(jsString(isFontFamily(family) ? family : QString()));
}

QString fireScript(int id) {
    return QStringLiteral("window.malachi.fire(%1)").arg(id);
}

const QString bridgeScriptName = QStringLiteral("malachi-editor");

QString bridgeSource() {
    return QStringLiteral("userscript:") + bridgeScriptName;
}

QString newToken() {
    quint32 words[4];
    QRandomGenerator::system()->fillRange(words);
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(words), sizeof words).toHex());
}

bool isToken(const QString &token) {
    if (token.size() != 32)
        return false;
    for (const QChar c : token) {
        const bool hex = (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f'));
        if (!hex)
            return false;
    }
    return true;
}

std::optional<QString> transportPayload(const QString &token, const QString &sourceId, const QString &message) {
    if (!isToken(token) || sourceId != bridgeSource())
        return std::nullopt;
    if (message.size() > MaxTransportChars || !message.startsWith(token))
        return std::nullopt;
    return message.mid(token.size());
}

QString withoutHeader(const QString &source) {
    qsizetype at = 0;
    while (at < source.size() && source.mid(at, 2) == QLatin1String("//")) {
        const qsizetype end = source.indexOf(QLatin1Char('\n'), at);
        if (end < 0)
            return QString();
        at = end + 1;
    }
    return source.mid(at);
}

QString bridgeScript(const QString &shim, const QString &bridge, const QString &token, bool sized) {
    static const QLatin1String tokenMark("@TOKEN@"), sizedMark("@SIZED@"), bridgeMark("@BRIDGE@");
    QString script = withoutHeader(shim);
    const QString body = withoutHeader(bridge);
    if (!isToken(token) || body.trimmed().isEmpty() || script.count(tokenMark) != 1 || script.count(sizedMark) != 1 ||
        script.count(bridgeMark) != 1)
        return QString();
    // The bridge last: nothing of it is a mark to the two before it.
    script.replace(tokenMark, token);
    script.replace(sizedMark, sized ? QLatin1String("true") : QLatin1String("false"));
    script.replace(bridgeMark, body);
    return script;
}

QString quotedScript(const QString &quoted, const QString &token, bool sized) {
    static const QLatin1String tokenMark("@TOKEN@"), sizedMark("@SIZED@");
    QString script = withoutHeader(quoted);
    if (!isToken(token) || script.count(tokenMark) != 1 || script.count(sizedMark) != 1)
        return QString();
    script.replace(tokenMark, token);
    script.replace(sizedMark, sized ? QLatin1String("true") : QLatin1String("false"));
    return script;
}

} // namespace malachi::editor
