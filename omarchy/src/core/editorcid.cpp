// SPDX-FileCopyrightText: 2026 Vladislav Janeček
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/editorcid.h"

#include <QFile>
#include <QFileInfo>

namespace malachi::editor {

QString inlineMediaType(const QString &contentType) {
    QString type = contentType.trimmed().toLower();
    const qsizetype parameters = type.indexOf(QLatin1Char(';'));
    if (parameters >= 0)
        type = type.left(parameters).trimmed();
    return type;
}

QString checkInline(const QByteArray &data, const QString &contentType) {
    if (data.isEmpty())
        return QStringLiteral("inline image is empty");
    if (data.size() > MaxCidBytes)
        return QStringLiteral("inline image too big");
    if (!isInlinePictureType(contentType))
        return QStringLiteral("inline image is not a picture");
    return QString();
}

bool isInlinePictureType(const QString &contentType) {
    const QString type = inlineMediaType(contentType);
    return type.startsWith(QLatin1String("image/")) && type.size() > 6 && type != QLatin1String("image/svg+xml");
}

QString cidOfUrl(const QUrl &url) {
    if (!url.isValid() || url.scheme() != QLatin1String("cid") || url.hasQuery() || url.hasFragment() ||
        !url.authority().isEmpty())
        return QString();
    return url.path(QUrl::FullyDecoded);
}

std::optional<QByteArray> readInlineFile(const QString &path) {
    const QFileInfo info(path);
    if (path.isEmpty() || !info.isFile() || info.size() > MaxCidBytes)
        return std::nullopt;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const QByteArray data = file.read(MaxCidBytes + 1);
    if (data.size() > MaxCidBytes || file.error() != QFileDevice::NoError)
        return std::nullopt;
    return data;
}

void CidRegistry::registerFile(const QString &id, const QString &path, const QString &contentType) {
    m_entries.insert(id, Entry{path, contentType, nullptr});
}

void CidRegistry::registerFetcher(const QString &id, Fetcher fetch) {
    m_entries.insert(id, Entry{QString(), QString(), std::move(fetch)});
}

bool CidRegistry::registered(const QString &id) const {
    return m_entries.contains(id);
}

void CidRegistry::unregister(const QString &id) {
    m_entries.remove(id);
}

std::optional<CidRegistry::Entry> CidRegistry::lookup(const QString &id) const {
    const auto it = m_entries.constFind(id);
    if (it == m_entries.constEnd())
        return std::nullopt;
    return *it;
}

} // namespace malachi::editor
