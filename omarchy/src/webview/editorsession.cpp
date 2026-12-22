// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "webview/editorsession.h"

#include "webview/documentstore.h"
#include "webview/editorweb.h"

#include <QMetaMethod>
#include <QTimer>

#include <cmath>

namespace malachi::webview {

namespace {
// How long a loaded document's bridge has to report, and how often the
// document is loaded again when it does not.
constexpr int bridgeWaitMs = 1500;
constexpr int maxReloads = 2;
} // namespace

namespace {

QString hex(const QColor &color) {
    return color.isValid() ? color.name(QColor::HexRgb) : QString();
}

} // namespace

EditorSession::EditorSession(QObject *parent) : ComposeEditor(parent) {
    using editor::EditorChannel;
    connect(&m_channel, &EditorChannel::evaluate, this, &EditorSession::evaluate);
    connect(&m_channel, &EditorChannel::ready, this, [this] {
        // A size that changed while the document was loading.
        if (m_textSize != m_loadedTextSize && !m_channel.isReadOnly())
            emit evaluate(editor::textSizeScript(m_textSize));
        // A face that changed while the document was loading.
        if (m_fontFamily != m_loadedFontFamily && !m_channel.isReadOnly())
            emit evaluate(editor::fontFamilyScript(m_fontFamily));
        emit readyChanged();
        emit ready();
    });
    connect(&m_channel, &EditorChannel::changed, this, &ComposeEditor::changed);
    connect(&m_channel, &EditorChannel::stateChanged, this, &EditorSession::stateChanged);
    connect(&m_channel, &EditorChannel::pasteImageRequested, this, &EditorSession::pasteImageRequested);
    connect(&m_channel, &EditorChannel::heightReported, this, [this](double css) {
        if (!m_sized)
            return;
        const int height = int(std::ceil(css));
        if (height != m_documentHeight) {
            m_documentHeight = height;
            emit documentHeightChanged();
        }
    });
    connect(this, &EditorSession::paletteChanged, this, [this] {
        const QString script = editor::paletteScript(palette());
        if (m_channel.isReady() && !script.isEmpty())
            emit evaluate(script);
    });
}

EditorSession::~EditorSession() {
    m_channel.close();
    if (EditorWeb *web = EditorWeb::existing(); web && !m_address.isEmpty()) {
        if (EditorRealm *realm = web->existingRealm(m_realm))
            realm->documents()->retire(m_address);
    }
}

EditorRealm *EditorSession::realmObject() const {
    return EditorWeb::instance()->realm(m_realm);
}

void EditorSession::setRealm(const QString &realm) {
    // Before the first document only: a view never changes its profile.
    if (realm == m_realm || m_loaded)
        return;
    m_realm = realm;
    emit realmChanged();
}

QQuickWebEngineProfile *EditorSession::profile() const {
    return realmObject()->profile();
}

void EditorSession::setTextSize(int px) {
    if (px == m_textSize)
        return;
    m_textSize = px;
    emit textSizeChanged();
    if (m_channel.isReady() && !m_channel.isReadOnly())
        emit evaluate(editor::textSizeScript(m_textSize));
}

void EditorSession::setFontFamily(const QString &family) {
    if (family == m_fontFamily)
        return;
    m_fontFamily = family;
    emit fontFamilyChanged();
    if (m_channel.isReady() && !m_channel.isReadOnly())
        emit evaluate(editor::fontFamilyScript(m_fontFamily));
}

// The channel tells a receiver of pasteRequested from none; so must this
// object, which stands between the two.
void EditorSession::connectNotify(const QMetaMethod &signal) {
    if (signal == QMetaMethod::fromSignal(&EditorSession::pasteRequested) && !m_pasteRelayed) {
        m_pasteRelayed = true;
        connect(&m_channel, &editor::EditorChannel::pasteRequested, this, &EditorSession::pasteRequested);
    }
}

bool EditorSession::isAvailable() const {
    return realmObject()->profile() != nullptr;
}

void EditorSession::setReadOnly(bool readOnly) {
    if (readOnly == m_channel.isReadOnly())
        return;
    m_channel.setReadOnly(readOnly);
    emit readOnlyChanged();
    emit paletteChanged();
}

void EditorSession::setSized(bool sized) {
    if (sized == m_sized)
        return;
    m_sized = sized;
    emit sizedChanged();
}

editor::Palette EditorSession::palette() const {
    editor::Palette palette;
    palette.text = hex(m_text);
    palette.background = hex(m_paper);
    palette.link = hex(m_link);
    palette.quoteLine = hex(m_quoteLine);
    palette.quoteText = hex(m_quoteText);
    palette.dark = m_dark;
    return editor::paletteFor(palette, m_channel.isReadOnly(), m_wholeDraft);
}

QColor EditorSession::shownPaper() const {
    const editor::Palette shown = palette();
    return shown.isValid() ? QColor(shown.background) : QColor(Qt::white);
}

void EditorSession::setHtml(const QString &body) {
    m_retried = false;
    load(body);
}

void EditorSession::start() {
    if (!m_loaded)
        setHtml(m_channel.html());
}

void EditorSession::load(const QString &body) {
    EditorRealm *web = realmObject();
    const bool wasReady = m_channel.isReady();
    if (!m_address.isEmpty())
        web->documents()->retire(m_address);
    m_address.clear();
    m_script.clear();
    m_loaded = true;
    const QString token = m_channel.load(body);
    if (m_documentHeight != -1) {
        m_documentHeight = -1;
        emit documentHeightChanged();
    }
    if (wasReady)
        emit readyChanged();
    emit stateChanged();
    if (web->profile()) {
        editor::Options options;
        options.readOnly = m_channel.isReadOnly();
        options.fill = !m_sized;
        options.palette = palette();
        options.textPx = m_textSize;
        m_loadedTextSize = m_textSize;
        options.fontFamily = m_fontFamily;
        m_loadedFontFamily = m_fontFamily;
        // The quoted original gets no editing script at all.
        m_script = options.readOnly ? editor::quotedScript(EditorWeb::quotedSource(), token, m_sized)
                                    : editor::bridgeScript(EditorWeb::shimSource(), EditorWeb::bridgeSource(), token, m_sized);
        if (!m_script.isEmpty())
            m_address = web->documents()->publish(editor::document(body, options).toUtf8());
    }
    m_reloads = 0;
    emit documentChanged();
    if (m_address.isEmpty())
        emit unavailable();
}

void EditorSession::requestContent(std::function<void(const QString &, const QString &)> done) {
    if (!done)
        return;
    m_channel.flush([this, done = std::move(done)] { done(m_channel.html(), m_channel.text()); });
}

bool EditorSession::isEmptyBody(const QString &html, const QString &text) {
    if (!text.trimmed().isEmpty())
        return false;
    for (const char *tag : {"<img", "<hr", "<table"}) {
        if (html.contains(QLatin1String(tag), Qt::CaseInsensitive))
            return false;
    }
    return true;
}

bool EditorSession::isEmpty() const {
    // Before the page's first report the text is not known: what was
    // loaded decides, and markup with words in it is not nothing.
    if (m_channel.text().isEmpty() && !m_channel.html().isEmpty()) {
        QString words = m_channel.html();
        bool inTag = false;
        QString plain;
        for (const QChar c : std::as_const(words)) {
            if (c == QLatin1Char('<'))
                inTag = true;
            else if (c == QLatin1Char('>'))
                inTag = false;
            else if (!inTag)
                plain += c;
        }
        plain.replace(QLatin1String("&nbsp;"), QLatin1String(" "));
        return isEmptyBody(m_channel.html(), plain);
    }
    return isEmptyBody(m_channel.html(), m_channel.text());
}

void EditorSession::focusStart() {
    emit focusRequested();
    m_channel.focusStart();
}

void EditorSession::focus() {
    emit focusRequested();
}

void EditorSession::exec(const QString &command, const QString &argument) {
    if (!m_channel.isReadOnly())
        m_channel.exec(command, argument);
}

void EditorSession::formatBlock(const QString &tag) {
    static const QStringList tags = {QStringLiteral("p"),  QStringLiteral("h1"), QStringLiteral("h2"),
                                     QStringLiteral("h3"), QStringLiteral("h4"), QStringLiteral("h5"),
                                     QStringLiteral("h6"), QStringLiteral("pre"), QStringLiteral("blockquote")};
    if (tags.contains(tag))
        exec(QStringLiteral("formatBlock"), tag);
}

void EditorSession::toggleQuote() {
    if (m_channel.state().block == QLatin1String("blockquote"))
        exec(QStringLiteral("outdent"));
    else
        exec(QStringLiteral("formatBlock"), QStringLiteral("blockquote"));
}

void EditorSession::createLink(const QString &address) {
    if (!address.isEmpty())
        exec(QStringLiteral("createLink"), address);
}

void EditorSession::clearFormatting() {
    exec(QStringLiteral("removeFormat"));
    exec(QStringLiteral("unlink"));
}

void EditorSession::setForeColor(const QColor &color) {
    if (color.isValid())
        exec(QStringLiteral("foreColor"), color.name(QColor::HexRgb));
}

void EditorSession::insertImage(const QString &contentId) {
    if (!contentId.isEmpty())
        exec(QStringLiteral("insertImage"), QStringLiteral("cid:") + contentId);
}

void EditorSession::consoleMessage(const QString &sourceId, const QString &message) {
    m_channel.consoleMessage(sourceId, message);
}

bool EditorSession::accepts(const QUrl &url) const {
    EditorWeb *web = EditorWeb::existing();
    EditorRealm *realm = web ? web->existingRealm(m_realm) : nullptr;
    return realm && !m_address.isEmpty() && url == m_address && realm->documents()->contains(url);
}

void EditorSession::loadFailed(const QUrl &url) {
    if (url != m_address)
        return;
    m_channel.rendererGone();
    emit readyChanged();
    emit unavailable();
}

void EditorSession::loadSucceeded(const QUrl &url) {
    if (url != m_address || m_channel.isReady())
        return;
    QTimer::singleShot(bridgeWaitMs, this, [this, address = m_address] {
        if (address != m_address || m_channel.isReady())
            return;
        if (m_reloads >= maxReloads) {
            emit unavailable();
            return;
        }
        m_reloads++;
        emit reloadRequested();
    });
}

void EditorSession::rendererGone() {
    const bool wasReady = m_channel.isReady();
    m_channel.rendererGone();
    if (wasReady)
        emit readyChanged();
    // The same content once more, then no more.
    if (!m_retried) {
        m_retried = true;
        load(m_channel.html());
        return;
    }
    emit unavailable();
}

} // namespace malachi::webview
