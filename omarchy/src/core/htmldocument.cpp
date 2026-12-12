// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/htmldocument.h"

#include <QJsonObject>

#include <cmath>

namespace malachi::htmlview {

const QString CSP = QStringLiteral("default-src 'none'; img-src malachi-cid: data:; style-src 'unsafe-inline'");

// !important, because the mail's own <style> comes later.
const QString foldCSS = QStringLiteral(
    "html:has(details.malachi-quoted:not([open])) .malachi-quoted-more { display: none !important; }\n"
    "details.malachi-quoted { display: block !important; margin: 10px 0 !important; padding: 0 !important; border: 0 !important; }\n"
    "details.malachi-quoted > summary { display: inline-block !important; list-style: none !important; margin: 0 !important; padding: 2px 9px 4px !important; border: 0 !important; border-radius: 6px !important; background: #e9e9ee !important; color: #5c5c66 !important; font: 700 12px/1 sans-serif !important; letter-spacing: 1px !important; cursor: default !important; -webkit-user-select: none !important; user-select: none !important; }\n"
    "details.malachi-quoted > summary::-webkit-details-marker { display: none !important; }\n"
    "details.malachi-quoted > summary:hover { background: #dedee5 !important; }\n"
    "details.malachi-quoted[open] > summary { background: #d4d4dc !important; }\n"
    "details.malachi-quoted > summary:focus { outline: none !important; }\n"
    "details.malachi-quoted > summary:focus-visible { outline: 2px solid Highlight !important; outline-offset: 1px !important; }\n"
    "details.malachi-quoted > summary > a { color: inherit !important; text-decoration: none !important; cursor: default !important; outline: none !important; }\n"
    "details.malachi-quoted > summary > a:focus-visible { outline: 2px solid Highlight !important; outline-offset: 3px !important; }");

QString columnCSS(const QString &padding) {
    return QStringLiteral(
               "html, body { margin: 0; padding: 0; background: #ffffff; color: #000000; }\n"
               "body { font-family: sans-serif; line-height: 1.35; overflow-wrap: anywhere; }\n"
               "#malachi-column { display: block !important; box-sizing: border-box !important; width: min(100%, 900px) !important; margin: 0 auto !important; padding: ") +
           padding +
           QStringLiteral(
               " !important; position: relative !important; left: min(calc((100vw - 100%) / 2), max(0px, calc((100% - 900px) / 2))) !important; }\n"
               "#malachi-column > :first-child { margin-top: 0 !important; }\n"
               "img { max-width: 100%; }\n"
               "pre { white-space: pre-wrap; }\n"
               "table { max-width: 100%; }\n"
               "blockquote { margin: 0.5em 0 0.5em 1em; padding-left: 0.75em; border-left: 2px solid #c0c0c0; }\n") +
           foldCSS;
}

QString baseCSS() {
    return columnCSS(QStringLiteral("12px 24px 24px"));
}

QString compactCSS() {
    return columnCSS(QStringLiteral("4px 14px"));
}

QString printCSS() {
    return columnCSS(QStringLiteral("0")) +
           QStringLiteral("\n#malachi-column { width: auto !important; left: 0 !important; margin: 0 !important; }");
}

namespace {

QString page(const QString &body, const QString &css) {
    return QStringLiteral(
               "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta http-equiv=\"Content-Security-Policy\" content=\"") +
           CSP + QStringLiteral("\"><style>") + css +
           QStringLiteral("</style></head><body><div id=\"malachi-column\">") + body +
           QStringLiteral("</div></body></html>");
}

} // namespace

QString pageDarkCSS(const PageStyle &style) {
    if (!style.dark) {
        // A light theme: the page takes the theme's paper (a theme's light
        // is rarely pure white, and a white page stood out of it) and its
        // ink where the message sets none; what the message colours itself
        // stays as it wrote it. No colours given (black paper): white.
        if (style.back.r == 0 && style.back.g == 0 && style.back.b == 0)
            return QString();
        return QStringLiteral("\nhtml, body { background-color: ") + style.back.css() +
               QStringLiteral(" !important; }\nbody { color: ") + style.text.css() + QStringLiteral("; }");
    }
    const QString back = style.back.css(), text = style.text.css(), link = style.link.css();
    return QStringLiteral("\nhtml, body, *, *::before, *::after { background-color: transparent !important; background-image: none !important; }\n"
                          "html, body { background-color: ") + back + QStringLiteral(" !important; }\n"
                          "* { color: ") + text + QStringLiteral(" !important; border-color: rgba(127, 127, 127, 0.35) !important; }\n"
                          "a, a * { color: ") + link + QStringLiteral(" !important; }\n"
                          "details.malachi-quoted > summary { background: rgba(127, 127, 127, 0.22) !important; color: ") + text +
           QStringLiteral(" !important; }\n"
                          "details.malachi-quoted > summary:hover, details.malachi-quoted[open] > summary { background: rgba(127, 127, 127, 0.32) !important; }");
}

QString pageFontCSS(const PageStyle &style) {
    // Only what a family name may hold: no quote or brace leaves the string.
    QString family;
    for (const QChar ch : style.font)
        if (ch.isLetterOrNumber() || ch == QLatin1Char(' ') || ch == QLatin1Char('-') || ch == QLatin1Char('_'))
            family += ch;
    family = family.trimmed();
    if (family.isEmpty())
        return QString();
    QString css = QStringLiteral("\n*, *::before, *::after { font-family: \"") + family +
                  QStringLiteral("\", monospace !important;");
    if (style.fontPx >= 6 && style.fontPx <= 96)
        css += QStringLiteral(" font-size: ") + QString::number(style.fontPx, 'f', 2) +
               QStringLiteral("px !important; line-height: 1.35 !important;");
    return css + QStringLiteral(" }");
}

QString document(const QString &body, const PageStyle &style) {
    return page(body, baseCSS() + pageDarkCSS(style) + pageFontCSS(style));
}

QString compactDocument(const QString &body, const PageStyle &style) {
    return page(body, compactCSS() + pageDarkCSS(style) + pageFontCSS(style));
}

QString printDocument(const QString &body) {
    return page(body, printCSS());
}

QString Colour::css() const {
    return QStringLiteral("#%1%2%3")
        .arg(r, 2, 16, QLatin1Char('0'))
        .arg(g, 2, 16, QLatin1Char('0'))
        .arg(b, 2, 16, QLatin1Char('0'));
}

const QString chatSystemFonts =
    QStringLiteral("system-ui, -apple-system, \"Segoe UI\", Cantarell, \"Noto Sans\", sans-serif");

const QString chatNeutralCSS = QStringLiteral(
    "html, body, *, *::before, *::after { background-color: transparent !important; background-image: none !important; }");

const QString chatFitCSS = QStringLiteral("details.malachi-quoted { display: none !important; }\n"
                                          "html, body { overflow: hidden !important; margin: 0 !important; }\n"
                                          "#malachi-column { display: flow-root !important; }");

QString chatFontFamily(const QString &name) {
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty() || trimmed.toUtf8().size() > 100)
        return QString();
    for (const QChar ch : trimmed) {
        const ushort c = ch.unicode();
        const bool ok = c == ' ' || c == '-' || c == '_' || c == '.' || (c >= '0' && c <= '9') ||
                        (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        if (!ok)
            return QString();
    }
    return QLatin1Char('"') + trimmed + QLatin1Char('"');
}

QString chatFontCSS(const ChatStyle &style) {
    QString family = chatSystemFonts;
    const QString own = chatFontFamily(style.font);
    if (!own.isEmpty())
        family = own + QStringLiteral(", ") + family;
    QString css = QStringLiteral("* { font-family: ") + family +
                  QStringLiteral(" !important; line-height: normal !important;");
    if (style.fontPx >= 6 && style.fontPx <= 96)
        css += QStringLiteral(" font-size: ") + QString::number(style.fontPx, 'f', 2) +
               QStringLiteral("px !important;");
    return css + QStringLiteral(" }");
}

QString chatCSS(const ChatStyle &style) {
    QString css = columnCSS(QStringLiteral("0")) + QLatin1Char('\n') + chatNeutralCSS + QLatin1Char('\n') +
                  chatFitCSS + QLatin1Char('\n') + chatFontCSS(style);
    if (style.dark)
        css += QStringLiteral("\n* { color: ") + style.text.css() + QStringLiteral(" !important; }\na, a * { color: ") +
               style.link.css() + QStringLiteral(" !important; }");
    return css;
}

QString chatDocument(const QString &body, const ChatStyle &style) {
    return page(body, chatCSS(style));
}

// --- fold ----------------------------------------------------------------------

const QString foldToggle = QStringLiteral("<details class=\"malachi-quoted\"><summary>•••</summary>");

QString escapeHtml(const QString &text) {
    QString out;
    out.reserve(text.size());
    for (const QChar ch : text) {
        switch (ch.unicode()) {
        case '&':
            out += QStringLiteral("&amp;");
            break;
        case '<':
            out += QStringLiteral("&lt;");
            break;
        case '>':
            out += QStringLiteral("&gt;");
            break;
        case '"':
            out += QStringLiteral("&#34;");
            break;
        case '\'':
            out += QStringLiteral("&#39;");
            break;
        default:
            out += ch;
        }
    }
    return out;
}

QString folded(const QString &body, bool open, const FoldLabels &labels) {
    const qsizetype i = body.indexOf(foldToggle);
    if (i < 0)
        return body;
    const QString label = open ? labels.hide : labels.show;
    const QString attr = open ? QStringLiteral(" open=\"\"") : QString();
    const QString toggle = QStringLiteral("<details class=\"malachi-quoted\"") + attr +
                           QStringLiteral("><summary title=\"") + escapeHtml(label) +
                           QStringLiteral("\" aria-label=\"") + escapeHtml(label) +
                           QStringLiteral("\" data-malachi-show=\"") + escapeHtml(labels.show) +
                           QStringLiteral("\" data-malachi-hide=\"") + escapeHtml(labels.hide) +
                           QStringLiteral("\">•••</summary>");
    return body.left(i) + toggle + body.mid(i + foldToggle.size());
}

// --- scripts ---------------------------------------------------------------------

const QString sizeWorld = QStringLiteral("malachi-size");
const QString sizeHandler = QStringLiteral("size");
const QString foldHandler = QStringLiteral("fold");

QString webkitPost(const QString &handler) {
    return QStringLiteral("window.webkit.messageHandlers.") + handler + QStringLiteral(".postMessage");
}

QString sizeScript(const QString &post) {
    const QString fn = post.isEmpty() ? webkitPost(sizeHandler) : post;
    return QStringLiteral(
               "(function () {\n"
               "  var last = -1, vw = window.innerWidth, vh = window.innerHeight, viewport = false, timer = null;\n"
               "  function post(h) {\n"
               "    try { ") +
           fn +
           QStringLiteral(
               "({h: h, v: viewport}); } catch (e) {}\n"
               "  }\n"
               "  function measure() {\n"
               "    var col = document.getElementById('malachi-column');\n"
               "    var h = 0;\n"
               "    if (col) {\n"
               "      var r = col.getBoundingClientRect();\n"
               "      h = r.top + window.scrollY + Math.max(r.height, col.scrollHeight);\n"
               "    } else if (document.body) {\n"
               "      h = document.body.scrollHeight;\n"
               "    }\n"
               "    h = Math.ceil(h);\n"
               "    if (h !== last) { last = h; post(h); }\n"
               "  }\n"
               "  window.addEventListener('resize', function () {\n"
               "    var w = window.innerWidth, hh = window.innerHeight;\n"
               "    if (w === vw && hh !== vh) {\n"
               "      viewport = true;\n"
               "      if (timer !== null) { clearTimeout(timer); }\n"
               "      timer = setTimeout(function () { viewport = false; timer = null; }, 100);\n"
               "    } else {\n"
               "      viewport = false;\n"
               "    }\n"
               "    vw = w; vh = hh;\n"
               "  });\n"
               "  try {\n"
               "    var ro = new ResizeObserver(function () { measure(); });\n"
               "    ro.observe(document.documentElement);\n"
               "    var col = document.getElementById('malachi-column');\n"
               "    if (col) { ro.observe(col); }\n"
               "  } catch (e) {}\n"
               "  document.addEventListener('load', function () { measure(); }, true);\n"
               "  window.addEventListener('load', function () { measure(); });\n"
               "  measure();\n"
               "})();");
}

QString foldScript(const QString &post) {
    const QString fn = post.isEmpty() ? webkitPost(foldHandler) : post;
    return QStringLiteral(
               "(function () {\n"
               "  document.addEventListener('toggle', function (e) {\n"
               "    var d = e.target;\n"
               "    if (!d || !d.matches || !d.matches('details.malachi-quoted')) { return; }\n"
               "    var s = d.querySelector('summary');\n"
               "    if (s) {\n"
               "      var l = s.getAttribute(d.open ? 'data-malachi-hide' : 'data-malachi-show');\n"
               "      if (l) { s.setAttribute('title', l); s.setAttribute('aria-label', l); }\n"
               "    }\n"
               "    try { ") +
           fn +
           QStringLiteral("(!!d.open); } catch (e) {}\n"
                          "  }, true);\n"
                          "})();");
}

bool validHeight(double h, double *out) {
    if (std::isnan(h) || std::isinf(h) || h < 0)
        return false;
    if (out)
        *out = std::fmin(h, MaxReportedCSS);
    return true;
}

bool readSize(const QJsonValue &message, double *css, bool *viewport) {
    if (!message.isObject())
        return false;
    const QJsonObject o = message.toObject();
    const QJsonValue h = o.value(QLatin1String("h"));
    if (!h.isDouble())
        return false;
    double value = 0;
    if (!validHeight(h.toDouble(), &value))
        return false;
    if (css)
        *css = value;
    if (viewport) {
        const QJsonValue v = o.value(QLatin1String("v"));
        *viewport = v.isBool() && v.toBool();
    }
    return true;
}

bool readFold(const QJsonValue &message, bool *open) {
    if (!message.isBool())
        return false;
    if (open)
        *open = message.toBool();
    return true;
}

int sizePixels(double css, double zoom) {
    return int(std::ceil(css * zoom));
}

} // namespace malachi::htmlview
